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
#include <DirectXMath.h>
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

namespace volfx {

inline constexpr DWORD kMinHostVersion         = 2003500;
inline constexpr DWORD kVerScriptModuleName    = 2004500;
inline constexpr DWORD kVerParamType           = 2005300;
inline constexpr DWORD kVerUserDataSafe        = 2005600;
inline constexpr DWORD kVerHideMenu            = 2011000;
inline constexpr DWORD kVerCameraSync          = 2011500;

inline constexpr uint32_t kApiVersion          = 20000;
inline constexpr uint32_t kMaxParticles        = 1048576u;
inline constexpr uint32_t kMinParticles        = 64u;
inline constexpr uint32_t kMaxTextureDim       = 16384u;
inline constexpr uint64_t kMaxTexturePixels    = 67108864ULL;
inline constexpr uint64_t kDefaultMaxVramBytes = 512ULL * 1024ULL * 1024ULL;

inline double qpc_now_us() noexcept {
    LARGE_INTEGER freq{}, cnt{};
    if (!QueryPerformanceFrequency(&freq) || freq.QuadPart <= 0) return 0.0;
    QueryPerformanceCounter(&cnt);
    return (static_cast<double>(cnt.QuadPart) * 1000000.0) / static_cast<double>(freq.QuadPart);
}

inline constexpr float kPi      = 3.14159265358979323846f;
inline constexpr float kDegToRad = kPi / 180.0f;

extern std::atomic<DWORD> g_host_version;
extern LOG_HANDLE*        g_logger;
extern CONFIG_HANDLE*     g_config;
extern CACHE_HANDLE*      g_cache;
extern HMODULE            g_dll_module;

extern std::atomic<bool>  g_cfg_enabled;
extern std::atomic<int>   g_cfg_max_particles_k;
extern std::atomic<int>   g_cfg_substeps;
extern std::atomic<bool>  g_cfg_gpu_sort;

inline uint32_t active_max_particles() noexcept {
    const int k = std::clamp(g_cfg_max_particles_k.load(std::memory_order_relaxed), 10, 1024);
    return (std::min)(kMaxParticles, static_cast<uint32_t>(k) * 1024u);
}

inline int active_particle_substeps() noexcept {
    return std::clamp(g_cfg_substeps.load(std::memory_order_relaxed), 1, 4);
}

inline bool active_gpu_sort() noexcept {
    return g_cfg_gpu_sort.load(std::memory_order_relaxed);
}

inline void log_info(const wchar_t* msg) noexcept {
    if (!msg) return;
    if (g_logger && g_logger->info) {
        g_logger->info(g_logger, msg);
    } else {
        OutputDebugStringW(L"[ParticleFX] ");
        OutputDebugStringW(msg);
        OutputDebugStringW(L"\n");
    }
}

inline void log_warn(const wchar_t* msg) noexcept {
    if (!msg) return;
    if (g_logger && g_logger->warn) {
        g_logger->warn(g_logger, msg);
    } else {
        OutputDebugStringW(L"[ParticleFX WARN] ");
        OutputDebugStringW(msg);
        OutputDebugStringW(L"\n");
    }
}

inline void log_error(const wchar_t* msg) noexcept {
    if (!msg) return;
    if (g_logger && g_logger->error) {
        g_logger->error(g_logger, msg);
    } else {
        OutputDebugStringW(L"[ParticleFX ERROR] ");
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

inline uint32_t next_pow2_u32(uint32_t v) noexcept {
    if (v <= 512u) return 512u;
    if (v >= kMaxParticles) return kMaxParticles;
    --v;
    v |= v >> 1u;
    v |= v >> 2u;
    v |= v >> 4u;
    v |= v >> 8u;
    v |= v >> 16u;
    return v + 1u;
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
        case DXGI_FORMAT_R32_FLOAT:
        case DXGI_FORMAT_R32_UINT:
            return 4u;
        case DXGI_FORMAT_R16_FLOAT:
        case DXGI_FORMAT_R16_UNORM:
            return 2u;
        case DXGI_FORMAT_R8_UNORM:
        case DXGI_FORMAT_A8_UNORM:
            return 1u;
        default:
            return 8u;
    }
}

inline bool is_supported_color_format(DXGI_FORMAT fmt) noexcept {
    switch (fmt) {
        case DXGI_FORMAT_R16G16B16A16_FLOAT:
        case DXGI_FORMAT_R32G32B32A32_FLOAT:
        case DXGI_FORMAT_R16G16B16A16_UNORM:
        case DXGI_FORMAT_R8G8B8A8_UNORM:
        case DXGI_FORMAT_B8G8R8A8_UNORM:
            return true;
        default:
            return false;
    }
}

inline float srgb_to_linear(float c) noexcept {
    c = clamp_f(c, 0.0f, 1.0f);
    if (c <= 0.04045f) return c / 12.92f;
    return std::pow((c + 0.055f) / 1.055f, 2.4f);
}

inline void hex_to_linear_rgb(int hex, float out_rgb[3]) noexcept {
    float r = static_cast<float>((hex >> 16) & 0xFF) / 255.0f;
    float g = static_cast<float>((hex >>  8) & 0xFF) / 255.0f;
    float b = static_cast<float>((hex      ) & 0xFF) / 255.0f;
    out_rgb[0] = srgb_to_linear(r);
    out_rgb[1] = srgb_to_linear(g);
    out_rgb[2] = srgb_to_linear(b);
}

}

// Strict C-ABI Exception Firewalls (zero C++ exceptions may cross DLL boundary)
#define VOLFX_MOD_TRY try {
#define VOLFX_MOD_CATCH(param) \
    } catch (const std::bad_alloc&) { \
        if ((param) && (param)->set_error) (param)->set_error("ParticleFX: out of memory"); \
    } catch (const std::exception& e) { \
        if ((param) && (param)->set_error) (param)->set_error(e.what()); \
    } catch (...) { \
        if ((param) && (param)->set_error) (param)->set_error("ParticleFX: unknown internal error"); \
    }

#define VOLFX_FILTER_TRY try {
#define VOLFX_FILTER_CATCH(ret_val) \
    } catch (const std::bad_alloc&) { \
        ::volfx::log_error(L"ParticleFX filter out of memory"); \
        return (ret_val); \
    } catch (const std::exception&) { \
        ::volfx::log_error(L"ParticleFX filter std::exception"); \
        return (ret_val); \
    } catch (...) { \
        ::volfx::log_error(L"ParticleFX filter unknown exception"); \
        return (ret_val); \
    }
