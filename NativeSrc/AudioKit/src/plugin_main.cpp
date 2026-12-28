#include "common_audio.hpp"
#include "dsp_dynamics.hpp"
#include "dsp_reverb.hpp"
#include "live_bus.hpp"
#include "meter_dock.hpp"
#include "timeline_automator.hpp"
#include "../../PublicSDK/aul2box_bus.hpp"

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
        saudio::set_spectrum_enabled(true);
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
            host->register_edit_menu(L"AudioKit: Auto-Detect BPM & Set Grid", &saudio::menu_auto_detect_bpm_grid);
            if (ver >= saudio::kVerMarkFrame) host->register_edit_menu(L"AudioKit: Auto-Mark Beats on Timeline", &saudio::menu_auto_mark_beats);
            if (ver >= saudio::kVerMarkFrame) host->register_edit_menu(L"AudioKit: Auto-Mark Drum Hits", &saudio::menu_auto_mark_drums);
            if (ver >= saudio::kVerUserDataAndSection) host->register_edit_menu(L"AudioKit: Add Beat Midpoints to Selection", &saudio::menu_auto_add_beat_midpoints);
        }
        if (host->register_object_menu) {
            host->register_object_menu(L"AudioKit\\Auto-Detect BPM & Set Grid", &saudio::menu_auto_detect_bpm_grid);
            if (ver >= saudio::kVerMarkFrame) host->register_object_menu(L"AudioKit\\Auto-Mark Beats on Timeline", &saudio::menu_auto_mark_beats);
            if (ver >= saudio::kVerMarkFrame) host->register_object_menu(L"AudioKit\\Auto-Mark Drum Hits", &saudio::menu_auto_mark_drums);
            if (ver >= saudio::kVerUserDataAndSection) host->register_object_menu(L"AudioKit\\Add Beat Midpoints to Selection", &saudio::menu_auto_add_beat_midpoints);
            if (ver >= saudio::kVerMarkFrame) host->register_object_menu(L"AudioKit\\Mark Kick Hits", &saudio::menu_auto_mark_kick);
            if (ver >= saudio::kVerMarkFrame) host->register_object_menu(L"AudioKit\\Mark Snare Hits", &saudio::menu_auto_mark_snare);
            if (ver >= saudio::kVerMarkFrame) host->register_object_menu(L"AudioKit\\Mark Hi-Hat Hits", &saudio::menu_auto_mark_hat);
            if (ver >= saudio::kVerUserDataAndSection) host->register_object_menu(L"AudioKit\\Add Kick Midpoints", &saudio::menu_auto_add_kick_midpoints);
            if (ver >= saudio::kVerUserDataAndSection) host->register_object_menu(L"AudioKit\\Add Snare Midpoints", &saudio::menu_auto_add_snare_midpoints);
            if (ver >= saudio::kVerUserDataAndSection) host->register_object_menu(L"AudioKit\\Add Hi-Hat Midpoints", &saudio::menu_auto_add_hat_midpoints);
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
