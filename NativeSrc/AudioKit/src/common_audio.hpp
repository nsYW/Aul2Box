#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <intrin.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <deque>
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

namespace saudio {

inline constexpr DWORD kMinHostVersion        = 2003500;
inline constexpr DWORD kVerReadSection        = 2004200;
inline constexpr DWORD kVerScriptModuleName   = 2004500;
inline constexpr DWORD kVerCacheHandle        = 2004800;
inline constexpr DWORD kVerCacheAudioFile     = 2005000;
inline constexpr DWORD kVerBpmAndParamType    = 2005300;
inline constexpr DWORD kVerUserDataAndSection = 2005500;
inline constexpr DWORD kVerUserDataSafe       = 2005600;
inline constexpr DWORD kVerMarkFrame          = 2005700;

inline constexpr int kApiVersion              = 20000;
inline constexpr double kPi                   = 3.14159265358979323846;
inline constexpr double kTwoPi                = 6.28318530717958647692;
inline constexpr float  kDenormalFloor        = 1.0e-24f;
inline constexpr double kDenormalFloorD       = 1.0e-30;
inline constexpr float  kHardSafetyCeiling    = 8.0f;    // +18 dBFS absolute safety cap

// Global host interfaces (never static-destroyed inside DllMain!)
extern std::atomic<DWORD> g_host_ver;
extern LOG_HANDLE*        g_logger;
extern CONFIG_HANDLE*     g_config;
extern CACHE_HANDLE*      g_cache;
extern EDIT_HANDLE*       g_edit_handle;
extern HMODULE            g_dll_module;

extern std::atomic<int>   g_soundreg_queued;
extern std::atomic<int>   g_soundreg_applied;

// Master enable switch (updated hot by reload_audiokit_settings() / Control Center)
inline std::atomic<bool>  g_audiokit_enabled{ true };

inline bool is_audiokit_enabled() noexcept {
    return g_audiokit_enabled.load(std::memory_order_relaxed);
}

inline void set_audiokit_enabled(bool enabled) noexcept {
    g_audiokit_enabled.store(enabled, std::memory_order_relaxed);
}

// Shared monotonic reset generation for EBU R128 LUFS / True-Peak accumulators (M19)
inline std::atomic<uint64_t> g_lufs_reset_gen{ 0 };

inline uint64_t lufs_reset_generation() noexcept {
    return g_lufs_reset_gen.load(std::memory_order_acquire);
}

inline uint64_t bump_lufs_reset_generation() noexcept {
    return g_lufs_reset_gen.fetch_add(1, std::memory_order_acq_rel) + 1;
}

inline int next_pow2_int(int v) noexcept {
    int p = 1;
    while (p < v && p < (1 << 29)) p <<= 1;
    return p;
}

// Runtime CPUID check for AVX2 + FMA3 + OSXSAVE (safe on SSE2-only CPUs!)
inline bool cpu_has_avx2_fma() noexcept {
    static const bool supported = []() noexcept -> bool {
        int regs[4] = { 0, 0, 0, 0 };
        __cpuid(regs, 0);
        if (regs[0] < 7) return false;
        __cpuid(regs, 1);
        const bool osxsave = (regs[2] & (1 << 27)) != 0;
        const bool avx     = (regs[2] & (1 << 28)) != 0;
        const bool fma     = (regs[2] & (1 << 12)) != 0;
        if (!osxsave || !avx || !fma) return false;
        const unsigned __int64 xcr0 = _xgetbv(0);
        if ((xcr0 & 0x6ULL) != 0x6ULL) return false;
        __cpuidex(regs, 7, 0);
        const bool avx2 = (regs[1] & (1 << 5)) != 0;
        return avx2;
    }();
    return supported;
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
    log_safe_dispatch(g_logger ? g_logger->info : nullptr, L"[AudioKit] ", msg);
}

inline void log_warn(const wchar_t* msg) noexcept {
    log_safe_dispatch(g_logger ? g_logger->warn : nullptr, L"[AudioKit WARN] ", msg);
}

inline void log_error(const wchar_t* msg) noexcept {
    log_safe_dispatch(g_logger ? g_logger->error : nullptr, L"[AudioKit ERROR] ", msg);
}

// Finite & denormal sanitization helpers (zero NaN/Inf/subnormal leakage!)
inline float sanitize_sample(float x) noexcept {
    if (!std::isfinite(x)) return 0.0f;
    if (std::fabs(x) < kDenormalFloor) return 0.0f;
    return x;
}

inline float sanitize_output_sample(float x) noexcept {
    if (!std::isfinite(x)) return 0.0f;
    if (std::fabs(x) < kDenormalFloor) return 0.0f;
    if (x > kHardSafetyCeiling) return kHardSafetyCeiling;
    if (x < -kHardSafetyCeiling) return -kHardSafetyCeiling;
    return x;
}

inline double flush_denormal_d(double x) noexcept {
    if (!std::isfinite(x)) return 0.0;
    if (std::fabs(x) < kDenormalFloorD) return 0.0;
    return x;
}

inline double safe_finite_d(double v, double fallback) noexcept {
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

inline double clamp_d(double v, double lo, double hi) noexcept {
    if (!std::isfinite(v)) return lo;
    return std::clamp(v, lo, hi);
}

inline int clamp_sr(int sr) noexcept {
    if (sr < 8000 || sr > 384000) return 48000;
    return sr;
}

inline double db_to_lin(double db) noexcept {
    return std::pow(10.0, clamp_d(db, -144.0, 48.0) * 0.05);
}

inline float db_to_lin_f(double db) noexcept {
    return static_cast<float>(db_to_lin(db));
}

inline double lin_to_db(double lin) noexcept {
    if (!std::isfinite(lin) || lin <= 1.0e-12) return -240.0;
    return 20.0 * std::log10(lin);
}

// Strict UTF-8 <-> UTF-16 conversion helpers (Win32 kernel32 only)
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

struct BiquadD {
    double b0 = 1.0, b1 = 0.0, b2 = 0.0;
    double a1 = 0.0, a2 = 0.0;
    double z1 = 0.0, z2 = 0.0;
    bool   bypass = true;

    void reset() noexcept {
        z1 = 0.0;
        z2 = 0.0;
    }

    void set_bypass() noexcept {
        b0 = 1.0; b1 = 0.0; b2 = 0.0;
        a1 = 0.0; a2 = 0.0;
        z1 = 0.0; z2 = 0.0;
        bypass = true;
    }

    void set_coeffs(double nb0, double nb1, double nb2, double na1, double na2) noexcept {
        b0 = nb0; b1 = nb1; b2 = nb2;
        a1 = na1; a2 = na2;
        bypass = false;
    }

    inline double process(double x) noexcept {
        if (bypass) return x;
        double y = b0 * x + z1;
        z1 = flush_denormal_d(b1 * x - a1 * y + z2);
        z2 = flush_denormal_d(b2 * x - a2 * y);
        return y;
    }

    void set_lowpass(double sr, double freq, double q) noexcept {
        double f = clamp_d(freq, 5.0, sr * 0.49);
        double w0 = kTwoPi * f / sr;
        double cw = std::cos(w0);
        double sw = std::sin(w0);
        double alpha = sw / (2.0 * clamp_d(q, 0.1, 20.0));
        double a0 = 1.0 + alpha;
        double inv = 1.0 / a0;
        set_coeffs(
            ((1.0 - cw) * 0.5) * inv,
            (1.0 - cw) * inv,
            ((1.0 - cw) * 0.5) * inv,
            (-2.0 * cw) * inv,
            (1.0 - alpha) * inv);
    }

    void set_highpass(double sr, double freq, double q) noexcept {
        double f = clamp_d(freq, 5.0, sr * 0.49);
        double w0 = kTwoPi * f / sr;
        double cw = std::cos(w0);
        double sw = std::sin(w0);
        double alpha = sw / (2.0 * clamp_d(q, 0.1, 20.0));
        double a0 = 1.0 + alpha;
        double inv = 1.0 / a0;
        set_coeffs(
            ((1.0 + cw) * 0.5) * inv,
            -(1.0 + cw) * inv,
            ((1.0 + cw) * 0.5) * inv,
            (-2.0 * cw) * inv,
            (1.0 - alpha) * inv);
    }

    void set_allpass(double sr, double freq, double q) noexcept {
        double f = clamp_d(freq, 5.0, sr * 0.49);
        double w0 = kTwoPi * f / sr;
        double cw = std::cos(w0);
        double sw = std::sin(w0);
        double alpha = sw / (2.0 * clamp_d(q, 0.1, 20.0));
        double a0 = 1.0 + alpha;
        double inv = 1.0 / a0;
        set_coeffs(
            (1.0 - alpha) * inv,
            (-2.0 * cw) * inv,
            (1.0 + alpha) * inv,
            (-2.0 * cw) * inv,
            (1.0 - alpha) * inv);
    }

    void set_peaking(double sr, double freq, double q, double gain_db) noexcept {
        if (std::fabs(gain_db) < 1.0e-4) {
            set_bypass();
            return;
        }
        double f = clamp_d(freq, 10.0, sr * 0.48);
        double A = std::pow(10.0, clamp_d(gain_db, -24.0, 24.0) / 40.0);
        double w0 = kTwoPi * f / sr;
        double cw = std::cos(w0);
        double sw = std::sin(w0);
        double alpha = sw / (2.0 * clamp_d(q, 0.1, 20.0));
        double a0 = 1.0 + alpha / A;
        double inv = 1.0 / a0;
        set_coeffs(
            (1.0 + alpha * A) * inv,
            (-2.0 * cw) * inv,
            (1.0 - alpha * A) * inv,
            (-2.0 * cw) * inv,
            (1.0 - alpha / A) * inv);
    }

    void set_lowshelf(double sr, double freq, double q, double gain_db) noexcept {
        if (std::fabs(gain_db) < 1.0e-4) {
            set_bypass();
            return;
        }
        double f = clamp_d(freq, 10.0, sr * 0.48);
        double A = std::pow(10.0, clamp_d(gain_db, -24.0, 24.0) / 40.0);
        double w0 = kTwoPi * f / sr;
        double cw = std::cos(w0);
        double sw = std::sin(w0);
        double alpha = sw / (2.0 * clamp_d(q, 0.1, 18.0));
        double two_sqrtA_alpha = 2.0 * std::sqrt(A) * alpha;
        double a0 = (A + 1.0) + (A - 1.0) * cw + two_sqrtA_alpha;
        double inv = 1.0 / a0;
        set_coeffs(
            (A * ((A + 1.0) - (A - 1.0) * cw + two_sqrtA_alpha)) * inv,
            (2.0 * A * ((A - 1.0) - (A + 1.0) * cw)) * inv,
            (A * ((A + 1.0) - (A - 1.0) * cw - two_sqrtA_alpha)) * inv,
            (-2.0 * ((A - 1.0) + (A + 1.0) * cw)) * inv,
            ((A + 1.0) + (A - 1.0) * cw - two_sqrtA_alpha) * inv);
    }

    void set_highshelf(double sr, double freq, double q, double gain_db) noexcept {
        if (std::fabs(gain_db) < 1.0e-4) {
            set_bypass();
            return;
        }
        double f = clamp_d(freq, 10.0, sr * 0.48);
        double A = std::pow(10.0, clamp_d(gain_db, -24.0, 24.0) / 40.0);
        double w0 = kTwoPi * f / sr;
        double cw = std::cos(w0);
        double sw = std::sin(w0);
        double alpha = sw / (2.0 * clamp_d(q, 0.1, 18.0));
        double two_sqrtA_alpha = 2.0 * std::sqrt(A) * alpha;
        double a0 = (A + 1.0) - (A - 1.0) * cw + two_sqrtA_alpha;
        double inv = 1.0 / a0;
        set_coeffs(
            (A * ((A + 1.0) + (A - 1.0) * cw + two_sqrtA_alpha)) * inv,
            (-2.0 * A * ((A - 1.0) + (A + 1.0) * cw)) * inv,
            (A * ((A + 1.0) + (A - 1.0) * cw - two_sqrtA_alpha)) * inv,
            (2.0 * ((A - 1.0) - (A + 1.0) * cw)) * inv,
            ((A + 1.0) - (A - 1.0) * cw - two_sqrtA_alpha) * inv);
    }
};

// Shared in-place iterative Radix-2 Cooley-Tukey FFT/IFFT (N must be power of 2)
inline void fft_radix2_inplace(float* re, float* im, int n, bool inverse = false) noexcept {
    if (!re || !im || n < 2) return;
    int j = 0;
    for (int i = 1; i < n; ++i) {
        int bit = n >> 1;
        while (j & bit) {
            j ^= bit;
            bit >>= 1;
        }
        j ^= bit;
        if (i < j) {
            std::swap(re[i], re[j]);
            std::swap(im[i], im[j]);
        }
    }
    const double sign = inverse ? 1.0 : -1.0;
    for (int len = 2; len <= n; len <<= 1) {
        const double ang    = sign * kTwoPi / static_cast<double>(len);
        const double wlen_r = std::cos(ang);
        const double wlen_i = std::sin(ang);
        const int half = len >> 1;
        for (int i = 0; i < n; i += len) {
            double wr = 1.0;
            double wi = 0.0;
            for (int k = 0; k < half; ++k) {
                const int u_idx = i + k;
                const int v_idx = u_idx + half;
                const double ur = static_cast<double>(re[u_idx]);
                const double ui = static_cast<double>(im[u_idx]);
                const double vr = static_cast<double>(re[v_idx]);
                const double vi = static_cast<double>(im[v_idx]);
                const double tr = vr * wr - vi * wi;
                const double ti = vr * wi + vi * wr;
                re[u_idx] = static_cast<float>(ur + tr);
                im[u_idx] = static_cast<float>(ui + ti);
                re[v_idx] = static_cast<float>(ur - tr);
                im[v_idx] = static_cast<float>(ui - ti);
                const double nwr = wr * wlen_r - wi * wlen_i;
                wi = wr * wlen_i + wi * wlen_r;
                wr = nwr;
            }
        }
    }
    if (inverse) {
        const float inv_n = 1.0f / static_cast<float>(n);
        for (int i = 0; i < n; ++i) {
            re[i] *= inv_n;
            im[i] *= inv_n;
        }
    }
}

}

// Strict C-ABI Exception Firewalls (zero C++ exceptions cross DLL boundary)
#define SAUDIO_MOD_TRY try {
#define SAUDIO_MOD_CATCH(param) \
    } catch (const std::bad_alloc&) { \
        if ((param) && (param)->set_error) (param)->set_error("AudioKit: out of memory"); \
    } catch (const std::exception& e) { \
        if ((param) && (param)->set_error) (param)->set_error(e.what()); \
    } catch (...) { \
        if ((param) && (param)->set_error) (param)->set_error("AudioKit: unknown internal error"); \
    }

#define SAUDIO_FILTER_TRY try {
#define SAUDIO_FILTER_CATCH(ret_val) \
    } catch (const std::bad_alloc&) { \
        ::saudio::log_error(L"AudioKit filter out of memory"); \
        return (ret_val); \
    } catch (const std::exception&) { \
        ::saudio::log_error(L"AudioKit filter std::exception"); \
        return (ret_val); \
    } catch (...) { \
        ::saudio::log_error(L"AudioKit filter unknown exception"); \
        return (ret_val); \
    }
