#include "common_mesh3d.hpp"
#include "scene_types.hpp"
#include "scene_output.hpp"
#include "gpu_renderer.hpp"
#include "../../PublicSDK/aul2box_bus.hpp"
#include "../../PublicSDK/aul2box_control.hpp"

#include "../../PublicSDK/automatic_output.hpp"

namespace mesh3d {

std::atomic<DWORD> g_host_version{ 0 };
LOG_HANDLE*        g_logger     = nullptr;
CONFIG_HANDLE*     g_config     = nullptr;
CACHE_HANDLE*      g_cache      = nullptr;
HMODULE            g_dll_module = nullptr;
static EDIT_HANDLE* g_edit_handle = nullptr;

// Live settings (reloaded hot via Aul2Box_PluginControl)
std::atomic<bool> g_cfg_enabled{ true };
std::atomic<int>  g_cfg_msaa_mode{ 2 };
std::atomic<int>  g_cfg_shadow_res{ 1 };
std::atomic<bool> g_cfg_enable_oit{ true };
std::atomic<int>  g_cfg_max_vram_mb{ 512 };

static void reload_settings() noexcept {
    g_cfg_enabled.store(aul2box_ctrl::read_setting(aul2box_ctrl::kPluginMesh3D, 0) != 0, std::memory_order_relaxed);
    g_cfg_msaa_mode.store(aul2box_ctrl::read_setting(aul2box_ctrl::kPluginMesh3D, 1), std::memory_order_relaxed);
    g_cfg_shadow_res.store(aul2box_ctrl::read_setting(aul2box_ctrl::kPluginMesh3D, 2), std::memory_order_relaxed);
    g_cfg_enable_oit.store(aul2box_ctrl::read_setting(aul2box_ctrl::kPluginMesh3D, 3) != 0, std::memory_order_relaxed);
    g_cfg_max_vram_mb.store(aul2box_ctrl::read_setting(aul2box_ctrl::kPluginMesh3D, 4), std::memory_order_relaxed);
    if (g_gpu_renderer) {
        g_gpu_renderer->enforce_vram_budget();
    }
}

// Explicit heap singletons: deterministically constructed in InitializePlugin()
// and torn down in UninitializePlugin() — NEVER inside DllMain or static destructors!
RenderCommandQueue*              g_cmd_queue    = nullptr;
GpuRenderer*                     g_gpu_renderer = nullptr;
aul2box_bus::ScopedMemoryConsumer* g_bus_consumer = nullptr;

extern SCRIPT_MODULE_TABLE g_s3d_mod_table;
extern FILTER_PLUGIN_TABLE g_filter_pbr_model;
extern FILTER_PLUGIN_TABLE g_filter_dispatch,g_layer_output;
extern FILTER_PLUGIN_TABLE g_scene_light,g_scene_output,g_scene_material;

static uint64_t on_cooperative_evict(int pressure_level, void*) {
    try {
        if (!g_gpu_renderer) return 0;
        const uint64_t freed = g_gpu_renderer->evict_memory(pressure_level);
        if (freed > 0) {
            log_info(L"Mesh3D: Cooperative PerfOpt VRAM eviction released cached resources");
        }
        return freed;
    } catch (...) {
        return 0;
    }
}

static void on_project_load(PROJECT_FILE* project) noexcept {
    scene_output::project_changed();
    if (!g_gpu_renderer) return;
    try {
        const auto* file=project && project->get_project_file_path ? project->get_project_file_path() : nullptr;
        g_gpu_renderer->load_editor_views(file);
    } catch (...) {
        g_gpu_renderer->load_editor_views(nullptr);
        log_warn(L"Mesh3D: Failed to read project camera positions");
    }
}

static void on_clear_cache(EDIT_SECTION*) {
    try {
        if (g_gpu_renderer) g_gpu_renderer->clear_cache();
        log_info(L"Mesh3D: GPU model, IBL, VMD, texture, and render target caches cleared");
    } catch (...) {
    }
}

} // namespace mesh3d

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        mesh3d::g_dll_module = hModule;
        DisableThreadLibraryCalls(hModule);
    }
    return TRUE;
}

extern "C" DWORD RequiredVersion() {
    return mesh3d::kMinHostVersion; // 2003500 (v2.00 beta35) with strict runtime feature gating
}

extern "C" void InitializeLogger(LOG_HANDLE* logger) {
    mesh3d::g_logger = logger;
}

extern "C" void InitializeConfig(CONFIG_HANDLE* config) {
    mesh3d::g_config = config;
    if (config && config->app_data_path) {
        aul2box_ctrl::set_app_data_path(config->app_data_path);
    }
    mesh3d::reload_settings();
}

extern "C" void InitializeCache(CACHE_HANDLE* cache) {
    mesh3d::g_cache = cache;
}

extern "C" bool InitializePlugin(DWORD version) {
    try {
        mesh3d::g_host_version.store(version, std::memory_order_relaxed);
        if (!mesh3d::g_cmd_queue) {
            mesh3d::g_cmd_queue = new mesh3d::RenderCommandQueue();
        }
        if (!mesh3d::g_gpu_renderer) {
            mesh3d::g_gpu_renderer = new mesh3d::GpuRenderer();
        }
        if (!mesh3d::g_bus_consumer) {
            mesh3d::g_bus_consumer = new aul2box_bus::ScopedMemoryConsumer();
        }
        mesh3d::log_info(L"Mesh3D Hardware D3D11 4xMSAA PBR + HDRI IBL + PCSS + XeGTAO + 512-Bone/VMD Engine v1.0.0 initialized");
        return true;
    } catch (...) {
        return false;
    }
}

extern "C" void UninitializePlugin() {
    mesh3d::scene_output::stop();
    try {
        if (mesh3d::g_bus_consumer) {
            mesh3d::g_bus_consumer->unregister();
            delete mesh3d::g_bus_consumer;
            mesh3d::g_bus_consumer = nullptr;
        }
        if (mesh3d::g_cmd_queue) {
            // In-flight dispatch tokens survive cache eviction. Cancel them only at shutdown.
            mesh3d::g_cmd_queue->clear();
            delete mesh3d::g_cmd_queue;
            mesh3d::g_cmd_queue = nullptr;
        }
        if (mesh3d::g_gpu_renderer) {
            mesh3d::g_gpu_renderer->shutdown();
            delete mesh3d::g_gpu_renderer;
            mesh3d::g_gpu_renderer = nullptr;
        }
        mesh3d::g_edit_handle = nullptr;
    } catch (...) {
    }
}

extern "C" void RegisterPlugin(HOST_APP_TABLE* host) {
    try {
        if (!host) return;

        if (!mesh3d::g_cmd_queue)    mesh3d::g_cmd_queue    = new mesh3d::RenderCommandQueue();
        if (!mesh3d::g_gpu_renderer) mesh3d::g_gpu_renderer = new mesh3d::GpuRenderer();
        if (!mesh3d::g_bus_consumer) mesh3d::g_bus_consumer = new aul2box_bus::ScopedMemoryConsumer();

        const DWORD ver = mesh3d::g_host_version.load(std::memory_order_relaxed);

        if (host->set_plugin_information) {
            host->set_plugin_information(L"Mesh3D Hardware D3D11 4xMSAA PBR + HDRI IBL + PCSS + XeGTAO + 512-Bone/VMD Engine v1.0.0");
        }

        if (host->create_edit_handle) {
            mesh3d::g_edit_handle = host->create_edit_handle();
        }

        if (ver >= mesh3d::kVerScriptModuleName && host->register_script_module_name) {
            host->register_script_module_name(&mesh3d::g_s3d_mod_table, L"Mesh3D");
        } else if (host->register_script_module) {
            host->register_script_module(&mesh3d::g_s3d_mod_table);
        }

        mesh3d::g_filter_pbr_model.flag = FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_INPUT;
        if (ver >= mesh3d::kVerUserDataSafe) {
            mesh3d::g_filter_pbr_model.flag |= FILTER_PLUGIN_TABLE::FLAG_USERDATA;
        }
        mesh3d::g_filter_dispatch.flag = FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER;
        if (ver >= mesh3d::kVerHideMenu) {
            mesh3d::g_filter_dispatch.flag |= FILTER_PLUGIN_TABLE::FLAG_HIDEMENU;
        }

        if (host->register_filter_plugin) {
            host->register_filter_plugin(aul2box::automatic_output<mesh3d::g_filter_pbr_model>(ver));
            host->register_filter_plugin(aul2box::automatic_dispatch<mesh3d::g_filter_dispatch>(ver));
            if (ver>=2011800) {
                host->register_filter_plugin(&mesh3d::g_layer_output);
            }
            if (ver>=mesh3d::kVerCameraSync) {
                if (ver>=mesh3d::kVerHideMenu) {
                    mesh3d::g_scene_light.flag    |= FILTER_PLUGIN_TABLE::FLAG_HIDEMENU;
                    mesh3d::g_scene_material.flag |= FILTER_PLUGIN_TABLE::FLAG_HIDEMENU;
                }
                host->register_filter_plugin(&mesh3d::g_scene_light);
                host->register_filter_plugin(&mesh3d::g_scene_material);
                host->register_filter_plugin(&mesh3d::g_scene_output);
            }
        }

        if (ver>=mesh3d::kVerCameraSync && host->register_project_load_handler)
            host->register_project_load_handler(&mesh3d::on_project_load);

        if (ver>=mesh3d::scene_output::minimum_host && host->register_filter_plugin)
            mesh3d::scene_output::start(host);

        if (host->register_clear_cache_handler) {
            host->register_clear_cache_handler(&mesh3d::on_clear_cache);
        }

        // Register with PerfOpt v2 cooperative VRAM eviction bus (graceful no-op if absent)
        mesh3d::g_bus_consumer->register_now("Mesh3D", &mesh3d::on_cooperative_evict, nullptr);

        mesh3d::log_info(L"Mesh3D: Registered v1.0.0 module, Mesh3D PBR Model, Mesh3D::Dispatch, and PerfOpt v2 bus");
    } catch (...) {
        mesh3d::log_error(L"Mesh3D: RegisterPlugin threw an unexpected exception");
    }
}

extern "C" ID3D11ShaderResourceView* Mesh3D_GetLastDepthSRV() {
    try {
        return mesh3d::g_gpu_renderer ? mesh3d::g_gpu_renderer->get_last_depth_srv() : nullptr;
    } catch (...) {
        return nullptr;
    }
}

extern "C" ID3D11ShaderResourceView* Mesh3D_GetLastNormalSRV() {
    try {
        return mesh3d::g_gpu_renderer ? mesh3d::g_gpu_renderer->get_last_normal_srv() : nullptr;
    } catch (...) {
        return nullptr;
    }
}

extern "C" ID3D11ShaderResourceView* Mesh3D_AcquireIBL(
        ID3D11Device* dev, const Aul2RenderStamp* stamp, Aul2SceneLighting* out) {
    try {
        return mesh3d::g_gpu_renderer ? mesh3d::g_gpu_renderer->acquire_ibl(dev, stamp, out) : nullptr;
    } catch (...) { return nullptr; }
}

extern "C" ID3D11ShaderResourceView* Aul2Box_AcquireDepth(
        ID3D11Device* dev, const Aul2RenderStamp* stamp, Aul2DepthInfo* info) {
    try {
        return mesh3d::g_gpu_renderer ? mesh3d::g_gpu_renderer->acquire_depth(dev, stamp, info) : nullptr;
    } catch (...) { return nullptr; }
}

extern "C" ID3D11ShaderResourceView* Mesh3D_AcquireCameraDepthV1(
        ID3D11Device* dev, const Aul2RenderStamp* stamp, Aul2DepthInfo* info, uintptr_t camera) {
    try {
        return camera && mesh3d::g_gpu_renderer ? mesh3d::g_gpu_renderer->acquire_depth(dev,stamp,info,camera) : nullptr;
    } catch (...) { return nullptr; }
}

extern "C" bool Aul2Box_GetAovMeta(uint32_t channel_id, Aul2AovMeta* out_meta) {
    try {
        return mesh3d::g_gpu_renderer ? mesh3d::g_gpu_renderer->get_aov_meta(channel_id, out_meta) : false;
    } catch (...) {
        return false;
    }
}

extern "C" bool Aul2Box_PluginControl(int cmd, int arg, wchar_t* out_buf, int out_cap) {
    try {
        switch (cmd) {
        case aul2box_ctrl::kCtrlGetStatus: {
            const bool en = mesh3d::g_cfg_enabled.load(std::memory_order_relaxed);
            const int msaa = mesh3d::g_gpu_renderer
                ? mesh3d::g_gpu_renderer->msaa_sample_count()
                : static_cast<int>(mesh3d::requested_msaa_samples());
            const uint32_t shadow = mesh3d::g_gpu_renderer
                ? mesh3d::g_gpu_renderer->shadow_map_size()
                : mesh3d::active_shadow_map_size();
            const bool oit = mesh3d::g_cfg_enable_oit.load(std::memory_order_relaxed);
            const int vram = mesh3d::clamp_i(mesh3d::g_cfg_max_vram_mb.load(std::memory_order_relaxed), 128, 2048);
            wchar_t buf[160] = {};
            swprintf_s(buf, L"%s | MSAA %dx | Shadow %u | OIT %s | VRAM %d MB",
                       en ? L"Active" : L"Disabled", msaa, shadow, oit ? L"On" : L"Off", vram);
            aul2box_ctrl::write_status_str(out_buf, out_cap, buf);
            return true;
        }
        case aul2box_ctrl::kCtrlReloadSettings:
            mesh3d::reload_settings();
            aul2box_ctrl::write_status_str(out_buf, out_cap, L"Mesh3D settings reloaded");
            return true;
        case aul2box_ctrl::kCtrlEvictCache: {
            const uint64_t freed = mesh3d::on_cooperative_evict(aul2box_bus::kPressureCrit, nullptr);
            wchar_t buf[160] = {};
            if (freed > 0) {
                swprintf_s(buf, L"Mesh3D VRAM cleared (%.1f MB)", static_cast<double>(freed) / (1024.0 * 1024.0));
            } else {
                swprintf_s(buf, L"Mesh3D VRAM cleared");
            }
            aul2box_ctrl::write_status_str(out_buf, out_cap, buf);
            return true;
        }
        case aul2box_ctrl::kCtrlOpenUI:
            return false;
        case aul2box_ctrl::kCtrlSetEnabled:
            aul2box_ctrl::write_setting(aul2box_ctrl::kPluginMesh3D, 0, arg ? 1 : 0);
            mesh3d::reload_settings();
            return true;
        default:
            return false;
        }
    } catch (...) {
        return false;
    }
}
