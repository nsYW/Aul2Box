#include "common_volfx.hpp"
#include "command_queue.hpp"
#include "gpu_engine.hpp"
#include "../../PublicSDK/aul2box_bus.hpp"
#include "../../PublicSDK/aul2box_control.hpp"

#include "../../PublicSDK/automatic_output.hpp"

namespace volfx {

std::atomic<DWORD> g_host_version{ 0 };
LOG_HANDLE*        g_logger     = nullptr;
CONFIG_HANDLE*     g_config     = nullptr;
CACHE_HANDLE*      g_cache      = nullptr;
HMODULE            g_dll_module = nullptr;
static EDIT_HANDLE* g_edit_handle = nullptr;

// Live settings (reloaded hot via Aul2Box_PluginControl)
std::atomic<bool> g_cfg_enabled{ true };
std::atomic<int>  g_cfg_max_particles_k{ 1024 };
std::atomic<int>  g_cfg_substeps{ 1 };
std::atomic<bool> g_cfg_gpu_sort{ true };

static void reload_settings() noexcept {
    g_cfg_enabled.store(aul2box_ctrl::read_setting(aul2box_ctrl::kPluginParticleFX, 0) != 0, std::memory_order_relaxed);
    g_cfg_max_particles_k.store(aul2box_ctrl::read_setting(aul2box_ctrl::kPluginParticleFX, 1), std::memory_order_relaxed);
    g_cfg_substeps.store(aul2box_ctrl::read_setting(aul2box_ctrl::kPluginParticleFX, 2), std::memory_order_relaxed);
    g_cfg_gpu_sort.store(aul2box_ctrl::read_setting(aul2box_ctrl::kPluginParticleFX, 3) != 0, std::memory_order_relaxed);
}

// Explicit heap singletons: NEVER destroyed in DllMain or static destructors!
// Deterministically constructed in InitializePlugin() and torn down in UninitializePlugin().
CommandQueue*                      g_cmd_queue    = nullptr;
VolGpuEngine*                      g_gpu_engine   = nullptr;
aul2box_bus::ScopedMemoryConsumer* g_bus_consumer = nullptr;

extern SCRIPT_MODULE_TABLE g_volfx_mod_table;
extern FILTER_PLUGIN_TABLE g_filter_particles;
extern FILTER_PLUGIN_TABLE g_filter_layer_dissolve;
extern FILTER_PLUGIN_TABLE g_filter_clouds;
extern FILTER_PLUGIN_TABLE g_filter_fire_smoke;
extern FILTER_PLUGIN_TABLE g_filter_mpm_2d;
extern FILTER_PLUGIN_TABLE g_filter_dispatch;

static uint64_t on_cooperative_evict(int pressure_level, void* ) {
    try {
        if (!g_gpu_engine) return 0ULL;
        return g_gpu_engine->evict_for_pressure(pressure_level);
    } catch (...) {
        return 0ULL;
    }
}

void ensure_bus_registered() noexcept {
    try {
        if (g_bus_consumer && !g_bus_consumer->is_registered()) {
            g_bus_consumer->register_now("ParticleFX", &on_cooperative_evict, nullptr);
        }
    } catch (...) {
    }
}

static void on_clear_cache(EDIT_SECTION* ) {
    try {
        if (g_gpu_engine) g_gpu_engine->clear_cache();
        log_info(L"ParticleFX: GPU particle simulations & volumetric VRAM pool cleared");
    } catch (...) {
    }
}

}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID ) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        volfx::g_dll_module = hModule;
        DisableThreadLibraryCalls(hModule);
    }
    // CRITICAL: NEVER release D3D11 COM objects inside DLL_PROCESS_DETACH (OS loader lock!).
    return TRUE;
}

extern "C" DWORD RequiredVersion() {
    return volfx::kMinHostVersion; // 2003500 (v2.00 beta35) with runtime feature gating
}

extern "C" void InitializeLogger(LOG_HANDLE* logger) {
    volfx::g_logger = logger;
}

extern "C" void InitializeConfig(CONFIG_HANDLE* config) {
    volfx::g_config = config;
    if (config && config->app_data_path) {
        aul2box_ctrl::set_app_data_path(config->app_data_path);
    }
    volfx::reload_settings();
}

extern "C" void InitializeCache(CACHE_HANDLE* cache) {
    volfx::g_cache = cache;
}

extern "C" bool InitializePlugin(DWORD version) {
    try {
        volfx::g_host_version.store(version, std::memory_order_relaxed);
        if (!volfx::g_cmd_queue) {
            volfx::g_cmd_queue = new volfx::CommandQueue();
        }
        if (!volfx::g_gpu_engine) {
            volfx::g_gpu_engine = new volfx::VolGpuEngine();
        }
        if (!volfx::g_bus_consumer) {
            volfx::g_bus_consumer = new aul2box_bus::ScopedMemoryConsumer();
        }
        volfx::ensure_bus_registered();
        volfx::log_info(L"ParticleFX GPU 1M-Particle, Radix Sort, Depth Collision, Bilateral Clouds & 256^2 RGB MLS-MPM Engine v1.0.0 initialized");
        return true;
    } catch (...) {
        return false;
    }
}

extern "C" void UninitializePlugin() {
    try {
        if (volfx::g_bus_consumer) {
            volfx::g_bus_consumer->unregister();
            delete volfx::g_bus_consumer;
            volfx::g_bus_consumer = nullptr;
        }
        if (volfx::g_cmd_queue) {
            // In-flight dispatch tokens survive cache eviction. Cancel them only at shutdown.
            volfx::g_cmd_queue->clear();
            delete volfx::g_cmd_queue;
            volfx::g_cmd_queue = nullptr;
        }
        if (volfx::g_gpu_engine) {
            volfx::g_gpu_engine->shutdown();
            delete volfx::g_gpu_engine;
            volfx::g_gpu_engine = nullptr;
        }
        volfx::g_edit_handle = nullptr;
    } catch (...) {
    }
}

extern "C" void RegisterPlugin(HOST_APP_TABLE* host) {
    try {
        if (!host) return;

        if (!volfx::g_cmd_queue)    volfx::g_cmd_queue    = new volfx::CommandQueue();
        if (!volfx::g_gpu_engine)   volfx::g_gpu_engine   = new volfx::VolGpuEngine();
        if (!volfx::g_bus_consumer) volfx::g_bus_consumer = new aul2box_bus::ScopedMemoryConsumer();
        volfx::ensure_bus_registered();

        const DWORD ver = volfx::g_host_version.load(std::memory_order_relaxed);

        if (host->set_plugin_information) {
            host->set_plugin_information(L"ParticleFX GPU 1M-Particle, Depth Collision, Half-Res Clouds & 256^2 RGB MLS-MPM Engine v1.0.0");
        }

        if (host->create_edit_handle) {
            volfx::g_edit_handle = host->create_edit_handle();
        }

        // Register Script Module "ParticleFX" (gated >= 2004500 for register_script_module_name)
        if (ver >= volfx::kVerScriptModuleName && host->register_script_module_name) {
            host->register_script_module_name(&volfx::g_volfx_mod_table, L"ParticleFX");
        } else if (host->register_script_module) {
            host->register_script_module(&volfx::g_volfx_mod_table);
        }

        // Gate FLAG_USERDATA strictly on host >= v2.00 beta56 (2005600) and FLAG_HIDEMENU on host >= 2011000
        const DWORD ud_flag = (ver >= volfx::kVerUserDataSafe) ? FILTER_PLUGIN_TABLE::FLAG_USERDATA : 0u;
        volfx::g_filter_particles.flag      = FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_INPUT  | ud_flag;
        volfx::g_filter_layer_dissolve.flag = FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER | ud_flag;
        volfx::g_filter_clouds.flag         = FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_INPUT  | ud_flag;
        volfx::g_filter_fire_smoke.flag     = FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER | ud_flag;
        volfx::g_filter_mpm_2d.flag         = FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER | ud_flag;

        volfx::g_filter_dispatch.flag = FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER;
        if (ver >= volfx::kVerHideMenu) {
            volfx::g_filter_particles.flag      |= FILTER_PLUGIN_TABLE::FLAG_HIDEMENU;
            volfx::g_filter_layer_dissolve.flag |= FILTER_PLUGIN_TABLE::FLAG_HIDEMENU;
            volfx::g_filter_mpm_2d.flag         |= FILTER_PLUGIN_TABLE::FLAG_HIDEMENU;
            volfx::g_filter_dispatch.flag       |= FILTER_PLUGIN_TABLE::FLAG_HIDEMENU;
        }

        if (host->register_filter_plugin) {
            host->register_filter_plugin(aul2box::automatic_output<volfx::g_filter_particles>(ver));
            host->register_filter_plugin(aul2box::automatic_output<volfx::g_filter_layer_dissolve>(ver));
            host->register_filter_plugin(aul2box::automatic_output<volfx::g_filter_clouds>(ver));
            host->register_filter_plugin(aul2box::automatic_output<volfx::g_filter_fire_smoke>(ver));
            host->register_filter_plugin(aul2box::automatic_output<volfx::g_filter_mpm_2d>(ver));
            host->register_filter_plugin(aul2box::automatic_dispatch<volfx::g_filter_dispatch>(ver));
        }

        if (host->register_clear_cache_handler) {
            host->register_clear_cache_handler(&volfx::on_clear_cache);
        }

        volfx::log_info(L"ParticleFX: Registered ParticleFX module, 5 native GPU filters, and ParticleFX::Dispatch");
    } catch (...) {
        volfx::log_error(L"ParticleFX: RegisterPlugin threw an unexpected exception");
    }
}

extern "C" bool Aul2Box_GetAovMeta(uint32_t channel_id, Aul2AovMeta* out_meta) {
    try {
        return volfx::g_gpu_engine ? volfx::g_gpu_engine->get_aov_meta(channel_id, out_meta) : false;
    } catch (...) {
        return false;
    }
}

extern "C" bool ParticleFX_AcquireForeground(ID3D11Device* dev, const Aul2RenderStamp* wanted,
                                              int32_t layer, Aul2ParticleForeground* out) {
    try {
        return volfx::g_gpu_engine && volfx::g_gpu_engine->acquire_foreground(dev, wanted, layer, out);
    } catch (...) {
        return false;
    }
}

extern "C" bool Aul2Box_PluginControl(int cmd, int arg, wchar_t* out_buf, int out_cap) {
    try {
        switch (cmd) {
        case aul2box_ctrl::kCtrlGetStatus: {
            const bool en = volfx::g_cfg_enabled.load(std::memory_order_relaxed);
            const int max_k = volfx::clamp_i(volfx::g_cfg_max_particles_k.load(std::memory_order_relaxed), 10, 1024);
            const int sub = volfx::active_particle_substeps();
            const bool sort = volfx::active_gpu_sort();
            wchar_t buf[160] = {};
            swprintf_s(buf, L"%s | Max %dk | Substeps %d | Sort %s",
                       en ? L"Active" : L"Disabled", max_k, sub, sort ? L"On" : L"Off");
            aul2box_ctrl::write_status_str(out_buf, out_cap, buf);
            return true;
        }
        case aul2box_ctrl::kCtrlReloadSettings:
            volfx::reload_settings();
            aul2box_ctrl::write_status_str(out_buf, out_cap, L"ParticleFX settings reloaded");
            return true;
        case aul2box_ctrl::kCtrlEvictCache: {
            const uint64_t freed = volfx::on_cooperative_evict(aul2box_bus::kPressureCrit, nullptr);
            wchar_t buf[160] = {};
            if (freed > 0) {
                swprintf_s(buf, L"ParticleFX VRAM cleared (%.1f MB)", static_cast<double>(freed) / (1024.0 * 1024.0));
            } else {
                swprintf_s(buf, L"ParticleFX VRAM cleared");
            }
            aul2box_ctrl::write_status_str(out_buf, out_cap, buf);
            return true;
        }
        case aul2box_ctrl::kCtrlOpenUI:
            return false;
        case aul2box_ctrl::kCtrlSetEnabled:
            aul2box_ctrl::write_setting(aul2box_ctrl::kPluginParticleFX, 0, arg ? 1 : 0);
            volfx::reload_settings();
            return true;
        default:
            return false;
        }
    } catch (...) {
        return false;
    }
}
