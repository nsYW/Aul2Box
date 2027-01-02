#include "timeline_automator.hpp"

#include <charconv>
#include <map>

namespace saudio {

namespace {

constexpr wchar_t kMsgWindowClass[] = L"AudioKitMsgMarshalerWndClass";

struct SoundRegisterReq {
    uint64_t     id     = 0;
    std::wstring wpath;
    int          layer  = -1;
    int          frame  = -1;
    int          length = 0;
};

std::mutex                   g_sr_mtx;
std::deque<SoundRegisterReq> g_sr_queue;
uint64_t                     g_sr_next_id = 0;
HWND                         g_msg_hwnd = nullptr;
ATOM                         g_msg_atom = 0;
std::atomic<PostMessageFn>   g_post_msg_fn{ &PostMessageW };

void apply_soundregister_edit_cb(void* param, EDIT_SECTION* edit) {
    try {
        if (!param || !edit || !edit->create_object_from_media_file) return;
        const auto* req = static_cast<const SoundRegisterReq*>(param);
        if (req->wpath.empty()) return;

        int layer = req->layer;
        int frame = req->frame;
        if (layer < 0) {
            layer = (edit->info && edit->info->layer >= 0) ? (edit->info->layer + 1) : 0;
        }
        if (frame < 0) {
            frame = (edit->info && edit->info->frame >= 0) ? edit->info->frame : 0;
        }
        const int length = std::max(0, req->length);

        OBJECT_HANDLE created = edit->create_object_from_media_file(req->wpath.c_str(), layer, frame, length);
        if (created) {
            g_soundreg_applied.fetch_add(1, std::memory_order_relaxed);
            log_info(L"AudioKit: soundregister created audio object on timeline (Undo-safe)");
        } else {
            log_warn(L"AudioKit: soundregister create_object_from_media_file returned nullptr (overlap or unsupported media)");
        }
    } catch (...) {
    }
}

void drain_soundregister_queue_on_ui_thread() noexcept {
    try {
        for (;;) {
            SoundRegisterReq req;
            {
                std::lock_guard<std::mutex> lk(g_sr_mtx);
                if (g_sr_queue.empty()) break;
                req = std::move(g_sr_queue.front());
                g_sr_queue.pop_front();
            }
            if (g_edit_handle && g_edit_handle->call_edit_section_param) {
                g_edit_handle->call_edit_section_param(&req, &apply_soundregister_edit_cb);
            }
        }
    } catch (...) {
    }
}

LRESULT CALLBACK msg_wnd_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    try {
        if (msg == WM_AUDIOKIT_SOUNDREGISTER) {
            drain_soundregister_queue_on_ui_thread();
            return 0;
        }
        if (msg == WM_APP + 2) {
            DestroyWindow(hwnd);
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    } catch (...) {
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

struct FoundAudioSource {
    OBJECT_LAYER_FRAME lf{};
    std::wstring path;
    int track = 0;
    double offset = 0.0;  // seconds in the media file
    double speed = 1.0;
    bool video = false;
};

bool read_number(const std::string& text, double& value) {
    if (text.empty()) return true;
    auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    return result.ec == std::errc{} && result.ptr == text.data() + text.size() && std::isfinite(value);
}

// AviUtl2 stores a two-point playback range in seconds as
// "from,to,再生範囲,0". Only this linear form has a constant media clock.
bool read_clock(const std::string& position, const std::string& speed, double fps, FoundAudioSource& src) {
    double percent = 100.0;
    if (!read_number(speed, percent)) return false;
    src.speed = percent * .01;
    if (const auto comma = position.find(','); comma != std::string::npos) {
        const auto marker = position.find(",再生範囲,", comma + 1);
        double end = 0;
        if (marker == std::string::npos || marker <= comma + 1 || comma == 0 ||
            src.lf.start == src.lf.end || position.find('|') != std::string::npos ||
            !read_number(position.substr(0, comma), src.offset) ||
            !read_number(position.substr(comma + 1, marker - comma - 1), end)) return false;
        src.speed = (end - src.offset) * fps / (src.lf.end - src.lf.start);
    } else if (!read_number(position, src.offset)) {
        return false;
    }
    return std::isfinite(src.speed) && src.speed != 0 && std::isfinite(1.0 / src.speed);
}

bool extract_source(EDIT_SECTION* edit, OBJECT_HANDLE obj, FoundAudioSource& src) {
    // Only media effects own a playback clock. A file picker on an image,
    // a LUT or a reverb effect must not prevent locating the soundtrack.
    if (!obj) return false;
    const DWORD ver = g_host_ver.load(std::memory_order_relaxed);
    constexpr LPCWSTR names[] = { L"音声ファイル", L"Audio File", L"動画ファイル", L"Video File" };
    std::array<EFFECT_HANDLE, std::size(names)> media{};
    if (ver >= kVerBpmAndParamType && edit->get_effect_item_value && !edit->find_effect &&
        edit->get_effect_list && edit->get_effect_name) {
        EFFECT_HANDLE effects[64]{};
        const int count = std::min(64, edit->get_effect_list(obj, effects, 64));
        for (int n = 0; n < count; ++n) {
            auto name = effects[n] ? edit->get_effect_name(effects[n]) : nullptr;
            if (!name) continue;
            for (size_t i = 0; i < std::size(names); ++i) {
                if (!std::wcscmp(name, names[i])) media[i] = effects[n];
            }
        }
    }
    for (size_t i = 0; i < std::size(names); ++i) {
        const auto name = names[i];
        EFFECT_HANDLE effect = media[i];
        if (ver >= kVerBpmAndParamType && edit->find_effect && edit->get_effect_item_value) {
            effect = edit->find_effect(obj, name);
        }
        if (effect && edit->get_effect_enable && !edit->get_effect_enable(effect)) continue;
        auto value = [&](LPCWSTR key) -> std::string {
            // The SDK invalidates the previous string on the next query.
            LPCSTR raw = effect ? edit->get_effect_item_value(effect, key) :
                (edit->get_object_item_value ? edit->get_object_item_value(obj, name, key) : nullptr);
            return raw ? raw : "";
        };
        const std::string path = value(L"ファイル");
        if (path.empty()) continue;

        src = {};
        src.lf = edit->get_object_layer_frame(obj);
        src.video = i >= 2;
        src.path = utf8_to_wide(path.c_str());
        if (src.lf.start < 0 || src.lf.end < src.lf.start || src.path.empty()) return false;
        double track = 1.0;
        const double fps = static_cast<double>(edit->info->rate) / edit->info->scale;
        if (!read_clock(value(L"再生位置"), value(L"再生速度"), fps, src) ||
            !read_number(value(L"トラック"), track) ||
            track < 0 || track > INT_MAX || std::trunc(track) != track) {
            log_warn(L"AudioKit: Select media with a constant playback rate");
            return false;
        }
        src.track = std::max(0, static_cast<int>(track) - 1);
        return true;
    }
    return false;
}

OBJECT_HANDLE selected_object(EDIT_SECTION* edit) {
    if (edit->get_focus_object) {
        if (OBJECT_HANDLE obj = edit->get_focus_object()) return obj;
    }
    return edit->get_selected_object_num && edit->get_selected_object && edit->get_selected_object_num() > 0
        ? edit->get_selected_object(0) : nullptr;
}

bool locate_source(EDIT_SECTION* edit, OBJECT_HANDLE target, FoundAudioSource& out) {
    OBJECT_HANDLE focus = selected_object(edit);
    int first = std::max(0, edit->info->frame), last = first;
    if (target) {
        const auto lf = edit->get_object_layer_frame(target);
        first = lf.start;
        last = lf.end;
    }
    bool invalid_selection = false;
    auto consider = [&](OBJECT_HANDLE obj, bool selected) {
        FoundAudioSource candidate;
        if (!extract_source(edit, obj, candidate)) {
            // An explicitly chosen audio clip with an unsupported clock
            // must not silently redirect edits to a different soundtrack.
            if (selected && !candidate.video && !candidate.path.empty()) invalid_selection = true;
            return false;
        }
        if (target && (candidate.lf.start > last || candidate.lf.end < first)) return false;
        if (!candidate.video || out.path.empty()) out = std::move(candidate);
        return !out.video;
    };
    if (consider(focus, true)) return true;
    if (invalid_selection) return false;
    if (edit->get_selected_object_num && edit->get_selected_object) {
        const int count = std::min(edit->get_selected_object_num(), 256);
        for (int i = 0; i < count; ++i) {
            auto obj = edit->get_selected_object(i);
            if (obj != focus && consider(obj, true)) return true;
            if (invalid_selection) return false;
        }
    }
    if (!out.path.empty() && !target) return true;
    if (edit->find_object) {
        // find_object may return the NEXT object after the search frame.
        // Avoid accidentally editing to unrelated music earlier or later.
        const int layer_max = std::clamp(edit->info->layer_max, 0, 4096);
        const int current = std::clamp(edit->info->layer, 0, layer_max);
        const int pivot = std::clamp(edit->info->frame, first, last);
        auto scan = [&](int start, int end) {
            for (int i = -1; i <= layer_max; ++i) {
                if (i == current) continue;
                const int layer = i < 0 ? current : i;
                if (g_host_ver.load(std::memory_order_relaxed) >= kVerScriptModuleName &&
                    edit->get_layer_enable && !edit->get_layer_enable(layer)) continue;
                int cursor = start;
                for (int n = 0; n < 256; ++n) {
                    auto obj = edit->find_object(layer, cursor);
                    if (!obj) break;
                    const auto lf = edit->get_object_layer_frame(obj);
                    if (lf.start > end || lf.end < cursor) break;
                    if (obj != focus && consider(obj, false)) return true;
                    if (lf.end >= end) break;
                    cursor = lf.end + 1;
                }
            }
            return false;
        };
        if (scan(pivot, pivot)) return true;
        if (last > first && scan(first, last)) return true;
    }
    return !out.path.empty();
}

enum Hit : unsigned { Beat = 1, Kick = 2, Snare = 4, Hat = 8, Drums = Kick | Snare | Hat };

using FrameHits = std::map<int, unsigned>;

FrameHits mapped_hits(const BeatAnalysisResult& analysis, const FoundAudioSource& src,
                      double fps, unsigned kinds, int first, int last) {
    FrameHits hits;
    first = std::max(first, src.lf.start);
    last = std::min(last, src.lf.end);
    auto add = [&](Hit type, const std::vector<double>& times) {
        if (!(kinds & type)) return;
        for (double time : times) {
            const double relative = (time - src.offset) / src.speed;
            if (!std::isfinite(relative) || relative < -1e-9) continue;
            const double frame = src.lf.start + std::round(relative * fps);
            if (frame >= first && frame <= last) hits[static_cast<int>(frame)] |= type;
        }
    };
    add(Beat, analysis.beat_times);
    add(Kick, analysis.kick_times);
    add(Snare, analysis.snare_times);
    add(Hat, analysis.hat_times);
    return hits;
}

void set_grid(EDIT_SECTION* edit, const FoundAudioSource& src, double fps, double tempo, double phase) {
    const double period = 60.0 / tempo;
    double offset = std::fmod((phase - src.offset) / src.speed, period);
    if (offset < 0) offset += period;
    if (!std::isfinite(offset)) return;
    BPM_INFO entry{static_cast<float>(tempo), 4, src.lf.start / fps, static_cast<float>(offset)};
    if (g_host_ver.load(std::memory_order_relaxed) >= kVerBpmAndParamType && edit->set_grid_bpm_list) {
        if (!edit->get_grid_bpm_list) {
            // M18: Without a paired getter, calling set_grid_bpm_list would overwrite the project's
            // existing tempo map with a single entry. Preserve the existing map cleanly!
            log_warn(L"AudioKit: Host provides set_grid_bpm_list without get_grid_bpm_list; existing tempo map preserved");
            return;
        }
        std::vector<BPM_INFO> grid;
        constexpr int bytes = static_cast<int>(sizeof(BPM_INFO));
        const int count = edit->get_grid_bpm_list(nullptr, 0, bytes);
        if (count < 0) {
            log_warn(L"AudioKit: Cannot read the existing tempo map. Grid unchanged");
            return;
        }
        grid.resize(static_cast<size_t>(count));
        if (count && edit->get_grid_bpm_list(grid.data(), count, bytes) != count) {
            log_warn(L"AudioKit: Cannot read the existing tempo map. Grid unchanged");
            return;
        }
        // Replace only the tempo entry at this clip's start, preserving
        // earlier/later changes and the current time signature.
        auto at = std::lower_bound(grid.begin(), grid.end(), entry.start - 0.5 / fps,
            [](const BPM_INFO& info, double time) { return info.start < time; });
        const bool match = at != grid.end() && std::abs(at->start - entry.start) <= 0.5 / fps;
        if (match || at != grid.begin()) {
            const int meter = (match ? at : std::prev(at))->beat;
            if (meter > 0) entry.beat = meter;
        }
        if (match && at->tempo == entry.tempo && at->beat == entry.beat &&
            at->start == entry.start && at->offset == entry.offset) {
            log_info(L"AudioKit: The existing grid already matches the clip");
            return;
        }
        if (match) *at = entry;
        else grid.insert(at, entry);
        edit->set_grid_bpm_list(grid.data(), static_cast<int>(grid.size()), bytes);
    } else if (edit->set_grid_bpm) {
        edit->set_grid_bpm(entry.tempo, entry.beat, static_cast<float>(entry.start + offset));
    } else {
        log_warn(L"AudioKit: This host cannot set the BPM grid");
        return;
    }
    wchar_t msg[128];
    swprintf_s(msg, L"AudioKit: Set %.2f BPM at frame %d (phase %.3fs)", tempo, src.lf.start, offset);
    log_info(msg);
}

std::wstring hit_label(unsigned mask) {
    std::wstring label;
    if (mask & Kick) label = L"Kick";
    if (mask & Snare) label += label.empty() ? L"Snare" : L" + Snare";
    if (mask & Hat) label += label.empty() ? L"Hi-Hat" : L" + Hi-Hat";
    return label;
}

void mark_hits(EDIT_SECTION* edit, const FrameHits& hits, double tempo) {
    std::vector<int> existing;
    if (edit->get_mark_frame_list) {
        const int count = edit->get_mark_frame_list(nullptr, 0);
        if (count < 0) return;
        existing.resize(static_cast<size_t>(count));
        if (count && edit->get_mark_frame_list(existing.data(), count) != count) {
            log_warn(L"AudioKit: Cannot read existing marks. Timeline unchanged");
            return;
        }
        std::sort(existing.begin(), existing.end());
    }
    int marked = 0, index = 0;
    for (const auto& [frame, mask] : hits) {
        ++index;
        if (std::binary_search(existing.begin(), existing.end(), frame) ||
            (!edit->get_mark_frame_list && edit->get_mark_frame_memo && edit->get_mark_frame_memo(frame))) continue;
        if (marked >= 4096) {
            log_warn(L"AudioKit: Reached the per-command limit of 4096 new marks");
            break;
        }
        wchar_t memo[96];
        if (mask == Beat) swprintf_s(memo, L"Beat #%d (%.1f BPM)", index, tempo);
        else swprintf_s(memo, L"%ls #%d", hit_label(mask).c_str(), index);
        edit->set_mark_frame(frame, memo);
        ++marked;
    }
    wchar_t msg[128];
    swprintf_s(msg, L"AudioKit: Added %d new timeline marks. Existing marks retained", marked);
    log_info(msg);
}

void add_midpoints(EDIT_SECTION* edit, OBJECT_HANDLE target, FrameHits& hits) {
    if (edit->get_object_section_num && edit->get_object_section_frame) {
        const int count = edit->get_object_section_num(target);
        for (int i = 1; i < count; ++i) hits.erase(edit->get_object_section_frame(target, i));
    }
    int created = 0;
    for (const auto& hit : hits) {
        if (created >= 1024) {
            log_warn(L"AudioKit: Reached the per-command limit of 1024 new midpoints");
            break;
        }
        if (!edit->create_object_section(target, hit.first)) {
            log_warn(L"AudioKit: Host rejected a midpoint. Stopped adding sections");
            break;
        }
        ++created;
    }
    wchar_t msg[128];
    swprintf_s(msg, L"AudioKit: Added %d new midpoints to the selected object", created);
    log_info(msg);
}

enum class Action { Grid, Mark, Midpoint };

void run_action(EDIT_SECTION* edit, Action action, Hit kinds) noexcept {
    try {
        if (!edit || !edit->info || !edit->get_object_layer_frame ||
            edit->info->scale <= 0 || edit->info->rate <= 0) return;
        const DWORD ver = g_host_ver.load(std::memory_order_relaxed);
        if (action == Action::Mark && (ver < kVerMarkFrame || !edit->set_mark_frame)) return;
        OBJECT_HANDLE target = nullptr;
        int first = 0, last = INT_MAX;
        if (action == Action::Midpoint) {
            if (ver < kVerUserDataAndSection || !edit->create_object_section) return;
            target = selected_object(edit);
            if (!target) {
                log_warn(L"AudioKit: Select the object that should receive midpoints");
                return;
            }
            const auto lf = edit->get_object_layer_frame(target);
            if (lf.start < 0 || lf.end < lf.start || lf.end - lf.start < 2 ||
                (edit->get_layer_lock && edit->get_layer_lock(lf.layer))) {
                log_warn(L"AudioKit: The target layer is locked or the selection is too short");
                return;
            }
            first = lf.start + 1;
            last = lf.end - 1;
        }
        FoundAudioSource src;
        if (!locate_source(edit, target, src)) {
            log_warn(L"AudioKit: Select audio or place the cursor over a media clip");
            return;
        }
        const double fps = static_cast<double>(edit->info->rate) / edit->info->scale;
        const auto analysis = analyze_media_beats(src.path, src.track, g_cache, fps);
        const double tempo = analysis.bpm * std::abs(src.speed);
        if (kinds == Beat && (!analysis.ok || !(analysis.support >= .2) ||
            !std::isfinite(tempo) || tempo <= 0 || tempo > std::numeric_limits<float>::max())) {
            log_warn(L"AudioKit: No reliable pulse. Try individual drum hits");
            return;
        }
        auto hits = mapped_hits(analysis, src, fps, kinds, first, last);
        if (hits.empty()) {
            log_warn(L"AudioKit: No matching events in the available clip range");
            return;
        }
        switch (action) {
        case Action::Grid: set_grid(edit, src, fps, tempo, analysis.phase_sec); break;
        case Action::Mark: mark_hits(edit, hits, tempo); break;
        case Action::Midpoint: add_midpoints(edit, target, hits); break;
        }
    } catch (...) {
        log_error(L"AudioKit: Timeline command failed");
    }
}

}

bool init_ui_marshaler() noexcept {
    try {
        if (g_msg_hwnd && IsWindow(g_msg_hwnd)) return true;
        HINSTANCE hinst = g_dll_module ? g_dll_module : GetModuleHandleW(nullptr);
        WNDCLASSEXW wc{};
        wc.cbSize        = sizeof(wc);
        wc.lpfnWndProc   = &msg_wnd_proc;
        wc.hInstance     = hinst;
        wc.lpszClassName = kMsgWindowClass;
        g_msg_atom = RegisterClassExW(&wc);
        if (g_msg_atom == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            log_warn(L"AudioKit: Failed to register hidden message window class");
            return false;
        }
        g_msg_hwnd = CreateWindowExW(
            0, kMsgWindowClass, L"AudioKitMarshaler",
            0, 0, 0, 0, 0,
            HWND_MESSAGE, nullptr, hinst, nullptr);
        if (!g_msg_hwnd) {
            log_warn(L"AudioKit: Failed to create HWND_MESSAGE marshaler window");
            return false;
        }
        return true;
    } catch (...) {
        return false;
    }
}

void shutdown_ui_marshaler() noexcept {
    try {
        HWND hwnd_to_destroy = nullptr;
        {
            std::lock_guard<std::mutex> lk(g_sr_mtx);
            hwnd_to_destroy = g_msg_hwnd;
            g_msg_hwnd = nullptr;
            g_sr_queue.clear();
        }
        if (hwnd_to_destroy && IsWindow(hwnd_to_destroy)) {
            if (GetWindowThreadProcessId(hwnd_to_destroy, nullptr) == GetCurrentThreadId()) {
                DestroyWindow(hwnd_to_destroy);
            } else {
                SendMessageW(hwnd_to_destroy, WM_APP + 2, 0, 0);
            }
        }
        if (g_msg_atom != 0) {
            HINSTANCE hinst = g_dll_module ? g_dll_module : GetModuleHandleW(nullptr);
            UnregisterClassW(kMsgWindowClass, hinst);
            g_msg_atom = 0;
        }
    } catch (...) {
    }
}

bool is_ui_marshaler_ready() noexcept {
    std::lock_guard<std::mutex> lk(g_sr_mtx);
    return (g_msg_hwnd != nullptr) && (IsWindow(g_msg_hwnd) != FALSE);
}

void set_post_message_fn_for_test(PostMessageFn fn) noexcept {
    g_post_msg_fn.store(fn ? fn : &PostMessageW, std::memory_order_release);
}

bool enqueue_soundregister_request(const std::wstring& wpath, int layer, int frame, int length) noexcept {
    try {
        if (wpath.empty()) {
            return false;
        }
        // M17: Keep queue commit + PostMessageW atomic under g_sr_mtx so a failed PostMessageW
        // NEVER drops another thread's request (no pop_back race) and NEVER leaks an unnotified
        // request to an earlier queued WM_AUDIOKIT_SOUNDREGISTER drain!
        std::lock_guard<std::mutex> lk(g_sr_mtx);
        if (!g_msg_hwnd || !IsWindow(g_msg_hwnd)) {
            return false;
        }
        if (g_sr_queue.size() >= 256u) {
            return false;
        }
        PostMessageFn post_fn = g_post_msg_fn.load(std::memory_order_acquire);
        if (!post_fn || !post_fn(g_msg_hwnd, WM_AUDIOKIT_SOUNDREGISTER, 0, 0)) {
            return false;
        }
        g_sr_queue.push_back(SoundRegisterReq{ ++g_sr_next_id, wpath, layer, frame, length });
        g_soundreg_queued.fetch_add(1, std::memory_order_relaxed);
        return true;
    } catch (...) {
        return false;
    }
}

void clear_mir_cache() noexcept {
    clear_tempo_cache();
}

void menu_auto_detect_bpm_grid(EDIT_SECTION* edit) { run_action(edit, Action::Grid, Beat); }
void menu_auto_mark_beats(EDIT_SECTION* edit) { run_action(edit, Action::Mark, Beat); }
void menu_auto_mark_drums(EDIT_SECTION* edit) { run_action(edit, Action::Mark, Drums); }
void menu_auto_add_beat_midpoints(EDIT_SECTION* edit) { run_action(edit, Action::Midpoint, Beat); }
void menu_auto_mark_kick(EDIT_SECTION* edit) { run_action(edit, Action::Mark, Kick); }
void menu_auto_mark_snare(EDIT_SECTION* edit) { run_action(edit, Action::Mark, Snare); }
void menu_auto_mark_hat(EDIT_SECTION* edit) { run_action(edit, Action::Mark, Hat); }
void menu_auto_add_kick_midpoints(EDIT_SECTION* edit) { run_action(edit, Action::Midpoint, Kick); }
void menu_auto_add_snare_midpoints(EDIT_SECTION* edit) { run_action(edit, Action::Midpoint, Snare); }
void menu_auto_add_hat_midpoints(EDIT_SECTION* edit) { run_action(edit, Action::Midpoint, Hat); }

}
