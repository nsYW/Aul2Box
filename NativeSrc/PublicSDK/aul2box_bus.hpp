#pragma once
// Aul2Box AviUtl2 Public Inter-Plugin Shared VRAM & Cooperative Eviction Bus SDK
// Header-only C++17/C++20, Zero External Dependencies, Zero Hard DLL Coupling
//
// Enables any Aul2Box or third-party AviUtl2 (.aux2 / .auf2 / .mod2) plugin to:
//   1. Discover and acquire zero-copy D3D11 ShaderResourceViews across plugins:
//        - GfxCore.aux2 : GfxCore_GetStbnSRV       (64x64x16 R8_UNORM STBN Texture3D)
//        - Mesh3D.aux2  : Mesh3D_GetLastDepthSRV   (R32_FLOAT linear depth)
//        - SmartFX.aux2 : SmartFX_GetLastDepthSRV  (R32_FLOAT monocular depth)
//                         SmartFX_GetLastNormalSRV (R16G16B16A16_FLOAT normals)
//                         SmartFX_GetLastMatteSRV  (R16_FLOAT / R32_FLOAT matte)
//        - CompKit.aux2 : CompKit_GetLastFlowSRV   (R16G16_FLOAT / R32G32_FLOAT optical flow)
//      ABI CONTRACT (Bus SDK v1.1+):
//        Every *_GetLast*SRV export acquires an OWNING COM reference (calls AddRef()
//        while holding the producer's internal mutex) before returning. The caller
//        MUST Release() any non-null pointer (automatically handled by ScopedSrvRef).
//      Includes strict same-ID3D11Device ownership verification.
//   2. Register/unregister cooperative VRAM/RAM eviction callbacks and report
//      microsecond profiling metrics to PerfOpt.aux2 when present:
//        - PerfOpt.aux2 : PerfOpt_RegisterMemoryConsumer
//                         PerfOpt_UnregisterMemoryConsumer
//                         PerfOpt_ReportMetrics
//
// Safety Guarantees:
//   - Uses ONLY GetModuleHandleW + GetProcAddress (NEVER LoadLibraryW) so
//     AviUtl2's .au2pkg hot-uninstall is never blocked by pinned module refs.
//   - All lookups and invocations are noexcept and fail gracefully to nullptr/false
//     when a provider plugin is not installed or not loaded.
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
#include <cstdint>

namespace aul2box_bus {

inline constexpr uint32_t kBusSdkVersion = 10200u;

inline constexpr int kPressureOk   = 0;
inline constexpr int kPressureWarn = 1;
inline constexpr int kPressureCrit = 2;

// Exact C-ABI function signatures exported across the Aul2Box plugin suite
using EvictCallbackFn         = uint64_t (*)(int pressure_level, void* userdata);
using RegisterConsumerFn      = bool (*)(const char* name, EvictCallbackFn cb, void* userdata);
using UnregisterConsumerFn    = void (*)(const char* name);
using ReportMetricsFn         = void (*)(const char* name, double us, double gc_kb, int draws, int readbacks);
using GetLastSrvFn            = ID3D11ShaderResourceView* (*)();

inline constexpr const wchar_t* kModGfxCore     = L"GfxCore.aux2";
inline constexpr const wchar_t* kModPerfOpt     = L"PerfOpt.aux2";
inline constexpr const wchar_t* kModMesh3D      = L"Mesh3D.aux2";
inline constexpr const wchar_t* kModSmartFX      = L"SmartFX.aux2";
inline constexpr const wchar_t* kModCompKit    = L"CompKit.aux2";
inline constexpr const wchar_t* kModColorIO = L"ColorIO.aux2";

inline constexpr const char* kSymOptRegisterConsumer   = "PerfOpt_RegisterMemoryConsumer";
inline constexpr const char* kSymOptUnregisterConsumer = "PerfOpt_UnregisterMemoryConsumer";
inline constexpr const char* kSymOptReportMetrics      = "PerfOpt_ReportMetrics";

inline constexpr const char* kSymGfxStbnSRV    = "GfxCore_GetStbnSRV";
inline constexpr const char* kSym3DDepthSRV    = "Mesh3D_GetLastDepthSRV";
inline constexpr const char* kSymAIDepthSRV    = "SmartFX_GetLastDepthSRV";
inline constexpr const char* kSymAINormalSRV   = "SmartFX_GetLastNormalSRV";
inline constexpr const char* kSymAIMatteSRV    = "SmartFX_GetLastMatteSRV";
inline constexpr const char* kSymCompFlowSRV   = "CompKit_GetLastFlowSRV";

template <typename FnPtr>
inline FnPtr resolve_symbol(const wchar_t* module_name, const char* symbol_name) noexcept {
    if (!module_name || !symbol_name) return nullptr;
    HMODULE hmod = ::GetModuleHandleW(module_name);
    if (!hmod) return nullptr;
    FARPROC proc = ::GetProcAddress(hmod, symbol_name);
    return reinterpret_cast<FnPtr>(proc);
}

struct BusCapabilities {
    bool has_opt_memory_bus = false;
    bool has_opt_metrics    = false;
    bool has_3d_depth       = false;
    bool has_ai_depth       = false;
    bool has_ai_normal      = false;
    bool has_ai_matte       = false;
    bool has_comp_flow      = false;
    bool has_gfx_stbn       = false;
};

inline BusCapabilities probe_capabilities() noexcept {
    BusCapabilities caps{};
    caps.has_opt_memory_bus =
        (resolve_symbol<RegisterConsumerFn>(kModPerfOpt, kSymOptRegisterConsumer) != nullptr) &&
        (resolve_symbol<UnregisterConsumerFn>(kModPerfOpt, kSymOptUnregisterConsumer) != nullptr);
    caps.has_opt_metrics = (resolve_symbol<ReportMetricsFn>(kModPerfOpt, kSymOptReportMetrics) != nullptr);
    caps.has_3d_depth    = (resolve_symbol<GetLastSrvFn>(kModMesh3D, kSym3DDepthSRV) != nullptr);
    caps.has_ai_depth    = (resolve_symbol<GetLastSrvFn>(kModSmartFX, kSymAIDepthSRV) != nullptr);
    caps.has_ai_normal   = (resolve_symbol<GetLastSrvFn>(kModSmartFX, kSymAINormalSRV) != nullptr);
    caps.has_ai_matte    = (resolve_symbol<GetLastSrvFn>(kModSmartFX, kSymAIMatteSRV) != nullptr);
    caps.has_comp_flow   = (resolve_symbol<GetLastSrvFn>(kModCompKit, kSymCompFlowSRV) != nullptr);
    caps.has_gfx_stbn    = (resolve_symbol<GetLastSrvFn>(kModGfxCore, kSymGfxStbnSRV) != nullptr);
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

inline ScopedSrvRef acquire_3d_depth_srv(ID3D11Device* dev) noexcept {
    return query_srv_for_device(kModMesh3D, kSym3DDepthSRV, dev);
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

inline bool register_memory_consumer(const char* consumer_name, EvictCallbackFn cb, void* userdata = nullptr) noexcept {
    if (!consumer_name || !cb) return false;
    auto fn = resolve_symbol<RegisterConsumerFn>(kModPerfOpt, kSymOptRegisterConsumer);
    if (!fn) return false;
    return fn(consumer_name, cb, userdata);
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
        if (register_memory_consumer(consumer_name, cb, userdata)) {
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

}
