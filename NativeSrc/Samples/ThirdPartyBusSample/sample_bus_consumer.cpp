// sample_bus_consumer.cpp — Third-Party AviUtl2 (.aux2) Plugin Sample Consuming Aul2Box Bus SDK v2.0
// ===================================================================================================
// Demonstrates zero-dependency, zero-LoadLibraryW-pinning consumption of every Aul2Box Bus SDK v2.0
// surface from an independent third-party AviUtl2 plugin:
//   1. GfxCore.aux2   : Zero-copy 64x64x16 R8_UNORM STBN Texture3D SRV (`acquire_stbn_srv`)
//   2. Mesh3D/SmartFX : Zero-copy Depth SRV (`acquire_best_depth_srv`) + `Aul2AovMeta` (`get_3d_aov_meta` / `get_ai_aov_meta`)
//   3. CompKit.aux2   : Zero-copy Optical Flow SRV (`acquire_flow_srv`) + `Aul2AovMeta` (`get_comp_aov_meta`)
//   4. AudioKit.aux2  : Real-time Audio MIR Bus (`get_audio_live_bus` -> BPM / beat / LUFS / bass / rms)
//   5. PerfOpt.aux2   : Cooperative VRAM Eviction Governor (`ScopedMemoryConsumer`) +
//                       Non-blocking Triple-Buffered GPU Timestamp Ring (`Aul2GpuTimerRing` / `ScopedGpuTimer`) +
//                       Hardware GPU Telemetry Reporting (`report_gpu_metrics`)
//   6. Full D3D11 pipeline state preservation via `aul2box_bus::D3D11StateGuard` (zero `ClearState()` calls).
//
// Safety Guarantees:
//   - Compiles cleanly with 0 warnings under MSVC `/std:c++20 /W4 /WX /MT /GS /sdl /guard:cf`.
//   - Fails gracefully (pass-through) whenever any optional Aul2Box provider plugin is not installed.
//   - Never pins sibling plugins via `LoadLibraryW`, keeping AviUtl2 `.au2pkg` hot-uninstall 100% functional.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <d3d11.h>
#include <wrl/client.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <mutex>

#include "plugin2.h"
#include "filter2.h"
#include "logger2.h"
#include "config2.h"
#include "cache2.h"

#include "aul2box_bus.hpp"
#include "d3d11_state_guard.hpp"

using Microsoft::WRL::ComPtr;

namespace {

constexpr DWORD       kRequiredAviUtl2Version = 2003500u;
constexpr const char* kPluginBusName          = "ThirdPartyBusSample";

LOG_HANDLE*                       g_logger = nullptr;
std::mutex                        g_gpu_mutex;
aul2box_bus::ScopedMemoryConsumer g_mem_consumer;
aul2box_bus::Aul2GpuTimerRing     g_gpu_timer;
std::atomic<uint64_t>             g_cached_vram_bytes{ 0 };
std::atomic<uint64_t>             g_eviction_count{ 0 };

// Optional filter UI controls
auto g_prefer_3d_depth = FILTER_ITEM_CHECK(L"3D深度を優先", true);
auto g_use_audio_bus   = FILTER_ITEM_CHECK(L"AudioKit MIR連動", true);
auto g_strength        = FILTER_ITEM_TRACK(L"適用強度", 50.0, 0.0, 100.0, 0.1);

void* g_filter_items[] = {
    &g_prefer_3d_depth,
    &g_use_audio_bus,
    &g_strength,
    nullptr,
};

void log_info(const wchar_t* msg) noexcept {
    if (g_logger && g_logger->info && msg) {
        g_logger->info(g_logger, msg);
    }
}

// Cooperative VRAM Eviction Callback invoked by PerfOpt.aux2 under memory pressure
uint64_t on_perfopt_evict(int pressure_level, void* /*userdata*/) {
    std::lock_guard<std::mutex> lk(g_gpu_mutex);
    uint64_t freed = 0;
    if (pressure_level >= aul2box_bus::kPressureWarn) {
        g_gpu_timer.reset();
        freed = g_cached_vram_bytes.exchange(0, std::memory_order_relaxed);
        g_eviction_count.fetch_add(1, std::memory_order_relaxed);
    }
    return freed;
}

void on_clear_cache(EDIT_SECTION* /*edit*/) {
    std::lock_guard<std::mutex> lk(g_gpu_mutex);
    g_gpu_timer.reset();
    g_cached_vram_bytes.store(0, std::memory_order_relaxed);
}

bool func_proc_video(FILTER_PROC_VIDEO* video) {
    if (!video || !video->object || !video->get_image_texture2d) {
        return true;
    }

    const auto t0 = std::chrono::steady_clock::now();

    ID3D11Texture2D* obj_tex = video->get_image_texture2d();
    if (!obj_tex) {
        return true;
    }

    ComPtr<ID3D11Device> dev;
    obj_tex->GetDevice(dev.GetAddressOf());
    if (!dev) {
        return true;
    }

    ComPtr<ID3D11DeviceContext> ctx;
    dev->GetImmediateContext(ctx.GetAddressOf());
    if (!ctx) {
        return true;
    }

    std::lock_guard<std::mutex> lk(g_gpu_mutex);

    // 1. Preserve 100% of AviUtl2's D3D11 immediate context pipeline state via RAII guard
    aul2box_bus::D3D11StateGuard state_guard(ctx.Get());

    // 2. Measure true non-blocking GPU time with triple-buffered timestamp query ring
    aul2box_bus::ScopedGpuTimer gpu_scope(g_gpu_timer, dev.Get(), ctx.Get());

    // 3. Acquire zero-copy cross-plugin SRVs on the exact same ID3D11Device (RAII Release on scope exit)
    const bool prefer_3d = g_prefer_3d_depth.value;
    aul2box_bus::ScopedSrvRef stbn_srv  = aul2box_bus::acquire_stbn_srv(dev.Get());
    aul2box_bus::ScopedSrvRef depth_srv = aul2box_bus::acquire_best_depth_srv(dev.Get(), prefer_3d);
    aul2box_bus::ScopedSrvRef flow_srv  = aul2box_bus::acquire_flow_srv(dev.Get());

    // 4. Query Bus SDK v2.0 AOV metadata (near/far planes, view-proj matrix, flags)
    Aul2AovMeta depth_meta{};
    bool has_depth_meta = false;
    if (prefer_3d) {
        has_depth_meta = aul2box_bus::get_3d_aov_meta(&depth_meta, aul2box_bus::kAovChannelDepth);
        if (!has_depth_meta) {
            has_depth_meta = aul2box_bus::get_ai_aov_meta(&depth_meta, aul2box_bus::kAovChannelDepth);
        }
    } else {
        has_depth_meta = aul2box_bus::get_ai_aov_meta(&depth_meta, aul2box_bus::kAovChannelDepth);
        if (!has_depth_meta) {
            has_depth_meta = aul2box_bus::get_3d_aov_meta(&depth_meta, aul2box_bus::kAovChannelDepth);
        }
    }

    Aul2AovMeta flow_meta{};
    const bool has_flow_meta = aul2box_bus::get_comp_aov_meta(&flow_meta, aul2box_bus::kAovChannelFlow);

    // 5. Query Bus SDK v2.0 live Audio MIR telemetry (AudioKit.aux2)
    Aul2AudioLiveBus audio_bus{};
    const bool has_audio_mir = g_use_audio_bus.value && aul2box_bus::get_audio_live_bus(&audio_bus);

    // Bind acquired SRVs safely inside your custom HLSL pass (example: t1=STBN, t2=Depth, t3=Flow).
    // Here we demonstrate binding & deterministic unbinding so a real shader pass drops right in.
    ID3D11ShaderResourceView* bus_srvs[3] = {
        stbn_srv.get(),
        depth_srv.get(),
        flow_srv.get(),
    };
    ctx->CSSetShaderResources(1, 3, bus_srvs);

    // Compute a derived blend parameter combining UI trackbar + AudioKit beat pulse + AOV metadata
    float effective_strength = static_cast<float>(g_strength.value) * 0.01f;
    if (has_audio_mir && audio_bus.beat > 0.0f) {
        effective_strength *= (1.0f + 0.25f * audio_bus.beat);
    }
    if (has_depth_meta && (depth_meta.flags & aul2box_bus::kAovFlagValid) != 0u && depth_meta.depth_far > depth_meta.depth_near) {
        effective_strength *= 1.0f; // Ready to pass depth_meta.depth_near / depth_far into cbuffer
    }
    (void)has_flow_meta;
    (void)effective_strength;

    // Always unbind cross-plugin SRVs before leaving proc_video()
    ID3D11ShaderResourceView* null_srvs[3] = { nullptr, nullptr, nullptr };
    ctx->CSSetShaderResources(1, 3, null_srvs);

    // 6. Report CPU microseconds + non-blocking hardware GPU ms + VRAM footprint to PerfOpt.aux2
    const auto t1 = std::chrono::steady_clock::now();
    const double cpu_us = std::chrono::duration<double, std::micro>(t1 - t0).count();
    const double gpu_ms = gpu_scope.last_ms();
    const double vram_kb = static_cast<double>(g_cached_vram_bytes.load(std::memory_order_relaxed)) / 1024.0;
    aul2box_bus::report_gpu_metrics(kPluginBusName, cpu_us, gpu_ms, vram_kb, /*draws=*/0, /*readbacks=*/0);

    return true;
}

COMMON_PLUGIN_TABLE g_common_table = {
    L"ThirdPartyBusSample",
    L"Aul2Box Bus SDK v2.0 Third-Party Consumer Sample v1.0.0",
};

FILTER_PLUGIN_TABLE g_filter_table = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO,
    L"Aul2Box Bus Sample",
    L"Aul2Box",
    L"Aul2Box Bus SDK v2.0 Third-Party Sample Filter v1.0.0",
    g_filter_items,
    func_proc_video,
    nullptr,
};

} // namespace

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID /*reserved*/) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
    }
    return TRUE;
}

EXTERN_C __declspec(dllexport) DWORD RequiredVersion() {
    return kRequiredAviUtl2Version;
}

EXTERN_C __declspec(dllexport) void InitializeLogger(LOG_HANDLE* handle) {
    g_logger = handle;
}

EXTERN_C __declspec(dllexport) void InitializeConfig(CONFIG_HANDLE* /*handle*/) {
}

EXTERN_C __declspec(dllexport) void InitializeCache(CACHE_HANDLE* /*handle*/) {
}

EXTERN_C __declspec(dllexport) COMMON_PLUGIN_TABLE* GetCommonPluginTable() {
    return &g_common_table;
}

EXTERN_C __declspec(dllexport) bool InitializePlugin(DWORD /*version*/) {
    // Register with PerfOpt.aux2 cooperative VRAM eviction governor (no-op if PerfOpt is absent)
    g_mem_consumer.register_now(kPluginBusName, on_perfopt_evict, nullptr);

    const aul2box_bus::BusCapabilities caps = aul2box_bus::probe_capabilities();
    wchar_t buf[256] = {};
    std::swprintf(
        buf,
        sizeof(buf) / sizeof(buf[0]),
        L"ThirdPartyBusSample initialized (Bus v%u): STBN=%d 3DDepth=%d AIDepth=%d Flow=%d AudioMIR=%d PerfOptGPU=%d",
        aul2box_bus::kBusSdkVersion,
        caps.has_gfx_stbn ? 1 : 0,
        caps.has_3d_depth ? 1 : 0,
        caps.has_ai_depth ? 1 : 0,
        caps.has_comp_flow ? 1 : 0,
        caps.has_audio_live_bus ? 1 : 0,
        caps.has_opt_gpu_metrics ? 1 : 0);
    log_info(buf);
    return true;
}

EXTERN_C __declspec(dllexport) void UninitializePlugin() {
    // Always unregister eviction callback & release all D3D11 query objects before DLL unload!
    g_mem_consumer.unregister();
    {
        std::lock_guard<std::mutex> lk(g_gpu_mutex);
        g_gpu_timer.reset();
        g_cached_vram_bytes.store(0, std::memory_order_relaxed);
    }
    g_logger = nullptr;
}

EXTERN_C __declspec(dllexport) void RegisterPlugin(HOST_APP_TABLE* host) {
    if (!host) return;
    if (host->register_filter_plugin) {
        host->register_filter_plugin(&g_filter_table);
    }
    if (host->register_clear_cache_handler) {
        host->register_clear_cache_handler(on_clear_cache);
    }
}
