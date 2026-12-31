#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <d3d11.h>
#include <d3d11_3.h>
#include <dxgi.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <condition_variable>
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
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include "logger2.h"
#include "config2.h"
#include "cache2.h"
#include "module2.h"
#include "filter2.h"
#include "plugin2.h"

namespace sopt {

inline constexpr DWORD kMinHostVersion      = 2003500;
inline constexpr DWORD kVerReadSection      = 2004200;
inline constexpr DWORD kVerScriptModuleName = 2004500;
inline constexpr DWORD kVerCacheAndShader   = 2004800;
inline constexpr DWORD kVerParamType        = 2005300;
inline constexpr DWORD kVerHideMenu         = 2011000;
inline constexpr DWORD kVerEventListener    = 2011000;
inline constexpr DWORD kVerGetD3DDevice     = 2011500;

inline constexpr uint32_t kApiVersion       = 10000;
inline constexpr uint32_t kMaxTextureDim    = 16384;
inline constexpr uint64_t kMaxTexturePixels = 67108864ULL; // 64M pixels (512 MB FP16 single-tex ceiling)
inline constexpr uint64_t kDefaultVramCap   = 256ULL * 1024ULL * 1024ULL;

// Forward declarations of explicit-lifetime singletons (never static-destroyed in DllMain!)
class TelemetryHub;
class MemoryGovernor;
class OptCommandQueue;
class OptGpuEngine;
class AsyncPrewarmer;
class PerfDockPanel;

extern std::atomic<DWORD> g_host_ver;
extern LOG_HANDLE*        g_logger;
extern CONFIG_HANDLE*     g_config;
extern CACHE_HANDLE*      g_cache;
extern EDIT_HANDLE*       g_edit_handle;
extern HMODULE            g_dll_module;

extern TelemetryHub*      g_telemetry;
std::shared_ptr<TelemetryHub> acquire_telemetry_hub() noexcept;
extern MemoryGovernor*    g_mem_gov;
extern OptCommandQueue*   g_cmd_queue;
extern OptGpuEngine*      g_gpu_engine;
extern AsyncPrewarmer*    g_prewarmer;
extern PerfDockPanel*     g_dock_panel;

inline void log_safe_dispatch(void (*fn)(LOG_HANDLE*, LPCWSTR), const wchar_t* prefix, const wchar_t* msg) noexcept {
    if (!msg) return;
    wchar_t buf[1020];
    wcsncpy_s(buf, msg, _TRUNCATE);
    if (fn && g_logger) {
        fn(g_logger, buf);
    } else {
        if (prefix) OutputDebugStringW(prefix);
        OutputDebugStringW(buf);
        OutputDebugStringW(L"\n");
    }
}

inline void log_info(const wchar_t* msg) noexcept {
    log_safe_dispatch(g_logger ? g_logger->info : nullptr, L"[PerfOpt] ", msg);
}

inline void log_warn(const wchar_t* msg) noexcept {
    log_safe_dispatch(g_logger ? g_logger->warn : nullptr, L"[PerfOpt WARN] ", msg);
}

inline void log_error(const wchar_t* msg) noexcept {
    log_safe_dispatch(g_logger ? g_logger->error : nullptr, L"[PerfOpt ERROR] ", msg);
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
        case DXGI_FORMAT_R16_UINT:
            return 2u;
        default:
            return 8u;
    }
}

inline std::wstring utf8_to_wide(const char* s) {
    if (!s || s[0] == '\0') return {};
    int need = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    if (need <= 1) return {};
    std::wstring out(static_cast<size_t>(need - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s, -1, out.data(), need);
    return out;
}

inline std::string wide_to_utf8(const wchar_t* s) {
    if (!s || s[0] == L'\0') return {};
    int need = WideCharToMultiByte(CP_UTF8, 0, s, -1, nullptr, 0, nullptr, nullptr);
    if (need <= 1) return {};
    std::string out(static_cast<size_t>(need - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, s, -1, out.data(), need, nullptr, nullptr);
    return out;
}

uint64_t perform_coordinated_purge(int pressure_level) noexcept;

// Live Control Center settings (hot-reloaded via Aul2Box_PluginControl)
inline std::atomic<bool> g_perfopt_enabled{ true };
inline std::atomic<int>  g_perfopt_vram_budget_mb{ 2048 }; // 256..8192
inline std::atomic<bool> g_perfopt_auto_evict{ true };
inline std::atomic<int>  g_perfopt_telemetry_hz{ 10 };     // 2..30

inline bool is_perfopt_enabled() noexcept {
    return g_perfopt_enabled.load(std::memory_order_relaxed);
}

inline int get_perfopt_vram_budget_mb() noexcept {
    return std::clamp(g_perfopt_vram_budget_mb.load(std::memory_order_relaxed), 256, 8192);
}

inline bool is_perfopt_auto_evict_enabled() noexcept {
    return g_perfopt_auto_evict.load(std::memory_order_relaxed);
}

inline int get_perfopt_telemetry_hz() noexcept {
    return std::clamp(g_perfopt_telemetry_hz.load(std::memory_order_relaxed), 2, 30);
}

inline UINT get_perfopt_timer_ms() noexcept {
    const UINT hz = static_cast<UINT>(get_perfopt_telemetry_hz());
    return (std::max)(33u, 1000u / hz);
}

}

// Strict C-ABI Exception Firewalls (zero C++ exceptions cross DLL boundary)
#define SOPT_MOD_TRY try {
#define SOPT_MOD_CATCH(param) \
    } catch (const std::bad_alloc&) { \
        if ((param) && (param)->set_error) (param)->set_error("PerfOpt: out of memory"); \
    } catch (const std::exception& e) { \
        if ((param) && (param)->set_error) (param)->set_error(e.what()); \
    } catch (...) { \
        if ((param) && (param)->set_error) (param)->set_error("PerfOpt: unknown internal error"); \
    }

#define SOPT_FILTER_TRY try {
#define SOPT_FILTER_CATCH(ret_val) \
    } catch (const std::bad_alloc&) { \
        ::sopt::log_error(L"PerfOpt filter out of memory"); \
        return (ret_val); \
    } catch (const std::exception&) { \
        ::sopt::log_error(L"PerfOpt filter std::exception"); \
        return (ret_val); \
    } catch (...) { \
        ::sopt::log_error(L"PerfOpt filter unknown exception"); \
        return (ret_val); \
    }
