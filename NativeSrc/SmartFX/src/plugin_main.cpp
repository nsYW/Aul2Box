#include "common_smartfx.hpp"
#include "command_queue.hpp"
#include "gpu_engine.hpp"

namespace sai {

std::atomic<DWORD> g_host_version{ 0 };
LOG_HANDLE*        g_logger     = nullptr;
CONFIG_HANDLE*     g_config     = nullptr;
CACHE_HANDLE*      g_cache      = nullptr;
HMODULE            g_dll_module = nullptr;

// Explicit heap singletons: NEVER destroyed inside static destructors or DllMain!
CommandQueue* g_cmd_queue  = nullptr;
GpuEngine*    g_gpu_engine = nullptr;

extern SCRIPT_MODULE_TABLE g_sai_mod_table;
extern FILTER_PLUGIN_TABLE g_filter_dispatch;
extern FILTER_PLUGIN_TABLE g_filter_anime4k;
extern FILTER_PLUGIN_TABLE g_filter_depth_relight;
extern FILTER_PLUGIN_TABLE g_filter_matting;
extern FILTER_PLUGIN_TABLE g_filter_denoise;

static void on_clear_cache(EDIT_SECTION* ) {
    try {
        if (g_cmd_queue) {
            g_cmd_queue->clear();
        }
        if (g_gpu_engine) {
            g_gpu_engine->clear_vram_cache();
        }
        log_info(L"SmartFX: VRAM pool, shared SRVs, ORT sessions & command queue cleared");
    } catch (...) {
    }
}

}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID ) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        sai::g_dll_module = hModule;
        // Disable thread notifications; NEVER self-pin so hot-uninstall works cleanly!
        DisableThreadLibraryCalls(hModule);
    }
    // CRITICAL: NEVER release D3D11 COM objects or ORT sessions inside DLL_PROCESS_DETACH!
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
}

extern "C" void InitializeCache(CACHE_HANDLE* cache) {
    sai::g_cache = cache;
}

extern "C" bool InitializePlugin(DWORD version) {
    try {
        sai::g_host_version.store(version, std::memory_order_relaxed);
        if (!sai::g_cmd_queue) {
            sai::g_cmd_queue = new sai::CommandQueue();
        }
        if (!sai::g_gpu_engine) {
            sai::g_gpu_engine = new sai::GpuEngine();
        }
        sai::log_info(L"SmartFX Zero-Cloud On-Device GPU AI Hub v1.0.0 initialized");
        return true;
    } catch (...) {
        return false;
    }
}

extern "C" void UninitializePlugin() {
    try {
        if (sai::g_cmd_queue) {
            sai::g_cmd_queue->clear();
            delete sai::g_cmd_queue;
            sai::g_cmd_queue = nullptr;
        }
        if (sai::g_gpu_engine) {
            sai::g_gpu_engine->shutdown();
            delete sai::g_gpu_engine;
            sai::g_gpu_engine = nullptr;
        }
    } catch (...) {
    }
}

extern "C" void RegisterPlugin(HOST_APP_TABLE* host) {
    try {
        if (!host) return;

        if (!sai::g_cmd_queue)  sai::g_cmd_queue  = new sai::CommandQueue();
        if (!sai::g_gpu_engine) sai::g_gpu_engine = new sai::GpuEngine();

        const DWORD ver = sai::g_host_version.load(std::memory_order_relaxed);

        if (host->set_plugin_information) {
            host->set_plugin_information(L"SmartFX Zero-Cloud On-Device GPU AI Visual Processing Hub v1.0.0");
        }

        if (ver >= sai::kVerScriptModuleName && host->register_script_module_name) {
            host->register_script_module_name(&sai::g_sai_mod_table, L"SmartFX");
        } else if (host->register_script_module) {
            host->register_script_module(&sai::g_sai_mod_table);
        }

        // 3. Register Hidden Zero-Copy Dispatch Bridge + 4 User-Facing Zero-Copy AI Filters
        //    Gate FLAG_HIDEMENU strictly on host >= v2.1.10 (2011000)
        sai::g_filter_dispatch.flag = FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER;
        if (ver >= sai::kVerHideMenu) {
            sai::g_filter_dispatch.flag |= FILTER_PLUGIN_TABLE::FLAG_HIDEMENU;
        }

        if (host->register_filter_plugin) {
            host->register_filter_plugin(&sai::g_filter_dispatch);
            host->register_filter_plugin(&sai::g_filter_anime4k);
            host->register_filter_plugin(&sai::g_filter_depth_relight);
            host->register_filter_plugin(&sai::g_filter_matting);
            host->register_filter_plugin(&sai::g_filter_denoise);
        }

        if (host->register_clear_cache_handler) {
            host->register_clear_cache_handler(&sai::on_clear_cache);
        }

        sai::log_info(L"SmartFX: Registered SmartFX script module, SmartFX::Dispatch, and 4 GPU AI filters");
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
