#pragma once
// Aul2Box Unified Control Center & Per-Plugin Persistent Settings SDK (v1.0)
// Header-only C++20, Zero Hard DLL Coupling, Hot-Uninstall Safe, Full 4-Language Ready.
//
// All UI text fields in SettingSpec / PluginMeta are localization keys under
// [Aul2Box_ControlCenter] in *.Aul2Box_Plugins.aul2 (Default / 简体中文 / English / 한국어),
// with readable English text as the built-in fallback when no language pack is loaded.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

namespace aul2box_ctrl {

enum PluginIndex : int {
    kPluginOverview   = -1,
    kPluginAudioKit   = 0,
    kPluginColorIO    = 1,
    kPluginCompKit    = 2,
    kPluginGfxCore    = 3,
    kPluginMesh3D     = 4,
    kPluginParticleFX = 5,
    kPluginPerfOpt    = 6,
    kPluginQuickFX    = 7,
    kPluginSmartFX    = 8,
    kPluginTextVec    = 9,
    kPluginCount      = 10,
};

enum ControlCmd : int {
    kCtrlGetStatus      = 0, // Fills out_buf with live status summary
    kCtrlReloadSettings = 1, // Reloads settings from settings.ini live
    kCtrlEvictCache     = 2, // Flushes plugin caches / VRAM immediately
    kCtrlOpenUI         = 3, // Opens/focuses plugin tool/panel (arg = sub-action 0,1,2...)
    kCtrlSetEnabled     = 4, // Sets master enable flag (arg = 0/1) & saves
};

using PluginControlFn     = bool (*)(int cmd, int arg, wchar_t* out_buf, int out_cap);
using OpenControlCenterFn = bool (*)(int plugin_index, HWND parent_hwnd);

inline constexpr const char*    kSymPluginControl     = "Aul2Box_PluginControl";
inline constexpr const char*    kSymOpenControlCenter = "Aul2Box_OpenControlCenter";
inline constexpr const wchar_t* kHostControlModule    = L"QuickFX.aux2";
inline constexpr const wchar_t* kLangSection          = L"Aul2Box_ControlCenter";

enum class SettingKind : int {
    Bool = 0,
    Int  = 1,
    Enum = 2,
};

struct SettingSpec {
    const wchar_t* key;
    const wchar_t* label_key;
    const wchar_t* desc_key;
    SettingKind    kind;
    int            def_val;
    int            min_val;
    int            max_val;
    int            step;
    const wchar_t* enum_key; // Translation key whose value is '|'-delimited choices
    const wchar_t* unit_key; // Optional unit translation key (e.g. L"MB", L"FPS", L"%")
    bool           is_live;  // True when consumed by actual runtime processing (not status-only)
};

struct PluginMeta {
    int                index;
    const wchar_t*     id;           // INI section & short ID (e.g. L"AudioKit")
    const wchar_t*     dll_name;     // Module filename (e.g. L"AudioKit.aux2")
    const wchar_t*     title_key;    // Sidebar & header title key
    const wchar_t*     subtitle_key; // Role description key
    const wchar_t*     action0_key;  // Primary live action key (nullptr if none)
    const wchar_t*     action1_key;  // Secondary live action key (nullptr if none)
    const wchar_t*     menu_path;    // Top-bar Edit submenu path under Aul2Box\Settings\...
    const SettingSpec* settings;
    int                setting_count;
};

// -----------------------------------------------------------------------------
// Per-plugin declarative setting tables (persisted in <app_data>\Aul2Box\settings.ini)
// -----------------------------------------------------------------------------

inline constexpr SettingSpec kSettingsAudioKit[] = {
    { L"enabled",          L"Enable AudioKit Engine",        L"Master switch for live audio bus and automatic beat analysis",         SettingKind::Bool, 1,   0,   1,   1,  nullptr, L"",    true },
    { L"bpm_min",          L"Auto-BPM Search Min",           L"Minimum tempo considered during automatic BPM detection",                SettingKind::Int,  60,  40,  120, 5,  nullptr, L"BPM", true },
    { L"bpm_max",          L"Auto-BPM Search Max",           L"Maximum tempo for automatic BPM detection (covers fast anime/OtoMAD)",   SettingKind::Int,  220, 140, 280, 5,  nullptr, L"BPM", true },
    { L"prefer_high_bpm",  L"Prefer Fast Double-Time BPM",   L"Prefer 120-220 BPM metrical level over half-time on fast tracks",        SettingKind::Bool, 0,   0,   1,   1,  nullptr, L"",    true },
    { L"beat_sensitivity", L"Transient Sensitivity",         L"Adjust drum/onset detection sensitivity (100% is balanced)",             SettingKind::Int,  100, 50,  200, 10, nullptr, L"%",   true },
    { L"cache_limit_mb",   L"MIR Analysis Cache Cap",        L"Maximum RAM budget for cached audio beat and envelope analysis",         SettingKind::Int,  16,  4,   64,  4,  nullptr, L"MB",  true },
};

inline constexpr SettingSpec kSettingsColorIO[] = {
    { L"enabled",               L"Enable ColorIO Engine",     L"Master switch for ACES color grading and scopes modules",              SettingKind::Bool, 1,  0,  1,  1, nullptr, L"",    true },
    { L"default_working_space", L"Default Working Space",     L"Default linear color working space for grading and LUTs",              SettingKind::Enum, 0,  0,  2,  1, L"ACEScg Wide Gamut|Linear sRGB|Rec.709 Standard", L"", true },
    { L"lut_quality",           L"3D LUT Grid Precision",     L"Higher grid size eliminates banding with slightly more VRAM",          SettingKind::Enum, 1,  0,  2,  1, L"Fast 17pt|Standard 33pt|Cinema 65pt", L"", true },
    { L"auto_hdr_tonemap",      L"HDR Highlight Roll-off",    L"Protect bright highlights from hard clipping in HDR workflows",        SettingKind::Bool, 1,  0,  1,  1, nullptr, L"",    true },
    { L"scope_refresh_fps",     L"Scope Refresh Rate",        L"Maximum refresh rate for the docked video scopes panel",               SettingKind::Int,  30, 10, 60, 5, nullptr, L"FPS", true },
};

inline constexpr SettingSpec kSettingsCompKit[] = {
    { L"enabled",        L"Enable CompKit Engine",    L"Master switch for optical flow motion blur and compositing",            SettingKind::Bool, 1,   0,   1,   1,  nullptr, L"",   true },
    { L"flow_quality",   L"Optical Flow Quality",     L"Iteration precision for RSMB and inter-frame motion vectors",           SettingKind::Enum, 1,   0,   2,   1,  L"Fast Preview|Balanced|Cinema High", L"", true },
    { L"flow_cache_mb",  L"Flow Cache Budget",        L"Maximum GPU memory for cached inter-frame motion vectors",              SettingKind::Int,  128, 32,  512, 32, nullptr, L"MB", true },
    { L"use_half_float", L"FP16 Half-Float Vectors",  L"Store optical flow fields in FP16 for 2x speed and half VRAM",          SettingKind::Bool, 1,   0,   1,   1,  nullptr, L"",   true },
};

inline constexpr SettingSpec kSettingsGfxCore[] = {
    { L"enabled",       L"Enable GfxCore Engine",     L"Master switch for GPU bloom, lens flares and core shaders",             SettingKind::Bool, 1,   0,   1,    1,  nullptr, L"",   true },
    { L"hdr_precision", L"RGBA16F HDR Precision",     L"Prefer 16-bit half-float targets to prevent color banding",             SettingKind::Bool, 1,   0,   1,    1,  nullptr, L"",   true },
    { L"bloom_quality", L"Bloom & Optics Quality",    L"Sampling tier for Dual Kawase bloom and optical lens flares",           SettingKind::Enum, 1,   0,   2,    1,  L"Fast Preview|Standard|Cinema High", L"", true },
    { L"stbn_dither",   L"STBN Blue-Noise Dither",    L"Apply spatiotemporal blue-noise dithering in dark gradients",           SettingKind::Bool, 1,   0,   1,    1,  nullptr, L"",   true },
    { L"vram_pool_mb",  L"GPU Frame Pool Cap",        L"Maximum VRAM retained by GfxCore internal texture pool",                SettingKind::Int,  256, 64,  1024, 64, nullptr, L"MB", true },
};

inline constexpr SettingSpec kSettingsMesh3D[] = {
    { L"enabled",     L"Enable Mesh3D Engine",        L"Master switch for hardware PBR 3D models and volumetric lighting",      SettingKind::Bool, 1,   0,   1,    1,   nullptr, L"",   true },
    { L"msaa_mode",   L"Hardware MSAA",               L"Multisample anti-aliasing level for 3D geometry edges",                 SettingKind::Enum, 2,   0,   3,    1,   L"Off 1x|2x MSAA|4x MSAA|8x MSAA", L"", true },
    { L"shadow_res",  L"Shadow Map Resolution",       L"Real-time 3D shadow map resolution tier",                               SettingKind::Enum, 1,   0,   2,    1,   L"512 Fast|1024 Standard|2048 Sharp", L"", true },
    { L"enable_oit",  L"Order-Independent Transp.",   L"Enable OIT sorting for accurate glass and particle blending",           SettingKind::Bool, 1,   0,   1,    1,   nullptr, L"",   true },
    { L"max_vram_mb", L"3D VRAM Cache Cap",           L"Maximum VRAM for cached 3D meshes, textures and IBL cubemaps",          SettingKind::Int,  512, 128, 2048, 128, nullptr, L"MB", true },
};

inline constexpr SettingSpec kSettingsParticleFX[] = {
    { L"enabled",         L"Enable ParticleFX Engine", L"Master switch for GPU compute particle simulation and fields",         SettingKind::Bool, 1,    0,  1,    1,  nullptr, L"",      true },
    { L"max_particles_k", L"Max Active Particles",     L"Maximum particle count per GPU emitter (in thousands)",                SettingKind::Int,  1024, 10, 1024, 32, nullptr, L"k",     true },
    { L"substeps",        L"Physics Substeps",         L"Simulation substeps per frame for fast collision accuracy",            SettingKind::Int,  1,    1,  4,    1,  nullptr, L"steps", true },
    { L"gpu_sort",        L"GPU Depth Sorting",        L"Sort translucent particles on GPU for clean alpha compositing",        SettingKind::Bool, 1,    0,  1,    1,  nullptr, L"",      true },
};

inline constexpr SettingSpec kSettingsPerfOpt[] = {
    { L"enabled",        L"Enable PerfOpt Manager",    L"Monitor frame timing and coordinate cooperative VRAM eviction",        SettingKind::Bool, 1,    0,   1,    1,   nullptr, L"",   true },
    { L"vram_budget_mb", L"Global VRAM Budget",        L"Trigger cooperative eviction when total plugin VRAM exceeds limit",    SettingKind::Int,  2048, 256, 8192, 256, nullptr, L"MB", true },
    { L"auto_evict",     L"Auto Cooperative Eviction", L"Automatically reclaim idle caches from all plugins under pressure",    SettingKind::Bool, 1,    0,   1,    1,   nullptr, L"",   true },
    { L"telemetry_hz",   L"Telemetry Refresh Rate",    L"Sampling update frequency for the docked profiler panel",              SettingKind::Int,  10,   2,   30,   2,   nullptr, L"Hz", true },
};

inline constexpr SettingSpec kSettingsQuickFX[] = {
    { L"enabled",        L"Enable QuickFX Launcher",   L"Master switch for QuickFX effect and preset console",                  SettingKind::Bool, 1,  0,  1,   1,  nullptr, L"",      true },
    { L"enable_hotkey",  L"Enable Shortcut Hotkey",    L"Open QuickFX popup with Ctrl+Shift+Space or Alt+Q in AviUtl2",         SettingKind::Bool, 1,  0,  1,   1,  nullptr, L"",      true },
    { L"default_filter", L"Default Filter Tab",        L"Active category tab when opening the QuickFX launcher",                SettingKind::Enum, 0,  0,  4,   1,  L"All|Effects|Objects|Presets|Plugins", L"", true },
    { L"show_hidden",    L"Include Hidden Legacy",     L"Show hidden legacy compatibility scripts inside search results",       SettingKind::Bool, 0,  0,  1,   1,  nullptr, L"",      true },
    { L"max_results",    L"Max Visible Results",       L"Maximum number of matching items displayed per search",                SettingKind::Int,  80, 20, 200, 10, nullptr, L"items", true },
};

inline constexpr SettingSpec kSettingsSmartFX[] = {
    { L"enabled",        L"Enable SmartFX Engine",     L"Master switch for neural depth, matting and super-resolution",         SettingKind::Bool, 1, 0, 1, 1, nullptr, L"", true },
    { L"use_directml",   L"DirectML GPU Acceleration", L"Prefer GPU inference via DirectML (turn off to force CPU)",            SettingKind::Bool, 1, 0, 1, 1, nullptr, L"", true },
    { L"fp16_inference", L"FP16 Half Inference",       L"Run neural inference in FP16 for 2x throughput and half VRAM",         SettingKind::Bool, 1, 0, 1, 1, nullptr, L"", true },
    { L"max_infer_res",  L"Max Inference Resolution",  L"Maximum internal long-edge resolution fed into neural models",         SettingKind::Enum, 2, 0, 3, 1, L"512 Fast|720 Smooth|1080 Standard|1440 High", L"", true },
};

inline constexpr SettingSpec kSettingsTextVec[] = {
    { L"enabled",          L"Enable TextVec Engine",   L"Master switch for glyph contours, stroke splitting and MTSDF",         SettingKind::Bool, 1,    0,   1,    1,   nullptr, L"",       true },
    { L"glyph_cache_max",  L"Max Cached Glyphs",       L"Maximum number of parsed vector glyphs and stroke maps kept in RAM",   SettingKind::Int,  2048, 256, 8192, 256, nullptr, L"glyphs", true },
    { L"stroke_precision", L"Stroke Split Precision",  L"Detail level for skeleton thinning and CJK stroke decomposition",      SettingKind::Enum, 1,    0,   2,    1,   L"Fast|Balanced|Ultra Fine", L"", true },
    { L"mtsdf_size",       L"MTSDF Atlas Tile Size",   L"Distance-field tile resolution per glyph for sharp scaling",           SettingKind::Enum, 1,    0,   2,    1,   L"32 px|48 px|64 px", L"", true },
};

inline constexpr PluginMeta kAllPlugins[kPluginCount] = {
    { kPluginAudioKit,   L"AudioKit",   L"AudioKit.aux2",   L"AudioKit Audio Engine",     L"Auto BPM, beat & drum markers, loudness meter and live audio bus",     L"Auto-Detect BPM & Grid", L"Clear Beat Cache",    L"Aul2Box\\Settings\\AudioKit Settings",   kSettingsAudioKit,   static_cast<int>(sizeof(kSettingsAudioKit) / sizeof(SettingSpec)) },
    { kPluginColorIO,    L"ColorIO",    L"ColorIO.aux2",    L"ColorIO Color Management",  L"ACES filmic grading, interactive curves & wheels, video scopes",       L"Open Curves & Wheels",   L"Clear LUT Cache",     L"Aul2Box\\Settings\\ColorIO Settings",    kSettingsColorIO,    static_cast<int>(sizeof(kSettingsColorIO) / sizeof(SettingSpec)) },
    { kPluginCompKit,    L"CompKit",    L"CompKit.aux2",    L"CompKit Optical Flow",      L"Optical flow RSMB motion blur, stabilizer and compositing",            nullptr,                   L"Clear Flow Cache",    L"Aul2Box\\Settings\\CompKit Settings",    kSettingsCompKit,    static_cast<int>(sizeof(kSettingsCompKit) / sizeof(SettingSpec)) },
    { kPluginGfxCore,    L"GfxCore",    L"GfxCore.aux2",    L"GfxCore Graphics Core",     L"GPU rendering pipeline, Lens Studio flares and STBN blue noise",       L"Open Lens Studio",       L"Clear GPU Pool",      L"Aul2Box\\Settings\\GfxCore Settings",    kSettingsGfxCore,    static_cast<int>(sizeof(kSettingsGfxCore) / sizeof(SettingSpec)) },
    { kPluginMesh3D,     L"Mesh3D",     L"Mesh3D.aux2",     L"Mesh3D 3D Renderer",        L"Hardware PBR 3D models, real-time shadows and volumetric lighting",    nullptr,                   L"Clear 3D VRAM",       L"Aul2Box\\Settings\\Mesh3D Settings",     kSettingsMesh3D,     static_cast<int>(sizeof(kSettingsMesh3D) / sizeof(SettingSpec)) },
    { kPluginParticleFX, L"ParticleFX", L"ParticleFX.aux2", L"ParticleFX GPU Particles",  L"GPU compute shader particle physics, force fields and 3D blending",    nullptr,                   L"Clear Particle VRAM", L"Aul2Box\\Settings\\ParticleFX Settings", kSettingsParticleFX, static_cast<int>(sizeof(kSettingsParticleFX) / sizeof(SettingSpec)) },
    { kPluginPerfOpt,    L"PerfOpt",    L"PerfOpt.aux2",    L"PerfOpt Performance",       L"Cooperative VRAM eviction bus, frame profiler and timeline audit",     L"Audit Timeline",         L"Evict All Caches",    L"Aul2Box\\Settings\\PerfOpt Settings",    kSettingsPerfOpt,    static_cast<int>(sizeof(kSettingsPerfOpt) / sizeof(SettingSpec)) },
    { kPluginQuickFX,    L"QuickFX",    L"QuickFX.aux2",    L"QuickFX Launcher",          L"AE FX Console effect/preset launcher and unified Control Center",      L"Open QuickFX Search",    L"Rebuild Index",       L"Aul2Box\\Settings\\QuickFX Settings",    kSettingsQuickFX,    static_cast<int>(sizeof(kSettingsQuickFX) / sizeof(SettingSpec)) },
    { kPluginSmartFX,    L"SmartFX",    L"SmartFX.aux2",    L"SmartFX Neural FX",         L"Monocular depth estimation, smart matting and Anime4K upscaling",      nullptr,                   L"Clear AI VRAM",       L"Aul2Box\\Settings\\SmartFX Settings",    kSettingsSmartFX,    static_cast<int>(sizeof(kSettingsSmartFX) / sizeof(SettingSpec)) },
    { kPluginTextVec,    L"TextVec",    L"TextVec.aux2",    L"TextVec Vector Text",       L"TrueType glyph outlines, CJK stroke splitting and MTSDF engine",       nullptr,                   L"Clear Glyph Cache",   L"Aul2Box\\Settings\\TextVec Settings",    kSettingsTextVec,    static_cast<int>(sizeof(kSettingsTextVec) / sizeof(SettingSpec)) },
};

// -----------------------------------------------------------------------------
// Settings INI Path & Read/Write Helpers
// -----------------------------------------------------------------------------

inline std::wstring& cached_app_data_root() {
    static std::wstring s_root;
    return s_root;
}

inline std::mutex& settings_mutex() {
    static std::mutex s_mtx;
    return s_mtx;
}

inline std::mutex& ini_io_mutex() {
    static std::mutex s_ini_mtx;
    return s_ini_mtx;
}

inline void set_app_data_path(const wchar_t* path) noexcept {
    if (!path || !path[0]) return;
    try {
        std::lock_guard<std::mutex> lk(settings_mutex());
        cached_app_data_root() = path;
    } catch (...) {}
}

inline std::wstring get_settings_ini_path() {
    std::wstring base;
    {
        std::lock_guard<std::mutex> lk(settings_mutex());
        base = cached_app_data_root();
    }
    if (base.empty()) {
        wchar_t env_pd[MAX_PATH * 2] = {};
        const DWORD n = ::GetEnvironmentVariableW(L"ProgramData", env_pd, static_cast<DWORD>(std::size(env_pd)));
        if (n > 0 && n < std::size(env_pd)) {
            base = std::wstring(env_pd, n) + L"\\aviutl2";
        } else {
            base = L"C:\\ProgramData\\aviutl2";
        }
    }
    while (base.size() > 1 && (base.back() == L'\\' || base.back() == L'/')) {
        if (base.size() == 3 && base[1] == L':') break;
        base.pop_back();
    }
    std::filesystem::path dir = std::filesystem::path(base) / L"Aul2Box";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return (dir / L"settings.ini").wstring();
}

inline int read_int(const wchar_t* section, const wchar_t* key, int def_val, int min_val, int max_val) noexcept {
    if (!section || !key || min_val > max_val) return def_val;
    try {
        const std::wstring ini = get_settings_ini_path();
        int v = def_val;
        {
            std::lock_guard<std::mutex> lk(ini_io_mutex());
            v = static_cast<int>(::GetPrivateProfileIntW(section, key, def_val, ini.c_str()));
        }
        return std::clamp(v, min_val, max_val);
    } catch (...) {
        return def_val;
    }
}

inline bool write_int(const wchar_t* section, const wchar_t* key, int val) noexcept {
    if (!section || !key) return false;
    try {
        const std::wstring ini = get_settings_ini_path();
        wchar_t buf[32] = {};
        swprintf_s(buf, L"%d", val);
        std::lock_guard<std::mutex> lk(ini_io_mutex());
        return ::WritePrivateProfileStringW(section, key, buf, ini.c_str()) != FALSE;
    } catch (...) {
        return false;
    }
}

inline int read_setting(int plugin_idx, int setting_idx) noexcept {
    if (plugin_idx < 0 || plugin_idx >= kPluginCount) return 0;
    const auto& pm = kAllPlugins[plugin_idx];
    if (setting_idx < 0 || setting_idx >= pm.setting_count) return 0;
    const auto& sp = pm.settings[setting_idx];
    return read_int(pm.id, sp.key, sp.def_val, sp.min_val, sp.max_val);
}

inline bool write_setting(int plugin_idx, int setting_idx, int val) noexcept {
    if (plugin_idx < 0 || plugin_idx >= kPluginCount) return false;
    const auto& pm = kAllPlugins[plugin_idx];
    if (setting_idx < 0 || setting_idx >= pm.setting_count) return false;
    const auto& sp = pm.settings[setting_idx];
    val = std::clamp(val, sp.min_val, sp.max_val);
    return write_int(pm.id, sp.key, val);
}

inline bool is_setting_live(int plugin_idx, int setting_idx) noexcept {
    if (plugin_idx < 0 || plugin_idx >= kPluginCount) return false;
    const auto& pm = kAllPlugins[plugin_idx];
    if (setting_idx < 0 || setting_idx >= pm.setting_count) return false;
    return pm.settings[setting_idx].is_live;
}

inline bool reset_plugin_defaults(int plugin_idx) noexcept {
    if (plugin_idx < 0 || plugin_idx >= kPluginCount) return false;
    const auto& pm = kAllPlugins[plugin_idx];
    bool all_ok = true;
    for (int i = 0; i < pm.setting_count; ++i) {
        if (!write_int(pm.id, pm.settings[i].key, pm.settings[i].def_val)) {
            all_ok = false;
        }
    }
    return all_ok;
}

// -----------------------------------------------------------------------------
// Zero-Coupling Inter-Plugin Control Helpers (non-owning GetModuleHandleW)
// -----------------------------------------------------------------------------

inline bool is_plugin_loaded(int plugin_idx) noexcept {
    if (plugin_idx < 0 || plugin_idx >= kPluginCount) return false;
    return ::GetModuleHandleW(kAllPlugins[plugin_idx].dll_name) != nullptr;
}

inline bool call_plugin_control(int plugin_idx, int cmd, int arg = 0,
                                wchar_t* out_buf = nullptr, int out_cap = 0) noexcept {
    if (out_buf && out_cap > 0) out_buf[0] = L'\0';
    if (plugin_idx < 0 || plugin_idx >= kPluginCount) return false;
    HMODULE hmod = ::GetModuleHandleW(kAllPlugins[plugin_idx].dll_name);
    if (!hmod) return false;
    auto fn = reinterpret_cast<PluginControlFn>(::GetProcAddress(hmod, kSymPluginControl));
    if (!fn) return false;
    try {
        return fn(cmd, arg, out_buf, out_cap);
    } catch (...) {
        return false;
    }
}

inline bool open_control_center(int plugin_index = kPluginOverview, HWND parent_hwnd = nullptr) noexcept {
    HMODULE hmod = ::GetModuleHandleW(kHostControlModule);
    if (hmod) {
        auto fn = reinterpret_cast<OpenControlCenterFn>(::GetProcAddress(hmod, kSymOpenControlCenter));
        if (fn) {
            try {
                return fn(plugin_index, parent_hwnd);
            } catch (...) {}
        }
    }
    try {
        const std::wstring ini = get_settings_ini_path();
        if (plugin_index >= 0 && plugin_index < kPluginCount) {
            const auto& pm = kAllPlugins[plugin_index];
            for (int i = 0; i < pm.setting_count; ++i) {
                const int cur = read_setting(plugin_index, i);
                write_int(pm.id, pm.settings[i].key, cur);
            }
        }
        ::ShellExecuteW(parent_hwnd, L"open", ini.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return true;
    } catch (...) {
        return false;
    }
}

inline void write_status_str(wchar_t* out_buf, int out_cap, const wchar_t* text) noexcept {
    if (!out_buf || out_cap <= 0) return;
    if (!text) { out_buf[0] = L'\0'; return; }
    wcsncpy_s(out_buf, static_cast<size_t>(out_cap), text, _TRUNCATE);
}

} // namespace aul2box_ctrl
