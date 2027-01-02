#include "common_audio.hpp"
#include "dsp_dynamics.hpp"
#include "audio_mir.hpp"
#include "live_bus.hpp"
#include "timeline_automator.hpp"

// Registered Script Module ("AudioKit" + "AudioKit_Bridge")
// Exposes:
//   - soundregister(filepath_utf8 [, layer [, frame [, length]]]) -> bool (UI-thread marshaled, Undo-safe!)
//   - analyze_wav_beats(filepath_utf8 [, fps [, zero_based_track [, summary_only]]]) -> { bpm, phase_sec, beat_frames[], onset_frames[], duration_sec, sample_rate }
//   - measure_lufs(pcm_array, sample_rate [, pcm_array_r]) -> double (ITU-R BS.1770-4 K-weighted LUFS)
//   - live_bus() -> real-time zero-copy MIR & EBU R128 LUFS telemetry table
//   - get_capabilities() -> telemetry table

namespace saudio {

extern bool is_meter_dock_ready() noexcept;

namespace {

bool is_arg_missing(SCRIPT_MODULE_PARAM* p, int idx) noexcept {
    if (!p || !p->get_param_num || idx >= p->get_param_num()) return true;
    if (g_host_ver.load(std::memory_order_relaxed) >= kVerBpmAndParamType && p->get_param_type) {
        PARAM_TYPE t = p->get_param_type(idx);
        if (t == PARAM_TYPE::NIL || t == PARAM_TYPE::NONE) return true;
    }
    return false;
}

double arg_d(SCRIPT_MODULE_PARAM* p, int idx, double def) noexcept {
    if (is_arg_missing(p, idx) || !p->get_param_double) return def;
    return safe_finite_d(p->get_param_double(idx), def);
}

int arg_i(SCRIPT_MODULE_PARAM* p, int idx, int def) noexcept {
    if (is_arg_missing(p, idx) || !p->get_param_int) return def;
    return p->get_param_int(idx);
}

const char* arg_s(SCRIPT_MODULE_PARAM* p, int idx, const char* def) noexcept {
    if (is_arg_missing(p, idx) || !p->get_param_string) return def;
    LPCSTR s = p->get_param_string(idx);
    return (s && s[0] != '\0') ? s : def;
}

void beat_result_gc(SCRIPT_MODULE_PARAM* p) {
    try {
        if (!p || !p->userdata) return;
        delete static_cast<BeatAnalysisResult*>(p->userdata);
    } catch (...) {
    }
}

void beat_result_index(SCRIPT_MODULE_PARAM* p) {
    SAUDIO_MOD_TRY
    if (!p || !p->userdata || !p->get_param_num || p->get_param_num() < 2 || !p->get_param_string) return;
    auto* r = static_cast<BeatAnalysisResult*>(p->userdata);
    LPCSTR key = p->get_param_string(1);
    if (!key) return;

    if (std::strcmp(key, "bpm") == 0) {
        if (p->push_result_double) p->push_result_double(r->bpm);
    } else if (std::strcmp(key, "phase_sec") == 0) {
        if (p->push_result_double) p->push_result_double(r->phase_sec);
    } else if (std::strcmp(key, "duration_sec") == 0) {
        if (p->push_result_double) p->push_result_double(r->duration_sec);
    } else if (std::strcmp(key, "sample_rate") == 0) {
        if (p->push_result_int) p->push_result_int(r->sample_rate);
    } else if (std::strcmp(key, "ok") == 0) {
        if (p->push_result_boolean) p->push_result_boolean(r->ok);
    } else if (std::strcmp(key, "support") == 0) {
        if (p->push_result_double) p->push_result_double(r->support);
    } else if (std::strcmp(key, "downbeat_offset") == 0) {
        if (p->push_result_int) p->push_result_int(r->downbeat_offset);
    } else if (std::strcmp(key, "key_root") == 0) {
        if (p->push_result_int) p->push_result_int(r->key_root);
    } else if (std::strcmp(key, "key_minor") == 0) {
        if (p->push_result_int) p->push_result_int(r->key_minor ? 1 : 0);
    } else if (std::strcmp(key, "key_confidence") == 0) {
        if (p->push_result_double) p->push_result_double(r->key_confidence);
    } else {
        const auto frames = [p](std::vector<int>& data) {
            if (p->push_result_array_int) p->push_result_array_int(data.data(), static_cast<int>(data.size()));
        };
        const auto times = [p](std::vector<double>& data) {
            if (p->push_result_array_double) p->push_result_array_double(data.data(), static_cast<int>(data.size()));
        };
        if (std::strcmp(key, "beat_frames") == 0) frames(r->beat_frames);
        else if (std::strcmp(key, "beat_times") == 0) times(r->beat_times);
        else if (std::strcmp(key, "onset_frames") == 0) frames(r->onset_frames);
        else if (std::strcmp(key, "onset_times") == 0) times(r->onset_times);
        else if (std::strcmp(key, "kick_frames") == 0) frames(r->kick_frames);
        else if (std::strcmp(key, "kick_times") == 0) times(r->kick_times);
        else if (std::strcmp(key, "snare_frames") == 0) frames(r->snare_frames);
        else if (std::strcmp(key, "snare_times") == 0) times(r->snare_times);
        else if (std::strcmp(key, "hat_frames") == 0) frames(r->hat_frames);
        else if (std::strcmp(key, "hat_times") == 0) times(r->hat_times);
    }
    SAUDIO_MOD_CATCH(p)
}

META_METHOD_FUNCTION g_beat_meta_methods[] = {
    { "__index", &beat_result_index },
    { "__gc",    &beat_result_gc },
    { nullptr,   nullptr }
};

void mod_soundregister(SCRIPT_MODULE_PARAM* p) {
    SAUDIO_MOD_TRY
    const char* path_utf8 = arg_s(p, 0, nullptr);
    if (!path_utf8 || path_utf8[0] == '\0') {
        if (p && p->push_result_boolean) p->push_result_boolean(false);
        return;
    }
    const std::wstring wpath = utf8_to_wide(path_utf8);
    if (wpath.empty()) {
        if (p && p->push_result_boolean) p->push_result_boolean(false);
        return;
    }

    int layer  = is_arg_missing(p, 1) ? -1 : std::clamp(arg_i(p, 1, 0), 0, 1023);
    int frame  = is_arg_missing(p, 2) ? -1 : std::clamp(arg_i(p, 2, 0), 0, 10000000);
    int length = is_arg_missing(p, 3) ?  0 : std::clamp(arg_i(p, 3, 0), 0, 10000000);

    const bool ok = enqueue_soundregister_request(wpath, layer, frame, length);
    if (p && p->push_result_boolean) {
        p->push_result_boolean(ok);
    }
    SAUDIO_MOD_CATCH(p)
}

void mod_analyze_wav_beats(SCRIPT_MODULE_PARAM* p) {
    SAUDIO_MOD_TRY
    const char* path_utf8 = arg_s(p, 0, nullptr);
    const double fps = clamp_d(arg_d(p, 1, 60.0), 1.0, 240.0);

    const int track = std::clamp(arg_i(p, 2, 0), 0, 255);
    if (arg_i(p, 3, 0) == 1 && p && p->push_result_table_double) {
        const auto r = path_utf8 ? cached_tempo(utf8_to_wide(path_utf8), track, g_cache) : TempoSummary{};
        static LPCSTR keys[] = {"bpm", "phase_sec", "duration_sec", "support"};
        double vals[] = {r.bpm, r.phase, r.duration, r.support};
        p->push_result_table_double(keys, vals, 4);
        return;
    }
    BeatAnalysisResult res{};
    if (path_utf8 && path_utf8[0] != '\0') {
        std::wstring wpath = utf8_to_wide(path_utf8);
        if (!wpath.empty()) {
            res = analyze_media_beats(wpath, track, g_cache, fps);
        }
    }

    const DWORD ver = g_host_ver.load(std::memory_order_relaxed);
    if (ver >= kVerBpmAndParamType && p && p->push_result_meta_table) {
        auto* ud = new BeatAnalysisResult(std::move(res));
        p->push_result_meta_table(g_beat_meta_methods, ud);
        return;
    }

    if (p && p->push_result_table_double) {
        static LPCSTR kKeys[] = { "bpm", "phase_sec", "duration_sec", "sample_rate" };
        double vals[4] = { res.bpm, res.phase_sec, res.duration_sec, static_cast<double>(res.sample_rate) };
        p->push_result_table_double(kKeys, vals, 4);
    }
    if (p && p->push_result_array_int) {
        p->push_result_array_int(res.beat_frames.empty() ? nullptr : res.beat_frames.data(),
                                 static_cast<int>(res.beat_frames.size()));
        p->push_result_array_int(res.onset_frames.empty() ? nullptr : res.onset_frames.data(),
                                 static_cast<int>(res.onset_frames.size()));
    }
    SAUDIO_MOD_CATCH(p)
}

void mod_media_audio_at(SCRIPT_MODULE_PARAM* p) {
    SAUDIO_MOD_TRY
    if (!p || !p->push_result_table_double) return;
    const auto path = utf8_to_wide(arg_s(p, 0, ""));
    const auto r = media_audio_at(path, arg_d(p, 1, 0.), std::clamp(arg_i(p, 2, 0), 0, 255),
                                  arg_d(p, 3, 1.), g_cache);
    static LPCSTR keys[] = {
        "ok", "rms", "bass", "mid", "treble", "beat", "onset", "kick", "snare", "hat",
        "bpm", "phase_sec", "duration_sec", "support", "downbeat", "beat_index", "beat_in_bar",
        "key_root", "key_minor", "key_confidence"
    };
    double vals[] = {
        r.ok ? 1. : 0., r.rms, r.bass, r.mid, r.treble, r.beat, r.onset, r.kick, r.snare, r.hat,
        r.tempo.bpm, r.tempo.phase, r.tempo.duration, r.tempo.support, r.downbeat,
        double(r.beat_index), double(r.beat_in_bar), double(r.key_root), r.key_minor ? 1. : 0., r.key_confidence
    };
    static_assert(std::size(keys) == std::size(vals));
    p->push_result_table_double(keys, vals, r.ok ? static_cast<int>(std::size(keys)) : 1);
    SAUDIO_MOD_CATCH(p)
}

// Local state only. Seeking to a frame cannot inherit another object's filter tail.
struct BandSection {
    double b0,b1,a1,a2,s1=0,s2=0;
    BandSection(double hz, int sr, bool high) {
        const double k=std::tan(3.14159265358979323846*hz/sr);
        const double q=std::sqrt(2.)*k;
        const double norm=1./(1.+q+k*k);
        b0=(high ? 1. : k*k)*norm;
        b1=high ? -2.*b0 : 2.*b0;
        a1=2.*(k*k-1.)*norm;
        a2=(1.-q+k*k)*norm;
    }
    double filter(double x) {
        const double y=b0*x+s1;
        s1=b1*x-a1*y+s2;
        s2=b0*x-a2*y;
        return y;
    }
};

void mod_frame_band_rms(SCRIPT_MODULE_PARAM* p) {
    SAUDIO_MOD_TRY
    if (!p || !p->push_result_double) return;
    const int sr=clamp_sr(arg_i(p,1,48000)), band=arg_i(p,2,1);
    const int n=p->get_param_array_num && p->get_param_array_double ?
        std::min({8192,p->get_param_array_num(0),arg_i(p,3,8192)}) : 0;
    if (band<1 || band>4 || n<=0 || sr<8000) { p->push_result_double(0); return; }
    const int mode = arg_i(p,4,0);
    if (band == 1 && (mode == 1 || mode == 2) && p->push_result_array_double) {
        std::vector<double> pcm(n);
        double sum = 0., peak = 0.;
        for (int i = 0; i < n; ++i) {
            const double raw = p->get_param_array_double(0,i);
            const double sample = std::isfinite(raw) ? raw/32768. : 0.;
            pcm[i] = sample;
            peak = std::max(peak,std::abs(sample));
            sum += sample*sample;
        }
        p->push_result_double(std::sqrt(sum/n));
        p->push_result_double(peak);
        p->push_result_array_double(pcm.data(),n);
        if (mode == 2) p->push_result_double(estimate_pitch_hz(pcm, sr));
        return;
    }
    BandSection hp(band==4 ? 3000. : 200.,sr,true);
    BandSection lp(band==2 ? 200. : 3000.,sr,false);
    double power=0;
    for (int i=0;i<n;++i) {
        const double raw=p->get_param_array_double(0,i);
        double x=std::isfinite(raw) ? std::clamp(raw/32768.,-1.,1.) : 0.;
        if (band>=3) x=hp.filter(x);
        if (band==2 || band==3) x=lp.filter(x);
        power+=x*x;
    }
    p->push_result_double(std::min(1.,std::sqrt(power/n)));
    SAUDIO_MOD_CATCH(p)
}

void mod_measure_lufs(SCRIPT_MODULE_PARAM* p) {
    SAUDIO_MOD_TRY
    if (!p || !p->get_param_array_num || !p->get_param_array_double) {
        if (p && p->push_result_double) p->push_result_double(-70.0);
        return;
    }
    const int n_raw = p->get_param_array_num(0);
    if (n_raw <= 0) {
        if (p->push_result_double) p->push_result_double(-70.0);
        return;
    }
    constexpr int kMaxLen = 10 * 1024 * 1024;
    const int n = std::min(n_raw, kMaxLen);
    const int sr = clamp_sr(arg_i(p, 1, 48000));

    std::vector<float> left(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) {
        left[static_cast<size_t>(i)] = sanitize_sample(static_cast<float>(p->get_param_array_double(0, i)));
    }

    double lufs = -70.0;
    if (!is_arg_missing(p, 2)) {
        const int nr = p->get_param_array_num(2);
        if (nr > 0) {
            const int use = std::min(n, nr);
            std::vector<float> right(static_cast<size_t>(use));
            for (int i = 0; i < use; ++i) {
                right[static_cast<size_t>(i)] = sanitize_sample(static_cast<float>(p->get_param_array_double(2, i)));
            }
            lufs = measure_lufs_stereo(left.data(), right.data(), static_cast<size_t>(use), sr);
        } else {
            lufs = measure_lufs_mono(left.data(), static_cast<size_t>(n), sr);
        }
    } else {
        lufs = measure_lufs_mono(left.data(), static_cast<size_t>(n), sr);
    }

    if (p->push_result_double) {
        p->push_result_double(lufs);
    }
    SAUDIO_MOD_CATCH(p)
}

void mod_live_bus(SCRIPT_MODULE_PARAM* p) {
    SAUDIO_MOD_TRY
    if (!p || !p->push_result_table_double) return;

    static std::mutex       s_last_bus_mtx;
    static Aul2AudioLiveBus s_last_bus       = make_idle_live_bus();
    static uint64_t         s_last_reset_gen = 0;

    Aul2AudioLiveBus tmp{};
    const bool got = get_live_bus_hub().read_snapshot(tmp);
    const uint64_t cur_gen = get_live_bus_hub().reset_generation();

    Aul2AudioLiveBus bus{};
    {
        std::lock_guard<std::mutex> lk(s_last_bus_mtx);
        if (cur_gen != s_last_reset_gen) {
            s_last_bus       = make_idle_live_bus();
            s_last_reset_gen = cur_gen;
        }
        if (got) {
            s_last_bus = tmp;
        } else if (!is_audiokit_enabled()) {
            s_last_bus = tmp;
        }
        bus = s_last_bus;
    }

    static LPCSTR kKeys[] = {
        "frame_id",
        "rms",
        "peak",
        "lufs_momentary",
        "lufs_short",
        "lufs_integrated",
        "true_peak_dbtp",
        "true_peak_hold_dbtp",
        "gain_reduction_db",
        "dynamic_range_lu",
        "bass",
        "mid",
        "treble",
        "beat",
        "onset",
        "bpm",
        "pitch_hz"
    };
    double vals[17] = {
        static_cast<double>(bus.frame_id),
        static_cast<double>(bus.rms),
        static_cast<double>(bus.peak),
        static_cast<double>(bus.lufs_momentary),
        static_cast<double>(bus.lufs_short),
        static_cast<double>(bus.reserved[0]),
        static_cast<double>(bus.reserved[1]),
        static_cast<double>(bus.reserved[4]),
        static_cast<double>(bus.reserved[2]),
        static_cast<double>(bus.reserved[3]),
        static_cast<double>(bus.bass),
        static_cast<double>(bus.mid),
        static_cast<double>(bus.treble),
        static_cast<double>(bus.beat),
        static_cast<double>(bus.onset),
        static_cast<double>(bus.bpm),
        static_cast<double>(bus.pitch_hz)
    };
    p->push_result_table_double(kKeys, vals, 17);
    SAUDIO_MOD_CATCH(p)
}

void mod_get_capabilities(SCRIPT_MODULE_PARAM* p) {
    SAUDIO_MOD_TRY
    if (!p || !p->push_result_table_int) return;
    static LPCSTR kKeys[] = {
        "api_version",
        "host_version",
        "avx2_enabled",
        "has_cache_handle",
        "has_edit_handle",
        "msg_window_ready",
        "meter_dock_ready",
        "has_live_bus",
        "filter_count",
        "edit_menu_count",
        "soundregister_queued",
        "soundregister_applied"
    };
    int vals[12] = {
        kApiVersion,
        static_cast<int>(g_host_ver.load(std::memory_order_relaxed)),
        cpu_has_avx2_fma() ? 1 : 0,
        g_cache ? 1 : 0,
        g_edit_handle ? 1 : 0,
        is_ui_marshaler_ready() ? 1 : 0,
        is_meter_dock_ready() ? 1 : 0,
        1,
        5,
        4,
        g_soundreg_queued.load(std::memory_order_relaxed),
        g_soundreg_applied.load(std::memory_order_relaxed)
    };
    p->push_result_table_int(kKeys, vals, 12);
    SAUDIO_MOD_CATCH(p)
}

SCRIPT_MODULE_FUNCTION g_audio_mod_funcs[] = {
    { L"soundregister",     &mod_soundregister },
    { L"analyze_wav_beats", &mod_analyze_wav_beats },
    { L"media_audio_at",    &mod_media_audio_at },
    { L"frame_band_rms",    &mod_frame_band_rms },
    { L"measure_lufs",      &mod_measure_lufs },
    { L"live_bus",          &mod_live_bus },
    { L"get_capabilities",  &mod_get_capabilities },
    { nullptr,              nullptr }
};

} // namespace

SCRIPT_MODULE_TABLE g_audio_mod_table = {
    L"AudioKit Native Studio DSP, Live MIR Bus, ITU-R BS.1770-4 LUFS & Undo-Safe soundregister v1.0.0",
    g_audio_mod_funcs
};

}
