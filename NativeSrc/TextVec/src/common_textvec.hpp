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
#include <cstdlib>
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

namespace textvec {

inline constexpr DWORD kMinHostVersion      = 2003500;
inline constexpr DWORD kVerScriptModuleName = 2004500;
inline constexpr DWORD kVerParamType        = 2005300;
inline constexpr DWORD kVerUserDataSafe     = 2005600;
inline constexpr DWORD kVerHideMenu         = 2011000;
inline constexpr DWORD kVerFileDrop         = 2011000;

inline constexpr uint32_t kApiVersion       = 10000;
inline constexpr uint32_t kMaxCanvasDim     = 8192;
inline constexpr uint32_t kShaderCount      = 8;
inline constexpr uint32_t kMtsdfAtlasSize     = 2048;
inline constexpr uint32_t kMtsdfTileSize      = 64;
inline constexpr uint32_t kMtsdfMinTileSize   = 32;
inline constexpr uint32_t kMtsdfMaxAtlasSlots = (kMtsdfAtlasSize / kMtsdfMinTileSize) * (kMtsdfAtlasSize / kMtsdfMinTileSize);
inline constexpr float    kMtsdfPxRange       = 8.0f;
inline constexpr float    kPi               = 3.14159265358979323846f;
inline constexpr float    kTwoPi            = 6.28318530717958647692f;
inline constexpr float    kDegToRad         = kPi / 180.0f;

extern std::atomic<DWORD> g_host_version;
extern LOG_HANDLE*        g_logger;
extern CONFIG_HANDLE*     g_config;
extern CACHE_HANDLE*      g_cache;
extern HMODULE            g_dll_module;

inline std::atomic<bool>  g_cfg_enabled{ true };
inline std::atomic<int>   g_cfg_glyph_cache_max{ 2048 };
inline std::atomic<int>   g_cfg_stroke_precision{ 1 };
inline std::atomic<int>   g_cfg_mtsdf_size{ 1 };

inline uint32_t active_mtsdf_tile_size() noexcept {
    static constexpr uint32_t kSizes[3] = { 32u, 48u, 64u };
    const int idx = std::clamp(g_cfg_mtsdf_size.load(std::memory_order_relaxed), 0, 2);
    return kSizes[idx];
}

inline float active_mtsdf_px_range(uint32_t tile_size) noexcept {
    return static_cast<float>(tile_size) * 0.125f;
}

inline size_t active_glyph_cache_max() noexcept {
    return static_cast<size_t>(std::clamp(g_cfg_glyph_cache_max.load(std::memory_order_relaxed), 256, 8192));
}

inline int active_stroke_precision() noexcept {
    return std::clamp(g_cfg_stroke_precision.load(std::memory_order_relaxed), 0, 2);
}

inline void log_info(const wchar_t* msg) noexcept {
    if (!msg) return;
    if (g_logger && g_logger->info) {
        g_logger->info(g_logger, msg);
    } else {
        OutputDebugStringW(L"[TextVec] ");
        OutputDebugStringW(msg);
        OutputDebugStringW(L"\n");
    }
}

inline void log_warn(const wchar_t* msg) noexcept {
    if (!msg) return;
    if (g_logger && g_logger->warn) {
        g_logger->warn(g_logger, msg);
    } else {
        OutputDebugStringW(L"[TextVec WARN] ");
        OutputDebugStringW(msg);
        OutputDebugStringW(L"\n");
    }
}

inline void log_error(const wchar_t* msg) noexcept {
    if (!msg) return;
    if (g_logger && g_logger->error) {
        g_logger->error(g_logger, msg);
    } else {
        OutputDebugStringW(L"[TextVec ERROR] ");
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

inline void unpack_hex_rgb(int hex, float rgb[3]) noexcept {
    rgb[0] = static_cast<float>((hex >> 16) & 0xFF) / 255.0f;
    rgb[1] = static_cast<float>((hex >>  8) & 0xFF) / 255.0f;
    rgb[2] = static_cast<float>( hex        & 0xFF) / 255.0f;
}

inline std::wstring utf8_to_wide(const char* s, size_t len = static_cast<size_t>(-1)) {
    if (!s) return {};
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

inline std::string wide_to_utf8(const std::wstring& w) {
    if (w.empty()) return {};
    int need = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (need <= 0) return {};
    std::string out(static_cast<size_t>(need), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), need, nullptr, nullptr);
    return out;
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

inline std::wstring canonical_path_key_w(const std::wstring& path) {
    if (path.empty()) return {};
    DWORD need = GetFullPathNameW(path.c_str(), 0, nullptr, nullptr);
    std::wstring full = path;
    if (need > 0 && need < 32768) {
        std::wstring buf(need, L'\0');
        DWORD got = GetFullPathNameW(path.c_str(), need, buf.data(), nullptr);
        if (got > 0 && got < need) {
            buf.resize(got);
            full = std::move(buf);
        }
    }
    for (wchar_t& ch : full) {
        if (ch == L'/') ch = L'\\';
        if (ch >= L'A' && ch <= L'Z') ch = static_cast<wchar_t>(ch - L'A' + L'a');
    }
    return full;
}

struct FileStamp {
    uint64_t mtime = 0;
    uint64_t size  = 0;
    bool operator==(const FileStamp& o) const noexcept { return mtime == o.mtime && size == o.size; }
    bool operator!=(const FileStamp& o) const noexcept { return !(*this == o); }
};

inline bool stat_file_w(const std::wstring& path, FileStamp& out) noexcept {
    out = FileStamp{};
    if (path.empty()) return false;
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) {
        return false;
    }
    out.mtime = (static_cast<uint64_t>(fad.ftLastWriteTime.dwHighDateTime) << 32u) |
                 static_cast<uint64_t>(fad.ftLastWriteTime.dwLowDateTime);
    out.size  = (static_cast<uint64_t>(fad.nFileSizeHigh) << 32u) |
                 static_cast<uint64_t>(fad.nFileSizeLow);
    return true;
}

inline bool read_file_text_w(const std::wstring& path, std::string& out, size_t max_bytes = 64ULL * 1024ULL * 1024ULL) {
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
    // Strip UTF-8 BOM if present
    if (out.size() >= 3 &&
        static_cast<uint8_t>(out[0]) == 0xEF &&
        static_cast<uint8_t>(out[1]) == 0xBB &&
        static_cast<uint8_t>(out[2]) == 0xBF) {
        out.erase(0, 3);
    }
    return true;
}

}

// Strict C-ABI Exception Firewalls (zero C++ exceptions cross DLL boundary)
#define SVEC_MOD_TRY try {
#define SVEC_MOD_CATCH(param) \
    } catch (const std::bad_alloc&) { \
        if ((param) && (param)->set_error) (param)->set_error("TextVec: out of memory"); \
    } catch (const std::exception& e) { \
        if ((param) && (param)->set_error) (param)->set_error(e.what()); \
    } catch (...) { \
        if ((param) && (param)->set_error) (param)->set_error("TextVec: unknown internal error"); \
    }

#define SVEC_FILTER_TRY try {
#define SVEC_FILTER_CATCH(ret_val) \
    } catch (const std::bad_alloc&) { \
        ::textvec::log_error(L"TextVec filter out of memory"); \
        return (ret_val); \
    } catch (const std::exception&) { \
        ::textvec::log_error(L"TextVec filter std::exception"); \
        return (ret_val); \
    } catch (...) { \
        ::textvec::log_error(L"TextVec filter unknown exception"); \
        return (ret_val); \
    }
