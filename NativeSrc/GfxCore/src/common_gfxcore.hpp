#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <exception>
#include <limits>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "logger2.h"
#include "config2.h"
#include "cache2.h"
#include "module2.h"
#include "filter2.h"
#include "plugin2.h"

namespace gfxcore {

inline constexpr DWORD kGfxCoreMinHostVersion        = 2003500;
inline constexpr DWORD kVerScriptModuleName       = 2004500;
inline constexpr DWORD kVerCacheAndShaderData     = 2004800;
inline constexpr DWORD kVerParamType              = 2005300;
inline constexpr DWORD kVerHideMenu               = 2011000;
inline constexpr DWORD kVerAnchorHandle           = 2012000;

inline constexpr uint32_t kGfxCoreApiVersion         = 10000;
inline constexpr uint32_t kMaxTextureDim          = 16384;
inline constexpr uint64_t kMaxTexturePixels       = 67108864ULL; // 64M pixels (512 MB FP16 single-tex hard ceiling)
inline constexpr uint64_t kDefaultMaxVramBytes    = 256ULL * 1024ULL * 1024ULL;

extern std::atomic<DWORD> g_host_version;
extern LOG_HANDLE*        g_logger;
extern CONFIG_HANDLE*     g_config;
extern CACHE_HANDLE*      g_cache;
extern HMODULE            g_dll_module;

extern std::atomic<bool>  g_gfxcore_enabled;
extern std::atomic<bool>  g_gfxcore_hdr_fp16;
extern std::atomic<int>   g_gfxcore_bloom_quality;
extern std::atomic<bool>  g_gfxcore_stbn_dither;
extern std::atomic<int>   g_gfxcore_vram_pool_mb;

inline uint64_t gfxcore_vram_pool_bytes() noexcept {
    const int mb = std::clamp(g_gfxcore_vram_pool_mb.load(std::memory_order_relaxed), 64, 1024);
    return static_cast<uint64_t>(mb) * 1024ULL * 1024ULL;
}

inline DXGI_FORMAT gfxcore_hdr_color_format() noexcept {
    return g_gfxcore_hdr_fp16.load(std::memory_order_relaxed)
        ? DXGI_FORMAT_R16G16B16A16_FLOAT
        : DXGI_FORMAT_R8G8B8A8_UNORM;
}

inline double qpc_now_us() noexcept {
    static LARGE_INTEGER freq = []() {
        LARGE_INTEGER f{};
        QueryPerformanceFrequency(&f);
        if (f.QuadPart <= 0) f.QuadPart = 10000000LL;
        return f;
    }();
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    return (static_cast<double>(now.QuadPart) * 1000000.0) / static_cast<double>(freq.QuadPart);
}

inline void log_info(const wchar_t* msg) noexcept {
    if (!msg) return;
    if (g_logger && g_logger->info) {
        g_logger->info(g_logger, msg);
    } else {
        OutputDebugStringW(msg);
        OutputDebugStringW(L"\n");
    }
}

inline void log_warn(const wchar_t* msg) noexcept {
    if (!msg) return;
    if (g_logger && g_logger->warn) {
        g_logger->warn(g_logger, msg);
    } else {
        OutputDebugStringW(L"[GfxCore WARN] ");
        OutputDebugStringW(msg);
        OutputDebugStringW(L"\n");
    }
}

inline void log_error(const wchar_t* msg) noexcept {
    if (!msg) return;
    if (g_logger && g_logger->error) {
        g_logger->error(g_logger, msg);
    } else {
        OutputDebugStringW(L"[GfxCore ERROR] ");
        OutputDebugStringW(msg);
        OutputDebugStringW(L"\n");
    }
}

inline double safe_finite(double v, double fallback) noexcept {
    return std::isfinite(v) ? v : fallback;
}

inline float safe_finite_f(double v, float fallback) noexcept {
    if (!std::isfinite(v)) return fallback;
    double c = std::clamp(v, -1.0e9, 1.0e9);
    return static_cast<float>(c);
}

inline float clamp_f(float v, float lo, float hi) noexcept {
    if (!std::isfinite(v)) return lo;
    return std::clamp(v, lo, hi);
}

inline int clamp_i(int v, int lo, int hi) noexcept {
    return std::clamp(v, lo, hi);
}

inline bool checked_mul_u64(uint64_t a, uint64_t b, uint64_t& out) noexcept {
    if (a != 0 && b > (std::numeric_limits<uint64_t>::max)() / a) {
        return false;
    }
    out = a * b;
    return true;
}

inline uint32_t div_ceil_u32(uint32_t n, uint32_t d) noexcept {
    return (n + d - 1u) / d;
}

inline uint32_t bytes_per_pixel(DXGI_FORMAT fmt) noexcept {
    switch (fmt) {
        case DXGI_FORMAT_R32G32B32A32_FLOAT:
        case DXGI_FORMAT_R32G32B32A32_UINT:
        case DXGI_FORMAT_R32G32B32A32_SINT:
            return 16u;
        case DXGI_FORMAT_R16G16B16A16_FLOAT:
        case DXGI_FORMAT_R16G16B16A16_UNORM:
        case DXGI_FORMAT_R16G16B16A16_SNORM:
        case DXGI_FORMAT_R16G16B16A16_UINT:
            return 8u;
        case DXGI_FORMAT_R8G8B8A8_UNORM:
        case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
        case DXGI_FORMAT_B8G8R8A8_UNORM:
        case DXGI_FORMAT_R16G16_FLOAT:
        case DXGI_FORMAT_R16G16_UINT:
        case DXGI_FORMAT_R32_FLOAT:
        case DXGI_FORMAT_R32_UINT:
            return 4u;
        case DXGI_FORMAT_R16_FLOAT:
        case DXGI_FORMAT_R16_UINT:
        case DXGI_FORMAT_R16_UNORM:
            return 2u;
        case DXGI_FORMAT_R8_UNORM:
        case DXGI_FORMAT_A8_UNORM:
            return 1u;
        default:
            return 8u;
    }
}

}

// Strict C-ABI Exception Firewalls (zero C++ exceptions may cross DLL boundary)
#define AU2_MOD_TRY try {
#define AU2_MOD_CATCH(param) \
    } catch (const std::bad_alloc&) { \
        if ((param) && (param)->set_error) (param)->set_error("GfxCore: out of memory"); \
    } catch (const std::exception& e) { \
        if ((param) && (param)->set_error) (param)->set_error(e.what()); \
    } catch (...) { \
        if ((param) && (param)->set_error) (param)->set_error("GfxCore: unknown internal error"); \
    }

#define AU2_FILTER_TRY try {
#define AU2_FILTER_CATCH(ret_val) \
    } catch (const std::bad_alloc&) { \
        ::gfxcore::log_error(L"GfxCore filter out of memory"); \
        return (ret_val); \
    } catch (const std::exception&) { \
        ::gfxcore::log_error(L"GfxCore filter std::exception"); \
        return (ret_val); \
    } catch (...) { \
        ::gfxcore::log_error(L"GfxCore filter unknown exception"); \
        return (ret_val); \
    }
