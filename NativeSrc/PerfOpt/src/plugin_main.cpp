#include "common_opt.hpp"
#include "command_queue.hpp"
#include "gpu_engine.hpp"
#include "telemetry_hub.hpp"
#include "memory_governor.hpp"
#include "timeline_auditor.hpp"
#include "prewarmer.hpp"
#include "dock_panel.hpp"
#include "../../PublicSDK/aul2box_control.hpp"

#include "../../PublicSDK/automatic_output.hpp"

namespace sopt {

std::atomic<DWORD> g_host_ver{ 0 };
LOG_HANDLE*        g_logger      = nullptr;
CONFIG_HANDLE*     g_config      = nullptr;
CACHE_HANDLE*      g_cache       = nullptr;
EDIT_HANDLE*       g_edit_handle = nullptr;
HMODULE            g_dll_module  = nullptr;

// Explicit heap-managed singletons (NEVER static-destroyed inside DllMain!)
TelemetryHub*      g_telemetry   = nullptr;
static std::mutex  g_telemetry_life_mtx;
static std::shared_ptr<TelemetryHub> g_telemetry_sp;

std::shared_ptr<TelemetryHub> acquire_telemetry_hub() noexcept {
    try {
        std::lock_guard<std::mutex> lk(g_telemetry_life_mtx);
        return g_telemetry_sp;
    } catch (...) {
        return {};
    }
}
MemoryGovernor*    g_mem_gov     = nullptr;
OptCommandQueue*   g_cmd_queue   = nullptr;
OptGpuEngine*      g_gpu_engine  = nullptr;
AsyncPrewarmer*    g_prewarmer   = nullptr;
PerfDockPanel*     g_dock_panel  = nullptr;

extern SCRIPT_MODULE_TABLE g_sopt_mod_table;
extern FILTER_PLUGIN_TABLE g_filter_dispatch;
extern FILTER_PLUGIN_TABLE g_filter_fast_blur;
extern FILTER_PLUGIN_TABLE g_filter_fast_glow;
extern FILTER_PLUGIN_TABLE g_filter_fast_outline;
extern FILTER_PLUGIN_TABLE g_filter_resize_anime4k;
extern FILTER_PLUGIN_TABLE g_filter_oklab_key;
extern FILTER_PLUGIN_TABLE g_filter_noise_grain;

static COMMON_PLUGIN_TABLE g_common_table = {
    L"PerfOpt Performance Suite",
    L"PerfOpt Zero-Hook Official-SDK Performance Accelerator, Hardware GPU Profiler & Cooperative VRAM Governor v1.0.0"
};

static void reload_perfopt_settings() noexcept {
    const bool en     = aul2box_ctrl::read_setting(aul2box_ctrl::kPluginPerfOpt, 0) != 0;
    const int  budget = std::clamp(aul2box_ctrl::read_setting(aul2box_ctrl::kPluginPerfOpt, 1), 256, 8192);
    const bool aev    = aul2box_ctrl::read_setting(aul2box_ctrl::kPluginPerfOpt, 2) != 0;
    const int  hz     = std::clamp(aul2box_ctrl::read_setting(aul2box_ctrl::kPluginPerfOpt, 3), 2, 30);

    g_perfopt_enabled.store(en, std::memory_order_relaxed);
    g_perfopt_vram_budget_mb.store(budget, std::memory_order_relaxed);
    g_perfopt_auto_evict.store(aev, std::memory_order_relaxed);
    g_perfopt_telemetry_hz.store(hz, std::memory_order_relaxed);

    if (g_mem_gov) {
        g_mem_gov->reset_poll_throttle();
    }
    if (g_dock_panel) {
        g_dock_panel->update_refresh_rate(hz);
        g_dock_panel->request_repaint();
    }
}

static uint64_t on_self_vram_evict(int pressure_level, void*) noexcept {
    uint64_t freed = 0;
    try {
        if (pressure_level >= 2) {
            if (g_gpu_engine) freed += g_gpu_engine->request_purge();
        } else {
            if (g_gpu_engine) freed += g_gpu_engine->trim_cold_lru(10000ULL);
        }
        if (g_telemetry && g_gpu_engine) {
            g_telemetry->update_plugin_vram("PerfOpt", static_cast<double>(g_gpu_engine->pool_used_bytes()) / 1024.0);
        }
    } catch (...) {
    }
    return freed;
}

uint64_t perform_coordinated_purge(int pressure_level) noexcept {
    uint64_t freed = 0;
    try {
        if (g_telemetry) {
            g_telemetry->bump_cache_gen();
            // Invokes PerfOpt's own registered VRAM consumer callback AND every sibling plugin!
            freed += g_telemetry->notify_consumers(pressure_level);
        } else {
            freed += on_self_vram_evict(pressure_level, nullptr);
        }
        if (g_mem_gov && pressure_level >= 1) {
            g_mem_gov->trim_dxgi_driver();
        }
        if (g_mem_gov && pressure_level >= 2) {
            g_mem_gov->record_manual_eviction(freed);
        }
    } catch (...) {
    }
    return freed;
}

static void on_clear_cache(EDIT_SECTION* ) {
    try {
        perform_coordinated_purge(2);
        if (g_dock_panel) g_dock_panel->request_repaint();
        log_info(L"PerfOpt: VRAM pool, transient ring & cooperative caches purged + IDXGIDevice3::Trim()");
    } catch (...) {
    }
}

static void on_edit_menu(EDIT_SECTION* edit) {
    try {
        run_timeline_bottleneck_audit_in_section(edit);
        if (g_dock_panel) g_dock_panel->request_repaint();
    } catch (...) {
    }
}

static void on_event_frame_or_scene(void* ) {
    try {
        if (g_mem_gov) g_mem_gov->maybe_poll();
        if (g_prewarmer) g_prewarmer->on_frame_or_scene_changed();
    } catch (...) {
    }
}

static void on_event_edit_state(void* ) {
    try {
        if (g_prewarmer) g_prewarmer->on_edit_state_changed();
    } catch (...) {
    }
}

static void ensure_singletons() {
    {
        std::lock_guard<std::mutex> lk(g_telemetry_life_mtx);
        if (!g_telemetry_sp) {
            g_telemetry_sp = std::make_shared<TelemetryHub>();
            g_telemetry    = g_telemetry_sp.get();
        }
    }
    if (!g_mem_gov)    g_mem_gov    = new MemoryGovernor();
    if (!g_cmd_queue)  g_cmd_queue  = new OptCommandQueue();
    if (!g_gpu_engine) g_gpu_engine = new OptGpuEngine();
    if (!g_prewarmer)  g_prewarmer  = new AsyncPrewarmer();
    if (!g_dock_panel) g_dock_panel = new PerfDockPanel();

    if (g_telemetry) {
        g_telemetry->register_consumer_v2("PerfOpt", aul2box_bus::kBusSdkVersion, &on_self_vram_evict, nullptr);
    }
}

}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID ) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        sopt::g_dll_module = hModule;
        // Disable thread library calls; NEVER self-pin via LoadLibrary so .au2pkg hot-uninstall works!
        DisableThreadLibraryCalls(hModule);
    }
    // CRITICAL: NEVER release D3D11 COM objects or join threads inside DLL_PROCESS_DETACH!
    return TRUE;
}

extern "C" DWORD RequiredVersion() {
    return sopt::kMinHostVersion; // 2003500 (v2.00 beta35) with full runtime version gating
}

extern "C" COMMON_PLUGIN_TABLE* GetCommonPluginTable(void) {
    return &sopt::g_common_table;
}

extern "C" void InitializeLogger(LOG_HANDLE* logger) {
    sopt::g_logger = logger;
}

extern "C" void InitializeConfig(CONFIG_HANDLE* config) {
    sopt::g_config = config;
    if (config && config->app_data_path) {
        aul2box_ctrl::set_app_data_path(config->app_data_path);
    }
    sopt::reload_perfopt_settings();
}

extern "C" bool Aul2Box_PluginControl(int cmd, int arg, wchar_t* out_buf, int out_cap) {
    try {
        switch (cmd) {
        case aul2box_ctrl::kCtrlGetStatus: {
            const bool en     = sopt::is_perfopt_enabled();
            const int  budget = sopt::get_perfopt_vram_budget_mb();
            const int  hz     = sopt::get_perfopt_telemetry_hz();
            const uint32_t nodes = sopt::g_telemetry ? sopt::g_telemetry->registered_consumer_count() : 0u;
            wchar_t buf[160] = {};
            swprintf_s(buf, L"%s | Budget %d MB | %u Bus Nodes | %d Hz",
                       en ? L"Active" : L"Disabled", budget, nodes, hz);
            aul2box_ctrl::write_status_str(out_buf, out_cap, buf);
            return true;
        }
        case aul2box_ctrl::kCtrlReloadSettings:
            sopt::reload_perfopt_settings();
            aul2box_ctrl::write_status_str(out_buf, out_cap, L"PerfOpt settings reloaded");
            return true;
        case aul2box_ctrl::kCtrlEvictCache: {
            const uint64_t freed = sopt::perform_coordinated_purge(2);
            if (sopt::g_dock_panel) sopt::g_dock_panel->request_repaint();
            wchar_t buf[160] = {};
            swprintf_s(buf, L"PerfOpt evicted all caches (%.1f MB)",
                       static_cast<double>(freed) / (1024.0 * 1024.0));
            aul2box_ctrl::write_status_str(out_buf, out_cap, buf);
            return true;
        }
        case aul2box_ctrl::kCtrlOpenUI: {
            const sopt::AuditReport rep = sopt::run_timeline_bottleneck_audit();
            if (sopt::g_dock_panel) sopt::g_dock_panel->request_repaint();
            wchar_t buf[160] = {};
            swprintf_s(buf, L"Timeline audit done (%d objs, %zu findings)",
                       rep.objects_scanned, rep.findings.size());
            aul2box_ctrl::write_status_str(out_buf, out_cap, buf);
            return true;
        }
        case aul2box_ctrl::kCtrlSetEnabled:
            aul2box_ctrl::write_setting(aul2box_ctrl::kPluginPerfOpt, 0, arg ? 1 : 0);
            sopt::reload_perfopt_settings();
            return true;
        default:
            return false;
        }
    } catch (...) {
        return false;
    }
}

extern "C" void InitializeCache(CACHE_HANDLE* cache) {
    sopt::g_cache = cache;
}

extern "C" bool InitializePlugin(DWORD version) {
    try {
        sopt::g_host_ver.store(version, std::memory_order_relaxed);
        sopt::ensure_singletons();
        sopt::log_info(L"PerfOpt Zero-Hook Performance Accelerator & Hardware GPU Profiler Hub v1.0.0 initialized");
        return true;
    } catch (...) {
        return false;
    }
}

extern "C" void UninitializePlugin() {
    try {
        if (sopt::g_telemetry) {
            sopt::g_telemetry->unregister_consumer("PerfOpt");
        }
        if (sopt::g_prewarmer) {
            sopt::g_prewarmer->stop();
            delete sopt::g_prewarmer;
            sopt::g_prewarmer = nullptr;
        }
        if (sopt::g_dock_panel) {
            sopt::g_dock_panel->shutdown();
            delete sopt::g_dock_panel;
            sopt::g_dock_panel = nullptr;
        }
        if (sopt::g_mem_gov) {
            sopt::g_mem_gov->shutdown();
            delete sopt::g_mem_gov;
            sopt::g_mem_gov = nullptr;
        }
        if (sopt::g_cmd_queue) {
            // In-flight dispatch tokens survive cache eviction. Cancel them only at shutdown.
            sopt::g_cmd_queue->clear();
            delete sopt::g_cmd_queue;
            sopt::g_cmd_queue = nullptr;
        }
        if (sopt::g_gpu_engine) {
            sopt::g_gpu_engine->shutdown();
            delete sopt::g_gpu_engine;
            sopt::g_gpu_engine = nullptr;
        }
        {
            std::shared_ptr<sopt::TelemetryHub> old_hub;
            {
                std::lock_guard<std::mutex> lk(sopt::g_telemetry_life_mtx);
                old_hub = std::move(sopt::g_telemetry_sp);
                sopt::g_telemetry = nullptr;
            }
        }
        sopt::g_edit_handle = nullptr;
    } catch (...) {
    }
}

extern "C" void RegisterPlugin(HOST_APP_TABLE* host) {
    try {
        if (!host) return;
        sopt::ensure_singletons();

        const DWORD ver = sopt::g_host_ver.load(std::memory_order_relaxed);

        if (host->set_plugin_information) {
            host->set_plugin_information(sopt::g_common_table.information);
        }

        if (host->create_edit_handle) {
            sopt::g_edit_handle = host->create_edit_handle();
            if (ver >= sopt::kVerGetD3DDevice && sopt::g_edit_handle && sopt::g_edit_handle->get_direct3d_device) {
                ID3D11Device3* d3d = sopt::g_edit_handle->get_direct3d_device();
                if (d3d && sopt::g_mem_gov) {
                    sopt::g_mem_gov->bind_d3d_device(d3d);
                }
            }
        }

        if (ver >= sopt::kVerScriptModuleName && host->register_script_module_name) {
            host->register_script_module_name(&sopt::g_sopt_mod_table, L"PerfOpt");
        } else if (host->register_script_module) {
            host->register_script_module(&sopt::g_sopt_mod_table);
        }

        // Register Hidden PerfOpt::Dispatch + 6 Fast-Path GPU Filters (FLAG_HIDEMENU gated >= 2011000)
        const int hidden_flag = FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER
                              | ((ver >= sopt::kVerHideMenu) ? FILTER_PLUGIN_TABLE::FLAG_HIDEMENU : 0);
        sopt::g_filter_dispatch.flag       = hidden_flag;
        sopt::g_filter_fast_blur.flag      = hidden_flag;
        sopt::g_filter_fast_glow.flag      = hidden_flag;
        sopt::g_filter_fast_outline.flag   = hidden_flag;
        sopt::g_filter_resize_anime4k.flag = hidden_flag;
        sopt::g_filter_oklab_key.flag      = hidden_flag;
        sopt::g_filter_noise_grain.flag    = hidden_flag;

        if (host->register_filter_plugin) {
            host->register_filter_plugin(aul2box::automatic_dispatch<sopt::g_filter_dispatch>(ver));
            host->register_filter_plugin(aul2box::automatic_output<sopt::g_filter_fast_blur>(ver));
            host->register_filter_plugin(aul2box::automatic_output<sopt::g_filter_fast_glow>(ver));
            host->register_filter_plugin(aul2box::automatic_output<sopt::g_filter_fast_outline>(ver));
            host->register_filter_plugin(aul2box::automatic_output<sopt::g_filter_resize_anime4k>(ver));
            host->register_filter_plugin(aul2box::automatic_output<sopt::g_filter_oklab_key>(ver));
            host->register_filter_plugin(aul2box::automatic_output<sopt::g_filter_noise_grain>(ver));
        }

        if (host->register_clear_cache_handler) {
            host->register_clear_cache_handler(&sopt::on_clear_cache);
        }

        if (host->register_edit_menu) {
            host->register_edit_menu(L"Aul2Box\\PerfOpt Audit Timeline", &sopt::on_edit_menu);
        }

        // Register Event Listeners for Async Pre-Warmer (runtime version-gated >= 2011000)
        if (ver >= sopt::kVerEventListener && host->register_event_listener) {
            host->register_event_listener(EVENT_TYPE::CHANGE_EDIT_FRAME, nullptr, &sopt::on_event_frame_or_scene);
            host->register_event_listener(EVENT_TYPE::CHANGE_EDIT_SCENE, nullptr, &sopt::on_event_frame_or_scene);
            host->register_event_listener(EVENT_TYPE::CHANGE_EDIT_STATE, nullptr, &sopt::on_event_edit_state);
            if (sopt::g_prewarmer) {
                sopt::g_prewarmer->start();
            }
        }

        sopt::log_info(L"PerfOpt: Registered PerfOpt v2.0 bus, 7 GPU filters (16 DXBC shaders), Memory Governor, and Pre-Warmer");
    } catch (...) {
        sopt::log_error(L"PerfOpt: RegisterPlugin threw an unexpected exception");
    }
}
