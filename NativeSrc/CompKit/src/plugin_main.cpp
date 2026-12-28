#include "common_compkit.hpp"
#include "command_queue.hpp"
#include "gpu_comp_engine.hpp"
#include "../../PublicSDK/aul2box_bus.hpp"

#include "../../PublicSDK/automatic_output.hpp"

namespace scomp {

std::atomic<DWORD> g_host_version{ 0 };
LOG_HANDLE*        g_logger     = nullptr;
CONFIG_HANDLE*     g_config     = nullptr;
CACHE_HANDLE*      g_cache      = nullptr;
HMODULE            g_dll_module = nullptr;

// Explicit heap singletons: deterministically constructed in InitializePlugin()
// and torn down in UninitializePlugin() — NEVER inside DllMain or static destructors!
CompCommandQueue*                  g_cmd_queue    = nullptr;
CompGpuEngine*                     g_gpu_engine   = nullptr;
aul2box_bus::ScopedMemoryConsumer* g_bus_consumer = nullptr;

extern SCRIPT_MODULE_TABLE g_scomp_mod_table;
extern FILTER_PLUGIN_TABLE g_filter_rsmb;
extern FILTER_PLUGIN_TABLE g_filter_retime_mosh;
extern FILTER_PLUGIN_TABLE g_filter_svgf;
extern FILTER_PLUGIN_TABLE g_filter_stabilizer;
extern FILTER_PLUGIN_TABLE g_filter_ibk;
extern FILTER_PLUGIN_TABLE g_filter_bezier_roto;
extern FILTER_PLUGIN_TABLE g_filter_planar_track;
extern FILTER_PLUGIN_TABLE g_filter_optical_flares;
extern FILTER_PLUGIN_TABLE g_filter_z_defocus;
extern FILTER_PLUGIN_TABLE g_filter_dispatch;

static COMMON_PLUGIN_TABLE g_common_table = {
    L"CompKit",
    L"CompKit GPU Optical Flow VFX & Pro Compositing Suite v1.0.0 (34 Precompiled DXBC cs_5_0)"
};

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
            g_bus_consumer->register_now("CompKit", &on_cooperative_evict, nullptr);
        }
    } catch (...) {
    }
}

static void on_clear_cache(EDIT_SECTION* ) {
    try {
        if (g_cmd_queue)  g_cmd_queue->clear();
        if (g_gpu_engine) g_gpu_engine->request_purge();
        log_info(L"CompKit: Temporal FP16 history rings and GPU VRAM pool cleared");
    } catch (...) {
    }
}

} // namespace scomp

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID ) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        scomp::g_dll_module = hModule;
        DisableThreadLibraryCalls(hModule);
    }
    // CRITICAL: NEVER release D3D11 COM objects inside DLL_PROCESS_DETACH (OS loader lock!).
    return TRUE;
}

extern "C" DWORD RequiredVersion() {
    return scomp::kMinHostVersion; // 2003500 (v2.00 beta35) with strict runtime feature gating
}

extern "C" COMMON_PLUGIN_TABLE* GetCommonPluginTable() {
    return &scomp::g_common_table;
}

extern "C" void InitializeLogger(LOG_HANDLE* logger) {
    scomp::g_logger = logger;
}

extern "C" void InitializeConfig(CONFIG_HANDLE* config) {
    scomp::g_config = config;
}

extern "C" void InitializeCache(CACHE_HANDLE* cache) {
    scomp::g_cache = cache;
}

extern "C" bool InitializePlugin(DWORD version) {
    try {
        scomp::g_host_version.store(version, std::memory_order_relaxed);
        if (!scomp::g_cmd_queue) {
            scomp::g_cmd_queue = new scomp::CompCommandQueue();
        }
        if (!scomp::g_gpu_engine) {
            scomp::g_gpu_engine = new scomp::CompGpuEngine();
        }
        if (!scomp::g_bus_consumer) {
            scomp::g_bus_consumer = new aul2box_bus::ScopedMemoryConsumer();
        }
        scomp::ensure_bus_registered();
        scomp::log_info(L"CompKit GPU Optical Flow VFX & Pro Compositing Suite v1.0.0 initialized");
        return true;
    } catch (...) {
        return false;
    }
}

extern "C" void UninitializePlugin() {
    try {
        if (scomp::g_bus_consumer) {
            scomp::g_bus_consumer->unregister();
            delete scomp::g_bus_consumer;
            scomp::g_bus_consumer = nullptr;
        }
        if (scomp::g_cmd_queue) {
            scomp::g_cmd_queue->clear();
            delete scomp::g_cmd_queue;
            scomp::g_cmd_queue = nullptr;
        }
        if (scomp::g_gpu_engine) {
            scomp::g_gpu_engine->shutdown();
            delete scomp::g_gpu_engine;
            scomp::g_gpu_engine = nullptr;
        }
    } catch (...) {
    }
}

extern "C" void RegisterPlugin(HOST_APP_TABLE* host) {
    try {
        if (!host) return;

        if (!scomp::g_cmd_queue)    scomp::g_cmd_queue    = new scomp::CompCommandQueue();
        if (!scomp::g_gpu_engine)   scomp::g_gpu_engine   = new scomp::CompGpuEngine();
        if (!scomp::g_bus_consumer) scomp::g_bus_consumer = new aul2box_bus::ScopedMemoryConsumer();
        scomp::ensure_bus_registered();

        const DWORD ver = scomp::g_host_version.load(std::memory_order_relaxed);

        if (host->set_plugin_information) {
            host->set_plugin_information(scomp::g_common_table.information);
        }

        if (ver >= scomp::kVerScriptModuleName && host->register_script_module_name) {
            host->register_script_module_name(&scomp::g_scomp_mod_table, L"CompKit");
        } else if (host->register_script_module) {
            host->register_script_module(&scomp::g_scomp_mod_table);
        }

        // Gate FLAG_USERDATA strictly on host >= 2005600 and FLAG_HIDEMENU on host >= 2011000
        const int ud_flag = FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER
                          | ((ver >= scomp::kVerUserDataSafe) ? FILTER_PLUGIN_TABLE::FLAG_USERDATA : 0);
        scomp::g_filter_rsmb.flag         = ud_flag;
        scomp::g_filter_retime_mosh.flag  = ud_flag;
        scomp::g_filter_svgf.flag         = ud_flag;
        scomp::g_filter_stabilizer.flag   = ud_flag;
        scomp::g_filter_ibk.flag          = ud_flag;
        scomp::g_filter_bezier_roto.flag  = ud_flag;
        scomp::g_filter_planar_track.flag = ud_flag;

        scomp::g_filter_dispatch.flag = FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER;
        if (ver >= scomp::kVerHideMenu) {
            scomp::g_filter_dispatch.flag |= FILTER_PLUGIN_TABLE::FLAG_HIDEMENU;
        }

        if (host->register_filter_plugin) {
            host->register_filter_plugin(aul2box::automatic_output<scomp::g_filter_rsmb>(ver));
            host->register_filter_plugin(aul2box::automatic_output<scomp::g_filter_retime_mosh>(ver));
            host->register_filter_plugin(aul2box::automatic_output<scomp::g_filter_svgf>(ver));
            host->register_filter_plugin(aul2box::automatic_output<scomp::g_filter_stabilizer>(ver));
            host->register_filter_plugin(aul2box::automatic_output<scomp::g_filter_ibk>(ver));
            host->register_filter_plugin(aul2box::automatic_output<scomp::g_filter_bezier_roto>(ver));
            host->register_filter_plugin(aul2box::automatic_output<scomp::g_filter_planar_track>(ver));
            host->register_filter_plugin(aul2box::automatic_output<scomp::g_filter_optical_flares>(ver));
            host->register_filter_plugin(aul2box::automatic_output<scomp::g_filter_z_defocus>(ver));
            host->register_filter_plugin(aul2box::automatic_dispatch<scomp::g_filter_dispatch>(ver));
        }

        if (host->register_clear_cache_handler) {
            host->register_clear_cache_handler(&scomp::on_clear_cache);
        }

        scomp::log_info(L"CompKit: Registered 9 Pro VFX filters, CompKit::Dispatch bridge, and CompKit script module");
    } catch (...) {
        scomp::log_error(L"CompKit: RegisterPlugin threw an unexpected exception");
    }
}

extern "C" ID3D11ShaderResourceView* CompKit_GetLastFlowSRV() {
    try {
        return scomp::g_gpu_engine ? scomp::g_gpu_engine->get_last_flow_srv() : nullptr;
    } catch (...) {
        return nullptr;
    }
}

extern "C" bool Aul2Box_GetAovMeta(uint32_t channel_id, Aul2AovMeta* out_meta) {
    try {
        return scomp::g_gpu_engine ? scomp::g_gpu_engine->get_aov_meta(channel_id, out_meta) : false;
    } catch (...) {
        return false;
    }
}
