#include "common_colorio.hpp"
#include "command_queue.hpp"
#include "gpu_engine.hpp"
#include "scope_window.hpp"
#include "grade_state.hpp"
#include "grade_window.hpp"
#include "hdr_codecs.hpp"
#include "../../PublicSDK/aul2box_bus.hpp"
#include "../../PublicSDK/aul2box_control.hpp"

#include "../../PublicSDK/automatic_output.hpp"

namespace scio {

std::atomic<DWORD> g_host_ver{ 0 };
LOG_HANDLE*        g_logger      = nullptr;
CONFIG_HANDLE*     g_config      = nullptr;
CACHE_HANDLE*      g_cache       = nullptr;
EDIT_HANDLE*       g_edit_handle = nullptr;
HMODULE            g_dll_module  = nullptr;

// Explicit-lifetime singletons (NEVER static-destroyed inside DllMain!)
ColorCommandQueue* g_cmd_queue    = nullptr;
ColorGpuEngine*    g_gpu_engine   = nullptr;
ScopeDockWindow*   g_scope_window = nullptr;
GradeStateStore*   g_grade_store  = nullptr;
GradeDockWindow*   g_grade_window = nullptr;

extern SCRIPT_MODULE_TABLE g_scio_mod_table;
extern FILTER_PLUGIN_TABLE g_filter_dispatch;
extern FILTER_PLUGIN_TABLE g_filter_aces_grade;
extern FILTER_PLUGIN_TABLE g_filter_gpu_scopes;
extern FILTER_PLUGIN_TABLE g_filter_curves_wheels;

namespace {

std::mutex                    g_prefs_mtx;
ProjectColorPrefs             g_prefs{};
aul2box_bus::ScopedMemoryConsumer* g_bus_consumer = nullptr;

void reload_colorio_settings() noexcept {
    const bool en  = aul2box_ctrl::read_setting(aul2box_ctrl::kPluginColorIO, 0) != 0;
    const int  ws  = std::clamp(aul2box_ctrl::read_setting(aul2box_ctrl::kPluginColorIO, 1), 0, 2);
    const int  lq  = std::clamp(aul2box_ctrl::read_setting(aul2box_ctrl::kPluginColorIO, 2), 0, 2);
    const bool hdr = aul2box_ctrl::read_setting(aul2box_ctrl::kPluginColorIO, 3) != 0;
    const int  fps = std::clamp(aul2box_ctrl::read_setting(aul2box_ctrl::kPluginColorIO, 4), 10, 60);

    g_colorio_enabled.store(en, std::memory_order_relaxed);
    g_colorio_working_space.store(ws, std::memory_order_relaxed);
    const int prev_lq = g_colorio_lut_quality.exchange(lq, std::memory_order_relaxed);
    g_colorio_auto_hdr.store(hdr, std::memory_order_relaxed);
    g_colorio_scope_fps.store(fps, std::memory_order_relaxed);

    if (prev_lq != lq && g_gpu_engine) {
        g_gpu_engine->invalidate_lut_cache();
    }
    if (g_scope_window) {
        g_scope_window->update_refresh_rate(fps);
    }
}

COMMON_PLUGIN_TABLE g_common_table = {
    L"ColorIO ACES 2.0 & Native HDR Suite",
    L"ColorIO Wide-Gamut ACEScg + ACES 2.0 JMh DRT + .cube 3D LUT + Async GPU Scopes + EXR ZIP/Tiled/AOV v1.0.0"
};

uint64_t on_cooperative_evict(int pressure_level, void* ) {
    try {
        if (!g_gpu_engine) return 0ULL;
        if (pressure_level >= aul2box_bus::kPressureCrit) {
            return g_gpu_engine->request_purge();
        }
        return g_gpu_engine->trim_cold_lru(5000ULL);
    } catch (...) {
        return 0ULL;
    }
}

void on_clear_cache(EDIT_SECTION* ) {
    try {
        if (g_gpu_engine) g_gpu_engine->request_purge();
        if (g_scope_window) g_scope_window->request_repaint();
        log_info(L"ColorIO: VRAM scratch pool cleared (ClearState+Flush armed)");
    } catch (...) {
    }
}

void on_project_load(PROJECT_FILE* project) {
    try {
        ProjectColorPrefs p{};
        if (project && project->get_param_string) {
            if (LPCSTR s = project->get_param_string("default_idt")) {
                p.default_idt = clamp_i(std::atoi(s), 0, 9);
            }
            if (LPCSTR s = project->get_param_string("default_odt")) {
                p.default_odt = clamp_i(std::atoi(s), 0, static_cast<int>(kMaxOdtMode));
            }
            if (LPCSTR s = project->get_param_string("scope_mode")) {
                p.scope_mode = clamp_i(std::atoi(s), 0, 4);
            }
            if (LPCSTR s = project->get_param_string("scope_vector_oklab")) {
                p.scope_vector_oklab = (std::atoi(s) != 0);
            }
            if (LPCSTR s = project->get_param_string("exr_compression")) {
                p.exr_compression = clamp_i(std::atoi(s), 0, 3);
            }
            if (LPCSTR s = project->get_param_string("exr_half_float")) {
                p.exr_half_float = (std::atoi(s) != 0);
            }
            if (LPCSTR s = project->get_param_string("hdr_ceiling")) {
                float v = std::strtof(s, nullptr);
                if (std::isfinite(v)) p.hdr_ceiling = clamp_f(v, 1.0f, 16.0f);
            }
            if (LPCSTR s = project->get_param_string("exr_aov_layer")) {
                if (s[0] != '\0') p.exr_aov_layer = s;
            }
        }
        set_project_prefs(p);
        if (g_scope_window) {
            g_scope_window->set_mode(p.scope_mode);
            g_scope_window->request_repaint();
        }
    } catch (...) {
    }
}

void on_project_save(PROJECT_FILE* project) {
    try {
        if (!project || !project->set_param_string) return;
        const ProjectColorPrefs p = get_project_prefs();

        char buf[64];
        std::snprintf(buf, sizeof(buf), "%d", p.default_idt);
        project->set_param_string("default_idt", buf);

        std::snprintf(buf, sizeof(buf), "%d", p.default_odt);
        project->set_param_string("default_odt", buf);

        std::snprintf(buf, sizeof(buf), "%d", p.scope_mode);
        project->set_param_string("scope_mode", buf);

        project->set_param_string("scope_vector_oklab", p.scope_vector_oklab ? "1" : "0");
        std::snprintf(buf, sizeof(buf), "%d", clamp_i(p.exr_compression, 0, 3));
        project->set_param_string("exr_compression",    buf);
        project->set_param_string("exr_half_float",     p.exr_half_float     ? "1" : "0");
        project->set_param_string("exr_aov_layer",      p.exr_aov_layer.empty() ? "RGB" : p.exr_aov_layer.c_str());

        std::snprintf(buf, sizeof(buf), "%.3f", static_cast<double>(p.hdr_ceiling));
        project->set_param_string("hdr_ceiling", buf);
    } catch (...) {
    }
}

void on_file_drop(EDIT_SECTION* edit, LPCWSTR file) {
    try {
        if (!edit || !file || file[0] == L'\0') return;
        int layer = (edit->info) ? edit->info->layer : 0;
        int frame = (edit->info) ? edit->info->frame : 0;
        if (edit->get_mouse_layer_frame) {
            int ml = 0, mf = 0;
            if (edit->get_mouse_layer_frame(&ml, &mf)) {
                layer = ml;
                frame = mf;
            }
        }
        if (edit->create_object_from_media_file) {
            edit->create_object_from_media_file(file, layer, frame, 0);
        }
    } catch (...) {
    }
}

void ensure_singletons() {
    if (!g_cmd_queue)    g_cmd_queue    = new ColorCommandQueue();
    if (!g_gpu_engine)   g_gpu_engine   = new ColorGpuEngine();
    if (!g_scope_window) g_scope_window = new ScopeDockWindow();
    if (!g_grade_store) {
        g_grade_store = new GradeStateStore();
        g_grade_store->load_from_disk();
    }
    if (!g_grade_window) g_grade_window = new GradeDockWindow();
    if (!g_bus_consumer) g_bus_consumer = new aul2box_bus::ScopedMemoryConsumer();
}

void on_reload_language(void* ) {
    try {
        if (g_grade_window) g_grade_window->request_repaint();
        if (g_scope_window) g_scope_window->request_repaint();
    } catch (...) {
    }
}

void on_change_focus_object(void* ) {
    try {
        if (g_grade_window) g_grade_window->notify_host_focus_changed();
    } catch (...) {
    }
}

}

ProjectColorPrefs get_project_prefs() {
    std::lock_guard<std::mutex> lk(g_prefs_mtx);
    return g_prefs;
}

void set_project_prefs(const ProjectColorPrefs& prefs) {
    std::lock_guard<std::mutex> lk(g_prefs_mtx);
    g_prefs = prefs;
}

void update_project_prefs_cb(void (*fn)(ProjectColorPrefs&, void*), void* ctx) {
    if (!fn) return;
    std::lock_guard<std::mutex> lk(g_prefs_mtx);
    fn(g_prefs, ctx);
}

}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID ) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        scio::g_dll_module = hModule;
        // Disable thread notifications; NEVER self-pin via LoadLibrary so .au2pkg hot-uninstall works!
        DisableThreadLibraryCalls(hModule);
    }
    return TRUE;
}

extern "C" DWORD RequiredVersion() {
    return scio::kMinHostVersion; // 2003500 with full runtime version gating
}

extern "C" COMMON_PLUGIN_TABLE* GetCommonPluginTable(void) {
    return &scio::g_common_table;
}

extern "C" void InitializeLogger(LOG_HANDLE* logger) {
    scio::g_logger = logger;
}

extern "C" void InitializeConfig(CONFIG_HANDLE* config) {
    scio::g_config = config;
    if (config && config->app_data_path) {
        aul2box_ctrl::set_app_data_path(config->app_data_path);
    }
    scio::reload_colorio_settings();
}

extern "C" bool Aul2Box_PluginControl(int cmd, int arg, wchar_t* out_buf, int out_cap) {
    try {
        switch (cmd) {
        case aul2box_ctrl::kCtrlGetStatus: {
            static constexpr const wchar_t* kSpaces[] = { L"ACEScg", L"Linear sRGB", L"Rec.709" };
            static constexpr const wchar_t* kLuts[]   = { L"17pt", L"33pt", L"65pt" };
            const bool en  = scio::is_colorio_enabled();
            const int  ws  = scio::get_default_working_space();
            const int  lq  = scio::get_lut_quality();
            const int  fps = scio::get_scope_refresh_fps();
            wchar_t buf[160] = {};
            swprintf_s(buf, L"%s | %s | %s LUT | %d FPS",
                       en ? L"Active" : L"Disabled", kSpaces[ws], kLuts[lq], fps);
            aul2box_ctrl::write_status_str(out_buf, out_cap, buf);
            return true;
        }
        case aul2box_ctrl::kCtrlReloadSettings:
            scio::reload_colorio_settings();
            aul2box_ctrl::write_status_str(out_buf, out_cap, L"ColorIO settings reloaded");
            return true;
        case aul2box_ctrl::kCtrlEvictCache:
            scio::on_cooperative_evict(aul2box_bus::kPressureCrit, nullptr);
            if (scio::g_scope_window) scio::g_scope_window->request_repaint();
            aul2box_ctrl::write_status_str(out_buf, out_cap, L"ColorIO LUT & VRAM cache cleared");
            return true;
        case aul2box_ctrl::kCtrlOpenUI:
            if (scio::g_grade_window && scio::g_grade_window->hwnd()) {
                scio::g_grade_window->present_and_focus();
                aul2box_ctrl::write_status_str(out_buf, out_cap, L"ColorIO Curves & Wheels opened");
                return true;
            }
            return false;
        case aul2box_ctrl::kCtrlSetEnabled:
            aul2box_ctrl::write_setting(aul2box_ctrl::kPluginColorIO, 0, arg ? 1 : 0);
            scio::reload_colorio_settings();
            return true;
        default:
            return false;
        }
    } catch (...) {
        return false;
    }
}

extern "C" void InitializeCache(CACHE_HANDLE* cache) {
    scio::g_cache = cache;
}

extern "C" bool InitializePlugin(DWORD version) {
    try {
        scio::g_host_ver.store(version, std::memory_order_relaxed);
        scio::ensure_singletons();
        scio::log_info(L"ColorIO v1.0.0 initialized (ACES 2.0 JMh / AP1 / .cube 3D LUT / Async GPU Scopes / EXR ZIP+Tiled+AOV)");
        return true;
    } catch (...) {
        return false;
    }
}

extern "C" void UninitializePlugin() {
    try {
        if (scio::g_bus_consumer) {
            scio::g_bus_consumer->unregister();
            delete scio::g_bus_consumer;
            scio::g_bus_consumer = nullptr;
        }
        if (scio::g_grade_window) {
            scio::g_grade_window->shutdown();
            delete scio::g_grade_window;
            scio::g_grade_window = nullptr;
        }
        if (scio::g_grade_store) {
            scio::g_grade_store->save_if_dirty();
            delete scio::g_grade_store;
            scio::g_grade_store = nullptr;
        }
        if (scio::g_scope_window) {
            scio::g_scope_window->shutdown();
            delete scio::g_scope_window;
            scio::g_scope_window = nullptr;
        }
        if (scio::g_cmd_queue) {
            // In-flight dispatch tokens survive cache eviction. Cancel them only at shutdown.
            scio::g_cmd_queue->clear();
            delete scio::g_cmd_queue;
            scio::g_cmd_queue = nullptr;
        }
        if (scio::g_gpu_engine) {
            scio::g_gpu_engine->shutdown();
            delete scio::g_gpu_engine;
            scio::g_gpu_engine = nullptr;
        }
        scio::g_edit_handle = nullptr;
    } catch (...) {
    }
}

extern "C" void RegisterPlugin(HOST_APP_TABLE* host) {
    try {
        if (!host) return;
        scio::ensure_singletons();

        const DWORD ver = scio::g_host_ver.load(std::memory_order_relaxed);

        if (host->set_plugin_information) {
            host->set_plugin_information(scio::g_common_table.information);
        }

        if (host->create_edit_handle) {
            scio::g_edit_handle = host->create_edit_handle();
        }

        if (host->register_input_plugin) {
            host->register_input_plugin(&scio::g_hdr_input_table);
        }
        if (host->register_output_plugin) {
            scio::g_hdr_output_table.flag = OUTPUT_PLUGIN_TABLE::FLAG_VIDEO | OUTPUT_PLUGIN_TABLE::FLAG_IMAGE;
            if (ver >= scio::kVerOutputProjCfg) {
                scio::g_hdr_output_table.flag |= OUTPUT_PLUGIN_TABLE::FLAG_PROJECT_CONFIG;
            }
            host->register_output_plugin(&scio::g_hdr_output_table);
        }

        scio::g_filter_dispatch.flag   = FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER;
        scio::g_filter_aces_grade.flag = FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER;
        scio::g_filter_gpu_scopes.flag = FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER;
        if (ver >= scio::kVerHideMenu) {
            scio::g_filter_dispatch.flag   |= FILTER_PLUGIN_TABLE::FLAG_HIDEMENU;
            scio::g_filter_aces_grade.flag |= FILTER_PLUGIN_TABLE::FLAG_HIDEMENU;
            scio::g_filter_gpu_scopes.flag |= FILTER_PLUGIN_TABLE::FLAG_HIDEMENU;
        }
        if (host->register_filter_plugin) {
            host->register_filter_plugin(aul2box::automatic_dispatch<scio::g_filter_dispatch>(ver));
            host->register_filter_plugin(aul2box::automatic_output<scio::g_filter_aces_grade>(ver));
            host->register_filter_plugin(aul2box::automatic_output<scio::g_filter_gpu_scopes>(ver));
            host->register_filter_plugin(aul2box::automatic_output<scio::g_filter_curves_wheels>(ver));
        }

        if (ver >= scio::kVerScriptModuleName && host->register_script_module_name) {
            host->register_script_module_name(&scio::g_scio_mod_table, L"ColorIO");
        } else if (host->register_script_module) {
            host->register_script_module(&scio::g_scio_mod_table);
        }

        if (host->register_project_load_handler) {
            host->register_project_load_handler(&scio::on_project_load);
        }
        if (host->register_project_save_handler) {
            host->register_project_save_handler(&scio::on_project_save);
        }

        if (host->register_clear_cache_handler) {
            host->register_clear_cache_handler(&scio::on_clear_cache);
        }

        if (ver >= scio::kVerFileDrop && host->register_file_drop_handler) {
            host->register_file_drop_handler(
                L"ColorIO HDR Image (.exr/.hdr/.pfm)",
                L"HDR Image (*.exr;*.hdr;*.pic;*.pfm)\0*.exr;*.hdr;*.pic;*.pfm\0",
                &scio::on_file_drop);
        }

        if (scio::g_grade_window) {
            scio::g_grade_window->create_and_register(host);
        }
        if (host->register_event_listener) {
            host->register_event_listener(EVENT_TYPE::RELOAD_LANGUAGE, nullptr, &scio::on_reload_language);
            host->register_event_listener(EVENT_TYPE::CHANGE_FOCUS_OBJECT, nullptr, &scio::on_change_focus_object);
        }

        if (scio::g_bus_consumer) {
            scio::g_bus_consumer->register_now("ColorIO", &scio::on_cooperative_evict, nullptr);
        }

        scio::log_info(L"ColorIO: Registered HDR Input/Output, 4 GPU Filters, Scopes & Grading Windows, PerfOpt v2 Bus & AOV Meta");
    } catch (...) {
        scio::log_error(L"ColorIO: RegisterPlugin threw an unexpected exception");
    }
}

extern "C" ID3D11ShaderResourceView* ColorIO_GetLut3DSRV() {
    try {
        return scio::g_gpu_engine ? scio::g_gpu_engine->get_last_lut_srv() : nullptr;
    } catch (...) {
        return nullptr;
    }
}

extern "C" ID3D11ShaderResourceView* ColorIO_GetLastLutSRV() {
    return ColorIO_GetLut3DSRV();
}

extern "C" bool Aul2Box_GetAovMeta(uint32_t channel_id, Aul2AovMeta* out_meta) {
    try {
        return scio::g_gpu_engine ? scio::g_gpu_engine->get_aov_meta(channel_id, out_meta) : false;
    } catch (...) {
        return false;
    }
}
