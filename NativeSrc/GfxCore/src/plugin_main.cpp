#include "common_gfxcore.hpp"
#include "command_queue.hpp"
#include "gpu_engine.hpp"
#include "frame_pool.hpp"
#include "../../PublicSDK/aul2box_bus.hpp"
#include "../../PublicSDK/aul2box_control.hpp"

#include "../../PublicSDK/automatic_output.hpp"

namespace gfxcore {
namespace lens { void menu(EDIT_SECTION*); }

std::atomic<DWORD> g_host_version{ 0 };
LOG_HANDLE*        g_logger      = nullptr;
CONFIG_HANDLE*     g_config      = nullptr;
CACHE_HANDLE*      g_cache       = nullptr;
EDIT_HANDLE*       g_edit_handle = nullptr;
HMODULE            g_dll_module  = nullptr;

// Explicit heap singletons: NEVER destroyed inside static destructors or DllMain!
// Allocated in InitializePlugin() and deterministically torn down in UninitializePlugin().
CommandQueue*                     g_cmd_queue    = nullptr;
GpuEngine*                        g_gpu_engine   = nullptr;
aul2box_bus::ScopedMemoryConsumer* g_bus_consumer = nullptr;
static std::mutex                  g_bus_reg_mtx;

// Live settings (reloaded hot via Aul2Box_PluginControl)
std::atomic<bool> g_gfxcore_enabled{ true };
std::atomic<bool> g_gfxcore_hdr_fp16{ true };
std::atomic<int>  g_gfxcore_bloom_quality{ 1 };
std::atomic<bool> g_gfxcore_stbn_dither{ true };
std::atomic<int>  g_gfxcore_vram_pool_mb{ 256 };

static void reload_gfxcore_settings() noexcept {
    g_gfxcore_enabled.store(aul2box_ctrl::read_setting(aul2box_ctrl::kPluginGfxCore, 0) != 0, std::memory_order_relaxed);
    g_gfxcore_hdr_fp16.store(aul2box_ctrl::read_setting(aul2box_ctrl::kPluginGfxCore, 1) != 0, std::memory_order_relaxed);
    g_gfxcore_bloom_quality.store(aul2box_ctrl::read_setting(aul2box_ctrl::kPluginGfxCore, 2), std::memory_order_relaxed);
    g_gfxcore_stbn_dither.store(aul2box_ctrl::read_setting(aul2box_ctrl::kPluginGfxCore, 3) != 0, std::memory_order_relaxed);
    g_gfxcore_vram_pool_mb.store(aul2box_ctrl::read_setting(aul2box_ctrl::kPluginGfxCore, 4), std::memory_order_relaxed);
    try {
        frame_pool.trim_to_budget();
        if (g_gpu_engine) {
            g_gpu_engine->trim_to_budget();
        }
    } catch (...) {
    }
}

extern SCRIPT_MODULE_TABLE g_gfxcore_mod_table;
extern FILTER_PLUGIN_TABLE g_filter_dispatch;
extern FILTER_PLUGIN_TABLE g_filter_radiance_gi;
extern FILTER_PLUGIN_TABLE g_filter_cinematic_post;

static uint64_t on_bus_evict(int pressure_level, void*) noexcept {
    try {
        const auto scratch = pressure_level>=aul2box_bus::kPressureWarn ? frame_pool.purge() : 0ULL;
        return scratch + (g_gpu_engine ? g_gpu_engine->evict_vram(pressure_level) : 0ULL);
    } catch (...) {
        return 0ULL;
    }
}

void ensure_bus_registered() noexcept {
    try {
        std::lock_guard<std::mutex> lk(g_bus_reg_mtx);
        if (!g_bus_consumer) return;
        if (!g_bus_consumer->is_registered()) {
            g_bus_consumer->register_now("GfxCore", &on_bus_evict, nullptr);
        }
    } catch (...) {
    }
}

static void on_clear_cache(EDIT_SECTION* ) {
    try {
        if (g_gpu_engine) {
            g_gpu_engine->clear_vram_cache();
        }
        frame_pool.purge();
        log_info(L"GfxCore: VRAM pool cleared");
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
    if (config && config->app_data_path) {
        aul2box_ctrl::set_app_data_path(config->app_data_path);
    }
    gfxcore::reload_gfxcore_settings();
}

extern "C" bool Aul2Box_PluginControl(int cmd, int arg, wchar_t* out_buf, int out_cap) {
    try {
        switch (cmd) {
        case aul2box_ctrl::kCtrlGetStatus: {
            static constexpr const wchar_t* kQual[] = { L"Fast", L"Standard", L"Cinema" };
            const bool en   = gfxcore::g_gfxcore_enabled.load(std::memory_order_relaxed);
            const bool hdr  = gfxcore::g_gfxcore_hdr_fp16.load(std::memory_order_relaxed);
            const int  q    = std::clamp(gfxcore::g_gfxcore_bloom_quality.load(std::memory_order_relaxed), 0, 2);
            const int  pool = gfxcore::g_gfxcore_vram_pool_mb.load(std::memory_order_relaxed);
            wchar_t buf[160] = {};
            swprintf_s(buf, L"%s | %s | Bloom %s | Pool %d MB",
                       en ? L"Active" : L"Disabled", hdr ? L"RGBA16F" : L"RGBA8", kQual[q], pool);
            aul2box_ctrl::write_status_str(out_buf, out_cap, buf);
            return true;
        }
        case aul2box_ctrl::kCtrlReloadSettings:
            gfxcore::reload_gfxcore_settings();
            aul2box_ctrl::write_status_str(out_buf, out_cap, L"GfxCore settings reloaded");
            return true;
        case aul2box_ctrl::kCtrlEvictCache:
            gfxcore::on_bus_evict(aul2box_bus::kPressureCrit, nullptr);
            aul2box_ctrl::write_status_str(out_buf, out_cap, L"GfxCore GPU pool & VRAM cleared");
            return true;
        case aul2box_ctrl::kCtrlOpenUI:
            if (gfxcore::g_edit_handle && gfxcore::g_edit_handle->call_edit_section) {
                gfxcore::g_edit_handle->call_edit_section(&gfxcore::lens::menu);
                aul2box_ctrl::write_status_str(out_buf, out_cap, L"GfxCore Lens Studio opened");
                return true;
            }
            return false;
        case aul2box_ctrl::kCtrlSetEnabled:
            aul2box_ctrl::write_setting(aul2box_ctrl::kPluginGfxCore, 0, arg ? 1 : 0);
            gfxcore::reload_gfxcore_settings();
            return true;
        default:
            return false;
        }
    } catch (...) {
        return false;
    }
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
        {
            std::lock_guard<std::mutex> lk(gfxcore::g_bus_reg_mtx);
            if (!gfxcore::g_bus_consumer) {
                gfxcore::g_bus_consumer = new aul2box_bus::ScopedMemoryConsumer();
            }
        }
        gfxcore::frame_pool.start();
        gfxcore::ensure_bus_registered();
        gfxcore::log_info(L"GfxCore Zero-Copy HDR GPU Hub v1.0.0 initialized");
        return true;
    } catch (...) {
        return false;
    }
}

extern "C" bool GfxCore_FrameSurfaceV1(ID3D11Device* dev, UINT width, UINT height,
        DXGI_FORMAT format, aul2box::ScratchSurface* out) noexcept {
    if (!out || out->size!=sizeof(*out)) return false;
    try { return gfxcore::frame_pool.exchange(dev,width,height,format,*out); }
    catch (...) { return false; }
}

extern "C" bool GfxCore_RenderSurfaceV1(ID3D11Device* dev, UINT width, UINT height,
        DXGI_FORMAT format, aul2box::ScratchSurface* out, ID3D11RenderTargetView** rtv) noexcept {
    if (!dev || !out || out->size!=sizeof(*out) || !rtv) return false;
    try { return gfxcore::frame_pool.exchange(dev,width,height,format,*out,rtv); }
    catch (...) { return false; }
}

extern "C" void UninitializePlugin() {
    try {
        gfxcore::frame_pool.purge(true);
        {
            std::lock_guard<std::mutex> lk(gfxcore::g_bus_reg_mtx);
            if (gfxcore::g_bus_consumer) {
                gfxcore::g_bus_consumer->unregister();
                delete gfxcore::g_bus_consumer;
                gfxcore::g_bus_consumer = nullptr;
            }
        }
        if (gfxcore::g_cmd_queue) {
            // In-flight dispatch tokens survive cache eviction. Cancel them only at shutdown.
            gfxcore::g_cmd_queue->clear();
            delete gfxcore::g_cmd_queue;
            gfxcore::g_cmd_queue = nullptr;
        }
        if (gfxcore::g_gpu_engine) {
            gfxcore::g_gpu_engine->shutdown();
            delete gfxcore::g_gpu_engine;
            gfxcore::g_gpu_engine = nullptr;
        }
        gfxcore::g_edit_handle = nullptr;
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

extern "C" bool Aul2Box_GetAovMeta(uint32_t channel_id, Aul2AovMeta* out_meta) {
    try {
        return gfxcore::g_gpu_engine ? gfxcore::g_gpu_engine->get_aov_meta(channel_id, out_meta) : false;
    } catch (...) {
        return false;
    }
}

extern "C" void RegisterPlugin(HOST_APP_TABLE* host) {
    try {
        if (!host) return;

        if (!gfxcore::g_cmd_queue)  gfxcore::g_cmd_queue  = new gfxcore::CommandQueue();
        if (!gfxcore::g_gpu_engine) gfxcore::g_gpu_engine = new gfxcore::GpuEngine();
        {
            std::lock_guard<std::mutex> lk(gfxcore::g_bus_reg_mtx);
            if (!gfxcore::g_bus_consumer) {
                gfxcore::g_bus_consumer = new aul2box_bus::ScopedMemoryConsumer();
            }
        }
        gfxcore::ensure_bus_registered();

        const DWORD ver = gfxcore::g_host_version.load(std::memory_order_relaxed);

        if (host->set_plugin_information) {
            host->set_plugin_information(L"GfxCore Zero-Copy HDR GPU Hub v1.0.0");
        }

        if (host->create_edit_handle) {
            gfxcore::g_edit_handle = host->create_edit_handle();
        }

        if (ver >= gfxcore::kVerScriptModuleName && host->register_script_module_name) {
            host->register_script_module_name(&gfxcore::g_gfxcore_mod_table, L"GfxCore_GPU");
        } else if (host->register_script_module) {
            host->register_script_module(&gfxcore::g_gfxcore_mod_table);
        }

        // Gate FLAG_HIDEMENU strictly on host >= v2.1.10 (2011000)
        gfxcore::g_filter_dispatch.flag       = FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER;
        gfxcore::g_filter_radiance_gi.flag    = FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER;
        gfxcore::g_filter_cinematic_post.flag = FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER;
        if (ver >= gfxcore::kVerHideMenu) {
            gfxcore::g_filter_dispatch.flag       |= FILTER_PLUGIN_TABLE::FLAG_HIDEMENU;
            gfxcore::g_filter_radiance_gi.flag    |= FILTER_PLUGIN_TABLE::FLAG_HIDEMENU;
            gfxcore::g_filter_cinematic_post.flag |= FILTER_PLUGIN_TABLE::FLAG_HIDEMENU;
        }

        if (host->register_edit_menu) {
            host->register_edit_menu(L"Aul2Box\\GfxCore Lens Studio", &gfxcore::lens::menu);
        }
        if (host->register_filter_plugin) {
            host->register_filter_plugin(aul2box::automatic_dispatch<gfxcore::g_filter_dispatch>(ver));
            host->register_filter_plugin(aul2box::automatic_output<gfxcore::g_filter_radiance_gi>(ver));
            host->register_filter_plugin(aul2box::automatic_output<gfxcore::g_filter_cinematic_post>(ver));
        }

        if (host->register_clear_cache_handler) {
            host->register_clear_cache_handler(&gfxcore::on_clear_cache);
        }

        gfxcore::log_info(L"GfxCore: Registered GfxCore_GPU module, v2 bus consumer, AOV metadata, and 3 HDR filters");
    } catch (...) {
        gfxcore::log_error(L"GfxCore: RegisterPlugin threw an unexpected exception");
    }
}
