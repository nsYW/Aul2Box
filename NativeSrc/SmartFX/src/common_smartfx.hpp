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

namespace sai {

inline constexpr DWORD kSmartFxMinHostVersion      = 2003500;
inline constexpr DWORD kVerScriptModuleName       = 2004500;
inline constexpr DWORD kVerCacheAndShaderData     = 2004800;
inline constexpr DWORD kVerParamType              = 2005300;
inline constexpr DWORD kVerHideMenu               = 2011000;

inline constexpr uint32_t kSmartFxApiVersion       = 20000;
inline constexpr uint32_t kMaxTextureDim          = 16384;
inline constexpr uint64_t kMaxTexturePixels       = 67108864ULL;
inline constexpr uint64_t kDefaultMaxVramBytes    = 512ULL * 1024ULL * 1024ULL;

extern std::atomic<DWORD> g_host_version;
extern LOG_HANDLE*        g_logger;
extern CONFIG_HANDLE*     g_config;
extern CACHE_HANDLE*      g_cache;
extern HMODULE            g_dll_module;

extern std::atomic<bool>  g_cfg_enabled;
extern std::atomic<bool>  g_cfg_use_directml;
extern std::atomic<bool>  g_cfg_fp16_inference;
extern std::atomic<int>   g_cfg_max_infer_res;

inline uint32_t smartfx_max_infer_long_edge() noexcept {
    static constexpr uint32_t kResTable[4] = { 512u, 720u, 1080u, 1440u };
    const int idx = std::clamp(g_cfg_max_infer_res.load(std::memory_order_relaxed), 0, 3);
    return kResTable[idx];
}

inline DXGI_FORMAT smartfx_neural_work_format() noexcept {
    return g_cfg_fp16_inference.load(std::memory_order_relaxed)
        ? DXGI_FORMAT_R16G16B16A16_FLOAT
        : DXGI_FORMAT_R32G32B32A32_FLOAT;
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
        OutputDebugStringW(L"[SmartFX WARN] ");
        OutputDebugStringW(msg);
        OutputDebugStringW(L"\n");
    }
}

inline void log_error(const wchar_t* msg) noexcept {
    if (!msg) return;
    if (g_logger && g_logger->error) {
        g_logger->error(g_logger, msg);
    } else {
        OutputDebugStringW(L"[SmartFX ERROR] ");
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
        case DXGI_FORMAT_R10G10B10A2_UNORM:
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

inline std::wstring utf8_to_wide(const char* s) {
    if (!s || s[0] == '\0') return {};
    int needed = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    if (needed <= 1) return {};
    std::wstring out(static_cast<size_t>(needed - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s, -1, out.data(), needed);
    return out;
}

}

// Strict C-ABI Exception Firewalls (zero C++ exceptions may cross DLL boundary)
#define SAI_MOD_TRY try {
#define SAI_MOD_CATCH(param) \
    } catch (const std::bad_alloc&) { \
        if ((param) && (param)->set_error) (param)->set_error("SmartFX: out of memory"); \
    } catch (const std::exception& e) { \
        if ((param) && (param)->set_error) (param)->set_error(e.what()); \
    } catch (...) { \
        if ((param) && (param)->set_error) (param)->set_error("SmartFX: unknown internal error"); \
    }

#define SAI_FILTER_TRY try {
#define SAI_FILTER_CATCH(ret_val) \
    } catch (const std::bad_alloc&) { \
        ::sai::log_error(L"SmartFX filter out of memory"); \
        return (ret_val); \
    } catch (const std::exception&) { \
        ::sai::log_error(L"SmartFX filter std::exception"); \
        return (ret_val); \
    } catch (...) { \
        ::sai::log_error(L"SmartFX filter unknown exception"); \
        return (ret_val); \
    }
