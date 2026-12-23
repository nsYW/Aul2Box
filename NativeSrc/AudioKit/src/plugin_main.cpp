#include "common_audio.hpp"
#include "timeline_automator.hpp"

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
extern SCRIPT_MODULE_TABLE g_audio_mod_table;
extern void clear_fallback_filter_states() noexcept;

static COMMON_PLUGIN_TABLE g_common_table = {
    L"AudioKit DSP & AMV Automator",
    L"AudioKit Native Audio DSP Suite (EQ/LR4 Dynamics/LUFS/Hadamard FDN/WSOLA), 1-Click Beat/BPM Automator & Undo-Safe soundregister Bridge v1.0.0"
};

static void on_clear_cache(EDIT_SECTION* ) {
    try {
        clear_mir_cache();
        log_info(L"AudioKit: MIR beat/onset analysis cache cleared");
    } catch (...) {
    }
}

}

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
        saudio::log_info(L"AudioKit DSP Suite & AMV Timeline Automator v1.0.0 initialized");
        return true;
    } catch (...) {
        return false;
    }
}

extern "C" void UninitializePlugin() {
    try {
        saudio::shutdown_ui_marshaler();
        saudio::clear_mir_cache();
        saudio::clear_fallback_filter_states();
        saudio::g_edit_handle = nullptr;
    } catch (...) {
    }
}

extern "C" void RegisterPlugin(HOST_APP_TABLE* host) {
    try {
        if (!host) return;
        const DWORD ver = saudio::g_host_ver.load(std::memory_order_relaxed);

        if (host->set_plugin_information) {
            host->set_plugin_information(saudio::g_common_table.information);
        }

        // 2. Acquire EDIT_HANDLE (never call edit ops inside RegisterPlugin!)
        if (host->create_edit_handle) {
            saudio::g_edit_handle = host->create_edit_handle();
        }

        // 3. Create hidden HWND_MESSAGE on UI main thread for deadlock-free soundregister marshaling
        saudio::init_ui_marshaler();

        const int base_flag = FILTER_PLUGIN_TABLE::FLAG_AUDIO
                            | ((ver >= saudio::kVerUserDataSafe) ? FILTER_PLUGIN_TABLE::FLAG_USERDATA : 0);
        saudio::g_filter_eq.flag          = base_flag;
        saudio::g_filter_dynamics.flag    = base_flag;
        saudio::g_filter_reverb.flag      = base_flag;
        saudio::g_filter_pitch_vocal.flag = base_flag;

        if (host->register_filter_plugin) {
            host->register_filter_plugin(&saudio::g_filter_eq);
            host->register_filter_plugin(&saudio::g_filter_dynamics);
            host->register_filter_plugin(&saudio::g_filter_reverb);
            host->register_filter_plugin(&saudio::g_filter_pitch_vocal);
        }

        if (host->register_edit_menu) {
            host->register_edit_menu(L"AudioKit: Auto-Detect BPM & Set Grid",                 &saudio::menu_auto_detect_bpm_grid);
            host->register_edit_menu(L"AudioKit: Auto-Mark Beats on Timeline",                 &saudio::menu_auto_mark_beats);
            host->register_edit_menu(L"AudioKit: Auto-Mark Kick/Snare Onsets",                 &saudio::menu_auto_mark_kick_snare_onsets);
            host->register_edit_menu(L"AudioKit: Auto-Split/Midpoint Selected Object on Beats",&saudio::menu_auto_split_selected_on_beats);
        }
        if (host->register_object_menu) {
            host->register_object_menu(L"AudioKit\\Auto-Detect BPM & Set Grid",                 &saudio::menu_auto_detect_bpm_grid);
            host->register_object_menu(L"AudioKit\\Auto-Mark Beats on Timeline",                 &saudio::menu_auto_mark_beats);
            host->register_object_menu(L"AudioKit\\Auto-Mark Kick/Snare Onsets",                 &saudio::menu_auto_mark_kick_snare_onsets);
            host->register_object_menu(L"AudioKit\\Auto-Split/Midpoint Selected Object on Beats",&saudio::menu_auto_split_selected_on_beats);
        }

        if (ver >= saudio::kVerScriptModuleName && host->register_script_module_name) {
            host->register_script_module_name(&saudio::g_audio_mod_table, L"AudioKit_Bridge");
        } else if (host->register_script_module) {
            host->register_script_module(&saudio::g_audio_mod_table);
        }

        if (host->register_clear_cache_handler) {
            host->register_clear_cache_handler(&saudio::on_clear_cache);
        }

        saudio::log_info(L"AudioKit: Registered 4 Audio DSP filters, 4 AMV Edit Menus, and AudioKit_Bridge module");
    } catch (...) {
        saudio::log_error(L"AudioKit: RegisterPlugin threw an unexpected exception");
    }
}
