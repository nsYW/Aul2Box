#include "timeline_automator.hpp"

namespace saudio {

namespace {

constexpr wchar_t kMsgWindowClass[] = L"AudioKitMsgMarshalerWndClass";

struct SoundRegisterReq {
    std::wstring wpath;
    int          layer  = -1;
    int          frame  = -1;
    int          length = 0;
};

std::mutex                   g_sr_mtx;
std::deque<SoundRegisterReq> g_sr_queue;
HWND                         g_msg_hwnd = nullptr;
ATOM                         g_msg_atom = 0;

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

struct MirCacheEntry {
    std::wstring       path;
    int                track = 0;
    double             fps   = 60.0;
    BeatAnalysisResult result;
};

std::mutex    g_mir_cache_mtx;
MirCacheEntry g_mir_cache;

BeatAnalysisResult get_or_analyze_cached(const std::wstring& path, int track, double fps) {
    {
        std::lock_guard<std::mutex> lk(g_mir_cache_mtx);
        if (g_mir_cache.result.ok
            && g_mir_cache.path == path
            && g_mir_cache.track == track
            && std::fabs(g_mir_cache.fps - fps) < 1.0e-4) {
            return g_mir_cache.result;
        }
    }
    BeatAnalysisResult res = analyze_media_beats(path, track, g_cache, fps);
    if (res.ok) {
        std::lock_guard<std::mutex> lk(g_mir_cache_mtx);
        g_mir_cache.path   = path;
        g_mir_cache.track  = track;
        g_mir_cache.fps    = fps;
        g_mir_cache.result = res;
    }
    return res;
}

struct FoundAudioSource {
    OBJECT_HANDLE      obj            = nullptr;
    OBJECT_LAYER_FRAME lf             = { 0, 0, 0 };
    std::wstring       media_path;
    int                track          = 0;
    double             play_offset_s  = 0.0;
    double             fps            = 60.0;
};

bool try_extract_audio_source(EDIT_SECTION* edit, OBJECT_HANDLE obj, FoundAudioSource& out) {
    if (!edit || !obj || !edit->get_object_layer_frame) return false;
    const DWORD ver = g_host_ver.load(std::memory_order_relaxed);

    std::string path_utf8;
    std::string offset_utf8;
    std::string track_utf8;

    if (ver >= kVerBpmAndParamType && edit->get_effect_list && edit->get_effect_name && edit->get_effect_item_value) {
        int n_eff = edit->get_effect_list(obj, nullptr, 0);
        if (n_eff > 0) {
            n_eff = std::min(n_eff, 64);
            std::vector<EFFECT_HANDLE> effs(static_cast<size_t>(n_eff));
            int got = edit->get_effect_list(obj, effs.data(), n_eff);
            got = (got > 0) ? (std::min)(got, n_eff) : 0;
            for (int i = 0; i < got; ++i) {
                EFFECT_HANDLE eh = effs[static_cast<size_t>(i)];
                if (!eh) continue;
                LPCWSTR ename_raw = edit->get_effect_name(eh);
                std::wstring ename = ename_raw ? std::wstring(ename_raw) : std::wstring();

                LPCSTR fp = edit->get_effect_item_value(eh, L"ファイル");
                if (fp && fp[0] != '\0') {
                    std::string fp_copy(fp);
                    bool is_audio_eff = (ename.find(L"音声") != std::wstring::npos)
                                     || (ename.find(L"Audio") != std::wstring::npos)
                                     || (ename.find(L"動画") != std::wstring::npos)
                                     || (ename.find(L"Video") != std::wstring::npos)
                                     || (ename.find(L"Media") != std::wstring::npos);
                    if (is_audio_eff || path_utf8.empty()) {
                        path_utf8 = std::move(fp_copy);
                        if (LPCSTR po = edit->get_effect_item_value(eh, L"再生位置")) {
                            offset_utf8.assign(po);
                        }
                        if (LPCSTR tr = edit->get_effect_item_value(eh, L"トラック")) {
                            track_utf8.assign(tr);
                        }
                        if (ename.find(L"音声") != std::wstring::npos || ename.find(L"Audio") != std::wstring::npos) {
                            break;
                        }
                    }
                }
            }
        }
    }

    if (path_utf8.empty() && edit->get_object_item_value) {
        static constexpr LPCWSTR kCandidates[] = { L"音声ファイル", L"動画ファイル", L"Audio File", L"Video File" };
        for (LPCWSTR eff_name : kCandidates) {
            LPCSTR fp = edit->get_object_item_value(obj, eff_name, L"ファイル");
            if (fp && fp[0] != '\0') {
                path_utf8.assign(fp);
                if (LPCSTR po = edit->get_object_item_value(obj, eff_name, L"再生位置")) {
                    offset_utf8.assign(po);
                }
                if (LPCSTR tr = edit->get_object_item_value(obj, eff_name, L"トラック")) {
                    track_utf8.assign(tr);
                }
                break;
            }
        }
    }

    if (path_utf8.empty()) return false;

    out.obj        = obj;
    out.lf         = edit->get_object_layer_frame(obj);
    out.media_path = utf8_to_wide(path_utf8.c_str());
    out.track      = 0;
    out.play_offset_s = 0.0;
    if (!offset_utf8.empty()) {
        double v = std::atof(offset_utf8.c_str());
        if (std::isfinite(v) && v >= 0.0) out.play_offset_s = v;
    }
    if (!track_utf8.empty()) {
        int tr = std::atoi(track_utf8.c_str());
        if (tr > 0) out.track = tr - 1;
    }
    return !out.media_path.empty();
}

bool locate_timeline_audio_source(EDIT_SECTION* edit, FoundAudioSource& out) {
    if (!edit) return false;
    out = FoundAudioSource{};
    if (edit->info && edit->info->rate > 0 && edit->info->scale > 0) {
        out.fps = static_cast<double>(edit->info->rate) / static_cast<double>(edit->info->scale);
    } else {
        out.fps = 60.0;
    }

    if (edit->get_focus_object) {
        OBJECT_HANDLE focus = edit->get_focus_object();
        if (focus && try_extract_audio_source(edit, focus, out)) {
            return true;
        }
    }

    if (edit->get_selected_object_num && edit->get_selected_object) {
        const int n_sel = std::min(edit->get_selected_object_num(), 256);
        for (int i = 0; i < n_sel; ++i) {
            OBJECT_HANDLE obj = edit->get_selected_object(i);
            if (obj && try_extract_audio_source(edit, obj, out)) {
                return true;
            }
        }
    }

    if (edit->find_object && edit->get_object_layer_frame) {
        const int cur_layer = (edit->info && edit->info->layer >= 0) ? edit->info->layer : 0;
        const int max_layer = (edit->info && edit->info->layer_max >= 0) ? std::min(edit->info->layer_max, 128) : 16;

        auto scan_layer = [&](int layer) -> bool {
            int search_f = 0;
            for (int guard = 0; guard < 128; ++guard) {
                OBJECT_HANDLE obj = edit->find_object(layer, search_f);
                if (!obj) break;
                if (try_extract_audio_source(edit, obj, out)) return true;
                OBJECT_LAYER_FRAME lf = edit->get_object_layer_frame(obj);
                if (lf.end < search_f) break;
                search_f = lf.end + 1;
            }
            return false;
        };

        if (scan_layer(cur_layer)) return true;
        for (int layer = 0; layer <= max_layer; ++layer) {
            if (layer == cur_layer) continue;
            if (scan_layer(layer)) return true;
        }
    }

    return false;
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
        if (g_msg_hwnd) {
            if (IsWindow(g_msg_hwnd)) {
                if (GetWindowThreadProcessId(g_msg_hwnd, nullptr) == GetCurrentThreadId()) {
                    DestroyWindow(g_msg_hwnd);
                } else {
                    SendMessageW(g_msg_hwnd, WM_APP + 2, 0, 0);
                }
            }
            g_msg_hwnd = nullptr;
        }
        if (g_msg_atom != 0) {
            HINSTANCE hinst = g_dll_module ? g_dll_module : GetModuleHandleW(nullptr);
            UnregisterClassW(kMsgWindowClass, hinst);
            g_msg_atom = 0;
        }
        std::lock_guard<std::mutex> lk(g_sr_mtx);
        g_sr_queue.clear();
    } catch (...) {
    }
}

bool is_ui_marshaler_ready() noexcept {
    return (g_msg_hwnd != nullptr) && (IsWindow(g_msg_hwnd) != FALSE);
}

bool enqueue_soundregister_request(const std::wstring& wpath, int layer, int frame, int length) noexcept {
    try {
        if (wpath.empty() || !g_msg_hwnd || !IsWindow(g_msg_hwnd)) {
            return false;
        }
        {
            std::lock_guard<std::mutex> lk(g_sr_mtx);
            if (g_sr_queue.size() >= 256u) {
                return false;
            }
            g_sr_queue.push_back(SoundRegisterReq{ wpath, layer, frame, length });
        }
        if (!PostMessageW(g_msg_hwnd, WM_AUDIOKIT_SOUNDREGISTER, 0, 0)) {
            std::lock_guard<std::mutex> lk(g_sr_mtx);
            if (!g_sr_queue.empty()) g_sr_queue.pop_back();
            return false;
        }
        g_soundreg_queued.fetch_add(1, std::memory_order_relaxed);
        return true;
    } catch (...) {
        return false;
    }
}

void clear_mir_cache() noexcept {
    clear_tempo_cache();
    std::lock_guard<std::mutex> lk(g_mir_cache_mtx);
    g_mir_cache = MirCacheEntry{};
}

void menu_auto_detect_bpm_grid(EDIT_SECTION* edit) {
    try {
        if (!edit) return;
        FoundAudioSource src{};
        if (!locate_timeline_audio_source(edit, src)) {
            log_warn(L"AudioKit: No audio media object found for BPM detection");
            return;
        }
        BeatAnalysisResult res = get_or_analyze_cached(src.media_path, src.track, src.fps);
        if (!res.ok) {
            log_warn(L"AudioKit: Failed to decode/analyze audio media for BPM detection");
            return;
        }

        const DWORD ver = g_host_ver.load(std::memory_order_relaxed);
        const double beat_period = 60.0 / res.bpm;
        double aligned_phase = std::fmod(res.phase_sec - src.play_offset_s, beat_period);
        if (aligned_phase < 0.0) aligned_phase += beat_period;

        BPM_INFO bpm{};
        bpm.tempo  = static_cast<float>(res.bpm);
        bpm.beat   = 4;
        bpm.start  = static_cast<double>(src.lf.start) / src.fps;
        bpm.offset = static_cast<float>(aligned_phase);

        if (ver >= kVerBpmAndParamType && edit->set_grid_bpm_list) {
            edit->set_grid_bpm_list(&bpm, 1, static_cast<int>(sizeof(BPM_INFO)));
        } else if (edit->set_grid_bpm) {
            edit->set_grid_bpm(bpm.tempo, bpm.beat, static_cast<float>(bpm.start + bpm.offset));
        }

        wchar_t msg[256];
        swprintf_s(msg, L"AudioKit: Detected %.2f BPM (phase %.3fs, %zu beats) -> BPM Grid updated",
                   res.bpm, aligned_phase, res.beat_frames.size());
        log_info(msg);
    } catch (...) {
        log_error(L"AudioKit: Unexpected error in Auto-Detect BPM & Set Grid");
    }
}

void menu_auto_mark_beats(EDIT_SECTION* edit) {
    try {
        if (!edit) return;
        const DWORD ver = g_host_ver.load(std::memory_order_relaxed);
        if (ver < kVerMarkFrame || !edit->set_mark_frame) {
            log_warn(L"AudioKit: Host version does not support EDIT_SECTION::set_mark_frame");
            return;
        }
        FoundAudioSource src{};
        if (!locate_timeline_audio_source(edit, src)) {
            log_warn(L"AudioKit: No audio media object found for Beat Marking");
            return;
        }
        BeatAnalysisResult res = get_or_analyze_cached(src.media_path, src.track, src.fps);
        if (!res.ok) {
            log_warn(L"AudioKit: Failed to decode/analyze audio media for Beat Marking");
            return;
        }

        int marked = 0;
        const int max_marks = 4096;
        for (size_t i = 0; i < res.beat_times.size() && marked < max_marks; ++i) {
            const double rel_sec = res.beat_times[i] - src.play_offset_s;
            if (rel_sec < -0.001) continue;
            const int frame = src.lf.start + static_cast<int>(std::llround(rel_sec * src.fps));
            if (frame < src.lf.start || frame > src.lf.end) continue;

            wchar_t memo[64];
            swprintf_s(memo, L"Beat #%d (%.1f BPM)", marked + 1, res.bpm);
            edit->set_mark_frame(frame, memo);
            ++marked;
        }

        wchar_t msg[256];
        swprintf_s(msg, L"AudioKit: Marked %d beats (%.2f BPM) on timeline", marked, res.bpm);
        log_info(msg);
    } catch (...) {
        log_error(L"AudioKit: Unexpected error in Auto-Mark Beats on Timeline");
    }
}

void menu_auto_mark_kick_snare_onsets(EDIT_SECTION* edit) {
    try {
        if (!edit) return;
        const DWORD ver = g_host_ver.load(std::memory_order_relaxed);
        if (ver < kVerMarkFrame || !edit->set_mark_frame) {
            log_warn(L"AudioKit: Host version does not support EDIT_SECTION::set_mark_frame");
            return;
        }
        FoundAudioSource src{};
        if (!locate_timeline_audio_source(edit, src)) {
            log_warn(L"AudioKit: No audio media object found for Kick/Snare Onset Marking");
            return;
        }
        BeatAnalysisResult res = get_or_analyze_cached(src.media_path, src.track, src.fps);
        if (!res.ok) {
            log_warn(L"AudioKit: Failed to decode/analyze audio media for Onset Marking");
            return;
        }

        int marked = 0;
        const int max_marks = 4096;
        for (size_t i = 0; i < res.onset_times.size() && marked < max_marks; ++i) {
            const double rel_sec = res.onset_times[i] - src.play_offset_s;
            if (rel_sec < -0.001) continue;
            const int frame = src.lf.start + static_cast<int>(std::llround(rel_sec * src.fps));
            if (frame < src.lf.start || frame > src.lf.end) continue;

            wchar_t memo[64];
            swprintf_s(memo, L"Onset #%d", marked + 1);
            edit->set_mark_frame(frame, memo);
            ++marked;
        }

        wchar_t msg[256];
        swprintf_s(msg, L"AudioKit: Marked %d kick/snare spectral flux onsets on timeline", marked);
        log_info(msg);
    } catch (...) {
        log_error(L"AudioKit: Unexpected error in Auto-Mark Kick/Snare Onsets");
    }
}

void menu_auto_split_selected_on_beats(EDIT_SECTION* edit) {
    try {
        if (!edit || !edit->get_object_layer_frame) return;
        const DWORD ver = g_host_ver.load(std::memory_order_relaxed);
        if (ver < kVerUserDataAndSection || !edit->create_object_section) {
            log_warn(L"AudioKit: Host version does not support EDIT_SECTION::create_object_section");
            return;
        }

        OBJECT_HANDLE target_obj = edit->get_focus_object ? edit->get_focus_object() : nullptr;
        if (!target_obj && edit->get_selected_object_num && edit->get_selected_object && edit->get_selected_object_num() > 0) {
            target_obj = edit->get_selected_object(0);
        }

        FoundAudioSource src{};
        if (!locate_timeline_audio_source(edit, src)) {
            log_warn(L"AudioKit: No audio media object found for Beat Split/Midpoint");
            return;
        }
        if (!target_obj) target_obj = src.obj;

        BeatAnalysisResult res = get_or_analyze_cached(src.media_path, src.track, src.fps);
        if (!res.ok) {
            log_warn(L"AudioKit: Failed to decode/analyze audio media for Beat Split/Midpoint");
            return;
        }

        const OBJECT_LAYER_FRAME target_lf = edit->get_object_layer_frame(target_obj);
        int created = 0;
        int last_frame = -1;
        const int max_sections = 1024;
        for (size_t i = 0; i < res.beat_times.size() && created < max_sections; ++i) {
            const double rel_sec = res.beat_times[i] - src.play_offset_s;
            if (rel_sec < -0.001) continue;
            const int frame = src.lf.start + static_cast<int>(std::llround(rel_sec * src.fps));
            // Midpoints must be strictly inside (start, end)
            if (frame <= target_lf.start || frame >= target_lf.end) continue;
            if (frame == last_frame) continue;
            if (edit->create_object_section(target_obj, frame)) {
                ++created;
                last_frame = frame;
            }
        }

        wchar_t msg[256];
        swprintf_s(msg, L"AudioKit: Added %d beat midpoint sections (%.2f BPM) to selected object", created, res.bpm);
        log_info(msg);
    } catch (...) {
        log_error(L"AudioKit: Unexpected error in Auto-Split/Midpoint Selected Object on Beats");
    }
}

}
