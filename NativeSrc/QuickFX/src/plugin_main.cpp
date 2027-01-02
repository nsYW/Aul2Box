#include "control_center.hpp"
#include "indexer.hpp"
#include "pinyin_fuzzy.hpp"
#include "popup_ui.hpp"
#include "../../PublicSDK/aul2box_control.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <config2.h>
#include <logger2.h>
#include <plugin2.h>

#include <atomic>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

namespace qfx {

namespace {

constexpr DWORD kMinHostVersion     = 2003500; // AviUtl2 v2.00 beta35+
constexpr DWORD kVerEventListener   = 2011000;

std::atomic<DWORD> g_host_ver{ 0 };
LOG_HANDLE*        g_logger       = nullptr;
CONFIG_HANDLE*     g_config       = nullptr;
EDIT_HANDLE*       g_edit         = nullptr;
HMODULE            g_dll_module   = nullptr;
HHOOK              g_kbd_hook     = nullptr;

// Explicit heap-managed singletons (NEVER destroyed inside DllMain!)
CatalogIndex*        g_catalog      = nullptr;
QuickFxPopup*        g_popup        = nullptr;
QuickFxPopup*        g_dock         = nullptr;
ControlCenterWindow* g_ctrl_center  = nullptr;

// Live settings (reloaded hot via Aul2Box_PluginControl)
std::atomic<bool>   g_qfx_enabled{ true };
std::atomic<bool>   g_qfx_hotkey_enabled{ true };
std::atomic<bool>   g_qfx_show_hidden{ false };
std::atomic<size_t> g_catalog_item_count{ 0 };
std::mutex          g_singleton_mtx;

void reload_quickfx_settings() noexcept {
    const bool enabled = aul2box_ctrl::read_setting(aul2box_ctrl::kPluginQuickFX, 0) != 0;
    g_qfx_enabled.store(enabled, std::memory_order_relaxed);
    g_qfx_hotkey_enabled.store(aul2box_ctrl::read_setting(aul2box_ctrl::kPluginQuickFX, 1) != 0, std::memory_order_relaxed);
    const bool hidden = aul2box_ctrl::read_setting(aul2box_ctrl::kPluginQuickFX, 3) != 0;
    const bool changed = g_qfx_show_hidden.exchange(hidden, std::memory_order_relaxed) != hidden;
    const auto mode = aul2box_ctrl::read_setting(aul2box_ctrl::kPluginQuickFX, 2);
    const auto cap = aul2box_ctrl::read_setting(aul2box_ctrl::kPluginQuickFX, 4);
    for (QuickFxPopup* target : { g_popup, g_dock }) {
        if (target && target->hwnd()) {
            PostMessageW(target->hwnd(), WM_QFX_SEARCH_OPTIONS, static_cast<WPARAM>(mode), enabled ? cap : 0);
            if (changed) PostMessageW(target->hwnd(), WM_QFX_MARK_DIRTY, 0, 0);
        }
    }
}

// Pending save-preset snapshot captured inside EDIT_SECTION and consumed on UI thread
struct PendingSaveSnapshot {
    std::mutex   mtx;
    std::string  alias_utf8;
    std::wstring suggested_name;
    bool         has_data = false;
};
PendingSaveSnapshot* g_pending_save = nullptr;

COMMON_PLUGIN_TABLE g_common_table = {
    L"QuickFX \u6781\u901F\u641C\u7D22",
    L"Aul2Box QuickFX \u2014 AE FX Console-style Effect & .object Preset Launcher v1.0.0"
};

void log_info(LPCWSTR msg) noexcept {
    if (g_logger && g_logger->info && msg) {
        g_logger->info(g_logger, msg);
    }
}

void log_warn(LPCWSTR msg) noexcept {
    if (g_logger && g_logger->warn && msg) {
        g_logger->warn(g_logger, msg);
    }
}

std::wstring get_dll_path() {
    if (!g_dll_module) return {};
    wchar_t buf[MAX_PATH * 4] = {};
    const DWORD len = GetModuleFileNameW(g_dll_module, buf, static_cast<DWORD>(std::size(buf)));
    if (len == 0 || len >= std::size(buf)) return {};
    return std::wstring(buf, len);
}

std::vector<std::filesystem::path> current_data_roots() {
    const std::wstring cfg_path = (g_config && g_config->app_data_path)
        ? std::wstring(g_config->app_data_path)
        : std::wstring();
    return CatalogIndex::resolve_data_roots(cfg_path, get_dll_path());
}

std::wstring query_live_language_override() {
    if (g_config && g_config->get_language_text) {
        LPCWSTR code = g_config->get_language_text(g_config, L"Aul2Box.QuickFX", L"ActiveLangCode");
        if (code && code[0] && wcscmp(code, L"ActiveLangCode") != 0) {
            return std::wstring(code);
        }
    }
    return {};
}

void refresh_catalog_now() {
    if (!g_catalog) return;
    const auto roots = current_data_roots();
    const std::wstring lang_override = query_live_language_override();
    g_catalog->rebuild(roots, g_edit, lang_override, g_qfx_show_hidden.load(std::memory_order_relaxed));

    const auto& st = g_catalog->stats();
    g_catalog_item_count.store(st.total_items, std::memory_order_relaxed);
    wchar_t buf[256] = {};
    swprintf_s(
        buf,
        L"QuickFX: indexed %zu items (%zu filters, %zu objects, %zu plugins, %zu presets, %zu hidden skipped) in %.1f ms",
        st.total_items, st.filter_count, st.object_count, st.plugin_count,
        st.preset_count, st.hidden_skipped, st.scan_ms);
    log_info(buf);
}

// Apply a chosen CatalogItem inside an AviUtl2 EDIT_SECTION
struct ApplyPayload {
    CatalogItem item;
    std::string preset_bytes;
};

void apply_in_edit_section(void* param, EDIT_SECTION* edit) {
    if (!param || !edit) return;
    auto* payload = static_cast<ApplyPayload*>(param);
    const CatalogItem& item = payload->item;

    const int layer = edit->info ? edit->info->layer : 0;
    const int frame = edit->info ? edit->info->frame : 0;

    if (item.kind == ItemKind::PresetObject) {
        if (payload->preset_bytes.empty() || !edit->create_object_from_alias) return;
        OBJECT_HANDLE created = edit->create_object_from_alias(
            payload->preset_bytes.c_str(), layer, frame, 0);
        if (created && edit->set_focus_object) {
            edit->set_focus_object(created);
        }
        return;
    }

    if (item.kind == ItemKind::CustomObject || item.kind == ItemKind::Scene || item.is_input_object) {
        if (!edit->create_object) return;
        OBJECT_HANDLE created = edit->create_object(item.effect_name.c_str(), layer, frame, 0);
        if (created && edit->set_focus_object) {
            edit->set_focus_object(created);
        }
        return;
    }

    if (item.kind == ItemKind::Camera) {
        if (item.effect_name == L"\u30AB\u30E1\u30E9\u5236\u5FA1") { // カメラ制御
            if (edit->create_object) {
                OBJECT_HANDLE created = edit->create_object(item.effect_name.c_str(), layer, frame, 0);
                if (created && edit->set_focus_object) edit->set_focus_object(created);
            }
            return;
        }
        OBJECT_HANDLE obj = edit->get_focus_object ? edit->get_focus_object() : nullptr;
        if (!obj && edit->get_selected_object_num && edit->get_selected_object && edit->get_selected_object_num() > 0) {
            obj = edit->get_selected_object(0);
        }
        if (obj && edit->create_effect) {
            if (edit->create_effect(obj, item.effect_name.c_str()) != nullptr) {
                return;
            }
        }
        // Fallback: create カメラ制御 and attach the camera effect
        if (edit->create_object && edit->create_effect) {
            OBJECT_HANDLE cam = edit->create_object(L"\u30AB\u30E1\u30E9\u5236\u5FA1", layer, frame, 0);
            if (cam) {
                edit->create_effect(cam, item.effect_name.c_str());
                if (edit->set_focus_object) edit->set_focus_object(cam);
            }
        }
        return;
    }

    // FilterEffect / NativePlugin (non-input)
    OBJECT_HANDLE obj = edit->get_focus_object ? edit->get_focus_object() : nullptr;
    if (!obj && edit->get_selected_object_num && edit->get_selected_object && edit->get_selected_object_num() > 0) {
        obj = edit->get_selected_object(0);
    }

    if (obj && edit->create_effect) {
        edit->create_effect(obj, item.effect_name.c_str());
        return;
    }

    // If no object is currently focused, create an adjustment Filter Object and attach the filter
    if (edit->create_object && edit->create_effect) {
        OBJECT_HANDLE flt = edit->create_object(
            L"\u30D5\u30A3\u30EB\u30BF\u30AA\u30D6\u30B8\u30A7\u30AF\u30C8", layer, frame, 0); // フィルタオブジェクト
        if (flt) {
            edit->create_effect(flt, item.effect_name.c_str());
            if (edit->set_focus_object) edit->set_focus_object(flt);
        }
    }
}

void on_apply_item(const CatalogItem& item) {
    if (!g_edit || !g_edit->call_edit_section_param) return;

    ApplyPayload payload;
    payload.item = item;
    if (item.kind == ItemKind::PresetObject) {
        if (!CatalogIndex::read_utf8_file(item.file_path, payload.preset_bytes) ||
            payload.preset_bytes.empty() ||
            payload.preset_bytes.find('\0') != std::string::npos) {
            log_warn(L"QuickFX: failed to read valid .object preset file");
            return;
        }
    }

    g_edit->call_edit_section_param(&payload, &apply_in_edit_section);
}

// Deferred UI handler invoked on the UI thread after EDIT_SECTION unlocks
void process_pending_save_request() {
    if (!g_pending_save || !g_popup) return;

    std::string alias;
    std::wstring suggested;
    {
        std::lock_guard<std::mutex> lk(g_pending_save->mtx);
        if (!g_pending_save->has_data) return;
        alias = std::move(g_pending_save->alias_utf8);
        suggested = std::move(g_pending_save->suggested_name);
        g_pending_save->has_data = false;
    }

    g_popup->prompt_save_preset(suggested, [&](const std::wstring& preset_name, std::wstring& out_saved) -> bool {
        const auto roots = current_data_roots();
        const std::filesystem::path save_root = !roots.empty()
            ? roots.front()
            : std::filesystem::path(L"C:\\ProgramData\\aviutl2");

        std::filesystem::path saved_path;
        if (!CatalogIndex::save_object_alias_file(save_root, preset_name, alias, saved_path)) {
            log_warn(L"QuickFX: failed to write .object preset file");
            return false;
        }
        out_saved = saved_path.wstring();
        if (g_popup && g_popup->hwnd()) PostMessageW(g_popup->hwnd(), WM_QFX_MARK_DIRTY, 0, 0);
        if (g_dock && g_dock->hwnd())   PostMessageW(g_dock->hwnd(),  WM_QFX_MARK_DIRTY, 0, 0);
        const std::wstring msg = L"QuickFX: saved preset -> " + out_saved;
        log_info(msg.c_str());
        return true;
    });
}

// Menu callbacks (safe across all AviUtl2 beta35+ versions: never block inside EDIT_SECTION!)
void on_menu_open_quickfx(EDIT_SECTION*) {
    if (!g_qfx_enabled.load(std::memory_order_relaxed)) return;
    if (g_popup && g_popup->hwnd()) {
        PostMessageW(g_popup->hwnd(), WM_QFX_TOGGLE_POPUP, 0, 0);
    }
}

void on_menu_open_control_center(EDIT_SECTION*) {
    if (g_ctrl_center) {
        HWND host_hwnd = (g_edit && g_edit->get_host_app_window) ? g_edit->get_host_app_window() : nullptr;
        g_ctrl_center->post_show(aul2box_ctrl::kPluginOverview, host_hwnd);
    }
}

void on_config_open_control_center(HWND hwnd, HINSTANCE) {
    if (g_ctrl_center) {
        g_ctrl_center->post_show(aul2box_ctrl::kPluginOverview, hwnd);
    }
}

void on_menu_save_preset(EDIT_SECTION* edit) {
    if (!edit || !edit->get_focus_object || !edit->get_object_alias || !g_pending_save || !g_popup) {
        return;
    }

    OBJECT_HANDLE obj = edit->get_focus_object();
    if (!obj && edit->get_selected_object_num && edit->get_selected_object && edit->get_selected_object_num() > 0) {
        obj = edit->get_selected_object(0);
    }
    if (!obj) {
        log_warn(L"QuickFX: no focused object to save as .object preset");
        return;
    }

    LPCSTR borrowed = edit->get_object_alias(obj);
    if (!borrowed || !borrowed[0]) {
        log_warn(L"QuickFX: get_object_alias returned empty data");
        return;
    }

    // get_object_name/get_effect_name may reuse this thread's SDK buffer.
    std::string alias(borrowed);
    std::wstring suggested;
    if (edit->get_object_name) {
        LPCWSTR obj_name = edit->get_object_name(obj);
        if (obj_name && obj_name[0]) {
            suggested = obj_name;
        }
    }
    if (suggested.empty() && edit->find_effect && edit->get_effect_name) {
        EFFECT_HANDLE eff = edit->find_effect(obj, nullptr);
        if (eff) {
            LPCWSTR eff_name = edit->get_effect_name(eff);
            if (eff_name && eff_name[0]) {
                suggested = eff_name;
            }
        }
    }
    if (suggested.empty()) {
        suggested = L"Aul2Box_Preset";
    }

    {
        std::lock_guard<std::mutex> lk(g_pending_save->mtx);
        g_pending_save->alias_utf8     = std::move(alias);
        g_pending_save->suggested_name = std::move(suggested);
        g_pending_save->has_data       = true;
    }

    // Post asynchronously to the UI thread (SetTimer fails if called from an EDIT_SECTION worker thread!)
    if (g_popup->hwnd()) {
        PostMessageW(g_popup->hwnd(), WM_QFX_SAVE_PRESET, 0, 0);
    }
}

void on_event_reload_language(void*) {
    if (g_popup) g_popup->post_reload_language();
    if (g_dock)  g_dock->post_reload_language();
    if (g_ctrl_center) {
        g_ctrl_center->post_reload_language();
    }
}

// Strictly process-local / UI-thread-local WH_KEYBOARD hook (NEVER a global DLL hook!)
LRESULT CALLBACK local_keyboard_hook_proc(int code, WPARAM wp, LPARAM lp) {
    if (code == HC_ACTION && g_popup && g_popup->hwnd()
        && g_qfx_enabled.load(std::memory_order_relaxed)
        && g_qfx_hotkey_enabled.load(std::memory_order_relaxed)) {
        const bool is_key_down = (lp & 0x80000000) == 0;
        const bool is_repeat   = (lp & 0x40000000) != 0;

        if (is_key_down && !is_repeat) {
            HWND fg = GetForegroundWindow();
            DWORD fg_pid = 0;
            if (fg) GetWindowThreadProcessId(fg, &fg_pid);

            if (fg_pid == GetCurrentProcessId()) {
                const bool ctrl  = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
                const bool shift = (GetKeyState(VK_SHIFT)   & 0x8000) != 0;
                const bool alt   = (GetKeyState(VK_MENU)    & 0x8000) != 0;

                const bool is_ctrl_shift_space = (wp == VK_SPACE && ctrl && shift && !alt);
                const bool is_alt_q            = (wp == 'Q' && alt && !ctrl && !shift);

                if (is_ctrl_shift_space || is_alt_q) {
                    PostMessageW(g_popup->hwnd(), WM_QFX_TOGGLE_POPUP, 0, 0);
                    return 1;
                }
            }
        }
    }
    return CallNextHookEx(g_kbd_hook, code, wp, lp);
}

void ensure_singletons() {
    std::lock_guard<std::mutex> lk(g_singleton_mtx);
    if (!g_catalog)      g_catalog      = new CatalogIndex();
    if (!g_popup)        g_popup        = new QuickFxPopup();
    if (!g_dock)         g_dock         = new QuickFxPopup();
    if (!g_ctrl_center)  g_ctrl_center  = new ControlCenterWindow();
    if (!g_pending_save) g_pending_save = new PendingSaveSnapshot();
}

} // namespace

} // namespace qfx

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        qfx::g_dll_module = hModule;
        DisableThreadLibraryCalls(hModule);
    }
    return TRUE;
}

extern "C" DWORD RequiredVersion() {
    return qfx::kMinHostVersion;
}

extern "C" COMMON_PLUGIN_TABLE* GetCommonPluginTable(void) {
    return &qfx::g_common_table;
}

extern "C" void InitializeLogger(LOG_HANDLE* logger) {
    qfx::g_logger = logger;
}

extern "C" void InitializeConfig(CONFIG_HANDLE* config) {
    qfx::g_config = config;
    if (config && config->app_data_path) {
        aul2box_ctrl::set_app_data_path(config->app_data_path);
    }
    qfx::reload_quickfx_settings();
    if (qfx::g_popup)       qfx::g_popup->set_config(config);
    if (qfx::g_dock)        qfx::g_dock->set_config(config);
    if (qfx::g_ctrl_center) {
        qfx::g_ctrl_center->set_config(config);
    }
}

extern "C" bool Aul2Box_OpenControlCenter(int plugin_index, HWND parent_hwnd) {
    try {
        qfx::ensure_singletons();
        if (!qfx::g_ctrl_center) return false;
        HWND owner = parent_hwnd;
        if (!owner && qfx::g_edit && qfx::g_edit->get_host_app_window) {
            owner = qfx::g_edit->get_host_app_window();
        }
        // Always post asynchronously to the UI thread that owns ControlCenterWindow!
        // Calling show()/SetWindowTextW()/DestroyWindow() synchronously from an EDIT_SECTION
        // worker thread or RELOAD_LANGUAGE callback deadlocks against the host UI thread.
        if (qfx::g_ctrl_center->hwnd()) {
            return qfx::g_ctrl_center->post_show(plugin_index, owner);
        }
        // Never create a top-level Win32 window on a background worker thread without a message pump.
        if (owner && IsWindow(owner) && GetWindowThreadProcessId(owner, nullptr) != GetCurrentThreadId()) {
            return false;
        }
        if (!qfx::g_ctrl_center->init(qfx::g_dll_module, qfx::g_config)) return false;
        return qfx::g_ctrl_center->post_show(plugin_index, owner);
    } catch (...) {
        return false;
    }
}

extern "C" bool Aul2Box_PluginControl(int cmd, int arg, wchar_t* out_buf, int out_cap) {
    try {
        switch (cmd) {
        case aul2box_ctrl::kCtrlGetStatus: {
            const bool en = qfx::g_qfx_enabled.load(std::memory_order_relaxed);
            const bool hk = qfx::g_qfx_hotkey_enabled.load(std::memory_order_relaxed);
            const size_t n = qfx::g_catalog_item_count.load(std::memory_order_relaxed);
            wchar_t buf[160] = {};
            swprintf_s(buf, L"%s | %s | %zu items",
                       en ? L"Active" : L"Disabled",
                       hk ? L"Hotkey ON" : L"Hotkey OFF",
                       n);
            aul2box_ctrl::write_status_str(out_buf, out_cap, buf);
            return true;
        }
        case aul2box_ctrl::kCtrlReloadSettings:
            qfx::reload_quickfx_settings();
            aul2box_ctrl::write_status_str(out_buf, out_cap, L"QuickFX settings reloaded");
            return true;
        case aul2box_ctrl::kCtrlEvictCache:
            if (!qfx::g_popup || !qfx::g_popup->hwnd() ||
                !PostMessageW(qfx::g_popup->hwnd(), qfx::WM_QFX_MARK_DIRTY, 1, 0)) return false;
            if (qfx::g_dock && qfx::g_dock->hwnd()) {
                PostMessageW(qfx::g_dock->hwnd(), qfx::WM_QFX_MARK_DIRTY, 0, 0);
            }
            aul2box_ctrl::write_status_str(out_buf, out_cap, L"QuickFX catalog refresh queued");
            return true;
        case aul2box_ctrl::kCtrlOpenUI:
            if (qfx::g_qfx_enabled.load(std::memory_order_relaxed) && qfx::g_popup && qfx::g_popup->hwnd()) {
                PostMessageW(qfx::g_popup->hwnd(), qfx::WM_QFX_TOGGLE_POPUP, 0, 0);
                aul2box_ctrl::write_status_str(out_buf, out_cap, L"QuickFX search toggled");
                return true;
            }
            return false;
        case aul2box_ctrl::kCtrlSetEnabled:
            if (!aul2box_ctrl::write_setting(aul2box_ctrl::kPluginQuickFX, 0, arg ? 1 : 0)) return false;
            qfx::reload_quickfx_settings();
            return true;
        default:
            return false;
        }
    } catch (...) {
        return false;
    }
}

extern "C" bool InitializePlugin(DWORD version) {
    try {
        qfx::g_host_ver.store(version, std::memory_order_relaxed);
        qfx::ensure_singletons();
        qfx::log_info(L"QuickFX: initialized (Ctrl+Shift+Space / Alt+Q)");
        return true;
    } catch (...) {
        return false;
    }
}

extern "C" void UninitializePlugin() {
    try {
        if (qfx::g_kbd_hook) {
            UnhookWindowsHookEx(qfx::g_kbd_hook);
            qfx::g_kbd_hook = nullptr;
        }
        if (qfx::g_ctrl_center) {
            qfx::g_ctrl_center->destroy();
            delete qfx::g_ctrl_center;
            qfx::g_ctrl_center = nullptr;
        }
        if (qfx::g_dock) {
            qfx::g_dock->shutdown();
            delete qfx::g_dock;
            qfx::g_dock = nullptr;
        }
        if (qfx::g_popup) {
            qfx::g_popup->shutdown();
            delete qfx::g_popup;
            qfx::g_popup = nullptr;
        }
        if (qfx::g_catalog) {
            delete qfx::g_catalog;
            qfx::g_catalog = nullptr;
        }
        if (qfx::g_pending_save) {
            delete qfx::g_pending_save;
            qfx::g_pending_save = nullptr;
        }
        qfx::g_catalog_item_count.store(0, std::memory_order_relaxed);
        qfx::g_edit = nullptr;
        qfx::g_config = nullptr;
        qfx::g_logger = nullptr;
    } catch (...) {
    }
}

extern "C" void RegisterPlugin(HOST_APP_TABLE* host) {
    try {
        if (!host) return;
        qfx::ensure_singletons();

        const DWORD ver = qfx::g_host_ver.load(std::memory_order_relaxed);

        if (host->set_plugin_information) {
            host->set_plugin_information(qfx::g_common_table.information);
        }

        if (host->create_edit_handle) {
            qfx::g_edit = host->create_edit_handle();
        }

        HWND host_hwnd = nullptr;
        if (qfx::g_edit && qfx::g_edit->get_host_app_window) {
            host_hwnd = qfx::g_edit->get_host_app_window();
        }

        if (qfx::g_popup) {
            qfx::g_popup->set_actions(qfx::g_edit,ver);
            qfx::g_popup->set_save_request_handler(&qfx::process_pending_save_request);
            qfx::g_popup->initialize(
                qfx::g_dll_module,
                host_hwnd,
                qfx::g_catalog,
                &qfx::on_apply_item,
                &qfx::refresh_catalog_now,
                qfx::g_config);
        }

        if (qfx::g_dock) {
            qfx::g_dock->set_actions(qfx::g_edit,ver);
            if (qfx::g_dock->initialize_docked(
                    qfx::g_dll_module,
                    host_hwnd,
                    qfx::g_catalog,
                    &qfx::on_apply_item,
                    &qfx::refresh_catalog_now,
                    qfx::g_config) &&
                host->register_window_client && qfx::g_dock->hwnd()) {
                host->register_window_client(L"Aul2Box QuickFX", qfx::g_dock->hwnd());
            }
        }
        qfx::reload_quickfx_settings();

        if (qfx::g_ctrl_center) {
            qfx::g_ctrl_center->init(qfx::g_dll_module, qfx::g_config);
        }

        // Register unified top-bar Edit -> Aul2Box submenu & Config -> Aul2Box Control Center
        constexpr LPCWSTR kMenuCtrlCenter  = L"Aul2Box\\Control Center";
        constexpr LPCWSTR kMenuQuickFx     = L"Aul2Box\\QuickFX \u6781\u901F\u641C\u7D22 (\u6548\u679C\u4E0E\u9884\u8BBE)";
        constexpr LPCWSTR kMenuSaveObj     = L"Aul2Box\\\u4FDD\u5B58\u5F53\u524D\u7269\u4EF6\u4E3A\u9884\u8BBE (.object)";

        if (host->register_edit_menu) {
            host->register_edit_menu(kMenuCtrlCenter,  &qfx::on_menu_open_control_center);
            host->register_edit_menu(kMenuQuickFx,     &qfx::on_menu_open_quickfx);
            host->register_edit_menu(kMenuSaveObj,     &qfx::on_menu_save_preset);
        }
        if (host->register_config_menu) {
            host->register_config_menu(L"Aul2Box Control Center", &qfx::on_config_open_control_center);
        }
        if (host->register_object_menu) {
            host->register_object_menu(kMenuQuickFx, &qfx::on_menu_open_quickfx);
            host->register_object_menu(kMenuSaveObj, &qfx::on_menu_save_preset);
        }
        if (host->register_layer_menu) {
            host->register_layer_menu(kMenuQuickFx, &qfx::on_menu_open_quickfx);
        }

        // Listen for language reload so QuickFX re-parses .aul2 on next open
        if (ver >= qfx::kVerEventListener && host->register_event_listener) {
            host->register_event_listener(EVENT_TYPE::RELOAD_LANGUAGE, nullptr, &qfx::on_event_reload_language);
        }

        // Install thread-local WH_KEYBOARD hook on the AviUtl2 UI thread (never global!)
        if (!qfx::g_kbd_hook) {
            const DWORD ui_tid = (host_hwnd && IsWindow(host_hwnd))
                ? GetWindowThreadProcessId(host_hwnd, nullptr)
                : GetCurrentThreadId();
            if (ui_tid != 0) {
                qfx::g_kbd_hook = SetWindowsHookExW(
                    WH_KEYBOARD, &qfx::local_keyboard_hook_proc, nullptr, ui_tid);
            }
        }

        qfx::log_info(L"QuickFX: registered menus and local keyboard hook (Ctrl+Shift+Space / Alt+Q)");
    } catch (...) {
        qfx::log_warn(L"QuickFX: RegisterPlugin encountered an unexpected exception");
    }
}
