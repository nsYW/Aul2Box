#include "common_audio.hpp"
#include "dsp_dynamics.hpp"
#include "dsp_reverb.hpp"
#include "live_bus.hpp"
#include "meter_dock.hpp"
#include "timeline_automator.hpp"
#include "../../PublicSDK/aul2box_bus.hpp"
#include "../../PublicSDK/aul2box_control.hpp"

namespace saudio {

std::atomic<DWORD> g_host_ver{ 0 };
LOG_HANDLE*        g_logger      = nullptr;
CONFIG_HANDLE*     g_config      = nullptr;
CACHE_HANDLE*      g_cache       = nullptr;
EDIT_HANDLE*       g_edit_handle = nullptr;
HMODULE            g_dll_module  = nullptr;

std::atomic<int>   g_soundreg_queued{ 0 };
std::atomic<int>   g_soundreg_applied{ 0 };

extern FILTER_PLUGIN_TABLE g_filter_eq;
extern FILTER_PLUGIN_TABLE g_filter_dynamics;
extern FILTER_PLUGIN_TABLE g_filter_reverb;
extern FILTER_PLUGIN_TABLE g_filter_pitch_vocal;
extern FILTER_PLUGIN_TABLE g_filter_denoise;
extern SCRIPT_MODULE_TABLE g_audio_mod_table;
extern void clear_fallback_filter_states() noexcept;
void set_spectrum_enabled(bool enabled);

static aul2box_bus::ScopedMemoryConsumer* g_bus_consumer = nullptr;
static AudioMeterDock*                    g_meter_dock   = nullptr;

// Live settings (reloaded hot via Aul2Box_PluginControl)
std::atomic<int>  g_audiokit_bpm_min{ 60 };
std::atomic<int>  g_audiokit_bpm_max{ 220 };
std::atomic<bool> g_audiokit_prefer_high{ false };
std::atomic<int>  g_audiokit_beat_sens{ 100 };
std::atomic<int>  g_audiokit_cache_mb{ 16 };

static void reload_audiokit_settings() noexcept {
    const bool en   = aul2box_ctrl::read_setting(aul2box_ctrl::kPluginAudioKit, 0) != 0;
    const int  bmin = aul2box_ctrl::read_setting(aul2box_ctrl::kPluginAudioKit, 1);
    const int  bmax = aul2box_ctrl::read_setting(aul2box_ctrl::kPluginAudioKit, 2);
    const bool phi  = aul2box_ctrl::read_setting(aul2box_ctrl::kPluginAudioKit, 3) != 0;
    const int  sens = aul2box_ctrl::read_setting(aul2box_ctrl::kPluginAudioKit, 4);
    const int  cmb  = aul2box_ctrl::read_setting(aul2box_ctrl::kPluginAudioKit, 5);

    set_audiokit_enabled(en);
    set_spectrum_enabled(en);
    g_audiokit_bpm_min.store(bmin, std::memory_order_relaxed);
    g_audiokit_bpm_max.store(bmax, std::memory_order_relaxed);
    g_audiokit_prefer_high.store(phi, std::memory_order_relaxed);
    g_audiokit_beat_sens.store(sens, std::memory_order_relaxed);
    g_audiokit_cache_mb.store(cmb, std::memory_order_relaxed);

    MirSettings ms{};
    ms.bpm_min          = bmin;
    ms.bpm_max          = bmax;
    ms.prefer_high_bpm  = phi;
    ms.beat_sensitivity = sens;
    ms.cache_limit_mb   = cmb;
    set_mir_settings(ms);
}

bool is_meter_dock_ready() noexcept {
    return g_meter_dock && g_meter_dock->is_ready();
}

static COMMON_PLUGIN_TABLE g_common_table = {
    L"AudioKit DSP & AMV Automator",
    L"AudioKit Studio DSP Suite (8-Band EQ / LR4 Dynamics + Sidechain / FFT Conv Reverb / Spectral De-Noise / WSOLA), Live MIR Bus & EBU R128 LUFS Meter v1.0.0"
};

static uint64_t on_cooperative_evict(int pressure_level, void*) {
    try {
        uint64_t freed = clear_reverb_ir_cache();
        clear_mir_cache();
        freed += 65536ULL;
        if (pressure_level >= aul2box_bus::kPressureCrit) {
            clear_fallback_filter_states();
            freed += 131072ULL;
        }
        return freed;
    } catch (...) {
        return 0;
    }
}

static void on_clear_cache(EDIT_SECTION* ) {
    try {
        clear_mir_cache();
        clear_reverb_ir_cache();
        sidechain_bus_reset_all();
        get_live_bus_hub().reset();
        log_info(L"AudioKit: MIR, Convolution IR, Sidechain, and Live Bus caches cleared");
    } catch (...) {
    }
}

} // namespace saudio

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID ) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        saudio::g_dll_module = hModule;
        // Disable thread notifications; NEVER self-pin via LoadLibrary so .au2pkg hot-uninstall works!
        DisableThreadLibraryCalls(hModule);
    }
    return TRUE;
}

extern "C" DWORD RequiredVersion() {
    return saudio::kMinHostVersion; // 2003500 (AviUtl2 v2.00 beta35) with full runtime version gating
}

extern "C" COMMON_PLUGIN_TABLE* GetCommonPluginTable(void) {
    return &saudio::g_common_table;
}

extern "C" void InitializeLogger(LOG_HANDLE* logger) {
    saudio::g_logger = logger;
}

extern "C" void InitializeConfig(CONFIG_HANDLE* config) {
    saudio::g_config = config;
    if (config && config->app_data_path) {
        aul2box_ctrl::set_app_data_path(config->app_data_path);
    }
    saudio::reload_audiokit_settings();
}

extern "C" bool Aul2Box_PluginControl(int cmd, int arg, wchar_t* out_buf, int out_cap) {
    try {
        switch (cmd) {
        case aul2box_ctrl::kCtrlGetStatus: {
            const bool en   = saudio::is_audiokit_enabled();
            const int  bmin = saudio::g_audiokit_bpm_min.load(std::memory_order_relaxed);
            const int  bmax = saudio::g_audiokit_bpm_max.load(std::memory_order_relaxed);
            const int  cmb  = saudio::g_audiokit_cache_mb.load(std::memory_order_relaxed);
            size_t res_bytes = 0, res_entries = 0, last_decode_bytes = 0;
            saudio::get_cache_stats(res_bytes, res_entries, last_decode_bytes);
            const size_t res_kb = (res_bytes + 1023u) / 1024u;
            wchar_t buf[160] = {};
            swprintf_s(buf, L"%s | BPM %d-%d | Cache %zu KB / %d MB (%zu)",
                       en ? L"Active" : L"Disabled", bmin, bmax, res_kb, cmb, res_entries);
            aul2box_ctrl::write_status_str(out_buf, out_cap, buf);
            return true;
        }
        case aul2box_ctrl::kCtrlReloadSettings:
            saudio::reload_audiokit_settings();
            aul2box_ctrl::write_status_str(out_buf, out_cap, L"AudioKit settings reloaded");
            return true;
        case aul2box_ctrl::kCtrlEvictCache:
            saudio::clear_tempo_cache();
            saudio::on_cooperative_evict(aul2box_bus::kPressureCrit, nullptr);
            aul2box_ctrl::write_status_str(out_buf, out_cap, L"AudioKit beat & DSP caches cleared");
            return true;
        case aul2box_ctrl::kCtrlOpenUI:
            if (saudio::g_edit_handle && saudio::g_edit_handle->call_edit_section) {
                saudio::g_edit_handle->call_edit_section(&saudio::menu_auto_detect_bpm_grid);
                aul2box_ctrl::write_status_str(out_buf, out_cap, L"AudioKit auto-BPM detection triggered");
                return true;
            }
            if (saudio::g_meter_dock && saudio::g_meter_dock->is_ready()) {
                HWND hw = saudio::g_meter_dock->hwnd();
                ShowWindow(hw, SW_SHOW);
                SetForegroundWindow(hw);
                aul2box_ctrl::write_status_str(out_buf, out_cap, L"AudioKit meter dock focused");
                return true;
            }
            return false;
        case aul2box_ctrl::kCtrlSetEnabled:
            aul2box_ctrl::write_setting(aul2box_ctrl::kPluginAudioKit, 0, arg ? 1 : 0);
            saudio::reload_audiokit_settings();
            return true;
        default:
            return false;
        }
    } catch (...) {
        return false;
    }
}

extern "C" void InitializeCache(CACHE_HANDLE* cache) {
    saudio::g_cache = cache;
}

extern "C" bool InitializePlugin(DWORD version) {
    try {
        saudio::g_host_ver.store(version, std::memory_order_relaxed);
        saudio::g_soundreg_queued.store(0, std::memory_order_relaxed);
        saudio::g_soundreg_applied.store(0, std::memory_order_relaxed);
        if (!saudio::g_bus_consumer) {
            saudio::g_bus_consumer = new aul2box_bus::ScopedMemoryConsumer();
        }
        if (!saudio::g_meter_dock) {
            saudio::g_meter_dock = new saudio::AudioMeterDock();
        }
        saudio::get_live_bus_hub().reset();
        saudio::sidechain_bus_reset_all();
        saudio::set_spectrum_enabled(saudio::is_audiokit_enabled());
        saudio::log_info(L"AudioKit Studio DSP Suite, Live MIR Bus & EBU R128 LUFS Dock v1.0.0 initialized");
        return true;
    } catch (...) {
        return false;
    }
}

extern "C" void UninitializePlugin() {
    try {
        saudio::set_spectrum_enabled(false);
        if (saudio::g_bus_consumer) {
            saudio::g_bus_consumer->unregister();
            delete saudio::g_bus_consumer;
            saudio::g_bus_consumer = nullptr;
        }
        if (saudio::g_meter_dock) {
            saudio::g_meter_dock->shutdown();
            delete saudio::g_meter_dock;
            saudio::g_meter_dock = nullptr;
        }
        saudio::shutdown_ui_marshaler();
        saudio::clear_mir_cache();
        saudio::clear_reverb_ir_cache();
        saudio::clear_fallback_filter_states();
        saudio::sidechain_bus_reset_all();
        saudio::g_edit_handle = nullptr;
    } catch (...) {
    }
}

extern "C" void RegisterPlugin(HOST_APP_TABLE* host) {
    try {
        if (!host) return;
        const DWORD ver = saudio::g_host_ver.load(std::memory_order_relaxed);

        if (!saudio::g_bus_consumer) saudio::g_bus_consumer = new aul2box_bus::ScopedMemoryConsumer();
        if (!saudio::g_meter_dock)   saudio::g_meter_dock   = new saudio::AudioMeterDock();

        saudio::g_bus_consumer->register_now("AudioKit", &saudio::on_cooperative_evict, nullptr);

        if (host->set_plugin_information) {
            host->set_plugin_information(saudio::g_common_table.information);
        }

        if (host->create_edit_handle) {
            saudio::g_edit_handle = host->create_edit_handle();
        }

        saudio::init_ui_marshaler();
        saudio::g_meter_dock->create_and_register(host);

        const int base_flag = FILTER_PLUGIN_TABLE::FLAG_AUDIO
                            | ((ver >= saudio::kVerUserDataSafe) ? FILTER_PLUGIN_TABLE::FLAG_USERDATA : 0);
        saudio::g_filter_eq.flag          = base_flag;
        saudio::g_filter_dynamics.flag    = base_flag;
        saudio::g_filter_reverb.flag      = base_flag;
        saudio::g_filter_pitch_vocal.flag = base_flag;
        saudio::g_filter_denoise.flag     = base_flag;

        if (host->register_filter_plugin) {
            host->register_filter_plugin(&saudio::g_filter_eq);
            host->register_filter_plugin(&saudio::g_filter_dynamics);
            host->register_filter_plugin(&saudio::g_filter_reverb);
            host->register_filter_plugin(&saudio::g_filter_pitch_vocal);
            host->register_filter_plugin(&saudio::g_filter_denoise);
        }

        if (host->register_edit_menu) {
            host->register_edit_menu(L"Aul2Box\\AudioKit\\Auto-Detect BPM & Set Grid", &saudio::menu_auto_detect_bpm_grid);
            if (ver >= saudio::kVerMarkFrame) host->register_edit_menu(L"Aul2Box\\AudioKit\\Auto-Mark Beats on Timeline", &saudio::menu_auto_mark_beats);
            if (ver >= saudio::kVerMarkFrame) host->register_edit_menu(L"Aul2Box\\AudioKit\\Auto-Mark Drum Hits", &saudio::menu_auto_mark_drums);
            if (ver >= saudio::kVerUserDataAndSection) host->register_edit_menu(L"Aul2Box\\AudioKit\\Add Beat Midpoints to Selection", &saudio::menu_auto_add_beat_midpoints);
        }
        if (host->register_object_menu) {
            host->register_object_menu(L"Aul2Box\\AudioKit\\Auto-Detect BPM & Set Grid", &saudio::menu_auto_detect_bpm_grid);
            if (ver >= saudio::kVerMarkFrame) host->register_object_menu(L"Aul2Box\\AudioKit\\Auto-Mark Beats on Timeline", &saudio::menu_auto_mark_beats);
            if (ver >= saudio::kVerMarkFrame) host->register_object_menu(L"Aul2Box\\AudioKit\\Auto-Mark Drum Hits", &saudio::menu_auto_mark_drums);
            if (ver >= saudio::kVerUserDataAndSection) host->register_object_menu(L"Aul2Box\\AudioKit\\Add Beat Midpoints to Selection", &saudio::menu_auto_add_beat_midpoints);
            if (ver >= saudio::kVerMarkFrame) host->register_object_menu(L"Aul2Box\\AudioKit\\Mark Kick Hits", &saudio::menu_auto_mark_kick);
            if (ver >= saudio::kVerMarkFrame) host->register_object_menu(L"Aul2Box\\AudioKit\\Mark Snare Hits", &saudio::menu_auto_mark_snare);
            if (ver >= saudio::kVerMarkFrame) host->register_object_menu(L"Aul2Box\\AudioKit\\Mark Hi-Hat Hits", &saudio::menu_auto_mark_hat);
            if (ver >= saudio::kVerUserDataAndSection) host->register_object_menu(L"Aul2Box\\AudioKit\\Add Kick Midpoints", &saudio::menu_auto_add_kick_midpoints);
            if (ver >= saudio::kVerUserDataAndSection) host->register_object_menu(L"Aul2Box\\AudioKit\\Add Snare Midpoints", &saudio::menu_auto_add_snare_midpoints);
            if (ver >= saudio::kVerUserDataAndSection) host->register_object_menu(L"Aul2Box\\AudioKit\\Add Hi-Hat Midpoints", &saudio::menu_auto_add_hat_midpoints);
        }

        if (ver >= saudio::kVerScriptModuleName && host->register_script_module_name) {
            // Expose both "AudioKit" (direct audiokit.live_bus()) and "AudioKit_Bridge" (legacy compatibility)
            host->register_script_module_name(&saudio::g_audio_mod_table, L"AudioKit");
            host->register_script_module_name(&saudio::g_audio_mod_table, L"AudioKit_Bridge");
        } else if (host->register_script_module) {
            host->register_script_module(&saudio::g_audio_mod_table);
        }

        if (host->register_clear_cache_handler) {
            host->register_clear_cache_handler(&saudio::on_clear_cache);
        }

        saudio::log_info(L"AudioKit: Registered 5 Audio DSP filters, beat and drum timeline menus, LUFS Dock Panel & AudioKit/AudioKit_Bridge modules");
    } catch (...) {
        saudio::log_error(L"AudioKit: RegisterPlugin threw an unexpected exception");
    }
}
