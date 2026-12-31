#include "common_smartfx.hpp"
#include "command_queue.hpp"
#include "gpu_engine.hpp"
#include "../../PublicSDK/aul2box_bus.hpp"
#include "../../PublicSDK/aul2box_control.hpp"

#include "../../PublicSDK/automatic_output.hpp"

namespace sai {

std::atomic<DWORD> g_host_version{ 0 };
LOG_HANDLE*        g_logger     = nullptr;
CONFIG_HANDLE*     g_config     = nullptr;
CACHE_HANDLE*      g_cache      = nullptr;
HMODULE            g_dll_module = nullptr;
static EDIT_HANDLE* g_edit_handle = nullptr;

// Live settings (reloaded hot via Aul2Box_PluginControl)
std::atomic<bool> g_cfg_enabled{ true };
std::atomic<bool> g_cfg_use_directml{ true };
std::atomic<bool> g_cfg_fp16_inference{ true };
std::atomic<int>  g_cfg_max_infer_res{ 2 };

static void reload_settings() noexcept {
    const bool prev_dml  = g_cfg_use_directml.load(std::memory_order_relaxed);
    const bool prev_fp16 = g_cfg_fp16_inference.load(std::memory_order_relaxed);
    const bool next_dml  = aul2box_ctrl::read_setting(aul2box_ctrl::kPluginSmartFX, 1) != 0;
    const bool next_fp16 = aul2box_ctrl::read_setting(aul2box_ctrl::kPluginSmartFX, 2) != 0;
    g_cfg_enabled.store(aul2box_ctrl::read_setting(aul2box_ctrl::kPluginSmartFX, 0) != 0, std::memory_order_relaxed);
    g_cfg_use_directml.store(next_dml, std::memory_order_relaxed);
    g_cfg_fp16_inference.store(next_fp16, std::memory_order_relaxed);
    g_cfg_max_infer_res.store(aul2box_ctrl::read_setting(aul2box_ctrl::kPluginSmartFX, 3), std::memory_order_relaxed);
    if ((prev_dml != next_dml || prev_fp16 != next_fp16) && g_gpu_engine) {
        try {
            g_gpu_engine->notify_settings_changed();
        } catch (...) {
        }
    }
}

// Explicit heap singletons: NEVER destroyed inside static destructors or DllMain!
CommandQueue*                      g_cmd_queue    = nullptr;
GpuEngine*                         g_gpu_engine   = nullptr;
aul2box_bus::ScopedMemoryConsumer* g_bus_consumer = nullptr;

extern SCRIPT_MODULE_TABLE g_sai_mod_table;
extern FILTER_PLUGIN_TABLE g_filter_dispatch;
extern FILTER_PLUGIN_TABLE g_filter_anime4k;
extern FILTER_PLUGIN_TABLE g_filter_depth_relight;
extern FILTER_PLUGIN_TABLE g_filter_matting;
extern FILTER_PLUGIN_TABLE g_filter_denoise;
extern FILTER_PLUGIN_TABLE g_filter_frame_interp;
extern FILTER_PLUGIN_TABLE g_filter_inpaint;

static uint64_t on_cooperative_evict(int pressure_level, void*) {
    try {
        return g_gpu_engine ? g_gpu_engine->evict_vram(pressure_level) : 0ULL;
    } catch (...) {
        return 0ULL;
    }
}

static void on_clear_cache(EDIT_SECTION*) {
    try {
        if (g_gpu_engine) {
            g_gpu_engine->clear_vram_cache();
        }
        log_info(L"SmartFX: VRAM pool, D3D12 interop surfaces, shared SRVs and ORT sessions cleared");
    } catch (...) {
    }
}

static void ensure_singletons() {
    if (!g_cmd_queue)    g_cmd_queue    = new CommandQueue();
    if (!g_gpu_engine)   g_gpu_engine   = new GpuEngine();
    if (!g_bus_consumer) g_bus_consumer = new aul2box_bus::ScopedMemoryConsumer();
}

} // namespace sai

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        sai::g_dll_module = hModule;
        // Disable thread notifications; NEVER self-pin so hot-uninstall works cleanly!
        DisableThreadLibraryCalls(hModule);
    }
    // CRITICAL: NEVER release D3D11/D3D12 COM objects or ORT sessions inside DLL_PROCESS_DETACH!
    return TRUE;
}

extern "C" DWORD RequiredVersion() {
    return sai::kSmartFxMinHostVersion; // 2003500 (AviUtl2 v2.00 beta35) with full runtime version gating
}

extern "C" void InitializeLogger(LOG_HANDLE* logger) {
    sai::g_logger = logger;
}

extern "C" void InitializeConfig(CONFIG_HANDLE* config) {
    sai::g_config = config;
    if (config && config->app_data_path) {
        aul2box_ctrl::set_app_data_path(config->app_data_path);
    }
    sai::reload_settings();
}

extern "C" void InitializeCache(CACHE_HANDLE* cache) {
    sai::g_cache = cache;
}

extern "C" bool InitializePlugin(DWORD version) {
    try {
        sai::g_host_version.store(version, std::memory_order_relaxed);
        sai::ensure_singletons();
        sai::log_info(L"SmartFX Zero-Cloud On-Device GPU AI Hub v1.0.0 initialized");
        return true;
    } catch (...) {
        return false;
    }
}

extern "C" void UninitializePlugin() {
    try {
        if (sai::g_bus_consumer) {
            sai::g_bus_consumer->unregister();
            delete sai::g_bus_consumer;
            sai::g_bus_consumer = nullptr;
        }
        if (sai::g_cmd_queue) {
            // In-flight dispatch tokens survive cache eviction. Cancel them only at shutdown.
            sai::g_cmd_queue->clear();
            delete sai::g_cmd_queue;
            sai::g_cmd_queue = nullptr;
        }
        if (sai::g_gpu_engine) {
            sai::g_gpu_engine->shutdown();
            delete sai::g_gpu_engine;
            sai::g_gpu_engine = nullptr;
        }
        sai::g_edit_handle = nullptr;
    } catch (...) {
    }
}

extern "C" void RegisterPlugin(HOST_APP_TABLE* host) {
    try {
        if (!host) return;
        sai::ensure_singletons();

        const DWORD ver = sai::g_host_version.load(std::memory_order_relaxed);

        if (host->set_plugin_information) {
            host->set_plugin_information(
                L"SmartFX Zero-Copy D3D11/D3D12 DirectML Neural Video VFX Hub v1.0.0");
        }

        if (host->create_edit_handle) {
            sai::g_edit_handle = host->create_edit_handle();
        }

        if (ver >= sai::kVerScriptModuleName && host->register_script_module_name) {
            host->register_script_module_name(&sai::g_sai_mod_table, L"SmartFX");
        } else if (host->register_script_module) {
            host->register_script_module(&sai::g_sai_mod_table);
        }

        // Gate FLAG_HIDEMENU strictly on host >= v2.1.10 (2011000)
        sai::g_filter_dispatch.flag = FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER;
        sai::g_filter_denoise.flag  = FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER;
        if (ver >= sai::kVerHideMenu) {
            sai::g_filter_dispatch.flag |= FILTER_PLUGIN_TABLE::FLAG_HIDEMENU;
            sai::g_filter_denoise.flag  |= FILTER_PLUGIN_TABLE::FLAG_HIDEMENU;
        }

        if (host->register_filter_plugin) {
            host->register_filter_plugin(aul2box::automatic_dispatch<sai::g_filter_dispatch>(ver));
            host->register_filter_plugin(aul2box::automatic_output<sai::g_filter_anime4k>(ver));
            host->register_filter_plugin(aul2box::automatic_output<sai::g_filter_depth_relight>(ver));
            host->register_filter_plugin(aul2box::automatic_output<sai::g_filter_matting>(ver));
            host->register_filter_plugin(aul2box::automatic_output<sai::g_filter_denoise>(ver));
            host->register_filter_plugin(aul2box::automatic_output<sai::g_filter_frame_interp>(ver));
            host->register_filter_plugin(aul2box::automatic_output<sai::g_filter_inpaint>(ver));
        }

        if (host->register_clear_cache_handler) {
            host->register_clear_cache_handler(&sai::on_clear_cache);
        }

        // Register with PerfOpt v2 Cooperative VRAM Eviction & Telemetry Bus (falls back cleanly to v1)
        if (sai::g_bus_consumer) {
            sai::g_bus_consumer->register_now("SmartFX", &sai::on_cooperative_evict, nullptr);
        }

        sai::log_info(L"SmartFX v1.0.0: Registered script module, Dispatch, 6 GPU AI filters (21 DXBC), PerfOpt v2 bus & AOV metadata");
    } catch (...) {
        sai::log_error(L"SmartFX: RegisterPlugin threw an unexpected exception");
    }
}

extern "C" ID3D11ShaderResourceView* SmartFX_GetLastDepthSRV() {
    try {
        return sai::g_gpu_engine ? sai::g_gpu_engine->get_last_depth_srv() : nullptr;
    } catch (...) {
        return nullptr;
    }
}

extern "C" ID3D11ShaderResourceView* SmartFX_GetLastNormalSRV() {
    try {
        return sai::g_gpu_engine ? sai::g_gpu_engine->get_last_normal_srv() : nullptr;
    } catch (...) {
        return nullptr;
    }
}

extern "C" ID3D11ShaderResourceView* SmartFX_GetLastMatteSRV() {
    try {
        return sai::g_gpu_engine ? sai::g_gpu_engine->get_last_matte_srv() : nullptr;
    } catch (...) {
        return nullptr;
    }
}

extern "C" ID3D11ShaderResourceView* Aul2Box_AcquireDepth(
        ID3D11Device* dev, const Aul2RenderStamp* stamp, Aul2DepthInfo* info) {
    try {
        return sai::g_gpu_engine ? sai::g_gpu_engine->acquire_depth(dev, stamp, info) : nullptr;
    } catch (...) { return nullptr; }
}

extern "C" bool Aul2Box_GetAovMeta(uint32_t channel_id, Aul2AovMeta* out_meta) {
    try {
        return sai::g_gpu_engine ? sai::g_gpu_engine->get_aov_meta(channel_id, out_meta) : false;
    } catch (...) {
        return false;
    }
}

extern "C" bool Aul2Box_PluginControl(int cmd, int arg, wchar_t* out_buf, int out_cap) {
    try {
        switch (cmd) {
        case aul2box_ctrl::kCtrlGetStatus: {
            const bool en = sai::g_cfg_enabled.load(std::memory_order_relaxed);
            const bool dml = sai::g_cfg_use_directml.load(std::memory_order_relaxed);
            const bool fp16 = sai::g_cfg_fp16_inference.load(std::memory_order_relaxed);
            wchar_t buf[160] = {};
            swprintf_s(buf, L"%s | %s %s",
                       en ? L"Active" : L"Disabled",
                       dml ? L"DirectML" : L"CPU",
                       fp16 ? L"FP16" : L"FP32");
            aul2box_ctrl::write_status_str(out_buf, out_cap, buf);
            return true;
        }
        case aul2box_ctrl::kCtrlReloadSettings:
            sai::reload_settings();
            aul2box_ctrl::write_status_str(out_buf, out_cap, L"SmartFX settings reloaded");
            return true;
        case aul2box_ctrl::kCtrlEvictCache: {
            const uint64_t freed = sai::on_cooperative_evict(aul2box_bus::kPressureCrit, nullptr);
            wchar_t buf[160] = {};
            if (freed > 0) {
                swprintf_s(buf, L"SmartFX AI VRAM cleared (%.1f MB)", static_cast<double>(freed) / (1024.0 * 1024.0));
            } else {
                swprintf_s(buf, L"SmartFX AI VRAM cleared");
            }
            aul2box_ctrl::write_status_str(out_buf, out_cap, buf);
            return true;
        }
        case aul2box_ctrl::kCtrlOpenUI:
            return false;
        case aul2box_ctrl::kCtrlSetEnabled:
            aul2box_ctrl::write_setting(aul2box_ctrl::kPluginSmartFX, 0, arg ? 1 : 0);
            sai::reload_settings();
            return true;
        default:
            return false;
        }
    } catch (...) {
        return false;
    }
}
