#include "common_textvec.hpp"
#include "vector_types.hpp"
#include "gpu_renderer.hpp"
#include "../../PublicSDK/aul2box_bus.hpp"
#include "../../PublicSDK/aul2box_control.hpp"

#include "../../PublicSDK/automatic_output.hpp"

namespace textvec {

std::atomic<DWORD> g_host_version{ 0 };
LOG_HANDLE*        g_logger     = nullptr;
CONFIG_HANDLE*     g_config     = nullptr;
CACHE_HANDLE*      g_cache      = nullptr;
HMODULE            g_dll_module = nullptr;
static EDIT_HANDLE* g_edit_handle = nullptr;

// Live settings (reloaded hot via Aul2Box_PluginControl)
std::atomic<bool> g_cfg_enabled{ true };
std::atomic<int>  g_cfg_glyph_cache_max{ 2048 };
std::atomic<int>  g_cfg_stroke_precision{ 1 };
std::atomic<int>  g_cfg_mtsdf_size{ 1 };

static void reload_settings() noexcept {
    g_cfg_enabled.store(aul2box_ctrl::read_setting(aul2box_ctrl::kPluginTextVec, 0) != 0, std::memory_order_relaxed);
    g_cfg_glyph_cache_max.store(aul2box_ctrl::read_setting(aul2box_ctrl::kPluginTextVec, 1), std::memory_order_relaxed);
    g_cfg_stroke_precision.store(aul2box_ctrl::read_setting(aul2box_ctrl::kPluginTextVec, 2), std::memory_order_relaxed);
    g_cfg_mtsdf_size.store(aul2box_ctrl::read_setting(aul2box_ctrl::kPluginTextVec, 3), std::memory_order_relaxed);
    if (g_gpu_renderer) {
        try {
            g_gpu_renderer->apply_settings();
        } catch (...) {
        }
    }
}

// Deterministic heap singletons: constructed in InitializePlugin(), destroyed in UninitializePlugin()
// NEVER inside DllMain or static destructors (immune to OS loader lock deadlocks!).
RenderCommandQueue*                  g_cmd_queue    = nullptr;
VectorGpuRenderer*                   g_gpu_renderer = nullptr;
aul2box_bus::ScopedMemoryConsumer*   g_bus_consumer = nullptr;

static uint64_t on_cooperative_evict(int pressure_level, void*) {
    try {
        if (!g_gpu_renderer) return 0;
        const bool hard = (pressure_level >= aul2box_bus::kPressureCrit);
        return g_gpu_renderer->evict_memory(hard);
    } catch (...) {
        return 0;
    }
}

extern SCRIPT_MODULE_TABLE g_svec_mod_table;
extern FILTER_PLUGIN_TABLE g_filter_svg_lottie;
extern FILTER_PLUGIN_TABLE g_filter_mtsdf_text;
extern FILTER_PLUGIN_TABLE g_filter_shape_layer;
extern FILTER_PLUGIN_TABLE g_filter_dispatch;

static void on_clear_cache(EDIT_SECTION* ) {
    try {
        if (g_gpu_renderer) g_gpu_renderer->clear_cache();
        log_info(L"TextVec: SVG/Lottie, DirectWrite, MTSDF Atlas, and MSAA RT caches cleared");
    } catch (...) {
    }
}

// Official File Drop Handler for .svg & .json (Lottie) files (gated >= v2.1.10 / 2011000)
static void on_file_drop(EDIT_SECTION* edit, LPCWSTR file) {
    try {
        if (!edit || !file || file[0] == L'\0') return;
        std::wstring wpath(file);
        std::wstring ext = get_lower_ext_w(wpath);
        if (ext != L".svg" && ext != L".json") return;

        int length = 0;
        if (g_gpu_renderer) {
            FileInfoSummary info = g_gpu_renderer->get_file_info_cpu(wpath);
            if (!info.valid) return;
            if (info.format == 2 && info.duration_ms > 0 && edit->info && edit->info->rate > 0 && edit->info->scale > 0) {
                double scene_fps = static_cast<double>(edit->info->rate) / static_cast<double>(edit->info->scale);
                int frames = static_cast<int>(std::ceil((static_cast<double>(info.duration_ms) * 0.001) * scene_fps));
                length = clamp_i(frames, 1, 36000);
            }
        }

        int layer = (edit->info) ? edit->info->layer : 0;
        int frame = (edit->info) ? edit->info->frame : 0;
        if (edit->get_mouse_layer_frame) {
            int ml = 0, mf = 0;
            if (edit->get_mouse_layer_frame(&ml, &mf)) {
                layer = ml;
                frame = mf;
            }
        }

        if (!edit->create_object) return;
        OBJECT_HANDLE obj = edit->create_object(L"TextVec SVG & Lottie", layer, frame, length);
        if (!obj) return;

        if (edit->set_object_item_value) {
            std::string utf8_path = wide_to_utf8(wpath);
            edit->set_object_item_value(obj, L"TextVec SVG & Lottie", L"Vector File", utf8_path.c_str());
        }
        if (edit->set_focus_object) {
            edit->set_focus_object(obj);
        }
    } catch (...) {
    }
}

}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID ) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        textvec::g_dll_module = hModule;
        DisableThreadLibraryCalls(hModule);
    }
    // CRITICAL: NEVER release D3D11/DirectWrite COM objects or call FreeLibrary inside DLL_PROCESS_DETACH!
    return TRUE;
}

extern "C" DWORD RequiredVersion() {
    return textvec::kMinHostVersion; // 2003500 (v2.00 beta35) with strict runtime feature gating
}

extern "C" void InitializeLogger(LOG_HANDLE* logger) {
    textvec::g_logger = logger;
}

extern "C" void InitializeConfig(CONFIG_HANDLE* config) {
    textvec::g_config = config;
    if (config && config->app_data_path) {
        aul2box_ctrl::set_app_data_path(config->app_data_path);
    }
    textvec::reload_settings();
}

extern "C" void InitializeCache(CACHE_HANDLE* cache) {
    textvec::g_cache = cache;
}

extern "C" bool InitializePlugin(DWORD version) {
    try {
        textvec::g_host_version.store(version, std::memory_order_relaxed);
        if (!textvec::g_cmd_queue) {
            textvec::g_cmd_queue = new textvec::RenderCommandQueue();
        }
        if (!textvec::g_gpu_renderer) {
            textvec::g_gpu_renderer = new textvec::VectorGpuRenderer();
        }
        if (!textvec::g_bus_consumer) {
            textvec::g_bus_consumer = new aul2box_bus::ScopedMemoryConsumer();
        }
        textvec::log_info(L"TextVec Native SVG/Lottie + Variable Fonts/COLRv1 + LRU 2048 MTSDF Engine v1.0.0 initialized");
        return true;
    } catch (...) {
        return false;
    }
}

extern "C" void UninitializePlugin() {
    try {
        if (textvec::g_bus_consumer) {
            textvec::g_bus_consumer->unregister();
            delete textvec::g_bus_consumer;
            textvec::g_bus_consumer = nullptr;
        }
        if (textvec::g_cmd_queue) {
            // In-flight dispatch tokens survive cache eviction. Cancel them only at shutdown.
            textvec::g_cmd_queue->clear();
            delete textvec::g_cmd_queue;
            textvec::g_cmd_queue = nullptr;
        }
        if (textvec::g_gpu_renderer) {
            textvec::g_gpu_renderer->shutdown();
            delete textvec::g_gpu_renderer;
            textvec::g_gpu_renderer = nullptr;
        }
        textvec::g_edit_handle = nullptr;
    } catch (...) {
    }
}

extern "C" void RegisterPlugin(HOST_APP_TABLE* host) {
    try {
        if (!host) return;

        if (!textvec::g_cmd_queue)    textvec::g_cmd_queue    = new textvec::RenderCommandQueue();
        if (!textvec::g_gpu_renderer) textvec::g_gpu_renderer = new textvec::VectorGpuRenderer();
        if (!textvec::g_bus_consumer) textvec::g_bus_consumer = new aul2box_bus::ScopedMemoryConsumer();
        textvec::g_bus_consumer->register_now("TextVec", &textvec::on_cooperative_evict, nullptr);

        const DWORD ver = textvec::g_host_version.load(std::memory_order_relaxed);

        if (host->set_plugin_information) {
            host->set_plugin_information(L"TextVec SVG/Lottie + DirectWrite Variable Fonts & Analytical MTSDF Engine v1.0.0");
        }

        if (host->create_edit_handle) {
            textvec::g_edit_handle = host->create_edit_handle();
        }

        // Register Script Module "TextVec" (runtime-gated >= beta45 / 2004500)
        if (ver >= textvec::kVerScriptModuleName && host->register_script_module_name) {
            host->register_script_module_name(&textvec::g_svec_mod_table, L"TextVec");
        } else if (host->register_script_module) {
            host->register_script_module(&textvec::g_svec_mod_table);
        }

        // Gate FLAG_USERDATA strictly on host >= v2.00 beta56 (2005600) and FLAG_HIDEMENU on host >= v2.1.10 (2011000)
        const DWORD ud_flag = (ver >= textvec::kVerUserDataSafe) ? FILTER_PLUGIN_TABLE::FLAG_USERDATA : 0u;
        textvec::g_filter_svg_lottie.flag  = FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_INPUT | ud_flag;
        textvec::g_filter_mtsdf_text.flag  = FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_INPUT | ud_flag;
        textvec::g_filter_shape_layer.flag = FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_INPUT | ud_flag;

        textvec::g_filter_dispatch.flag = FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER;
        if (ver >= textvec::kVerHideMenu) {
            textvec::g_filter_dispatch.flag |= FILTER_PLUGIN_TABLE::FLAG_HIDEMENU;
        }

        if (host->register_filter_plugin) {
            host->register_filter_plugin(aul2box::automatic_output<textvec::g_filter_svg_lottie>(ver));
            host->register_filter_plugin(aul2box::automatic_output<textvec::g_filter_mtsdf_text>(ver));
            host->register_filter_plugin(aul2box::automatic_output<textvec::g_filter_shape_layer>(ver));
            host->register_filter_plugin(aul2box::automatic_dispatch<textvec::g_filter_dispatch>(ver));
        }

        if (host->register_clear_cache_handler) {
            host->register_clear_cache_handler(&textvec::on_clear_cache);
        }

        // Gate register_file_drop_handler strictly on host >= v2.1.10 (2011000)
        if (ver >= textvec::kVerFileDrop && host->register_file_drop_handler) {
            host->register_file_drop_handler(
                L"TextVec SVG & Lottie",
                L"Vector Files (*.svg;*.json)\0*.svg;*.json\0",
                &textvec::on_file_drop);
        }

        textvec::log_info(L"TextVec: Registered TextVec module, 3 user media objects, TextVec::Dispatch, and SVG/JSON file drop");
    } catch (...) {
        textvec::log_error(L"TextVec: RegisterPlugin threw an unexpected exception");
    }
}

extern "C" bool Aul2Box_PluginControl(int cmd, int arg, wchar_t* out_buf, int out_cap) {
    try {
        switch (cmd) {
        case aul2box_ctrl::kCtrlGetStatus: {
            const bool en = textvec::g_cfg_enabled.load(std::memory_order_relaxed);
            const int cache_max = textvec::g_cfg_glyph_cache_max.load(std::memory_order_relaxed);
            const int mtsdf_idx = textvec::g_cfg_mtsdf_size.load(std::memory_order_relaxed);
            static constexpr int kMtsdfPx[3] = { 32, 48, 64 };
            const int mtsdf_px = kMtsdfPx[(mtsdf_idx >= 0 && mtsdf_idx < 3) ? mtsdf_idx : 1];
            wchar_t buf[160] = {};
            swprintf_s(buf, L"%s | Cache %d | MTSDF %dpx",
                       en ? L"Active" : L"Disabled", cache_max, mtsdf_px);
            aul2box_ctrl::write_status_str(out_buf, out_cap, buf);
            return true;
        }
        case aul2box_ctrl::kCtrlReloadSettings:
            textvec::reload_settings();
            aul2box_ctrl::write_status_str(out_buf, out_cap, L"TextVec settings reloaded");
            return true;
        case aul2box_ctrl::kCtrlEvictCache: {
            const uint64_t freed = textvec::on_cooperative_evict(aul2box_bus::kPressureCrit, nullptr);
            wchar_t buf[160] = {};
            if (freed > 0) {
                swprintf_s(buf, L"TextVec glyph cache cleared (%.1f MB)", static_cast<double>(freed) / (1024.0 * 1024.0));
            } else {
                swprintf_s(buf, L"TextVec glyph cache cleared");
            }
            aul2box_ctrl::write_status_str(out_buf, out_cap, buf);
            return true;
        }
        case aul2box_ctrl::kCtrlOpenUI:
            return false;
        case aul2box_ctrl::kCtrlSetEnabled:
            aul2box_ctrl::write_setting(aul2box_ctrl::kPluginTextVec, 0, arg ? 1 : 0);
            textvec::reload_settings();
            return true;
        default:
            return false;
        }
    } catch (...) {
        return false;
    }
}
