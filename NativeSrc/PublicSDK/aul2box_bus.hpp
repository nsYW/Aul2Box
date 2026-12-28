#pragma once
// Aul2Box AviUtl2 Public Inter-Plugin Shared VRAM, Telemetry & Cooperative Eviction Bus SDK (v2.0)
// Header-only C++17/C++20, Zero External Dependencies, Zero Hard DLL Coupling
// 100% Backward-Compatible with Bus SDK v1.x (all v1 symbols, structs, and helpers preserved).
// Enables any Aul2Box or third-party AviUtl2 (.aux2 / .auf2 / .mod2) plugin to:
//   1. Discover and acquire zero-copy D3D11 ShaderResourceViews across plugins:
//        - GfxCore.aux2 : GfxCore_GetStbnSRV        (64x64x16 R8_UNORM STBN Texture3D)
//        - Mesh3D.aux2  : Mesh3D_GetLastDepthSRV    (R32_FLOAT linear depth)
//                         Mesh3D_GetLastNormalSRV   (optional v2 view/world normals)
//                         Mesh3D_GetLastMotionSRV   (optional v2 3D screen-space motion vectors)
//                         Mesh3D_GetLastObjectIdSRV (optional v2 object ID / Cryptomatte)
//        - SmartFX.aux2 : SmartFX_GetLastDepthSRV   (R32_FLOAT monocular depth)
//                         SmartFX_GetLastNormalSRV  (R16G16B16A16_FLOAT normals)
//                         SmartFX_GetLastMatteSRV   (R16_FLOAT / R32_FLOAT matte)
//        - CompKit.aux2 : CompKit_GetLastFlowSRV    (R16G16_FLOAT / R32G32_FLOAT optical flow)
//        - ColorIO.aux2 : ColorIO_GetLut3DSRV       (optional v2 Texture3D LUT SRV)
//      ABI CONTRACT (Bus SDK v1.1+):
//        Every *_GetLast*SRV export acquires an OWNING COM reference (calls AddRef()
//        while holding the producer's internal mutex) before returning. The caller
//        MUST Release() any non-null pointer (automatically handled by ScopedSrvRef).
//      Includes strict same-ID3D11Device ownership verification.
//   2. Query versioned AOV metadata (Aul2AovMeta via Aul2Box_GetAovMeta) and live
//      audio MIR telemetry (Aul2AudioLiveBus via AudioKit_GetLiveBus).
//   3. Register/unregister cooperative VRAM/RAM eviction callbacks and report CPU +
//      true hardware GPU milliseconds to PerfOpt.aux2:
//        - PerfOpt.aux2 : PerfOpt_RegisterMemoryConsumer
//                         PerfOpt_UnregisterMemoryConsumer
//                         PerfOpt_ReportMetrics
//                         Aul2Box_BusRegisterPluginV2 (v2 optional)
//                         PerfOpt_ReportGpuMetrics    (v2 optional)
//   4. Measure true hardware D3D11 GPU milliseconds with zero pipeline stall using
//      the triple-buffered non-blocking Aul2GpuTimerRing helper.
// Safety Guarantees:
//   - Uses non-owning module lookups and GetProcAddress (no LoadLibrary) so
//     AviUtl2's .au2pkg hot-uninstall is never blocked by pinned module refs.
//   - All lookups and invocations are noexcept and fail gracefully to nullptr/false
//     when a provider plugin is not installed, not loaded, or on an older v1 ABI.
//   - Acquired SRVs MUST only be bound inside AviUtl2's RenderVideoWorker
//     (func_proc_video) and MUST be unbound before returning to the host.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <d3d11.h>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cwchar>

// Versioned C-ABI metadata structs (global scope for C/C++ interop; also aliased inside aul2box_bus).
struct Aul2AovMeta {
    uint32_t struct_size;
    uint64_t frame_id;
    uint32_t width;
    uint32_t height;
    uint32_t flags;
    float    depth_near;
    float    depth_far;
    float    view_proj[16];
    double   gpu_time_ms;
};

// Separate ABI so v1/v2 clients keep their original layout and frame_id semantics.
struct Aul2RenderStamp {
    int64_t rendering_id, effect_id, object_id;
    int32_t scene_id, origin_frame;
    uint32_t reference, valid;
};
struct Aul2DepthInfo {
    uint32_t struct_size;
    uint32_t encoding; // 1 = linear metres, 2 = normalized inverse depth
    Aul2RenderStamp stamp;
    Aul2AovMeta meta;
};

// The returned specular cube and each non-null auxiliary view own one COM reference.
struct Aul2SceneLighting {
    uint32_t struct_size;
    float camera_to_world[3][4]; // camera X, Y and Z basis in world space
    float yaw_rad, max_mip, intensity, focal_px;
    float origin_depth;
    uint32_t viewport_height;
    ID3D11ShaderResourceView* irradiance;
    ID3D11ShaderResourceView* brdf_lut;
};
inline constexpr uint32_t kAul2LightingV1Size = offsetof(Aul2SceneLighting, viewport_height);
inline constexpr uint32_t kAul2LightingViewSize = offsetof(Aul2SceneLighting, irradiance);
using Aul2AcquireIblFn = ID3D11ShaderResourceView* (*)(ID3D11Device*, const Aul2RenderStamp*, Aul2SceneLighting*);

// Optional ParticleFX foreground for a subsequent Mesh3D scene draw.
// Both SRVs carry one owning reference on success. Depth is 1e-4 / view Z,
// zero for an empty pixel. Color contains the particle contribution only.
struct Aul2ParticleForeground {
    uint32_t struct_size;
    ID3D11ShaderResourceView* depth;
    ID3D11ShaderResourceView* color;
    float plane, units_per_pixel, bias, softness;
    uint32_t auto_plane, auto_units, width, height;
};
using Aul2AcquireParticleFn = bool (*)(ID3D11Device*, const Aul2RenderStamp*, int32_t, Aul2ParticleForeground*);

// Synchronous on the host's immediate context. The caller owns every pointer
// until return. Mesh3D retains only the fragments, never the callback or SRVs.
struct Aul2ParticleView {
    float local_to_view[16], projection[16]; // row-major, local coordinates in host pixels
    float width, height, alpha, focal;
    float basis[3][4];
    ID3D11ShaderResourceView *specular, *irradiance, *brdf_lut;
    float env_yaw, env_intensity, env_max_mip;
};
struct Aul2ParticleScene {
    uint32_t struct_size;
    void* state;
    bool (*gather)(void*, const Aul2ParticleView*);
};
struct Aul2ParticleStage {
    void* state;
    bool (*submit)(void*, const Aul2ParticleScene*);
};
struct Aul2ParticlePrepare {
    uint32_t struct_size;
    void* state;
    void (*execute)(void*, const Aul2ParticleStage*);
};
using Aul2DrawParticleSceneFn = bool (*)(void*, ID3D11Texture2D*, const Aul2ParticlePrepare*);

struct Aul2AudioLiveBus {
    uint32_t struct_size;
    uint64_t frame_id;
    float    rms;
    float    peak;
    float    lufs_momentary;
    float    lufs_short;
    float    bass;
    float    mid;
    float    treble;
    float    beat;
    float    onset;
    float    bpm;
    float    pitch_hz;
    float    reserved[5];
};

namespace aul2box_bus {

using ::Aul2AovMeta;
using ::Aul2AudioLiveBus;

inline constexpr uint32_t kBusSdkVersionV1 = 10200u;
inline constexpr uint32_t kBusSdkVersion   = 20000u;

inline constexpr int kPressureOk   = 0;
inline constexpr int kPressureWarn = 1;
inline constexpr int kPressureCrit = 2;

// Bitflags for Aul2AovMeta::flags
inline constexpr uint32_t kAovFlagValid       = 1u << 0;
inline constexpr uint32_t kAovFlagHasDepth    = 1u << 1;
inline constexpr uint32_t kAovFlagHasNormal   = 1u << 2;
inline constexpr uint32_t kAovFlagHasMotion   = 1u << 3;
inline constexpr uint32_t kAovFlagHasMatte    = 1u << 4;
inline constexpr uint32_t kAovFlagHasViewProj = 1u << 5;
inline constexpr uint32_t kAovFlagLinearDepth = 1u << 6;
inline constexpr uint32_t kAovFlagReversedZ   = 1u << 7;
inline constexpr uint32_t kAovFlagHasObjectId = 1u << 8;
inline constexpr uint32_t kAovFlagHasLut3D    = 1u << 9;

// Standard channel identifiers for Aul2Box_GetAovMeta(channel_id, out_meta)
inline constexpr uint32_t kAovChannelDepth    = 0u;
inline constexpr uint32_t kAovChannelNormal   = 1u;
inline constexpr uint32_t kAovChannelMatte    = 2u;
inline constexpr uint32_t kAovChannelFlow     = 3u;
inline constexpr uint32_t kAovChannelObjectId = 4u;
inline constexpr uint32_t kAovChannelLut3D    = 5u;

// Exact C-ABI function signatures exported across the Aul2Box plugin suite (v1 + v2)
using EvictCallbackFn         = uint64_t (*)(int pressure_level, void* userdata);
using RegisterConsumerFn      = bool (*)(const char* name, EvictCallbackFn cb, void* userdata);
using UnregisterConsumerFn    = void (*)(const char* name);
using ReportMetricsFn         = void (*)(const char* name, double us, double gc_kb, int draws, int readbacks);
using GetLastSrvFn            = ID3D11ShaderResourceView* (*)();

// Bus SDK v2 optional C-ABI function signatures (probed gracefully via GetProcAddress)
using RegisterPluginV2Fn      = bool (*)(const char* plugin_name, uint32_t bus_version, EvictCallbackFn cb, void* userdata);
using ReportGpuMetricsFn      = void (*)(const char* name, double cpu_us, double gpu_ms, double vram_kb, int draws, int readbacks);
using GetAovMetaFn            = bool (*)(uint32_t channel_id, Aul2AovMeta* out_meta);
using GetAudioLiveBusFn       = bool (*)(Aul2AudioLiveBus* out_bus);

inline constexpr const wchar_t* kModGfxCore    = L"GfxCore.aux2";
inline constexpr const wchar_t* kModPerfOpt    = L"PerfOpt.aux2";
inline constexpr const wchar_t* kModMesh3D     = L"Mesh3D.aux2";
inline constexpr const wchar_t* kModSmartFX    = L"SmartFX.aux2";
inline constexpr const wchar_t* kModCompKit    = L"CompKit.aux2";
inline constexpr const wchar_t* kModColorIO    = L"ColorIO.aux2";
inline constexpr const wchar_t* kModAudioKit   = L"AudioKit.aux2";
inline constexpr const wchar_t* kModParticleFX = L"ParticleFX.aux2";
inline constexpr const wchar_t* kModTextVec    = L"TextVec.aux2";

inline constexpr const char* kSymOptRegisterConsumer   = "PerfOpt_RegisterMemoryConsumer";
inline constexpr const char* kSymOptUnregisterConsumer = "PerfOpt_UnregisterMemoryConsumer";
inline constexpr const char* kSymOptReportMetrics      = "PerfOpt_ReportMetrics";

// Bus SDK v2 optional export symbol names
inline constexpr const char* kSymOptRegisterPluginV2   = "Aul2Box_BusRegisterPluginV2";
inline constexpr const char* kSymOptReportGpuMetrics   = "PerfOpt_ReportGpuMetrics";
inline constexpr const char* kSymGetAovMeta            = "Aul2Box_GetAovMeta";
inline constexpr const char* kSymAudioLiveBus          = "AudioKit_GetLiveBus";

inline constexpr const char* kSymGfxStbnSRV    = "GfxCore_GetStbnSRV";
inline constexpr const char* kSym3DDepthSRV    = "Mesh3D_GetLastDepthSRV";
inline constexpr const char* kSym3DNormalSRV   = "Mesh3D_GetLastNormalSRV";
inline constexpr const char* kSym3DMotionSRV   = "Mesh3D_GetLastMotionSRV";
inline constexpr const char* kSym3DObjectIdSRV = "Mesh3D_GetLastObjectIdSRV";
inline constexpr const char* kSymAIDepthSRV    = "SmartFX_GetLastDepthSRV";
inline constexpr const char* kSymAINormalSRV   = "SmartFX_GetLastNormalSRV";
inline constexpr const char* kSymAIMatteSRV    = "SmartFX_GetLastMatteSRV";
inline constexpr const char* kSymCompFlowSRV   = "CompKit_GetLastFlowSRV";
inline constexpr const char* kSymColorLut3DSRV = "ColorIO_GetLut3DSRV";

// A render callback may visit the same providers hundreds of times.
// Keep only a lookup hint. Revalidate the loaded image and resolve its
// export on each use. No cached function, module ref or stale API table.
inline HMODULE live_provider(const wchar_t* name) noexcept {
    if (!name) return nullptr;
    const int slot=name==kModGfxCore ? 0 : name==kModMesh3D ? 1 : name==kModPerfOpt ? 2 :
                   name==kModSmartFX ? 3 : name==kModCompKit ? 4 : name==kModColorIO ? 5 :
                   name==kModAudioKit ? 6 : name==kModParticleFX ? 7 : name==kModTextVec ? 8 : -1;
    if (slot<0) return ::GetModuleHandleW(name);
    static thread_local HMODULE hints[9]{};
    auto& hint=hints[slot];
    HMODULE current{};
    if (hint && ::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
            GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(hint), &current) && current==hint) {
        wchar_t path[MAX_PATH];
        const auto n=::GetModuleFileNameW(current,path,MAX_PATH);
        if (n && n<MAX_PATH) {
            const auto leaf=std::wcsrchr(path,L'\\');
            if (leaf && !std::wcscmp(leaf+1,name)) return current;
        }
    }
    hint=::GetModuleHandleW(name);
    return hint;
}

template <typename FnPtr>
inline FnPtr resolve_symbol(const wchar_t* module_name, const char* symbol_name) noexcept {
    if (!module_name || !symbol_name) return nullptr;
    HMODULE hmod = live_provider(module_name);
    if (!hmod) return nullptr;
    FARPROC proc = ::GetProcAddress(hmod, symbol_name);
    return reinterpret_cast<FnPtr>(proc);
}

struct BusCapabilities {
    // v1 fields (exact order preserved for backward compatibility)
    bool has_opt_memory_bus = false;
    bool has_opt_metrics    = false;
    bool has_3d_depth       = false;
    bool has_ai_depth       = false;
    bool has_ai_normal      = false;
    bool has_ai_matte       = false;
    bool has_comp_flow      = false;
    bool has_gfx_stbn       = false;
    // v2 optional extensions
    bool has_opt_register_v2  = false;
    bool has_opt_gpu_metrics  = false;
    bool has_3d_normal        = false;
    bool has_3d_motion        = false;
    bool has_3d_object_id     = false;
    bool has_3d_aov_meta      = false;
    bool has_ai_aov_meta      = false;
    bool has_comp_aov_meta    = false;
    bool has_color_lut3d      = false;
    bool has_audio_live_bus   = false;
};

inline BusCapabilities probe_capabilities() noexcept {
    BusCapabilities caps{};
    // Resolve each producer once per snapshot. Do not cache feature flags
    // across queries: a provider may be removed or replaced between frames.
    const auto has=[](HMODULE h,const char* symbol) noexcept {
        return h && ::GetProcAddress(h,symbol)!=nullptr;
    };
    const auto perfopt=live_provider(kModPerfOpt);
    const auto mesh3d=live_provider(kModMesh3D);
    const auto smartfx=live_provider(kModSmartFX);
    const auto compkit=live_provider(kModCompKit);
    const auto gfxcore=live_provider(kModGfxCore);
    const auto colorio=live_provider(kModColorIO);
    const auto audiokit=live_provider(kModAudioKit);
    caps.has_opt_memory_bus =
        has(perfopt, kSymOptRegisterConsumer) &&
        has(perfopt, kSymOptUnregisterConsumer);
    caps.has_opt_metrics     = has(perfopt, kSymOptReportMetrics);
    caps.has_3d_depth        = has(mesh3d, kSym3DDepthSRV);
    caps.has_ai_depth        = has(smartfx, kSymAIDepthSRV);
    caps.has_ai_normal       = has(smartfx, kSymAINormalSRV);
    caps.has_ai_matte        = has(smartfx, kSymAIMatteSRV);
    caps.has_comp_flow       = has(compkit, kSymCompFlowSRV);
    caps.has_gfx_stbn        = has(gfxcore, kSymGfxStbnSRV);
    caps.has_opt_register_v2 = has(perfopt, kSymOptRegisterPluginV2);
    caps.has_opt_gpu_metrics = has(perfopt, kSymOptReportGpuMetrics);
    caps.has_3d_normal       = has(mesh3d, kSym3DNormalSRV);
    caps.has_3d_motion       = has(mesh3d, kSym3DMotionSRV);
    caps.has_3d_object_id    = has(mesh3d, kSym3DObjectIdSRV);
    caps.has_3d_aov_meta     = has(mesh3d, kSymGetAovMeta);
    caps.has_ai_aov_meta     = has(smartfx, kSymGetAovMeta);
    caps.has_comp_aov_meta   = has(compkit, kSymGetAovMeta);
    caps.has_color_lut3d     = has(colorio, kSymColorLut3DSRV);
    caps.has_audio_live_bus  = has(audiokit, kSymAudioLiveBus);
    return caps;
}

// Owning RAII wrapper for a cross-plugin D3D11 ShaderResourceView.
// Use ScopedSrvRef::attach(owned) to adopt an already-AddRef'd SRV returned by
// *_GetLast*SRV (no double-AddRef), or ScopedSrvRef::add_ref(borrowed) if wrapping
// a non-owning pointer. Always calls Release() on destruction / reset.
class ScopedSrvRef {
public:
    struct AdoptTag {};
    static constexpr AdoptTag kAdopt{};

    ScopedSrvRef() noexcept = default;
    explicit ScopedSrvRef(ID3D11ShaderResourceView* owned, AdoptTag) noexcept : m_srv(owned) {}
    ~ScopedSrvRef() noexcept { reset(); }

    static ScopedSrvRef attach(ID3D11ShaderResourceView* owned) noexcept {
        return ScopedSrvRef(owned, kAdopt);
    }

    static ScopedSrvRef add_ref(ID3D11ShaderResourceView* borrowed) noexcept {
        if (borrowed) borrowed->AddRef();
        return ScopedSrvRef(borrowed, kAdopt);
    }

    ScopedSrvRef(const ScopedSrvRef&) = delete;
    ScopedSrvRef& operator=(const ScopedSrvRef&) = delete;

    ScopedSrvRef(ScopedSrvRef&& other) noexcept : m_srv(other.m_srv) {
        other.m_srv = nullptr;
    }
    ScopedSrvRef& operator=(ScopedSrvRef&& other) noexcept {
        if (this != &other) {
            reset();
            m_srv = other.m_srv;
            other.m_srv = nullptr;
        }
        return *this;
    }

    void reset() noexcept {
        if (m_srv) {
            m_srv->Release();
            m_srv = nullptr;
        }
    }

    [[nodiscard]] ID3D11ShaderResourceView* detach() noexcept {
        ID3D11ShaderResourceView* out = m_srv;
        m_srv = nullptr;
        return out;
    }

    ID3D11ShaderResourceView* get() const noexcept { return m_srv; }
    explicit operator bool() const noexcept { return m_srv != nullptr; }

private:
    ID3D11ShaderResourceView* m_srv = nullptr;
};

// Zero-Copy Cross-Plugin D3D11 SRV Acquisition (with Same-Device Verification)
// Producer exports AddRef() the SRV while holding their internal GPU mutex and
// return an owning pointer. We adopt it immediately into ScopedSrvRef (no double
// AddRef) and Release() it automatically on device mismatch or scope exit.
inline ScopedSrvRef query_srv_for_device(
    const wchar_t* module_name,
    const char* symbol_name,
    ID3D11Device* expected_dev) noexcept {
    auto fn = resolve_symbol<GetLastSrvFn>(module_name, symbol_name);
    if (!fn) return {};

    ScopedSrvRef ref = ScopedSrvRef::attach(fn());
    if (!ref) return {};

    if (expected_dev) {
        ID3D11Device* srv_dev = nullptr;
        ref.get()->GetDevice(&srv_dev);
        const bool same = (srv_dev == expected_dev);
        if (srv_dev) {
            srv_dev->Release();
        }
        if (!same) {
            return {}; // ~ScopedSrvRef() releases ref deterministically
        }
    }
    return ref;
}

using AcquireDepthFn = ID3D11ShaderResourceView* (*)(ID3D11Device*, const Aul2RenderStamp*, Aul2DepthInfo*);

inline bool same_render(const Aul2RenderStamp& actual, const Aul2RenderStamp* wanted) noexcept {
    if (!wanted || !wanted->valid) return true;
    return actual.valid && actual.scene_id == wanted->scene_id &&
        actual.rendering_id == wanted->rendering_id && actual.origin_frame == wanted->origin_frame &&
        actual.reference == wanted->reference &&
        (!wanted->effect_id || actual.effect_id == wanted->effect_id) &&
        (!wanted->object_id || actual.object_id == wanted->object_id);
}

// Filter callbacks and engine execute synchronously on the same thread.
// Nesting restores the enclosing stamp; no pointers into host memory survive.
inline thread_local Aul2RenderStamp current_render{};
inline thread_local int32_t current_layer = -1;
class RenderScope {
    Aul2RenderStamp saved = current_render;
    int32_t saved_layer = current_layer;
public:
    template<class Video>
    RenderScope(const Video* video, uint32_t host) noexcept {
        current_render = {};
        current_layer = -1;
        if (host >= 2011400 && video && video->scene && video->object) {
            const auto& s = *video->scene;
            const auto& o = *video->object;
            current_layer = o.layer;
            current_render = {s.rendering_id, o.effect_id, o.id, s.id, o.origin_frame,
                              s.is_reference_frame() ? 1u : 0u, 1u};
        }
    }
    ~RenderScope() { current_render = saved; current_layer = saved_layer; }
};

// Producer holds its engine lock across validation, AddRef and metadata copy.
// Callers needing a particular layer may also specify object_id or effect_id.
inline ScopedSrvRef acquire_depth_at(const wchar_t* module, ID3D11Device* dev,
                                     const Aul2RenderStamp& stamp, Aul2DepthInfo& info) noexcept {
    info = {};
    info.struct_size = sizeof(info);
    auto fn = resolve_symbol<AcquireDepthFn>(module, "Aul2Box_AcquireDepth");
    if (!fn || !dev) return {};
    return ScopedSrvRef::attach(fn(dev, &stamp, &info));
}

inline ScopedSrvRef acquire_render_depth(ID3D11Device* dev, bool mesh, Aul2DepthInfo& info) noexcept {
    const auto* module = mesh ? kModMesh3D : kModSmartFX;
    Aul2RenderStamp stamp = current_render;
    stamp.effect_id = stamp.object_id = 0;
    info = {};
    if (auto acquire=resolve_symbol<AcquireDepthFn>(module, "Aul2Box_AcquireDepth")) {
        info.struct_size=sizeof(info);
        if (!dev) return {};
        return ScopedSrvRef::attach(acquire(dev,&stamp,&info));
    }
    // Legacy producers have no scene clock. Keep their old behavior only on
    // hosts without a render identity, or for a direct v1 consumer.
    if (stamp.valid && stamp.rendering_id != 0) return {};
    auto ref = query_srv_for_device(module, mesh ? kSym3DDepthSRV : kSymAIDepthSRV, dev);
    if (ref) {
        auto get = resolve_symbol<GetAovMetaFn>(module, kSymGetAovMeta);
        info.meta.struct_size = sizeof(info.meta);
        if (get) get(kAovChannelDepth, &info.meta);
        info.encoding = mesh ? 1u : 2u;
    }
    return ref;
}

inline ScopedSrvRef acquire_3d_depth_srv(ID3D11Device* dev) noexcept {
    return query_srv_for_device(kModMesh3D, kSym3DDepthSRV, dev);
}

inline ScopedSrvRef acquire_3d_normal_srv(ID3D11Device* dev) noexcept {
    return query_srv_for_device(kModMesh3D, kSym3DNormalSRV, dev);
}

inline ScopedSrvRef acquire_3d_motion_srv(ID3D11Device* dev) noexcept {
    return query_srv_for_device(kModMesh3D, kSym3DMotionSRV, dev);
}

inline ScopedSrvRef acquire_3d_object_id_srv(ID3D11Device* dev) noexcept {
    return query_srv_for_device(kModMesh3D, kSym3DObjectIdSRV, dev);
}

inline ScopedSrvRef acquire_ai_depth_srv(ID3D11Device* dev) noexcept {
    return query_srv_for_device(kModSmartFX, kSymAIDepthSRV, dev);
}

inline ScopedSrvRef acquire_best_depth_srv(ID3D11Device* dev, bool prefer_3d = false) noexcept {
    if (prefer_3d) {
        if (auto s = acquire_3d_depth_srv(dev)) return s;
        return acquire_ai_depth_srv(dev);
    }
    if (auto s = acquire_ai_depth_srv(dev)) return s;
    return acquire_3d_depth_srv(dev);
}

inline ScopedSrvRef acquire_normal_srv(ID3D11Device* dev) noexcept {
    return query_srv_for_device(kModSmartFX, kSymAINormalSRV, dev);
}

inline ScopedSrvRef acquire_matte_srv(ID3D11Device* dev) noexcept {
    return query_srv_for_device(kModSmartFX, kSymAIMatteSRV, dev);
}

inline ScopedSrvRef acquire_flow_srv(ID3D11Device* dev) noexcept {
    return query_srv_for_device(kModCompKit, kSymCompFlowSRV, dev);
}

inline ScopedSrvRef acquire_stbn_srv(ID3D11Device* dev) noexcept {
    return query_srv_for_device(kModGfxCore, kSymGfxStbnSRV, dev);
}

inline ScopedSrvRef acquire_color_lut3d_srv(ID3D11Device* dev) noexcept {
    return query_srv_for_device(kModColorIO, kSymColorLut3DSRV, dev);
}

// Raw owning-pointer helpers (caller MUST Release() any non-null return; prefer acquire_*_srv)
[[nodiscard]] inline ID3D11ShaderResourceView* get_3d_depth_srv(ID3D11Device* dev) noexcept {
    return acquire_3d_depth_srv(dev).detach();
}

[[nodiscard]] inline ID3D11ShaderResourceView* get_ai_depth_srv(ID3D11Device* dev) noexcept {
    return acquire_ai_depth_srv(dev).detach();
}

[[nodiscard]] inline ID3D11ShaderResourceView* get_best_depth_srv(ID3D11Device* dev, bool prefer_3d = false) noexcept {
    return acquire_best_depth_srv(dev, prefer_3d).detach();
}

[[nodiscard]] inline ID3D11ShaderResourceView* get_normal_srv(ID3D11Device* dev) noexcept {
    return acquire_normal_srv(dev).detach();
}

[[nodiscard]] inline ID3D11ShaderResourceView* get_matte_srv(ID3D11Device* dev) noexcept {
    return acquire_matte_srv(dev).detach();
}

[[nodiscard]] inline ID3D11ShaderResourceView* get_flow_srv(ID3D11Device* dev) noexcept {
    return acquire_flow_srv(dev).detach();
}

[[nodiscard]] inline ID3D11ShaderResourceView* get_stbn_srv(ID3D11Device* dev) noexcept {
    return acquire_stbn_srv(dev).detach();
}

// Bus SDK v2 AOV Metadata probe (gracefully returns false if module/symbol absent)
inline bool get_aov_meta(
    const wchar_t* module_name,
    uint32_t channel_id,
    Aul2AovMeta* out_meta) noexcept {
    if (!module_name || !out_meta) return false;
    std::memset(out_meta, 0, sizeof(Aul2AovMeta));
    out_meta->struct_size = static_cast<uint32_t>(sizeof(Aul2AovMeta));
    auto fn = resolve_symbol<GetAovMetaFn>(module_name, kSymGetAovMeta);
    if (!fn) return false;
    return fn(channel_id, out_meta);
}

inline bool get_3d_aov_meta(Aul2AovMeta* out_meta, uint32_t channel_id = kAovChannelDepth) noexcept {
    return get_aov_meta(kModMesh3D, channel_id, out_meta);
}

inline bool get_ai_aov_meta(Aul2AovMeta* out_meta, uint32_t channel_id = kAovChannelDepth) noexcept {
    return get_aov_meta(kModSmartFX, channel_id, out_meta);
}

inline bool get_comp_aov_meta(Aul2AovMeta* out_meta, uint32_t channel_id = kAovChannelFlow) noexcept {
    return get_aov_meta(kModCompKit, channel_id, out_meta);
}

// Bus SDK v2 Real-Time Audio MIR Bus probe (gracefully returns false if AudioKit absent or v1)
inline bool get_audio_live_bus(Aul2AudioLiveBus* out_bus) noexcept {
    if (!out_bus) return false;
    std::memset(out_bus, 0, sizeof(Aul2AudioLiveBus));
    out_bus->struct_size = static_cast<uint32_t>(sizeof(Aul2AudioLiveBus));
    auto fn = resolve_symbol<GetAudioLiveBusFn>(kModAudioKit, kSymAudioLiveBus);
    if (!fn) return false;
    return fn(out_bus);
}

// Bus SDK v1 & v2 cooperative eviction registration and telemetry reporting
inline bool register_memory_consumer(const char* consumer_name, EvictCallbackFn cb, void* userdata = nullptr) noexcept {
    if (!consumer_name || !cb) return false;
    auto fn = resolve_symbol<RegisterConsumerFn>(kModPerfOpt, kSymOptRegisterConsumer);
    if (!fn) return false;
    return fn(consumer_name, cb, userdata);
}

// Bus SDK v2 plugin registration: uses Aul2Box_BusRegisterPluginV2 if available,
// falling back transparently to v1 PerfOpt_RegisterMemoryConsumer.
inline bool register_plugin_v2(
    const char* plugin_name,
    EvictCallbackFn cb,
    void* userdata = nullptr,
    uint32_t bus_version = kBusSdkVersion) noexcept {
    if (!plugin_name || !cb) return false;
    if (auto fn2 = resolve_symbol<RegisterPluginV2Fn>(kModPerfOpt, kSymOptRegisterPluginV2)) {
        return fn2(plugin_name, bus_version, cb, userdata);
    }
    return register_memory_consumer(plugin_name, cb, userdata);
}

inline void unregister_memory_consumer(const char* consumer_name) noexcept {
    if (!consumer_name) return;
    auto fn = resolve_symbol<UnregisterConsumerFn>(kModPerfOpt, kSymOptUnregisterConsumer);
    if (fn) {
        fn(consumer_name);
    }
}

inline bool report_metrics(
    const char* name,
    double elapsed_us,
    double gc_kb = 0.0,
    int draws = 1,
    int readbacks = 0) noexcept {
    if (!name) return false;
    auto fn = resolve_symbol<ReportMetricsFn>(kModPerfOpt, kSymOptReportMetrics);
    if (!fn) return false;
    fn(name, elapsed_us, gc_kb, draws, readbacks);
    return true;
}

// Bus SDK v2 hardware GPU telemetry reporter: calls PerfOpt_ReportGpuMetrics if exported,
// otherwise gracefully falls back to v1 PerfOpt_ReportMetrics.
inline bool report_gpu_metrics(
    const char* name,
    double cpu_us,
    double gpu_ms,
    double vram_kb = 0.0,
    int draws = 1,
    int readbacks = 0) noexcept {
    if (!name) return false;
    // Absence only suppresses optional telemetry. Retry periodically so a
    // newly installed provider starts receiving samples during playback.
    static thread_local ULONGLONG retry=0;
    const auto tick=::GetTickCount64();
    if (tick<retry) return false;
    const auto module=live_provider(kModPerfOpt);
    if (!module) {
        retry=tick+125;
        return false;
    }
    if (auto fn2 = reinterpret_cast<ReportGpuMetricsFn>(::GetProcAddress(module,kSymOptReportGpuMetrics))) {
        fn2(name, cpu_us, gpu_ms, vram_kb, draws, readbacks);
        return true;
    }
    const double fallback_us = (gpu_ms > 0.0) ? (gpu_ms * 1000.0) : cpu_us;
    auto fn1=reinterpret_cast<ReportMetricsFn>(::GetProcAddress(module,kSymOptReportMetrics));
    if (!fn1) return false;
    fn1(name,fallback_us,vram_kb,draws,readbacks);
    return true;
}

// Explicit-lifecycle RAII registration guard (always call unregister() in UninitializePlugin!)
class ScopedMemoryConsumer {
public:
    ScopedMemoryConsumer() noexcept = default;
    ~ScopedMemoryConsumer() noexcept { unregister(); }

    ScopedMemoryConsumer(const ScopedMemoryConsumer&) = delete;
    ScopedMemoryConsumer& operator=(const ScopedMemoryConsumer&) = delete;

    bool register_now(const char* consumer_name, EvictCallbackFn cb, void* userdata = nullptr) noexcept {
        unregister();
        if (!consumer_name || !cb) return false;
        if (register_plugin_v2(consumer_name, cb, userdata)) {
            m_name       = consumer_name;
            m_registered = true;
            return true;
        }
        return false;
    }

    void unregister() noexcept {
        if (m_registered && m_name) {
            unregister_memory_consumer(m_name);
        }
        m_name       = nullptr;
        m_registered = false;
    }

    bool is_registered() const noexcept { return m_registered; }

private:
    const char* m_name       = nullptr;
    bool        m_registered = false;
};

// Triple-Buffered Non-Blocking Hardware D3D11 GPU Timestamp Query Ring.
// Measures true GPU shader execution time in milliseconds with ZERO pipeline stalls:
//  - Uses 3 independent (DISJOINT + TIMESTAMP_START + TIMESTAMP_END) query slots.
//  - Reads completed slots strictly via D3D11_ASYNC_GETDATA_DONOTFLUSH (never stalls!).
//  - Automatically resets & re-creates queries if the host ID3D11Device pointer changes.
//  - Zero COM refcount leaks: call reset() on device teardown / UninitializePlugin (also called in ~Aul2GpuTimerRing).
// 3-line usage inside any .aux2 plugin's proc_video():
//   m_gpu_timer.begin(dev, ctx);
//   ... dispatch shaders / draw calls ...
//   const double gpu_ms = m_gpu_timer.end(ctx); // non-blocking!
class Aul2GpuTimerRing {
public:
    static constexpr uint32_t kSlots = 3u;

    Aul2GpuTimerRing() noexcept = default;
    ~Aul2GpuTimerRing() noexcept { reset(); }

    Aul2GpuTimerRing(const Aul2GpuTimerRing&) = delete;
    Aul2GpuTimerRing& operator=(const Aul2GpuTimerRing&) = delete;

    Aul2GpuTimerRing(Aul2GpuTimerRing&& other) noexcept {
        move_from(other);
    }

    Aul2GpuTimerRing& operator=(Aul2GpuTimerRing&& other) noexcept {
        if (this != &other) {
            reset();
            move_from(other);
        }
        return *this;
    }

    // Lazily initializes query objects for `dev`. Safe to call every frame.
    bool init(ID3D11Device* dev) noexcept {
        if (!dev) return false;
        if (m_initialized && m_device_tag == dev) return true;

        reset();

        D3D11_QUERY_DESC qd_disjoint{};
        qd_disjoint.Query = D3D11_QUERY_TIMESTAMP_DISJOINT;
        D3D11_QUERY_DESC qd_ts{};
        qd_ts.Query = D3D11_QUERY_TIMESTAMP;

        for (uint32_t i = 0; i < kSlots; ++i) {
            if (FAILED(dev->CreateQuery(&qd_disjoint, &m_slots[i].disjoint)) ||
                FAILED(dev->CreateQuery(&qd_ts, &m_slots[i].ts_begin)) ||
                FAILED(dev->CreateQuery(&qd_ts, &m_slots[i].ts_end))) {
                reset();
                return false;
            }
        }

        m_device_tag  = dev;
        m_initialized = true;
        return true;
    }

    // Releases all D3D11 query COM interfaces deterministically.
    void reset() noexcept {
        for (uint32_t i = 0; i < kSlots; ++i) {
            if (m_slots[i].ts_end)   { m_slots[i].ts_end->Release();   m_slots[i].ts_end   = nullptr; }
            if (m_slots[i].ts_begin) { m_slots[i].ts_begin->Release(); m_slots[i].ts_begin = nullptr; }
            if (m_slots[i].disjoint) { m_slots[i].disjoint->Release(); m_slots[i].disjoint = nullptr; }
            m_slots[i].clear_state();
        }
        m_device_tag  = nullptr;
        m_initialized = false;
        m_write_idx   = 0;
        m_read_idx    = 0;
        m_active_slot = -1;
        m_last_ms     = 0.0;
        m_ema_ms      = 0.0;
        m_has_sample  = false;
    }

    // Begins a hardware timestamp zone. Returns true if a query slot was opened
    // (caller MUST call end(ctx) when begin() returns true).
    bool begin(ID3D11Device* dev, ID3D11DeviceContext* ctx) noexcept {
        if (!dev || !ctx) return false;
        if (m_active_slot >= 0) return false; // guard against unbalanced nested begin()
        if (!init(dev)) return false;

        // Reap any completed older frames without blocking.
        poll(ctx);

        Slot& slot = m_slots[m_write_idx];
        if (slot.pending) {
            // All 3 slots are still in-flight on the GPU; skip timing this frame rather than stalling.
            return false;
        }

        slot.clear_state();
        ctx->Begin(slot.disjoint);
        ctx->End(slot.ts_begin);
        m_active_slot = static_cast<int>(m_write_idx);
        return true;
    }

    // Closes the active hardware timestamp zone and non-blockingly polls completed slots.
    // Returns the most recently completed hardware GPU time in milliseconds (0.0 until first slot resolves).
    double end(ID3D11DeviceContext* ctx) noexcept {
        if (ctx && m_active_slot >= 0) {
            Slot& slot = m_slots[static_cast<uint32_t>(m_active_slot)];
            ctx->End(slot.ts_end);
            ctx->End(slot.disjoint);
            slot.pending  = true;
            m_write_idx   = (m_write_idx + 1u) % kSlots;
            m_active_slot = -1;
        }
        if (ctx) {
            poll(ctx);
        }
        return m_last_ms;
    }

    // Non-blocking poll of any finished timestamp slots (D3D11_ASYNC_GETDATA_DONOTFLUSH).
    double poll(ID3D11DeviceContext* ctx) noexcept {
        if (!ctx || !m_initialized) return m_last_ms;

        for (uint32_t step = 0; step < kSlots; ++step) {
            Slot& slot = m_slots[m_read_idx];
            if (!slot.pending) break;

            if (!slot.disjoint_ready) {
                const HRESULT hr = ctx->GetData(
                    slot.disjoint, &slot.dj, sizeof(slot.dj), D3D11_ASYNC_GETDATA_DONOTFLUSH);
                if (hr == S_OK) {
                    slot.disjoint_ready = true;
                } else if (hr == S_FALSE) {
                    break; // oldest slot still running on GPU
                } else {
                    // Device lost or invalid query state: retire slot cleanly
                    slot.clear_state();
                    m_read_idx = (m_read_idx + 1u) % kSlots;
                    continue;
                }
            }

            if (!slot.begin_ready) {
                const HRESULT hr = ctx->GetData(
                    slot.ts_begin, &slot.t0, sizeof(slot.t0), D3D11_ASYNC_GETDATA_DONOTFLUSH);
                if (hr == S_OK) {
                    slot.begin_ready = true;
                } else if (hr == S_FALSE) {
                    break;
                } else {
                    slot.clear_state();
                    m_read_idx = (m_read_idx + 1u) % kSlots;
                    continue;
                }
            }

            if (!slot.end_ready) {
                const HRESULT hr = ctx->GetData(
                    slot.ts_end, &slot.t1, sizeof(slot.t1), D3D11_ASYNC_GETDATA_DONOTFLUSH);
                if (hr == S_OK) {
                    slot.end_ready = true;
                } else if (hr == S_FALSE) {
                    break;
                } else {
                    slot.clear_state();
                    m_read_idx = (m_read_idx + 1u) % kSlots;
                    continue;
                }
            }

            if (!slot.dj.Disjoint && slot.dj.Frequency > 0 && slot.t1 >= slot.t0) {
                const double ms =
                    static_cast<double>(slot.t1 - slot.t0) * 1000.0 /
                    static_cast<double>(slot.dj.Frequency);
                m_last_ms = ms;
                m_ema_ms  = m_has_sample ? (m_ema_ms * 0.85 + ms * 0.15) : ms;
                m_has_sample = true;
            }

            slot.clear_state();
            m_read_idx = (m_read_idx + 1u) % kSlots;
        }

        return m_last_ms;
    }

    double last_ms() const noexcept { return m_last_ms; }
    double ema_ms() const noexcept { return m_ema_ms; }
    bool   has_sample() const noexcept { return m_has_sample; }
    bool   is_active() const noexcept { return m_active_slot >= 0; }
    bool   is_initialized() const noexcept { return m_initialized; }

private:
    struct Slot {
        ID3D11Query* disjoint = nullptr;
        ID3D11Query* ts_begin = nullptr;
        ID3D11Query* ts_end   = nullptr;
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj{};
        UINT64 t0             = 0;
        UINT64 t1             = 0;
        bool   pending        = false;
        bool   disjoint_ready = false;
        bool   begin_ready    = false;
        bool   end_ready      = false;

        void clear_state() noexcept {
            dj             = {};
            t0             = 0;
            t1             = 0;
            pending        = false;
            disjoint_ready = false;
            begin_ready    = false;
            end_ready      = false;
        }
    };

    void move_from(Aul2GpuTimerRing& other) noexcept {
        for (uint32_t i = 0; i < kSlots; ++i) {
            m_slots[i]       = other.m_slots[i];
            other.m_slots[i] = Slot{};
        }
        m_device_tag        = other.m_device_tag;
        m_initialized       = other.m_initialized;
        m_write_idx         = other.m_write_idx;
        m_read_idx          = other.m_read_idx;
        m_active_slot       = other.m_active_slot;
        m_last_ms           = other.m_last_ms;
        m_ema_ms            = other.m_ema_ms;
        m_has_sample        = other.m_has_sample;
        other.m_device_tag  = nullptr;
        other.m_initialized = false;
        other.m_write_idx   = 0;
        other.m_read_idx    = 0;
        other.m_active_slot = -1;
        other.m_last_ms     = 0.0;
        other.m_ema_ms      = 0.0;
        other.m_has_sample  = false;
    }

    Slot          m_slots[kSlots]{};
    ID3D11Device* m_device_tag  = nullptr; // non-owning device identity tag
    bool          m_initialized = false;
    uint32_t      m_write_idx   = 0;
    uint32_t      m_read_idx    = 0;
    int           m_active_slot = -1;
    double        m_last_ms     = 0.0;
    double        m_ema_ms      = 0.0;
    bool          m_has_sample  = false;
};

// RAII scope helper around Aul2GpuTimerRing (guarantees end() on early return).
class ScopedGpuTimer {
public:
    ScopedGpuTimer(Aul2GpuTimerRing& ring, ID3D11Device* dev, ID3D11DeviceContext* ctx) noexcept
        : m_ring(&ring), m_ctx(ctx) {
        m_started = m_ring->begin(dev, ctx);
    }

    ~ScopedGpuTimer() noexcept {
        if (m_started && m_ring && m_ctx) {
            m_ring->end(m_ctx);
        }
    }

    ScopedGpuTimer(const ScopedGpuTimer&) = delete;
    ScopedGpuTimer& operator=(const ScopedGpuTimer&) = delete;

    double last_ms() const noexcept { return m_ring ? m_ring->last_ms() : 0.0; }

private:
    Aul2GpuTimerRing*    m_ring    = nullptr;
    ID3D11DeviceContext* m_ctx     = nullptr;
    bool                 m_started = false;
};

} // namespace aul2box_bus

using aul2box_bus::Aul2GpuTimerRing;
using aul2box_bus::ScopedGpuTimer;
