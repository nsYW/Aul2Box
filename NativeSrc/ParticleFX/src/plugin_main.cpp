#include "common_volfx.hpp"
#include "command_queue.hpp"
#include "gpu_engine.hpp"

namespace volfx {

std::atomic<DWORD> g_host_version{ 0 };
LOG_HANDLE*        g_logger     = nullptr;
CONFIG_HANDLE*     g_config     = nullptr;
CACHE_HANDLE*      g_cache      = nullptr;
HMODULE            g_dll_module = nullptr;

// Explicit heap singletons: NEVER destroyed in DllMain or static destructors!
// Deterministically constructed in InitializePlugin() and torn down in UninitializePlugin().
CommandQueue* g_cmd_queue  = nullptr;
VolGpuEngine* g_gpu_engine = nullptr;

extern SCRIPT_MODULE_TABLE g_volfx_mod_table;
extern FILTER_PLUGIN_TABLE g_filter_particles;
extern FILTER_PLUGIN_TABLE g_filter_clouds;
extern FILTER_PLUGIN_TABLE g_filter_fire_smoke;
extern FILTER_PLUGIN_TABLE g_filter_dispatch;

static void on_clear_cache(EDIT_SECTION* ) {
    try {
        if (g_cmd_queue)  g_cmd_queue->clear();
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
        volfx::log_info(L"ParticleFX GPU 1M-Particle & 3D Volumetric Engine v1.0.0 initialized");
        return true;
    } catch (...) {
        return false;
    }
}

extern "C" void UninitializePlugin() {
    try {
        if (volfx::g_cmd_queue) {
            volfx::g_cmd_queue->clear();
            delete volfx::g_cmd_queue;
            volfx::g_cmd_queue = nullptr;
        }
        if (volfx::g_gpu_engine) {
            volfx::g_gpu_engine->shutdown();
            delete volfx::g_gpu_engine;
            volfx::g_gpu_engine = nullptr;
        }
    } catch (...) {
    }
}

extern "C" void RegisterPlugin(HOST_APP_TABLE* host) {
    try {
        if (!host) return;

        if (!volfx::g_cmd_queue)  volfx::g_cmd_queue  = new volfx::CommandQueue();
        if (!volfx::g_gpu_engine) volfx::g_gpu_engine = new volfx::VolGpuEngine();

        const DWORD ver = volfx::g_host_version.load(std::memory_order_relaxed);

        if (host->set_plugin_information) {
            host->set_plugin_information(L"ParticleFX GPU 1M-Particle & 3D Volumetric Raymarch Engine v1.0.0");
        }

        // 2. Register Script Module "ParticleFX" (gated >= 2004500 for register_script_module_name)
        if (ver >= volfx::kVerScriptModuleName && host->register_script_module_name) {
            host->register_script_module_name(&volfx::g_volfx_mod_table, L"ParticleFX");
        } else if (host->register_script_module) {
            host->register_script_module(&volfx::g_volfx_mod_table);
        }

        // 3. Gate FLAG_USERDATA strictly on host >= v2.00 beta56 (2005600) and FLAG_HIDEMENU on host >= 2011000
        const DWORD ud_flag = (ver >= volfx::kVerUserDataSafe) ? FILTER_PLUGIN_TABLE::FLAG_USERDATA : 0u;
        volfx::g_filter_particles.flag  = FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_INPUT  | ud_flag;
        volfx::g_filter_clouds.flag     = FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_INPUT  | ud_flag;
        volfx::g_filter_fire_smoke.flag = FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER | ud_flag;

        volfx::g_filter_dispatch.flag = FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER;
        if (ver >= volfx::kVerHideMenu) {
            volfx::g_filter_dispatch.flag |= FILTER_PLUGIN_TABLE::FLAG_HIDEMENU;
        }

        if (host->register_filter_plugin) {
            host->register_filter_plugin(&volfx::g_filter_particles);
            host->register_filter_plugin(&volfx::g_filter_clouds);
            host->register_filter_plugin(&volfx::g_filter_fire_smoke);
            host->register_filter_plugin(&volfx::g_filter_dispatch);
        }

        if (host->register_clear_cache_handler) {
            host->register_clear_cache_handler(&volfx::on_clear_cache);
        }

        volfx::log_info(L"ParticleFX: Registered ParticleFX module, 3 volumetric/particle filters, and ParticleFX::Dispatch");
    } catch (...) {
        volfx::log_error(L"ParticleFX: RegisterPlugin threw an unexpected exception");
    }
}
