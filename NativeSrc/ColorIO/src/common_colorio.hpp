#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <mmreg.h>
#include <d3d11.h>
#include <d3d11_3.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <exception>
#include <limits>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <utility>
#include <vector>

#include "logger2.h"
#include "config2.h"
#include "cache2.h"
#include "module2.h"
#include "input2.h"
#include "output2.h"
#include "filter2.h"
#include "plugin2.h"

namespace scio {

inline constexpr DWORD kMinHostVersion      = 2003500;
inline constexpr DWORD kVerFileDrop         = 2003800;
inline constexpr DWORD kVerOutputProjCfg    = 2004400;
inline constexpr DWORD kVerScriptModuleName = 2004500;
inline constexpr DWORD kVerParamType        = 2005300;
inline constexpr DWORD kVerHideMenu         = 2011000;
inline constexpr DWORD kVerGetD3DDevice     = 2011500;

inline constexpr uint32_t kApiVersion       = 20000u;
inline constexpr uint32_t kMaxTextureDim    = 16384u;
inline constexpr uint64_t kMaxTexturePixels = 67108864ULL;
inline constexpr uint64_t kDefaultVramCap   = 256ULL * 1024ULL * 1024ULL;
inline constexpr uint32_t kMaxOdtMode       = 9u;

inline constexpr DWORD kFourCC_HF64 =
    static_cast<DWORD>('H') |
    (static_cast<DWORD>('F') << 8) |
    (static_cast<DWORD>('6') << 16) |
    (static_cast<DWORD>('4') << 24);

inline constexpr uint32_t kScopeBufDwords    = 29712u;
inline constexpr uint32_t kScopeBufBytes     = kScopeBufDwords * 4u;
inline constexpr uint32_t kScopeOffWaveform  = 0u;
inline constexpr uint32_t kScopeOffParadeR   = 8192u;
inline constexpr uint32_t kScopeOffParadeG   = 12288u;
inline constexpr uint32_t kScopeOffParadeB   = 16384u;
inline constexpr uint32_t kScopeOffVector    = 20480u;
inline constexpr uint32_t kScopeOffCie1931   = 24576u;
inline constexpr uint32_t kScopeOffHistR     = 28672u;
inline constexpr uint32_t kScopeOffHistG     = 28928u;
inline constexpr uint32_t kScopeOffHistB     = 29184u;
inline constexpr uint32_t kScopeOffHistY     = 29440u;
inline constexpr uint32_t kScopeOffMeta      = 29696u;

inline constexpr uint32_t kWaveformW = 128u;
inline constexpr uint32_t kWaveformH = 64u;
inline constexpr uint32_t kParadeW   = 64u;
inline constexpr uint32_t kParadeH   = 64u;
inline constexpr uint32_t kVectorDim = 64u;
inline constexpr uint32_t kCieDim    = 64u;

struct ProjectColorPrefs {
    int         default_idt        = 0;
    int         default_odt        = 2;
    int         scope_mode         = 0;
    bool        scope_vector_oklab = false; // false=Rec.709 Cb/Cr, true=Oklab a/b
    int         exr_compression    = 3;     // 0=None, 1=RLE, 2=ZIPS, 3=ZIP
    bool        exr_half_float     = true;  // true=HALF FP16, false=FLOAT FP32
    float       hdr_ceiling        = 1.25f;
    std::string exr_aov_layer      = "RGB";
};

struct ScopeSnapshot {
    bool     valid              = false;
    bool     use_oklab_vector   = false;
    float    hdr_ceiling        = 1.25f;
    uint32_t src_width          = 0;
    uint32_t src_height         = 0;
    uint32_t total_pixels       = 0;
    uint32_t hdr_over100_pixels = 0;
    uint32_t clip_zero_pixels   = 0;
    uint32_t non_finite_pixels  = 0;
    float    max_luma           = 0.0f;
    float    max_r              = 0.0f;
    float    max_g              = 0.0f;
    float    max_b              = 0.0f;
    double   mean_luma          = 0.0;
    uint64_t frame_seq          = 0;

    std::array<uint32_t, kWaveformW * kWaveformH> waveform{};
    std::array<uint32_t, kParadeW * kParadeH>     parade_r{};
    std::array<uint32_t, kParadeW * kParadeH>     parade_g{};
    std::array<uint32_t, kParadeW * kParadeH>     parade_b{};
    std::array<uint32_t, kVectorDim * kVectorDim> vectorscope{};
    std::array<uint32_t, kCieDim * kCieDim>       cie1931{};
    std::array<uint32_t, 256>                     hist_r{};
    std::array<uint32_t, 256>                     hist_g{};
    std::array<uint32_t, 256>                     hist_b{};
    std::array<uint32_t, 256>                     hist_y{};
};

// Forward declarations of explicit-lifetime singletons (never static-destroyed in DllMain!)
class ColorCommandQueue;
class ColorGpuEngine;
class ScopeDockWindow;
class GradeStateStore;
class GradeDockWindow;

extern std::atomic<DWORD> g_host_ver;
extern LOG_HANDLE*        g_logger;
extern CONFIG_HANDLE*     g_config;
extern CACHE_HANDLE*      g_cache;
extern EDIT_HANDLE*       g_edit_handle;
extern HMODULE            g_dll_module;

extern ColorCommandQueue* g_cmd_queue;
extern ColorGpuEngine*    g_gpu_engine;
extern ScopeDockWindow*   g_scope_window;
extern GradeStateStore*   g_grade_store;
extern GradeDockWindow*   g_grade_window;

ProjectColorPrefs get_project_prefs();
void set_project_prefs(const ProjectColorPrefs& prefs);
void update_project_prefs_cb(void (*fn)(ProjectColorPrefs&, void*), void* ctx);

template <typename Fn>
inline void update_project_prefs(Fn&& fn) {
    auto thunk = [](ProjectColorPrefs& prefs, void* ctx) {
        (*static_cast<std::remove_reference_t<Fn>*>(ctx))(prefs);
    };
    update_project_prefs_cb(thunk, &fn);
}

// Live Control Center settings (hot-reloaded via Aul2Box_PluginControl)
inline std::atomic<bool> g_colorio_enabled{ true };
inline std::atomic<int>  g_colorio_working_space{ 0 }; // 0=ACEScg, 1=Linear sRGB, 2=Rec.709
inline std::atomic<int>  g_colorio_lut_quality{ 1 };   // 0=17pt, 1=33pt, 2=65pt
inline std::atomic<bool> g_colorio_auto_hdr{ true };   // 0=off, 1=HDR highlight soft roll-off
inline std::atomic<int>  g_colorio_scope_fps{ 30 };    // 10..60

inline bool is_colorio_enabled() noexcept {
    return g_colorio_enabled.load(std::memory_order_relaxed);
}

inline int get_default_working_space() noexcept {
    return std::clamp(g_colorio_working_space.load(std::memory_order_relaxed), 0, 2);
}

inline int get_lut_quality() noexcept {
    return std::clamp(g_colorio_lut_quality.load(std::memory_order_relaxed), 0, 2);
}

inline int get_lut_grid_size() noexcept {
    static constexpr int kGridSizes[3] = { 17, 33, 65 };
    return kGridSizes[get_lut_quality()];
}

inline bool is_auto_hdr_tonemap_enabled() noexcept {
    return g_colorio_auto_hdr.load(std::memory_order_relaxed);
}

inline int get_scope_refresh_fps() noexcept {
    return std::clamp(g_colorio_scope_fps.load(std::memory_order_relaxed), 10, 60);
}

inline UINT get_scope_timer_ms() noexcept {
    const UINT fps = static_cast<UINT>(get_scope_refresh_fps());
    return (std::max)(16u, 1000u / fps);
}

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
    log_safe_dispatch(g_logger ? g_logger->info : nullptr, L"[ColorIO] ", msg);
}

inline void log_warn(const wchar_t* msg) noexcept {
    log_safe_dispatch(g_logger ? g_logger->warn : nullptr, L"[ColorIO WARN] ", msg);
}

inline void log_error(const wchar_t* msg) noexcept {
    log_safe_dispatch(g_logger ? g_logger->error : nullptr, L"[ColorIO ERROR] ", msg);
}

inline double safe_finite(double v, double fallback) noexcept {
    return std::isfinite(v) ? v : fallback;
}

inline float safe_finite_f(double v, float fallback) noexcept {
    if (!std::isfinite(v)) return fallback;
    return static_cast<float>(std::clamp(v, -1.0e9, 1.0e9));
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
        case DXGI_FORMAT_R32G32B32A32_FLOAT: return 16u;
        case DXGI_FORMAT_R16G16B16A16_FLOAT:
        case DXGI_FORMAT_R16G16B16A16_UNORM: return 8u;
        case DXGI_FORMAT_R8G8B8A8_UNORM:
        case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
        case DXGI_FORMAT_B8G8R8A8_UNORM:     return 4u;
        default:                             return 8u;
    }
}

// Exact IEEE-754 binary16 <-> binary32 conversions (round-to-nearest-even, NaN/Inf sanitized)
inline uint16_t float_to_half_safe(float f) noexcept {
    if (!std::isfinite(f)) f = 0.0f;
    f = std::clamp(f, -65504.0f, 65504.0f);
    uint32_t x = 0;
    std::memcpy(&x, &f, sizeof(x));
    const uint32_t sign = (x >> 16) & 0x8000u;
    const uint32_t exp  = (x >> 23) & 0xFFu;
    uint32_t mant       = x & 0x7FFFFFu;

    if (exp == 0xFFu) {
        return static_cast<uint16_t>(sign | 0x7BFFu);
    }
    int new_exp = static_cast<int>(exp) - 127 + 15;
    if (new_exp >= 31) {
        return static_cast<uint16_t>(sign | 0x7BFFu);
    }
    if (new_exp <= 0) {
        if (new_exp < -10) return static_cast<uint16_t>(sign);
        mant |= 0x800000u;
        const uint32_t shift = static_cast<uint32_t>(14 - new_exp);
        const uint32_t round_bit = 1u << (shift - 1u);
        uint32_t sub = (mant + round_bit) >> shift;
        return static_cast<uint16_t>(sign | sub);
    }
    uint32_t rounded = mant + 0x00001000u;
    if (rounded & 0x00800000u) {
        rounded = 0;
        ++new_exp;
        if (new_exp >= 31) return static_cast<uint16_t>(sign | 0x7BFFu);
    }
    return static_cast<uint16_t>(sign | (static_cast<uint32_t>(new_exp) << 10) | (rounded >> 13));
}

inline float half_to_float_safe(uint16_t h) noexcept {
    const uint32_t sign = static_cast<uint32_t>(h & 0x8000u) << 16;
    uint32_t exp        = (h >> 10) & 0x1Fu;
    uint32_t mant       = h & 0x03FFu;
    uint32_t out        = 0;

    if (exp == 0u) {
        if (mant == 0u) {
            out = sign;
        } else {
            exp = 127u - 14u;
            while ((mant & 0x0400u) == 0u) {
                mant <<= 1;
                --exp;
            }
            mant &= 0x03FFu;
            out = sign | (exp << 23) | (mant << 13);
        }
    } else if (exp == 31u) {
        return 0.0f; // Sanitize NaN/Inf to 0.0f
    } else {
        out = sign | ((exp + 127u - 15u) << 23) | (mant << 13);
    }
    float f = 0.0f;
    std::memcpy(&f, &out, sizeof(f));
    return std::isfinite(f) ? f : 0.0f;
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

}

// Strict C-ABI Exception Firewalls (zero C++ exceptions cross DLL boundary)
#define SCIO_MOD_TRY try {
#define SCIO_MOD_CATCH(param) \
    } catch (const std::bad_alloc&) { \
        if ((param) && (param)->set_error) (param)->set_error("ColorIO: out of memory"); \
    } catch (const std::exception& e) { \
        if ((param) && (param)->set_error) (param)->set_error(e.what()); \
    } catch (...) { \
        if ((param) && (param)->set_error) (param)->set_error("ColorIO: unknown internal error"); \
    }

#define SCIO_FILTER_TRY try {
#define SCIO_FILTER_CATCH(ret_val) \
    } catch (const std::bad_alloc&) { \
        ::scio::log_error(L"ColorIO filter out of memory"); \
        return (ret_val); \
    } catch (const std::exception&) { \
        ::scio::log_error(L"ColorIO filter std::exception"); \
        return (ret_val); \
    } catch (...) { \
        ::scio::log_error(L"ColorIO filter unknown exception"); \
        return (ret_val); \
    }
