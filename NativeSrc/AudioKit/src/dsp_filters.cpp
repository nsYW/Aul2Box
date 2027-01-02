#include "common_audio.hpp"
#include "dsp_eq.hpp"
#include "dsp_dynamics.hpp"
#include "dsp_reverb.hpp"
#include "dsp_pitch_vocal.hpp"
#include "dsp_denoise.hpp"
#include "live_bus.hpp"
#include "../../PublicSDK/aul2box_bus.hpp"

#include <chrono>

namespace saudio {

namespace {

template <typename StateT>
struct FallbackStatePool {
    std::mutex map_mtx;
    std::unordered_map<int64_t, std::shared_ptr<StateT>> states;

    std::shared_ptr<StateT> get_or_create(int64_t effect_id) {
        std::lock_guard<std::mutex> lk(map_mtx);
        auto it = states.find(effect_id);
        if (it != states.end() && it->second) return it->second;
        auto ptr = std::make_shared<StateT>();
        states[effect_id] = ptr;
        return ptr;
    }

    void clear() {
        std::unordered_map<int64_t, std::shared_ptr<StateT>> doomed;
        {
            std::lock_guard<std::mutex> lk(map_mtx);
            doomed.swap(states);
        }
        // Destroy removed entries outside map_mtx; in-flight callbacks hold strong shared_ptr refs (M05)!
    }
};

FallbackStatePool<ParametricEqState>    g_fb_eq;
FallbackStatePool<DynamicsState>        g_fb_dyn;
FallbackStatePool<HadamardReverbState>  g_fb_rev;
FallbackStatePool<PitchVocalState>      g_fb_pv;
FallbackStatePool<SpectralDenoiseState> g_fb_denoise;

std::atomic<uint64_t> g_live_frame_counter{ 0 };

template <typename StateT>
struct ResolvedFilterState {
    StateT*                 ptr = nullptr;
    std::shared_ptr<StateT> keep_alive;
};

template <typename StateT>
ResolvedFilterState<StateT> resolve_instance(FILTER_PROC_AUDIO* audio, FallbackStatePool<StateT>& fb) {
    if (audio && g_host_ver.load(std::memory_order_relaxed) >= kVerUserDataSafe && audio->userdata) {
        return { static_cast<StateT*>(audio->userdata), nullptr };
    }
    const int64_t eid = (audio && audio->object) ? audio->object->effect_id : 0;
    auto sp = fb.get_or_create(eid);
    return { sp.get(), std::move(sp) };
}

int64_t resolve_stream_id(const FILTER_PROC_AUDIO* audio) noexcept {
    if (!audio || !audio->object) return 0;
    if (audio->object->id != 0) return audio->object->id;
    if (audio->object->layer != 0) return 0x4000000000000000LL | static_cast<int64_t>(audio->object->layer);
    return 0;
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
bool run_planar_audio_filter(
    FILTER_PROC_AUDIO*        audio,
    FallbackStatePool<StateT>& fb,
    ProcessFn&&               fn,
    bool                      publish_dyn_telem = false)
{
    SAUDIO_FILTER_TRY
    if (!is_audiokit_enabled()) return true;
    if (!audio || !audio->object || !audio->scene || !audio->get_sample_data || !audio->set_sample_data) {
        return true;
    }
    const int n  = audio->object->sample_num;
    const int ch = audio->object->channel_num;
    if (n <= 0 || ch <= 0) return true;
    if (n > 1048576) return true;

    const auto t0 = std::chrono::high_resolution_clock::now();
    const int sr = clamp_sr(audio->scene->sample_rate);
    ResolvedFilterState<StateT> resolved = resolve_instance(audio, fb);
    StateT* st = resolved.ptr;
    if (!st) return true;

    std::lock_guard<std::mutex> lk(st->mtx);

    const int64_t cur_idx   = audio->object->sample_index;
    const int64_t stream_id = resolve_stream_id(audio);
    const int64_t filter_id = audio->object->effect_id;

    try {
        if (st->expected_next_sample != cur_idx || st->last_sample_rate != sr || st->last_channels != ch) {
            st->reset(sr);
            st->last_sample_rate = sr;
            st->last_channels    = ch;
        }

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

        if constexpr (std::is_same_v<StateT, DynamicsState>) {
            if (!st->is_initialized()) {
                st->expected_next_sample = -1;
                return true;
            }
        }
        st->expected_next_sample = cur_idx + static_cast<int64_t>(n);

        // Feed real-time MIR Live Bus & EBU R128 LUFS Dock Panel (M02: pass stream/filter/interval identity)
        const uint64_t fid = (cur_idx >= 0)
                                 ? static_cast<uint64_t>(cur_idx)
                                 : g_live_frame_counter.fetch_add(1, std::memory_order_relaxed);
        if constexpr (std::is_same_v<StateT, DynamicsState>) {
            if (publish_dyn_telem) {
                DynamicsTelemetry dt = st->last_telemetry();
                get_live_bus_hub().ingest_block(st->buf_l.data(), ptr_r, n, sr, fid, &dt, stream_id, filter_id, cur_idx);
            } else {
                get_live_bus_hub().ingest_block(st->buf_l.data(), ptr_r, n, sr, fid, nullptr, stream_id, filter_id, cur_idx);
            }
        } else {
            (void)publish_dyn_telem;
            get_live_bus_hub().ingest_block(st->buf_l.data(), ptr_r, n, sr, fid, nullptr, stream_id, filter_id, cur_idx);
        }

        audio->set_sample_data(st->buf_l.data(), 0);
        if (ch >= 2 && ptr_r) {
            audio->set_sample_data(ptr_r, 1);
        }
    } catch (...) {
        st->expected_next_sample = -1;
        throw;
    }

    const auto t1 = std::chrono::high_resolution_clock::now();
    const double cpu_us = std::chrono::duration<double, std::micro>(t1 - t0).count();
    aul2box_bus::report_gpu_metrics("AudioKit", cpu_us, 0.0, 0.0, 1, 0);
    return true;
    SAUDIO_FILTER_CATCH(true)
}

// 1. 8-Band Fully Parametric Swept RBJ EQ + 24dB/oct Cut + Spectral Tilt
FILTER_ITEM_SELECT::ITEM eq_band_type_opts[] = {
    { L"Bell",       0 },
    { L"Low Shelf",  1 },
    { L"High Shelf", 2 },
    { L"HPF",        3 },
    { L"LPF",        4 },
    { nullptr,       0 }
};

auto eq_grp_b1 = FILTER_ITEM_GROUP(L"Band 1 (Low Shelf / Sub)", true);
auto eq_b1_t   = FILTER_ITEM_SELECT(L"Band 1 Type", 1, eq_band_type_opts);
auto eq_b1_f   = FILTER_ITEM_TRACK(L"Band 1 Freq (Hz)",    80.0,   20.0, 20000.0, 1.0);
auto eq_b1_q   = FILTER_ITEM_TRACK(L"Band 1 Q",             0.71,   0.1,    18.0, 0.05);
auto eq_b1_g   = FILTER_ITEM_TRACK(L"Band 1 Gain (dB)",     0.0,  -24.0,    24.0, 0.1);

auto eq_grp_b2 = FILTER_ITEM_GROUP(L"Band 2 (Bass)", false);
auto eq_b2_t   = FILTER_ITEM_SELECT(L"Band 2 Type", 0, eq_band_type_opts);
auto eq_b2_f   = FILTER_ITEM_TRACK(L"Band 2 Freq (Hz)",   160.0,   20.0, 20000.0, 1.0);
auto eq_b2_q   = FILTER_ITEM_TRACK(L"Band 2 Q",             1.00,   0.1,    18.0, 0.05);
auto eq_b2_g   = FILTER_ITEM_TRACK(L"Band 2 Gain (dB)",     0.0,  -24.0,    24.0, 0.1);

auto eq_grp_b3 = FILTER_ITEM_GROUP(L"Band 3 (Low Mid)", false);
auto eq_b3_t   = FILTER_ITEM_SELECT(L"Band 3 Type", 0, eq_band_type_opts);
auto eq_b3_f   = FILTER_ITEM_TRACK(L"Band 3 Freq (Hz)",   350.0,   20.0, 20000.0, 1.0);
auto eq_b3_q   = FILTER_ITEM_TRACK(L"Band 3 Q",             1.00,   0.1,    18.0, 0.05);
auto eq_b3_g   = FILTER_ITEM_TRACK(L"Band 3 Gain (dB)",     0.0,  -24.0,    24.0, 0.1);

auto eq_grp_b4 = FILTER_ITEM_GROUP(L"Band 4 (Mid)", true);
auto eq_b4_t   = FILTER_ITEM_SELECT(L"Band 4 Type", 0, eq_band_type_opts);
auto eq_b4_f   = FILTER_ITEM_TRACK(L"Band 4 Freq (Hz)",  1000.0,   20.0, 20000.0, 1.0);
auto eq_b4_q   = FILTER_ITEM_TRACK(L"Band 4 Q",             1.00,   0.1,    18.0, 0.05);
auto eq_b4_g   = FILTER_ITEM_TRACK(L"Band 4 Gain (dB)",     0.0,  -24.0,    24.0, 0.1);

auto eq_grp_b5 = FILTER_ITEM_GROUP(L"Band 5 (Upper Mid)", false);
auto eq_b5_t   = FILTER_ITEM_SELECT(L"Band 5 Type", 0, eq_band_type_opts);
auto eq_b5_f   = FILTER_ITEM_TRACK(L"Band 5 Freq (Hz)",  2500.0,   20.0, 20000.0, 1.0);
auto eq_b5_q   = FILTER_ITEM_TRACK(L"Band 5 Q",             1.00,   0.1,    18.0, 0.05);
auto eq_b5_g   = FILTER_ITEM_TRACK(L"Band 5 Gain (dB)",     0.0,  -24.0,    24.0, 0.1);

auto eq_grp_b6 = FILTER_ITEM_GROUP(L"Band 6 (Presence)", false);
auto eq_b6_t   = FILTER_ITEM_SELECT(L"Band 6 Type", 0, eq_band_type_opts);
auto eq_b6_f   = FILTER_ITEM_TRACK(L"Band 6 Freq (Hz)",  5000.0,   20.0, 20000.0, 1.0);
auto eq_b6_q   = FILTER_ITEM_TRACK(L"Band 6 Q",             1.20,   0.1,    18.0, 0.05);
auto eq_b6_g   = FILTER_ITEM_TRACK(L"Band 6 Gain (dB)",     0.0,  -24.0,    24.0, 0.1);

auto eq_grp_b7 = FILTER_ITEM_GROUP(L"Band 7 (Brilliance)", false);
auto eq_b7_t   = FILTER_ITEM_SELECT(L"Band 7 Type", 0, eq_band_type_opts);
auto eq_b7_f   = FILTER_ITEM_TRACK(L"Band 7 Freq (Hz)",  8000.0,   20.0, 20000.0, 1.0);
auto eq_b7_q   = FILTER_ITEM_TRACK(L"Band 7 Q",             1.20,   0.1,    18.0, 0.05);
auto eq_b7_g   = FILTER_ITEM_TRACK(L"Band 7 Gain (dB)",     0.0,  -24.0,    24.0, 0.1);

auto eq_grp_b8 = FILTER_ITEM_GROUP(L"Band 8 (High Shelf / Air)", true);
auto eq_b8_t   = FILTER_ITEM_SELECT(L"Band 8 Type", 2, eq_band_type_opts);
auto eq_b8_f   = FILTER_ITEM_TRACK(L"Band 8 Freq (Hz)", 12000.0,   20.0, 20000.0, 1.0);
auto eq_b8_q   = FILTER_ITEM_TRACK(L"Band 8 Q",             0.71,   0.1,    18.0, 0.05);
auto eq_b8_g   = FILTER_ITEM_TRACK(L"Band 8 Gain (dB)",     0.0,  -24.0,    24.0, 0.1);

auto eq_grp_cut   = FILTER_ITEM_GROUP(L"Cut & Tilt");
auto eq_hpf       = FILTER_ITEM_TRACK(L"HPF Cut (Hz)",       20.0,    20.0,  500.0, 1.0);
auto eq_lpf       = FILTER_ITEM_TRACK(L"LPF Cut (Hz)",    22000.0,  1000.0,22000.0, 10.0);
auto eq_tilt      = FILTER_ITEM_TRACK(L"Spectral Tilt",       0.0,    -6.0,    6.0, 0.1);
auto eq_grp_out   = FILTER_ITEM_GROUP(L"Output");
auto eq_out_gain  = FILTER_ITEM_TRACK(L"Output Gain (dB)",    0.0,   -24.0,   24.0, 0.1);
auto eq_soft_clip = FILTER_ITEM_CHECK(L"Soft-Clip Limiter",   true);

void* g_eq_items[] = {
    &eq_grp_b1, &eq_b1_t, &eq_b1_f, &eq_b1_q, &eq_b1_g,
    &eq_grp_b2, &eq_b2_t, &eq_b2_f, &eq_b2_q, &eq_b2_g,
    &eq_grp_b3, &eq_b3_t, &eq_b3_f, &eq_b3_q, &eq_b3_g,
    &eq_grp_b4, &eq_b4_t, &eq_b4_f, &eq_b4_q, &eq_b4_g,
    &eq_grp_b5, &eq_b5_t, &eq_b5_f, &eq_b5_q, &eq_b5_g,
    &eq_grp_b6, &eq_b6_t, &eq_b6_f, &eq_b6_q, &eq_b6_g,
    &eq_grp_b7, &eq_b7_t, &eq_b7_f, &eq_b7_q, &eq_b7_g,
    &eq_grp_b8, &eq_b8_t, &eq_b8_f, &eq_b8_q, &eq_b8_g,
    &eq_grp_cut, &eq_hpf, &eq_lpf, &eq_tilt,
    &eq_grp_out, &eq_out_gain, &eq_soft_clip,
    nullptr
};

bool proc_eq(FILTER_PROC_AUDIO* audio) {
    ParametricEqParams p{};
    auto load_band = [](int idx, FILTER_ITEM_SELECT& t, FILTER_ITEM_TRACK& f, FILTER_ITEM_TRACK& q, FILTER_ITEM_TRACK& g, ParametricEqParams& out) {
        auto& b = out.bands[static_cast<size_t>(idx)];
        b.type    = static_cast<EqBandType>(std::clamp(t.value, 0, 4));
        b.freq_hz = safe_finite_d(f.value, b.freq_hz);
        b.q       = safe_finite_d(q.value, b.q);
        b.gain_db = safe_finite_d(g.value, 0.0);
    };
    load_band(0, eq_b1_t, eq_b1_f, eq_b1_q, eq_b1_g, p);
    load_band(1, eq_b2_t, eq_b2_f, eq_b2_q, eq_b2_g, p);
    load_band(2, eq_b3_t, eq_b3_f, eq_b3_q, eq_b3_g, p);
    load_band(3, eq_b4_t, eq_b4_f, eq_b4_q, eq_b4_g, p);
    load_band(4, eq_b5_t, eq_b5_f, eq_b5_q, eq_b5_g, p);
    load_band(5, eq_b6_t, eq_b6_f, eq_b6_q, eq_b6_g, p);
    load_band(6, eq_b7_t, eq_b7_f, eq_b7_q, eq_b7_g, p);
    load_band(7, eq_b8_t, eq_b8_f, eq_b8_q, eq_b8_g, p);

    p.hpf_hz      = safe_finite_d(eq_hpf.value, 20.0);
    p.lpf_hz      = safe_finite_d(eq_lpf.value, 22000.0);
    p.tilt_db_oct = safe_finite_d(eq_tilt.value, 0.0);
    p.output_db   = safe_finite_d(eq_out_gain.value, 0.0);
    p.soft_clip   = eq_soft_clip.value;

    return run_planar_audio_filter(audio, g_fb_eq, [&](ParametricEqState& st, float* l, float* r, int n, int sr) {
        st.process_block(l, r, n, sr, p);
    });
}

// 2. LR4 Multiband Dynamics, Sidechain Ducking, LUFS & O(1) True-Peak Limiter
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

FILTER_ITEM_SELECT::ITEM dyn_sc_mode_opts[] = {
    { L"Off",                 0 },
    { L"Send Key to Bus",     1 },
    { L"Duck from Bus",       2 },
    { L"Internal RMS Duck",   3 },
    { nullptr,                0 }
};

auto dyn_grp_sc     = FILTER_ITEM_GROUP(L"Sidechain Ducking", false);
auto dyn_sc_mode    = FILTER_ITEM_SELECT(L"SC Mode",            0, dyn_sc_mode_opts);
auto dyn_sc_bus     = FILTER_ITEM_TRACK(L"SC Bus (1-4)",        1.0,    1.0,    4.0,  1.0);
auto dyn_sc_thresh  = FILTER_ITEM_TRACK(L"SC Thresh (dB)",    -24.0,  -48.0,    0.0,  0.5);
auto dyn_sc_depth   = FILTER_ITEM_TRACK(L"SC Depth (dB)",      12.0,    0.0,   36.0,  0.5);
auto dyn_sc_atk     = FILTER_ITEM_TRACK(L"SC Attack (ms)",     10.0,    1.0,  200.0,  1.0);
auto dyn_sc_rel     = FILTER_ITEM_TRACK(L"SC Release (ms)",   200.0,   20.0, 1500.0,  5.0);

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
    &dyn_grp_sc,    &dyn_sc_mode, &dyn_sc_bus, &dyn_sc_thresh, &dyn_sc_depth, &dyn_sc_atk, &dyn_sc_rel,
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
    p.sc_mode         = static_cast<SidechainMode>(std::clamp(dyn_sc_mode.value, 0, 3));
    p.sc_bus          = std::clamp(static_cast<int>(std::llround(safe_finite_d(dyn_sc_bus.value, 1.0))), 1, 4);
    p.sc_thresh_db    = safe_finite_d(dyn_sc_thresh.value, -24.0);
    p.sc_depth_db     = safe_finite_d(dyn_sc_depth.value, 12.0);
    p.sc_attack_ms    = safe_finite_d(dyn_sc_atk.value, 10.0);
    p.sc_release_ms   = safe_finite_d(dyn_sc_rel.value, 200.0);
    p.lufs_enable     = dyn_lufs_en.value;
    p.lufs_target     = safe_finite_d(dyn_lufs_tgt.value, -14.0);
    p.limiter_enable  = dyn_lim_en.value;
    p.ceiling_db      = safe_finite_d(dyn_lim_ceil.value, -0.3);
    p.lookahead_ms    = safe_finite_d(dyn_lim_la.value, 3.0);

    const int64_t sc_src = (audio && audio->object) ? audio->object->effect_id : 0;
    const int64_t sc_idx = (audio && audio->object) ? audio->object->sample_index : -1;
    return run_planar_audio_filter(audio, g_fb_dyn, [&](DynamicsState& st, float* l, float* r, int n, int sr) {
        st.process_block(l, r, n, sr, p, sc_src, sc_idx);
    }, true);
}

// 3. Hadamard FDN & Zero-Latency FFT Partitioned Convolution Reverb
FILTER_ITEM_SELECT::ITEM rev_engine_opts[] = {
    { L"8-Ch Hadamard FDN", 0 },
    { L"FFT Convolution",   1 },
    { nullptr,              0 }
};

FILTER_ITEM_SELECT::ITEM rev_preset_opts[] = {
    { L"Concert Hall",  0 },
    { L"Studio Room",   1 },
    { L"Vintage Plate", 2 },
    { L"Cathedral",     3 },
    { nullptr,          0 }
};

auto rev_grp_space  = FILTER_ITEM_GROUP(L"Reverb Engine & Space");
auto rev_engine     = FILTER_ITEM_SELECT(L"Reverb Engine",    0, rev_engine_opts);
auto rev_ir_preset  = FILTER_ITEM_SELECT(L"IR Preset",        0, rev_preset_opts);
auto rev_ir_file    = FILTER_ITEM_FILE(L"IR WAV File",       L"", L"WAV Impulse (*.wav)\0*.wav\0All Files (*.*)\0*.*\0");
auto rev_predelay   = FILTER_ITEM_TRACK(L"Pre-Delay (ms)",    15.0,   0.0,  200.0, 0.5);
auto rev_room       = FILTER_ITEM_TRACK(L"Room Size",          1.0,  0.25,   2.50, 0.01);
auto rev_rt60       = FILTER_ITEM_TRACK(L"Decay RT60 (s)",     2.0,   0.1,   12.0, 0.05);
auto rev_damp       = FILTER_ITEM_TRACK(L"HF Damping (%)",    35.0,   0.0,   95.0, 0.5);
auto rev_grp_stereo = FILTER_ITEM_GROUP(L"Stereo & Mix");
auto rev_mix        = FILTER_ITEM_TRACK(L"Wet Mix (%)",       30.0,   0.0,  100.0, 0.5);
auto rev_width      = FILTER_ITEM_TRACK(L"Stereo Width (%)", 100.0,   0.0,  200.0, 1.0);
auto rev_haas       = FILTER_ITEM_TRACK(L"Haas Delay (ms)",    0.0, -30.0,   30.0, 0.1);

void* g_rev_items[] = {
    &rev_grp_space, &rev_engine, &rev_ir_preset, &rev_ir_file, &rev_predelay, &rev_room, &rev_rt60, &rev_damp,
    &rev_grp_stereo, &rev_mix, &rev_width, &rev_haas,
    nullptr
};

bool proc_reverb(FILTER_PROC_AUDIO* audio) {
    ReverbParams p{};
    p.engine       = static_cast<ReverbEngine>(std::clamp(rev_engine.value, 0, 1));
    p.ir_preset    = static_cast<ReverbIrPreset>(std::clamp(rev_ir_preset.value, 0, 3));
    if (rev_ir_file.value && rev_ir_file.value[0] != L'\0') {
        p.ir_wav_path = rev_ir_file.value;
    }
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

// 4. WSOLA Pitch & Vocal Tools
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

// 5. STFT Ephraim-Malah Wiener Spectral De-Noise
auto dn_grp_main   = FILTER_ITEM_GROUP(L"STFT Spectral De-Noise");
auto dn_reduction  = FILTER_ITEM_TRACK(L"Reduction (dB)",      12.0,   0.0,  36.0, 0.5);
auto dn_sens       = FILTER_ITEM_TRACK(L"Sensitivity",          1.5,   0.5,   4.0, 0.05);
auto dn_floor      = FILTER_ITEM_TRACK(L"Noise Floor (dB)",   -24.0, -60.0,  -6.0, 0.5);
auto dn_smooth     = FILTER_ITEM_TRACK(L"Musical Smooth",       0.85,  0.0,   0.98, 0.01);
auto dn_learn      = FILTER_ITEM_CHECK(L"Learn Noise Floor",   false);
auto dn_wet        = FILTER_ITEM_TRACK(L"Wet Mix (%)",        100.0,   0.0, 100.0, 1.0);

void* g_denoise_items[] = {
    &dn_grp_main, &dn_reduction, &dn_sens, &dn_floor, &dn_smooth, &dn_learn, &dn_wet,
    nullptr
};

bool proc_denoise(FILTER_PROC_AUDIO* audio) {
    SpectralDenoiseParams p{};
    p.reduction_db = safe_finite_d(dn_reduction.value, 12.0);
    p.sensitivity  = safe_finite_d(dn_sens.value, 1.5);
    p.floor_db     = safe_finite_d(dn_floor.value, -24.0);
    p.smooth       = safe_finite_d(dn_smooth.value, 0.85);
    p.learn_noise  = dn_learn.value;
    p.wet_mix      = safe_finite_d(dn_wet.value, 100.0) * 0.01;

    return run_planar_audio_filter(audio, g_fb_denoise, [&](SpectralDenoiseState& st, float* l, float* r, int n, int sr) {
        st.process_block(l, r, n, sr, p);
    });
}

} // namespace

FILTER_PLUGIN_TABLE g_filter_eq = {
    FILTER_PLUGIN_TABLE::FLAG_AUDIO,
    L"AudioKit Parametric EQ & Tilt",
    L"GfxCore",
    L"AudioKit 8-Band Fully Parametric Swept RBJ EQ (Bell/Shelf/HPF/LPF, Zero-Click Smoothing) & Tilt v1.0.0",
    g_eq_items,
    nullptr,
    proc_eq,
    generic_create<ParametricEqState>,
    generic_destroy<ParametricEqState>
};

FILTER_PLUGIN_TABLE g_filter_dynamics = {
    FILTER_PLUGIN_TABLE::FLAG_AUDIO,
    L"AudioKit Dynamics & LUFS",
    L"GfxCore",
    L"AudioKit 3-Band LR4 Multiband Comp, Cross-Track Sidechain Ducking, EBU R128 LUFS & O(1) 4x True-Peak Limiter v1.0.0",
    g_dyn_items,
    nullptr,
    proc_dynamics,
    generic_create<DynamicsState>,
    generic_destroy<DynamicsState>
};

FILTER_PLUGIN_TABLE g_filter_reverb = {
    FILTER_PLUGIN_TABLE::FLAG_AUDIO,
    L"AudioKit Hadamard FDN Reverb",
    L"GfxCore",
    L"AudioKit 8-Ch Hadamard FDN & Zero-Latency Partitioned FFT Convolution Reverb (WAV IR + Procedural Presets) v1.0.0",
    g_rev_items,
    nullptr,
    proc_reverb,
    generic_create<HadamardReverbState>,
    generic_destroy<HadamardReverbState>
};

FILTER_PLUGIN_TABLE g_filter_pitch_vocal = {
    FILTER_PLUGIN_TABLE::FLAG_AUDIO,
    L"AudioKit Pitch & Vocal Tools",
    L"GfxCore",
    L"AudioKit WSOLA Pitch Shifter, Band-Selective Mid/Side Vocal Isolation/Karaoke & Sub-Bass Exciter v1.0.0",
    g_pv_items,
    nullptr,
    proc_pitch_vocal,
    generic_create<PitchVocalState>,
    generic_destroy<PitchVocalState>
};

FILTER_PLUGIN_TABLE g_filter_denoise = {
    FILTER_PLUGIN_TABLE::FLAG_AUDIO,
    L"AudioKit Spectral De-Noise",
    L"GfxCore",
    L"AudioKit STFT Ephraim-Malah Decision-Directed Wiener Spectral De-Noise & Minimum-Statistics Tracker v1.0.0",
    g_denoise_items,
    nullptr,
    proc_denoise,
    generic_create<SpectralDenoiseState>,
    generic_destroy<SpectralDenoiseState>
};

void clear_fallback_filter_states() noexcept {
    g_fb_eq.clear();
    g_fb_dyn.clear();
    g_fb_rev.clear();
    g_fb_pv.clear();
    g_fb_denoise.clear();
}

}
