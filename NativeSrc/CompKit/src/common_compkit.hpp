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
#include <cstdio>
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

namespace scomp {

inline constexpr DWORD kMinHostVersion        = 2003500;
inline constexpr DWORD kVerScriptModuleName   = 2004500;
inline constexpr DWORD kVerParamType          = 2005300;
inline constexpr DWORD kVerUserDataSafe       = 2005600;
inline constexpr DWORD kVerHideMenu           = 2011000;
inline constexpr DWORD kVerAnchorHandle       = 2012000;

inline constexpr uint32_t kApiVersion         = 20000;
inline constexpr uint32_t kShaderCount        = 34;
inline constexpr uint32_t kMaxTextureDim      = 16384;
inline constexpr uint64_t kMaxTexturePixels   = 67108864ULL;
inline constexpr uint64_t kVramBudgetBytes    = 256ULL * 1024ULL * 1024ULL;

extern std::atomic<DWORD> g_host_version;
extern LOG_HANDLE*        g_logger;
extern CONFIG_HANDLE*     g_config;
extern CACHE_HANDLE*      g_cache;
extern HMODULE            g_dll_module;

extern std::atomic<bool>  g_compkit_enabled;
extern std::atomic<int>   g_compkit_flow_quality;
extern std::atomic<int>   g_compkit_flow_cache_mb;
extern std::atomic<bool>  g_compkit_use_fp16;

inline void log_info(const wchar_t* msg) noexcept {
    if (!msg) return;
    if (g_logger && g_logger->info) {
        g_logger->info(g_logger, msg);
    } else {
        OutputDebugStringW(L"[CompKit] ");
        OutputDebugStringW(msg);
        OutputDebugStringW(L"\n");
    }
}

inline void log_warn(const wchar_t* msg) noexcept {
    if (!msg) return;
    if (g_logger && g_logger->warn) {
        g_logger->warn(g_logger, msg);
    } else {
        OutputDebugStringW(L"[CompKit WARN] ");
        OutputDebugStringW(msg);
        OutputDebugStringW(L"\n");
    }
}

inline void log_error(const wchar_t* msg) noexcept {
    if (!msg) return;
    if (g_logger && g_logger->error) {
        g_logger->error(g_logger, msg);
    } else {
        OutputDebugStringW(L"[CompKit ERROR] ");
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

inline uint32_t div_ceil_u32(uint32_t n, uint32_t d) noexcept {
    return (n + d - 1u) / d;
}

inline bool checked_mul_u64(uint64_t a, uint64_t b, uint64_t& out) noexcept {
    if (a == 0ULL || b == 0ULL) {
        out = 0ULL;
        return true;
    }
    if (a > (std::numeric_limits<uint64_t>::max)() / b) {
        return false;
    }
    out = a * b;
    return true;
}

inline uint64_t bytes_per_pixel(DXGI_FORMAT fmt) noexcept {
    switch (fmt) {
        case DXGI_FORMAT_R32G32B32A32_FLOAT: return 16ULL;
        case DXGI_FORMAT_R16G16B16A16_FLOAT:
        case DXGI_FORMAT_R16G16B16A16_UNORM:
        case DXGI_FORMAT_R16G16B16A16_SNORM: return 8ULL;
        case DXGI_FORMAT_R32G32_FLOAT:       return 8ULL;
        case DXGI_FORMAT_R8G8B8A8_UNORM:
        case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
        case DXGI_FORMAT_B8G8R8A8_UNORM:
        case DXGI_FORMAT_R16G16_FLOAT:
        case DXGI_FORMAT_R32_FLOAT:
        case DXGI_FORMAT_R32_UINT:           return 4ULL;
        case DXGI_FORMAT_R16_FLOAT:
        case DXGI_FORMAT_R16_UNORM:          return 2ULL;
        case DXGI_FORMAT_R8_UNORM:
        case DXGI_FORMAT_A8_UNORM:           return 1ULL;
        default:                             return 8ULL;
    }
}

inline bool is_supported_color_format(DXGI_FORMAT fmt) noexcept {
    switch (fmt) {
        case DXGI_FORMAT_R16G16B16A16_FLOAT:
        case DXGI_FORMAT_R16G16B16A16_UNORM:
        case DXGI_FORMAT_R32G32B32A32_FLOAT:
        case DXGI_FORMAT_R8G8B8A8_UNORM:
        case DXGI_FORMAT_B8G8R8A8_UNORM:
            return true;
        default:
            return false;
    }
}

inline double qpc_now_ms() noexcept {
    LARGE_INTEGER freq{}, cnt{};
    if (!QueryPerformanceFrequency(&freq) || freq.QuadPart <= 0) return 0.0;
    QueryPerformanceCounter(&cnt);
    return (static_cast<double>(cnt.QuadPart) * 1000.0) / static_cast<double>(freq.QuadPart);
}

inline double qpc_now_us() noexcept {
    LARGE_INTEGER freq{}, cnt{};
    if (!QueryPerformanceFrequency(&freq) || freq.QuadPart <= 0) return 0.0;
    QueryPerformanceCounter(&cnt);
    return (static_cast<double>(cnt.QuadPart) * 1000000.0) / static_cast<double>(freq.QuadPart);
}

void ensure_bus_registered() noexcept;

}

// Strict C-ABI Exception Firewalls (zero C++ exceptions cross DLL boundary)
#define SCOMP_MOD_TRY try {
#define SCOMP_MOD_CATCH(param) \
    } catch (const std::bad_alloc&) { \
        if ((param) && (param)->set_error) (param)->set_error("CompKit: out of memory"); \
    } catch (const std::exception& e) { \
        if ((param) && (param)->set_error) (param)->set_error(e.what()); \
    } catch (...) { \
        if ((param) && (param)->set_error) (param)->set_error("CompKit: unknown internal error"); \
    }

#define SCOMP_FILTER_TRY try {
#define SCOMP_FILTER_CATCH(ret_val) \
    } catch (const std::bad_alloc&) { \
        ::scomp::log_error(L"CompKit filter out of memory"); \
        return (ret_val); \
    } catch (const std::exception&) { \
        ::scomp::log_error(L"CompKit filter std::exception"); \
        return (ret_val); \
    } catch (...) { \
        ::scomp::log_error(L"CompKit filter unknown exception"); \
        return (ret_val); \
    }
