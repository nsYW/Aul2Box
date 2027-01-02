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
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <cwctype>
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

namespace mesh3d {

inline constexpr DWORD kMinHostVersion        = 2003500;
inline constexpr DWORD kVerScriptModuleName   = 2004500;
inline constexpr DWORD kVerCacheAndShaderData = 2004800;
inline constexpr DWORD kVerParamType          = 2005300;
inline constexpr DWORD kVerUserDataSafe       = 2005600;
inline constexpr DWORD kVerHideMenu           = 2011000;
inline constexpr DWORD kVerCameraSync        = 2011500;
inline constexpr DWORD kVerAnchorHandle       = 2012000;

inline constexpr uint32_t kApiVersion         = 20000;
inline constexpr uint32_t kMaxCanvasDim       = 8192;
inline constexpr uint32_t kShadowMapSize      = 2048;
inline constexpr uint32_t kMaxBones           = 512;
inline constexpr uint32_t kMaxLights          = 16;
inline constexpr uint32_t kShaderCount        = 34;
inline constexpr uint64_t kDefaultVramBudget  = 512ULL * 1024ULL * 1024ULL;

extern std::atomic<DWORD> g_host_version;
extern LOG_HANDLE*        g_logger;
extern CONFIG_HANDLE*     g_config;
extern CACHE_HANDLE*      g_cache;
extern HMODULE            g_dll_module;

extern std::atomic<bool>  g_cfg_enabled;
extern std::atomic<int>   g_cfg_msaa_mode;
extern std::atomic<int>   g_cfg_shadow_res;
extern std::atomic<bool>  g_cfg_enable_oit;
extern std::atomic<int>   g_cfg_max_vram_mb;

inline uint32_t active_shadow_map_size() noexcept {
    switch (g_cfg_shadow_res.load(std::memory_order_relaxed)) {
        case 0:  return 512u;
        case 1:  return 1024u;
        case 2:  return 2048u;
        default: return 1024u;
    }
}

inline uint32_t requested_msaa_samples() noexcept {
    switch (g_cfg_msaa_mode.load(std::memory_order_relaxed)) {
        case 0:  return 1u;
        case 1:  return 2u;
        case 2:  return 4u;
        case 3:  return 8u;
        default: return 4u;
    }
}

inline uint64_t active_vram_budget_bytes() noexcept {
    const int mb = std::clamp(g_cfg_max_vram_mb.load(std::memory_order_relaxed), 128, 2048);
    return static_cast<uint64_t>(mb) * 1024ULL * 1024ULL;
}

inline void log_info(const wchar_t* msg) noexcept {
    if (!msg) return;
    if (g_logger && g_logger->info) {
        g_logger->info(g_logger, msg);
    } else {
        OutputDebugStringW(L"[Mesh3D] ");
        OutputDebugStringW(msg);
        OutputDebugStringW(L"\n");
    }
}

inline void log_warn(const wchar_t* msg) noexcept {
    if (!msg) return;
    if (g_logger && g_logger->warn) {
        g_logger->warn(g_logger, msg);
    } else {
        OutputDebugStringW(L"[Mesh3D WARN] ");
        OutputDebugStringW(msg);
        OutputDebugStringW(L"\n");
    }
}

inline void log_error(const wchar_t* msg) noexcept {
    if (!msg) return;
    if (g_logger && g_logger->error) {
        g_logger->error(g_logger, msg);
    } else {
        OutputDebugStringW(L"[Mesh3D ERROR] ");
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

inline float srgb_to_linear_scalar(float c) noexcept {
    c = clamp_f(c, 0.0f, 1.0f);
    return (c <= 0.04045f) ? (c / 12.92f) : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

// Strict UTF-8 <-> UTF-16 & CP932 -> UTF-16 conversion helpers (Win32 kernel32)
inline std::wstring utf8_to_wide(const char* s, size_t len = static_cast<size_t>(-1)) {
    if (!s) return {};
    if (len != static_cast<size_t>(-1) && len > static_cast<size_t>((std::numeric_limits<int>::max)())) {
        return {};
    }
    int slen = (len == static_cast<size_t>(-1)) ? -1 : static_cast<int>(len);
    if (slen == 0) return {};
    int need = MultiByteToWideChar(CP_UTF8, 0, s, slen, nullptr, 0);
    if (need <= 0) return {};
    std::wstring out(static_cast<size_t>(need), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s, slen, out.data(), need);
    if (slen == -1 && !out.empty() && out.back() == L'\0') {
        out.pop_back();
    }
    return out;
}

inline std::wstring utf8_to_wide(const std::string& s) {
    if (s.empty()) return {};
    return utf8_to_wide(s.data(), s.size());
}

inline std::wstring cp932_to_wide(const char* s, size_t len) {
    if (!s || len == 0 || len > static_cast<size_t>((std::numeric_limits<int>::max)())) return {};
    size_t actual = 0;
    while (actual < len && s[actual] != '\0') ++actual;
    if (actual == 0) return {};
    int need = MultiByteToWideChar(932, 0, s, static_cast<int>(actual), nullptr, 0);
    if (need <= 0) return utf8_to_wide(s, actual);
    std::wstring out(static_cast<size_t>(need), L'\0');
    MultiByteToWideChar(932, 0, s, static_cast<int>(actual), out.data(), need);
    return out;
}

inline std::wstring parent_dir_w(const std::wstring& path) {
    size_t pos = path.find_last_of(L"\\/");
    if (pos == std::wstring::npos) return {};
    return path.substr(0, pos + 1);
}

inline std::wstring resolve_contained_asset_path_w(const std::wstring& base_dir, const std::wstring& rel) {
    if (base_dir.empty() || rel.empty()) return {};

    // Reject control chars, drive specifiers / ADS (':'), and rooted/UNC/device paths
    if (rel[0] == L'\\' || rel[0] == L'/') return {};
    for (wchar_t ch : rel) {
        if (ch < 0x20 || ch == L':') return {};
    }

    // Normalize separators and reject any '..' traversal segment
    std::wstring norm_rel;
    norm_rel.reserve(rel.size());
    size_t seg_start = 0;
    for (size_t i = 0; i <= rel.size(); ++i) {
        const bool is_sep = (i == rel.size() || rel[i] == L'/' || rel[i] == L'\\');
        if (is_sep) {
            const size_t seg_len = i - seg_start;
            if (seg_len == 2 && rel[seg_start] == L'.' && rel[seg_start + 1] == L'.') {
                return {};
            }
            if (seg_len > 0 && !(seg_len == 1 && rel[seg_start] == L'.')) {
                if (!norm_rel.empty()) norm_rel.push_back(L'\\');
                norm_rel.append(rel, seg_start, seg_len);
            }
            seg_start = i + 1;
        }
    }
    if (norm_rel.empty()) return {};

    auto canonicalize = [](const std::wstring& p) -> std::wstring {
        DWORD need = GetFullPathNameW(p.c_str(), 0, nullptr, nullptr);
        if (need == 0 || need > 32768u) return {};
        std::wstring buf(static_cast<size_t>(need), L'\0');
        DWORD wrote = GetFullPathNameW(p.c_str(), need, buf.data(), nullptr);
        if (wrote == 0 || wrote >= need) return {};
        buf.resize(static_cast<size_t>(wrote));
        return buf;
    };

    std::wstring canon_base = canonicalize(base_dir);
    if (canon_base.empty()) return {};
    while (canon_base.size() > 1 && canon_base.back() == L'\\') {
        if (canon_base.size() == 3 && canon_base[1] == L':') break; // keep "C:\"
        canon_base.pop_back();
    }

    std::wstring joined = canon_base;
    if (joined.back() != L'\\') joined.push_back(L'\\');
    joined += norm_rel;

    std::wstring canon_target = canonicalize(joined);
    if (canon_target.empty()) return {};

    std::wstring prefix = canon_base;
    if (prefix.back() != L'\\') prefix.push_back(L'\\');
    if (canon_target.size() <= prefix.size()) return {};

    for (size_t i = 0; i < prefix.size(); ++i) {
        if (towlower(canon_target[i]) != towlower(prefix[i])) {
            return {};
        }
    }
    return canon_target;
}

inline std::wstring get_lower_ext_w(const std::wstring& path) {
    size_t dot = path.find_last_of(L'.');
    size_t sep = path.find_last_of(L"\\/");
    if (dot == std::wstring::npos || (sep != std::wstring::npos && dot < sep)) return {};
    std::wstring ext = path.substr(dot);
    for (wchar_t& c : ext) {
        if (c >= L'A' && c <= L'Z') c = static_cast<wchar_t>(c - L'A' + L'a');
    }
    return ext;
}

inline bool read_file_bytes_w(const std::wstring& path, std::vector<uint8_t>& out, size_t max_bytes = 256ULL * 1024ULL * 1024ULL) {
    out.clear();
    if (path.empty()) return false;
    FILE* fp = nullptr;
    if (_wfopen_s(&fp, path.c_str(), L"rb") != 0 || !fp) {
        return false;
    }
    if (_fseeki64(fp, 0, SEEK_END) != 0) {
        std::fclose(fp);
        return false;
    }
    __int64 sz = _ftelli64(fp);
    if (sz < 0 || static_cast<uint64_t>(sz) > max_bytes) {
        std::fclose(fp);
        return false;
    }
    if (_fseeki64(fp, 0, SEEK_SET) != 0) {
        std::fclose(fp);
        return false;
    }
    out.resize(static_cast<size_t>(sz));
    if (sz > 0) {
        size_t got = std::fread(out.data(), 1, static_cast<size_t>(sz), fp);
        if (got != static_cast<size_t>(sz)) {
            std::fclose(fp);
            out.clear();
            return false;
        }
    }
    std::fclose(fp);
    return true;
}

}

// Strict C-ABI Exception Firewalls (zero C++ exceptions cross DLL boundary)
#define S3D_MOD_TRY try {
#define S3D_MOD_CATCH(param) \
    } catch (const std::bad_alloc&) { \
        if ((param) && (param)->set_error) (param)->set_error("Mesh3D: out of memory"); \
    } catch (const std::exception& e) { \
        if ((param) && (param)->set_error) (param)->set_error(e.what()); \
    } catch (...) { \
        if ((param) && (param)->set_error) (param)->set_error("Mesh3D: unknown internal error"); \
    }

#define S3D_FILTER_TRY try {
#define S3D_FILTER_CATCH(ret_val) \
    } catch (const std::bad_alloc&) { \
        ::mesh3d::log_error(L"Mesh3D filter out of memory"); \
        return (ret_val); \
    } catch (const std::exception&) { \
        ::mesh3d::log_error(L"Mesh3D filter std::exception"); \
        return (ret_val); \
    } catch (...) { \
        ::mesh3d::log_error(L"Mesh3D filter unknown exception"); \
        return (ret_val); \
    }
