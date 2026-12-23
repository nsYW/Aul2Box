#include "common_gfxcore.hpp"
#include "command_queue.hpp"
#include "gpu_engine.hpp"

namespace gfxcore {

std::atomic<DWORD> g_host_version{ 0 };
LOG_HANDLE*        g_logger     = nullptr;
CONFIG_HANDLE*     g_config     = nullptr;
CACHE_HANDLE*      g_cache      = nullptr;
HMODULE            g_dll_module = nullptr;

// Explicit heap singletons: NEVER destroyed inside static destructors or DllMain!
// Allocated in InitializePlugin() and deterministically torn down in UninitializePlugin().
CommandQueue* g_cmd_queue  = nullptr;
GpuEngine*    g_gpu_engine = nullptr;

extern SCRIPT_MODULE_TABLE g_gfxcore_mod_table;
extern FILTER_PLUGIN_TABLE g_filter_dispatch;
extern FILTER_PLUGIN_TABLE g_filter_radiance_gi;
extern FILTER_PLUGIN_TABLE g_filter_cinematic_post;

static void on_clear_cache(EDIT_SECTION* ) {
    try {
        if (g_cmd_queue) {
            g_cmd_queue->clear();
        }
        if (g_gpu_engine) {
            g_gpu_engine->clear_vram_cache();
        }
        log_info(L"GfxCore: VRAM pool & command queue cleared");
    } catch (...) {
    }
}

}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID ) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        gfxcore::g_dll_module = hModule;
        // Disable thread notifications; never self-pin via LoadLibrary so hot-uninstall works!
        DisableThreadLibraryCalls(hModule);
    }
    // CRITICAL: NEVER release D3D11 COM objects inside DLL_PROCESS_DETACH (OS loader lock!).
    return TRUE;
}

extern "C" DWORD RequiredVersion() {
    return gfxcore::kGfxCoreMinHostVersion; // 2003500 (v2.00 beta35) with full runtime version gating
}

extern "C" void InitializeLogger(LOG_HANDLE* logger) {
    gfxcore::g_logger = logger;
}

extern "C" void InitializeConfig(CONFIG_HANDLE* config) {
    gfxcore::g_config = config;
}

extern "C" void InitializeCache(CACHE_HANDLE* cache) {
    gfxcore::g_cache = cache;
}

extern "C" bool InitializePlugin(DWORD version) {
    try {
        gfxcore::g_host_version.store(version, std::memory_order_relaxed);
        if (!gfxcore::g_cmd_queue) {
            gfxcore::g_cmd_queue = new gfxcore::CommandQueue();
        }
        if (!gfxcore::g_gpu_engine) {
            gfxcore::g_gpu_engine = new gfxcore::GpuEngine();
        }
        gfxcore::log_info(L"GfxCore Zero-Copy HDR GPU Hub v1.0.0 initialized");
        return true;
    } catch (...) {
        return false;
    }
}

extern "C" void UninitializePlugin() {
    try {
        if (gfxcore::g_cmd_queue) {
            gfxcore::g_cmd_queue->clear();
            delete gfxcore::g_cmd_queue;
            gfxcore::g_cmd_queue = nullptr;
        }
        if (gfxcore::g_gpu_engine) {
            gfxcore::g_gpu_engine->shutdown();
            delete gfxcore::g_gpu_engine;
            gfxcore::g_gpu_engine = nullptr;
        }
    } catch (...) {
    }
}

extern "C" ID3D11ShaderResourceView* GfxCore_GetStbnSRV() {
    try {
        return gfxcore::g_gpu_engine ? gfxcore::g_gpu_engine->get_stbn_srv() : nullptr;
    } catch (...) {
        return nullptr;
    }
}

extern "C" void RegisterPlugin(HOST_APP_TABLE* host) {
    try {
        if (!host) return;

        if (!gfxcore::g_cmd_queue)  gfxcore::g_cmd_queue  = new gfxcore::CommandQueue();
        if (!gfxcore::g_gpu_engine) gfxcore::g_gpu_engine = new gfxcore::GpuEngine();

        const DWORD ver = gfxcore::g_host_version.load(std::memory_order_relaxed);

        if (host->set_plugin_information) {
            host->set_plugin_information(L"GfxCore Zero-Copy HDR GPU Hub v1.0.0");
        }

        if (ver >= gfxcore::kVerScriptModuleName && host->register_script_module_name) {
            host->register_script_module_name(&gfxcore::g_gfxcore_mod_table, L"GfxCore_GPU");
        } else if (host->register_script_module) {
            host->register_script_module(&gfxcore::g_gfxcore_mod_table);
        }

        // 3. Register Hidden Zero-Copy Dispatch Filter + 2 Flagship HDR Filters
        //    Gate FLAG_HIDEMENU strictly on host >= v2.1.10 (2011000)
        gfxcore::g_filter_dispatch.flag = FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER;
        if (ver >= gfxcore::kVerHideMenu) {
            gfxcore::g_filter_dispatch.flag |= FILTER_PLUGIN_TABLE::FLAG_HIDEMENU;
        }

        if (host->register_filter_plugin) {
            host->register_filter_plugin(&gfxcore::g_filter_dispatch);
            host->register_filter_plugin(&gfxcore::g_filter_radiance_gi);
            host->register_filter_plugin(&gfxcore::g_filter_cinematic_post);
        }

        if (host->register_clear_cache_handler) {
            host->register_clear_cache_handler(&gfxcore::on_clear_cache);
        }

        gfxcore::log_info(L"GfxCore: Registered GfxCore_GPU module, GfxCore::Dispatch, and 2 HDR filters");
    } catch (...) {
        gfxcore::log_error(L"GfxCore: RegisterPlugin threw an unexpected exception");
    }
}
