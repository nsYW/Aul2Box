#include "common_audio.hpp"
#include "dsp_eq.hpp"
#include "dsp_dynamics.hpp"
#include "dsp_reverb.hpp"
#include "dsp_pitch_vocal.hpp"

namespace saudio {

namespace {

template <typename StateT>
struct FallbackStatePool {
    std::mutex map_mtx;
    std::unordered_map<int64_t, std::unique_ptr<StateT>> states;

    StateT* get_or_create(int64_t effect_id) {
        std::lock_guard<std::mutex> lk(map_mtx);
        auto it = states.find(effect_id);
        if (it != states.end()) return it->second.get();
        auto ptr = std::make_unique<StateT>();
        StateT* raw = ptr.get();
        states.emplace(effect_id, std::move(ptr));
        return raw;
    }

    void clear() {
        std::lock_guard<std::mutex> lk(map_mtx);
        states.clear();
    }
};

FallbackStatePool<ParametricEqState>  g_fb_eq;
FallbackStatePool<DynamicsState>      g_fb_dyn;
FallbackStatePool<HadamardReverbState> g_fb_rev;
FallbackStatePool<PitchVocalState>    g_fb_pv;

template <typename StateT>
StateT* resolve_instance(FILTER_PROC_AUDIO* audio, FallbackStatePool<StateT>& fb) {
    if (audio && g_host_ver.load(std::memory_order_relaxed) >= kVerUserDataSafe && audio->userdata) {
        return static_cast<StateT*>(audio->userdata);
    }
    const int64_t eid = (audio && audio->object) ? audio->object->effect_id : 0;
    return fb.get_or_create(eid);
}

template <typename StateT>
void* generic_create(int64_t ) {
    try {
        return new StateT();
    } catch (...) {
        return nullptr;
    }
}

template <typename StateT>
void generic_destroy(int64_t , void* userdata) {
    try {
        delete static_cast<StateT*>(userdata);
    } catch (...) {
    }
}

template <typename StateT, typename ProcessFn>
bool run_planar_audio_filter(FILTER_PROC_AUDIO* audio, FallbackStatePool<StateT>& fb, ProcessFn&& fn) {
    SAUDIO_FILTER_TRY
    if (!audio || !audio->object || !audio->scene || !audio->get_sample_data || !audio->set_sample_data) {
        return true;
    }
    const int n  = audio->object->sample_num;
    const int ch = audio->object->channel_num;
    if (n <= 0 || ch <= 0) return true;
    // Hard sanity cap to guard against corrupted host metadata
    if (n > 1048576) return true;

    const int sr = clamp_sr(audio->scene->sample_rate);
    StateT* st = resolve_instance(audio, fb);
    if (!st) return true;

    std::lock_guard<std::mutex> lk(st->mtx);

    const int64_t cur_idx = audio->object->sample_index;
    if (st->expected_next_sample != cur_idx || st->last_sample_rate != sr || st->last_channels != ch) {
        st->reset(sr);
        st->last_sample_rate = sr;
        st->last_channels    = ch;
    }
    st->expected_next_sample = cur_idx + static_cast<int64_t>(n);

    if (static_cast<int>(st->buf_l.size()) < n) {
        st->buf_l.resize(static_cast<size_t>(n));
    }
    audio->get_sample_data(st->buf_l.data(), 0);

    float* ptr_r = nullptr;
    if (ch >= 2) {
        if (static_cast<int>(st->buf_r.size()) < n) {
            st->buf_r.resize(static_cast<size_t>(n));
        }
        audio->get_sample_data(st->buf_r.data(), 1);
        ptr_r = st->buf_r.data();
    }

    fn(*st, st->buf_l.data(), ptr_r, n, sr);

    audio->set_sample_data(st->buf_l.data(), 0);
    if (ch >= 2 && ptr_r) {
        audio->set_sample_data(ptr_r, 1);
    }
    return true;
    SAUDIO_FILTER_CATCH(true)
}

auto eq_grp_bands  = FILTER_ITEM_GROUP(L"6-Band EQ");
auto eq_sub        = FILTER_ITEM_TRACK(L"Sub 80Hz (dB)",       0.0,   -18.0,   18.0, 0.1);
auto eq_low_mid    = FILTER_ITEM_TRACK(L"LowMid 250Hz (dB)",   0.0,   -18.0,   18.0, 0.1);
auto eq_mid        = FILTER_ITEM_TRACK(L"Mid 1kHz (dB)",       0.0,   -18.0,   18.0, 0.1);
auto eq_presence   = FILTER_ITEM_TRACK(L"Presence 3.5kHz (dB)",0.0,   -18.0,   18.0, 0.1);
auto eq_air        = FILTER_ITEM_TRACK(L"Air 10kHz (dB)",      0.0,   -18.0,   18.0, 0.1);
auto eq_q          = FILTER_ITEM_TRACK(L"Peak Q",              1.0,     0.3,   10.0, 0.05);
auto eq_grp_cut    = FILTER_ITEM_GROUP(L"Cut & Tilt");
auto eq_hpf        = FILTER_ITEM_TRACK(L"HPF Cut (Hz)",       20.0,    20.0,  500.0, 1.0);
auto eq_lpf        = FILTER_ITEM_TRACK(L"LPF Cut (Hz)",    22000.0,  1000.0,22000.0, 10.0);
auto eq_tilt       = FILTER_ITEM_TRACK(L"Spectral Tilt",       0.0,    -6.0,    6.0, 0.1);
auto eq_grp_out    = FILTER_ITEM_GROUP(L"Output");
auto eq_out_gain   = FILTER_ITEM_TRACK(L"Output Gain (dB)",    0.0,   -24.0,   24.0, 0.1);
auto eq_soft_clip  = FILTER_ITEM_CHECK(L"Soft-Clip Limiter",   true);

void* g_eq_items[] = {
    &eq_grp_bands, &eq_sub, &eq_low_mid, &eq_mid, &eq_presence, &eq_air, &eq_q,
    &eq_grp_cut, &eq_hpf, &eq_lpf, &eq_tilt,
    &eq_grp_out, &eq_out_gain, &eq_soft_clip,
    nullptr
};

bool proc_eq(FILTER_PROC_AUDIO* audio) {
    ParametricEqParams p{};
    p.sub_db      = safe_finite_d(eq_sub.value, 0.0);
    p.low_mid_db  = safe_finite_d(eq_low_mid.value, 0.0);
    p.mid_db      = safe_finite_d(eq_mid.value, 0.0);
    p.presence_db = safe_finite_d(eq_presence.value, 0.0);
    p.air_db      = safe_finite_d(eq_air.value, 0.0);
    p.mid_q       = safe_finite_d(eq_q.value, 1.0);
    p.hpf_hz      = safe_finite_d(eq_hpf.value, 20.0);
    p.lpf_hz      = safe_finite_d(eq_lpf.value, 22000.0);
    p.tilt_db_oct = safe_finite_d(eq_tilt.value, 0.0);
    p.output_db   = safe_finite_d(eq_out_gain.value, 0.0);
    p.soft_clip   = eq_soft_clip.value;

    return run_planar_audio_filter(audio, g_fb_eq, [&](ParametricEqState& st, float* l, float* r, int n, int sr) {
        st.process_block(l, r, n, sr, p);
    });
}

auto dyn_grp_xover  = FILTER_ITEM_GROUP(L"LR4 Crossover");
auto dyn_x_lo       = FILTER_ITEM_TRACK(L"Low Split (Hz)",    200.0,   60.0,  600.0,  1.0);
auto dyn_x_hi       = FILTER_ITEM_TRACK(L"High Split (Hz)",  2500.0, 1000.0, 8000.0, 10.0);

auto dyn_grp_low    = FILTER_ITEM_GROUP(L"Low Band Comp");
auto dyn_lo_th      = FILTER_ITEM_TRACK(L"Low Thresh (dB)",   -18.0,  -48.0,    0.0,  0.1);
auto dyn_lo_rat     = FILTER_ITEM_TRACK(L"Low Ratio",           2.0,    1.0,   20.0,  0.1);
auto dyn_lo_atk     = FILTER_ITEM_TRACK(L"Low Attack (ms)",    15.0,    0.5,  200.0,  0.5);
auto dyn_lo_rel     = FILTER_ITEM_TRACK(L"Low Release (ms)",  150.0,   10.0, 1500.0,  1.0);
auto dyn_lo_mk      = FILTER_ITEM_TRACK(L"Low Makeup (dB)",     0.0,  -12.0,   18.0,  0.1);

auto dyn_grp_mid    = FILTER_ITEM_GROUP(L"Mid Band Comp");
auto dyn_md_th      = FILTER_ITEM_TRACK(L"Mid Thresh (dB)",   -18.0,  -48.0,    0.0,  0.1);
auto dyn_md_rat     = FILTER_ITEM_TRACK(L"Mid Ratio",           2.0,    1.0,   20.0,  0.1);
auto dyn_md_atk     = FILTER_ITEM_TRACK(L"Mid Attack (ms)",    10.0,    0.5,  200.0,  0.5);
auto dyn_md_rel     = FILTER_ITEM_TRACK(L"Mid Release (ms)",  100.0,   10.0, 1500.0,  1.0);
auto dyn_md_mk      = FILTER_ITEM_TRACK(L"Mid Makeup (dB)",     0.0,  -12.0,   18.0,  0.1);

auto dyn_grp_hi     = FILTER_ITEM_GROUP(L"High Band Comp");
auto dyn_hi_th      = FILTER_ITEM_TRACK(L"High Thresh (dB)",  -18.0,  -48.0,    0.0,  0.1);
auto dyn_hi_rat     = FILTER_ITEM_TRACK(L"High Ratio",          2.0,    1.0,   20.0,  0.1);
auto dyn_hi_atk     = FILTER_ITEM_TRACK(L"High Attack (ms)",    5.0,    0.5,  200.0,  0.5);
auto dyn_hi_rel     = FILTER_ITEM_TRACK(L"High Release (ms)",  70.0,   10.0, 1500.0,  1.0);
auto dyn_hi_mk      = FILTER_ITEM_TRACK(L"High Makeup (dB)",    0.0,  -12.0,   18.0,  0.1);

auto dyn_grp_lufs   = FILTER_ITEM_GROUP(L"LUFS & True-Peak Limiter");
auto dyn_lufs_en    = FILTER_ITEM_CHECK(L"LUFS Normalizer",   false);
auto dyn_lufs_tgt   = FILTER_ITEM_TRACK(L"Target LUFS",       -14.0,  -30.0,   -6.0,  0.1);
auto dyn_lim_en     = FILTER_ITEM_CHECK(L"True-Peak Limiter",  true);
auto dyn_lim_ceil   = FILTER_ITEM_TRACK(L"Ceiling (dBFS)",     -0.3,   -6.0,    0.0,  0.1);
auto dyn_lim_la     = FILTER_ITEM_TRACK(L"Lookahead (ms)",      3.0,    0.0,   10.0,  0.1);

void* g_dyn_items[] = {
    &dyn_grp_xover, &dyn_x_lo, &dyn_x_hi,
    &dyn_grp_low,   &dyn_lo_th, &dyn_lo_rat, &dyn_lo_atk, &dyn_lo_rel, &dyn_lo_mk,
    &dyn_grp_mid,   &dyn_md_th, &dyn_md_rat, &dyn_md_atk, &dyn_md_rel, &dyn_md_mk,
    &dyn_grp_hi,    &dyn_hi_th, &dyn_hi_rat, &dyn_hi_atk, &dyn_hi_rel, &dyn_hi_mk,
    &dyn_grp_lufs,  &dyn_lufs_en, &dyn_lufs_tgt, &dyn_lim_en, &dyn_lim_ceil, &dyn_lim_la,
    nullptr
};

bool proc_dynamics(FILTER_PROC_AUDIO* audio) {
    DynamicsParams p{};
    p.xover_low_hz    = safe_finite_d(dyn_x_lo.value, 200.0);
    p.xover_high_hz   = safe_finite_d(dyn_x_hi.value, 2500.0);
    p.low  = { safe_finite_d(dyn_lo_th.value, -18.0), safe_finite_d(dyn_lo_rat.value, 2.0),
               safe_finite_d(dyn_lo_atk.value, 15.0), safe_finite_d(dyn_lo_rel.value, 150.0),
               safe_finite_d(dyn_lo_mk.value, 0.0) };
    p.mid  = { safe_finite_d(dyn_md_th.value, -18.0), safe_finite_d(dyn_md_rat.value, 2.0),
               safe_finite_d(dyn_md_atk.value, 10.0), safe_finite_d(dyn_md_rel.value, 100.0),
               safe_finite_d(dyn_md_mk.value, 0.0) };
    p.high = { safe_finite_d(dyn_hi_th.value, -18.0), safe_finite_d(dyn_hi_rat.value, 2.0),
               safe_finite_d(dyn_hi_atk.value,  5.0), safe_finite_d(dyn_hi_rel.value,  70.0),
               safe_finite_d(dyn_hi_mk.value, 0.0) };
    p.lufs_enable     = dyn_lufs_en.value;
    p.lufs_target     = safe_finite_d(dyn_lufs_tgt.value, -14.0);
    p.limiter_enable  = dyn_lim_en.value;
    p.ceiling_db      = safe_finite_d(dyn_lim_ceil.value, -0.3);
    p.lookahead_ms    = safe_finite_d(dyn_lim_la.value, 3.0);

    return run_planar_audio_filter(audio, g_fb_dyn, [&](DynamicsState& st, float* l, float* r, int n, int sr) {
        st.process_block(l, r, n, sr, p);
    });
}

auto rev_grp_space  = FILTER_ITEM_GROUP(L"8-Ch Hadamard FDN");
auto rev_predelay   = FILTER_ITEM_TRACK(L"Pre-Delay (ms)",    15.0,   0.0,  200.0, 0.5);
auto rev_room       = FILTER_ITEM_TRACK(L"Room Size",          1.0,  0.25,   2.50, 0.01);
auto rev_rt60       = FILTER_ITEM_TRACK(L"Decay RT60 (s)",     2.0,   0.1,   12.0, 0.05);
auto rev_damp       = FILTER_ITEM_TRACK(L"HF Damping (%)",    35.0,   0.0,   95.0, 0.5);
auto rev_grp_stereo = FILTER_ITEM_GROUP(L"Stereo & Mix");
auto rev_mix        = FILTER_ITEM_TRACK(L"Wet Mix (%)",       30.0,   0.0,  100.0, 0.5);
auto rev_width      = FILTER_ITEM_TRACK(L"Stereo Width (%)", 100.0,   0.0,  200.0, 1.0);
auto rev_haas       = FILTER_ITEM_TRACK(L"Haas Delay (ms)",    0.0, -30.0,   30.0, 0.1);

void* g_rev_items[] = {
    &rev_grp_space, &rev_predelay, &rev_room, &rev_rt60, &rev_damp,
    &rev_grp_stereo, &rev_mix, &rev_width, &rev_haas,
    nullptr
};

bool proc_reverb(FILTER_PROC_AUDIO* audio) {
    ReverbParams p{};
    p.pre_delay_ms = safe_finite_d(rev_predelay.value, 15.0);
    p.room_size    = safe_finite_d(rev_room.value, 1.0);
    p.rt60_sec     = safe_finite_d(rev_rt60.value, 2.0);
    p.hf_damping   = safe_finite_d(rev_damp.value, 35.0) * 0.01;
    p.wet_mix      = safe_finite_d(rev_mix.value, 30.0) * 0.01;
    p.stereo_width = safe_finite_d(rev_width.value, 100.0) * 0.01;
    p.haas_ms      = safe_finite_d(rev_haas.value, 0.0);

    return run_planar_audio_filter(audio, g_fb_rev, [&](HadamardReverbState& st, float* l, float* r, int n, int sr) {
        st.process_block(l, r, n, sr, p);
    });
}

auto pv_grp_pitch = FILTER_ITEM_GROUP(L"WSOLA Pitch Shift");
auto pv_semi      = FILTER_ITEM_TRACK(L"Pitch (Semitones)",   0.0,  -12.0,    12.0, 0.1);
auto pv_cents     = FILTER_ITEM_TRACK(L"Fine Detune (Cents)", 0.0, -100.0,   100.0, 1.0);

auto pv_grp_vocal = FILTER_ITEM_GROUP(L"Vocal Isolation / Karaoke");
FILTER_ITEM_SELECT::ITEM pv_vocal_modes[] = {
    { L"Off",                      0 },
    { L"Vocal Isolation (Center)", 1 },
    { L"Karaoke Vocal Remover",    2 },
    { nullptr, 0 }
};
auto pv_vmode     = FILTER_ITEM_SELECT(L"Vocal Mode", 0, pv_vocal_modes);
auto pv_vstr      = FILTER_ITEM_TRACK(L"Vocal Strength (%)", 100.0,    0.0,   100.0, 1.0);
auto pv_vlo       = FILTER_ITEM_TRACK(L"Sub Keep Cut (Hz)",  140.0,   60.0,   400.0, 1.0);
auto pv_vhi       = FILTER_ITEM_TRACK(L"Vocal High (Hz)",   8000.0, 3000.0, 16000.0, 50.0);
auto pv_keep_sub  = FILTER_ITEM_CHECK(L"Keep Sub-Bass Mono", true);

auto pv_grp_sub   = FILTER_ITEM_GROUP(L"Sub-Bass Exciter");
auto pv_excite    = FILTER_ITEM_TRACK(L"Sub Exciter (%)",      0.0,    0.0,   100.0, 1.0);

void* g_pv_items[] = {
    &pv_grp_pitch, &pv_semi, &pv_cents,
    &pv_grp_vocal, &pv_vmode, &pv_vstr, &pv_vlo, &pv_vhi, &pv_keep_sub,
    &pv_grp_sub,   &pv_excite,
    nullptr
};

bool proc_pitch_vocal(FILTER_PROC_AUDIO* audio) {
    PitchVocalParams p{};
    p.semitones      = safe_finite_d(pv_semi.value, 0.0);
    p.cents          = safe_finite_d(pv_cents.value, 0.0);
    p.vocal_mode     = static_cast<VocalMode>(std::clamp(pv_vmode.value, 0, 2));
    p.vocal_strength = safe_finite_d(pv_vstr.value, 100.0) * 0.01;
    p.vocal_low_hz   = safe_finite_d(pv_vlo.value, 140.0);
    p.vocal_high_hz  = safe_finite_d(pv_vhi.value, 8000.0);
    p.keep_subbass   = pv_keep_sub.value;
    p.sub_excite     = safe_finite_d(pv_excite.value, 0.0) * 0.01;

    return run_planar_audio_filter(audio, g_fb_pv, [&](PitchVocalState& st, float* l, float* r, int n, int sr) {
        st.process_block(l, r, n, sr, p);
    });
}

}

FILTER_PLUGIN_TABLE g_filter_eq = {
    FILTER_PLUGIN_TABLE::FLAG_AUDIO,
    L"AudioKit Parametric EQ & Tilt",
    L"AudioKit",
    L"AudioKit 6-Band RBJ Parametric EQ, 24dB/oct Cut, Spectral Tilt & Soft-Clip v1.0.0",
    g_eq_items,
    nullptr,
    proc_eq,
    generic_create<ParametricEqState>,
    generic_destroy<ParametricEqState>
};

FILTER_PLUGIN_TABLE g_filter_dynamics = {
    FILTER_PLUGIN_TABLE::FLAG_AUDIO,
    L"AudioKit Dynamics & LUFS",
    L"AudioKit",
    L"AudioKit 3-Band LR4 Multiband Compressor, ITU-R BS.1770-4 LUFS Normalizer & 4x True-Peak Lookahead Limiter v1.0.0",
    g_dyn_items,
    nullptr,
    proc_dynamics,
    generic_create<DynamicsState>,
    generic_destroy<DynamicsState>
};

FILTER_PLUGIN_TABLE g_filter_reverb = {
    FILTER_PLUGIN_TABLE::FLAG_AUDIO,
    L"AudioKit Hadamard FDN Reverb",
    L"AudioKit",
    L"AudioKit 8-Channel Orthogonal Hadamard FDN Reverb with HF Damping, M/S Width & Haas Delay v1.0.0",
    g_rev_items,
    nullptr,
    proc_reverb,
    generic_create<HadamardReverbState>,
    generic_destroy<HadamardReverbState>
};

FILTER_PLUGIN_TABLE g_filter_pitch_vocal = {
    FILTER_PLUGIN_TABLE::FLAG_AUDIO,
    L"AudioKit Pitch & Vocal Tools",
    L"AudioKit",
    L"AudioKit WSOLA Pitch Shifter, Band-Selective Mid/Side Vocal Isolation/Karaoke & Sub-Bass Exciter v1.0.0",
    g_pv_items,
    nullptr,
    proc_pitch_vocal,
    generic_create<PitchVocalState>,
    generic_destroy<PitchVocalState>
};

void clear_fallback_filter_states() noexcept {
    g_fb_eq.clear();
    g_fb_dyn.clear();
    g_fb_rev.clear();
    g_fb_pv.clear();
}

}
