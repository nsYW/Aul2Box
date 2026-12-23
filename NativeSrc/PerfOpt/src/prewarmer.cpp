#include "prewarmer.hpp"
#include "memory_governor.hpp"
#include "telemetry_hub.hpp"

namespace sopt {

namespace {

struct LookaheadScanCtx {
    EDIT_INFO                 info{};
    int                       end_frame = 0;
    std::vector<std::wstring> media_paths;
};

void lookahead_read_cb(void* param, EDIT_SECTION* edit) {
    try {
        const DWORD ver = g_host_ver.load(std::memory_order_relaxed);
        if (ver < kVerParamType) return;
        if (!param || !edit || !edit->find_object || !edit->get_object_layer_frame ||
            !edit->get_effect_list || !edit->get_effect_item_value) {
            return;
        }
        auto* ctx = static_cast<LookaheadScanCtx*>(param);
        const int cur_frame = (std::max)(ctx->info.frame, 0);
        const int max_layer = clamp_i(ctx->info.layer_max, 0, 64);

        std::vector<EFFECT_HANDLE> effs;
        for (int layer = 0; layer <= max_layer && ctx->media_paths.size() < 24; ++layer) {
            if (ver >= kVerScriptModuleName && edit->get_layer_enable && !edit->get_layer_enable(layer)) continue;

            int f = cur_frame;
            for (int iter = 0; iter < 16 && f <= ctx->end_frame && ctx->media_paths.size() < 24; ++iter) {
                OBJECT_HANDLE obj = edit->find_object(layer, f);
                if (!obj) break;
                OBJECT_LAYER_FRAME lf = edit->get_object_layer_frame(obj);
                if (lf.start > ctx->end_frame) break;
                f = (std::max)(lf.end + 1, f + 1);

                int n = edit->get_effect_list(obj, nullptr, 0);
                if (n <= 0) continue;
                if (n > 16) n = 16;
                effs.resize(static_cast<size_t>(n));
                int got = edit->get_effect_list(obj, effs.data(), n);
                if (got <= 0) continue;
                got = (std::min)(got, n);
                for (int e = 0; e < got && ctx->media_paths.size() < 24; ++e) {
                    EFFECT_HANDLE eh = effs[static_cast<size_t>(e)];
                    if (!eh) continue;
                    LPCSTR p_utf8 = edit->get_effect_item_value(eh, L"ファイル");
                    if (p_utf8 && p_utf8[0] != '\0') {
                        std::string copy(p_utf8);
                        std::wstring w = utf8_to_wide(copy.c_str());
                        if (!w.empty() &&
                            std::find(ctx->media_paths.begin(), ctx->media_paths.end(), w) == ctx->media_paths.end()) {
                            ctx->media_paths.push_back(std::move(w));
                        }
                    }
                }
            }
        }
    } catch (...) {
    }
}

bool is_image_ext(const std::wstring& path) {
    size_t dot = path.find_last_of(L'.');
    if (dot == std::wstring::npos) return false;
    std::wstring ext = path.substr(dot + 1);
    for (auto& c : ext) c = static_cast<wchar_t>(towlower(c));
    return ext == L"png" || ext == L"jpg" || ext == L"jpeg" || ext == L"webp" ||
           ext == L"bmp" || ext == L"tga" || ext == L"tif" || ext == L"tiff";
}

}

void AsyncPrewarmer::start() {
    std::lock_guard<std::mutex> lk(m_mtx);
    if (m_started) return;
    m_stop    = false;
    m_started = true;
    m_thread  = std::thread([this]() {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        worker_loop();
    });
}

void AsyncPrewarmer::stop() {
    {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (!m_started) return;
        m_stop = true;
    }
    m_cv.notify_all();
    if (m_thread.joinable()) {
        m_thread.join();
    }
    std::lock_guard<std::mutex> lk(m_mtx);
    m_started = false;
    m_dirty   = false;
}

void AsyncPrewarmer::on_frame_or_scene_changed() {
    if (m_paused_export.load(std::memory_order_relaxed)) return;
    {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (!m_started || m_stop) return;
        m_dirty         = true;
        m_last_event_ms = GetTickCount64();
    }
    m_cv.notify_one();
}

void AsyncPrewarmer::on_edit_state_changed() {
    const DWORD ver = g_host_ver.load(std::memory_order_relaxed);
    if (ver < kVerReadSection || !g_edit_handle || !g_edit_handle->get_edit_state) return;
    int st = g_edit_handle->get_edit_state();
    const bool exporting = (st == EDIT_HANDLE::EDIT_STATE_SAVE);
    m_paused_export.store(exporting, std::memory_order_relaxed);
    if (!exporting) {
        on_frame_or_scene_changed();
    }
}

void AsyncPrewarmer::worker_loop() {
    while (true) {
        {
            std::unique_lock<std::mutex> lk(m_mtx);
            m_cv.wait(lk, [this]() { return m_stop || m_dirty; });
            if (m_stop) break;

            while (!m_stop && m_dirty) {
                const uint64_t now = GetTickCount64();
                const uint64_t ready_at = (std::max)(m_last_event_ms + kDebounceMs, m_backoff_until);
                if (now >= ready_at) break;
                m_cv.wait_for(lk, std::chrono::milliseconds(ready_at - now));
            }
            if (m_stop) break;
            m_dirty = false;
        }

        try {
            run_prewarm_batch();
        } catch (...) {
        }
    }
}

void AsyncPrewarmer::run_prewarm_batch() {
    if (m_paused_export.load(std::memory_order_relaxed)) return;
    const DWORD ver = g_host_ver.load(std::memory_order_relaxed);
    if (ver >= kVerReadSection && g_edit_handle && g_edit_handle->get_edit_state &&
        g_edit_handle->get_edit_state() == EDIT_HANDLE::EDIT_STATE_SAVE) {
        m_paused_export.store(true, std::memory_order_relaxed);
        return;
    }
    if (g_mem_gov && g_mem_gov->pressure_level() != PressureLevel::OK) {
        return;
    }

    if (ver < kVerReadSection || !g_edit_handle || !g_edit_handle->call_read_section_param || !g_cache) {
        return;
    }

    const double batch_t0 = g_telemetry ? g_telemetry->qpc_us() : 0.0;

    LookaheadScanCtx scan{};
    if (g_edit_handle->get_edit_info) {
        g_edit_handle->get_edit_info(&scan.info, sizeof(scan.info));
    }
    scan.end_frame = scan.info.frame + kLookaheadFrames;
    if (!g_edit_handle->call_read_section_param(&scan, &lookahead_read_cb)) {
        return;
    }

    for (const auto& path : scan.media_paths) {
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            if (m_stop || m_dirty) return;
        }
        if (m_paused_export.load(std::memory_order_relaxed)) return;
        if (g_mem_gov && g_mem_gov->pressure_level() != PressureLevel::OK) return;

        if (g_telemetry) {
            const double elapsed_ms = (g_telemetry->qpc_us() - batch_t0) * 0.001;
            if (elapsed_ms >= kCircuitBreakerMs) {
                g_telemetry->note_prewarm_trip();
                std::lock_guard<std::mutex> lk(m_mtx);
                m_backoff_until = GetTickCount64() + kTripBackoffMs;
                return;
            }
        }

        const DWORD attr = GetFileAttributesW(path.c_str());
        if (attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            continue;
        }

        if (is_image_ext(path)) {
            if (g_cache->get_image_file_cache) {
                auto ref = g_cache->get_image_file_cache(path.c_str());
                if (ref && g_telemetry) {
                    g_telemetry->note_prewarm_item();
                }
            }
        } else {
            if (g_cache->get_video_file_info) {
                VIDEO_INFO vi{};
                if (g_cache->get_video_file_info(path.c_str(), &vi, sizeof(vi)) && g_telemetry) {
                    g_telemetry->note_prewarm_item();
                }
            }
        }
    }
}

}
