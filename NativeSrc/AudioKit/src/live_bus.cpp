#include "live_bus.hpp"
#include "audio_simd.hpp"

namespace saudio {

void AudioLiveBusHub::StreamContext::reset_all(int sr) noexcept {
    last_sr        = clamp_sr(sr);
    last_start     = -1;
    last_end       = -1;
    last_filter_id = 0;
    has_interval   = false;
    has_checkpoint = false;
    reset_gen      = lufs_reset_generation();

    try {
        lufs_meter.reset(last_sr);
    } catch (const std::bad_alloc&) {
        lufs_meter.reset_accumulators_keep_filters();
    }
    prev_lufs_cp = Bs1770LoudnessMeter::Checkpoint{};

    core = AnalysisCore{};
    core.ioi_ring.fill(0.5);
    prev_core = core;
    mono_ring.fill(0.0f);
    prev_mono_ring.fill(0.0f);
}

AudioLiveBusHub::AudioLiveBusHub() {
    for (int i = 0; i < kFftN; ++i) {
        m_hann[static_cast<size_t>(i)] = static_cast<float>(
            0.5 * (1.0 - std::cos(kTwoPi * static_cast<double>(i) / static_cast<double>(kFftN - 1))));
    }
    reset();
}

void AudioLiveBusHub::publish_snapshot_locked(const Aul2AudioLiveBus& snap) noexcept {
    std::lock_guard<std::mutex> plk(m_pub_mtx);
    m_pub = snap;
}

void AudioLiveBusHub::reset() noexcept {
    std::lock_guard<std::mutex> lk(m_write_mtx);
    const uint64_t new_gen = bump_lufs_reset_generation();
    for (auto& sp : m_streams) {
        if (sp) {
            sp->reset_all(sp->last_sr);
            sp->reset_gen = new_gen;
        }
    }
    m_tp_hold_dbtp = -144.0f;
    publish_snapshot_locked(make_idle_live_bus());
}

void AudioLiveBusHub::reset_peak_hold() noexcept {
    std::lock_guard<std::mutex> lk(m_write_mtx);
    const uint64_t new_gen = bump_lufs_reset_generation();
    m_tp_hold_dbtp = -144.0f;
    for (auto& sp : m_streams) {
        if (sp) {
            sp->lufs_meter.reset_accumulators_keep_filters();
            sp->core.lufs_m   = -70.0f;
            sp->core.lufs_s   = -70.0f;
            sp->core.lufs_i   = -70.0f;
            sp->core.tp_dbtp  = -144.0f;
            sp->core.dr_lu    = 0.0f;
            sp->has_checkpoint = false;
            sp->reset_gen     = new_gen;
        }
    }
    std::lock_guard<std::mutex> plk(m_pub_mtx);
    m_pub.lufs_momentary = -70.0f;
    m_pub.lufs_short     = -70.0f;
    m_pub.reserved[0]    = -70.0f;
    m_pub.reserved[1]    = -144.0f;
    m_pub.reserved[3]    = 0.0f;
    m_pub.reserved[4]    = -144.0f;
}

AudioLiveBusHub::StreamContext* AudioLiveBusHub::get_or_create_stream_locked(int64_t stream_id, int sr) noexcept {
    size_t free_idx   = kMaxStreams;
    size_t oldest_idx = 0;
    uint64_t oldest_tick = UINT64_MAX;

    for (size_t i = 0; i < kMaxStreams; ++i) {
        if (m_streams[i]) {
            if (m_streams[i]->stream_id == stream_id) {
                m_streams[i]->lru_tick = ++m_lru_clock;
                return m_streams[i].get();
            }
            if (m_streams[i]->lru_tick < oldest_tick) {
                oldest_tick = m_streams[i]->lru_tick;
                oldest_idx  = i;
            }
        } else if (free_idx == kMaxStreams) {
            free_idx = i;
        }
    }

    const size_t slot = (free_idx < kMaxStreams) ? free_idx : oldest_idx;
    if (!m_streams[slot]) {
        try {
            m_streams[slot] = std::make_unique<StreamContext>();
        } catch (const std::bad_alloc&) {
            return nullptr;
        }
    }
    m_streams[slot]->stream_id = stream_id;
    m_streams[slot]->lru_tick  = ++m_lru_clock;
    m_streams[slot]->reset_all(sr);
    return m_streams[slot].get();
}

double AudioLiveBusHub::active_stream_time_sec(int64_t stream_id) const noexcept {
    std::lock_guard<std::mutex> lk(m_write_mtx);
    for (const auto& sp : m_streams) {
        if (sp && sp->stream_id == stream_id) {
            return sp->core.time_sec;
        }
    }
    return 0.0;
}

void AudioLiveBusHub::analyze_fft_and_pitch(StreamContext& sc, int sr, double hop_dt_sec) noexcept {
    auto& c = sc.core;

    // Unwrap the most recent kFftN samples chronologically from rolling kPitchRingN ring
    std::array<float, kFftN> linear_mono{};
    const int fft_start = (c.mono_wr - kFftN) & (kPitchRingN - 1);
    for (int i = 0; i < kFftN; ++i) {
        const int idx = (fft_start + i) & (kPitchRingN - 1);
        linear_mono[static_cast<size_t>(i)] = sc.mono_ring[static_cast<size_t>(idx)];
    }

    simd_apply_hann_window(linear_mono.data(), m_hann.data(), m_fft_re.data(), m_fft_im.data(), kFftN);
    fft_radix2_inplace(m_fft_re.data(), m_fft_im.data(), kFftN, false);

    auto hz_to_bin = [&](double hz) noexcept -> int {
        return std::clamp(static_cast<int>(std::lround(hz * static_cast<double>(kFftN) / static_cast<double>(sr))),
                          1, kBins - 1);
    };
    const int b_bass_lo = hz_to_bin(20.0);
    const int b_bass_hi = hz_to_bin(250.0);
    const int b_mid_hi  = hz_to_bin(4000.0);
    const int b_hi_hi   = hz_to_bin(std::min(16000.0, static_cast<double>(sr) * 0.48));

    double e_bass = 0.0, e_mid = 0.0, e_hi = 0.0;
    int c_bass = 0, c_mid = 0, c_hi = 0;
    double flux = 0.0;
    const float inv_n = 2.0f / static_cast<float>(kFftN);

    for (int k = 1; k < kBins; ++k) {
        const float re   = m_fft_re[static_cast<size_t>(k)] * inv_n;
        const float im   = m_fft_im[static_cast<size_t>(k)] * inv_n;
        const float mag  = std::sqrt(re * re + im * im);
        const float lm   = std::log1p(100.0f * mag);
        const float diff = lm - c.prev_logmag[static_cast<size_t>(k)];
        if (diff > 0.0f && k <= b_hi_hi) {
            flux += static_cast<double>(diff);
        }
        c.prev_logmag[static_cast<size_t>(k)] = lm;

        if (k >= b_bass_lo && k <= b_bass_hi) { e_bass += static_cast<double>(mag) * mag; ++c_bass; }
        else if (k > b_bass_hi && k <= b_mid_hi) { e_mid += static_cast<double>(mag) * mag; ++c_mid; }
        else if (k > b_mid_hi && k <= b_hi_hi) { e_hi += static_cast<double>(mag) * mag; ++c_hi; }
    }

    const float raw_bass = static_cast<float>(std::sqrt(e_bass / static_cast<double>(std::max(1, c_bass))) * 4.0);
    const float raw_mid  = static_cast<float>(std::sqrt(e_mid  / static_cast<double>(std::max(1, c_mid)))  * 6.0);
    const float raw_hi   = static_cast<float>(std::sqrt(e_hi   / static_cast<double>(std::max(1, c_hi)))   * 8.0);
    c.bass   = clamp_f(0.45f * c.bass   + 0.55f * raw_bass, 0.0f, 4.0f);
    c.mid    = clamp_f(0.45f * c.mid    + 0.55f * raw_mid,  0.0f, 4.0f);
    c.treble = clamp_f(0.45f * c.treble + 0.55f * raw_hi,   0.0f, 4.0f);

    const double norm_flux = flux / static_cast<double>(std::max(1, b_hi_hi));
    c.flux_ema = (c.flux_ema <= 1.0e-6) ? norm_flux : (0.90 * c.flux_ema + 0.10 * norm_flux);
    const double onset_ratio = (c.flux_ema > 1.0e-5) ? ((norm_flux - c.flux_ema * 1.15) / (c.flux_ema * 2.5)) : 0.0;
    c.onset = clamp_f(static_cast<float>(onset_ratio), 0.0f, 1.0f);

    // Adaptive beat pulse & online IOI BPM tracker (exact hop_dt_sec — M03)
    c.beat_env *= std::exp(-hop_dt_sec / 0.14);
    const double since_last = c.time_sec - c.last_onset_sec;
    if (c.onset > 0.35f && since_last > 0.22) {
        c.beat_env = 1.0;
        if (since_last >= 0.25 && since_last <= 1.50) {
            c.ioi_ring[static_cast<size_t>(c.ioi_pos)] = since_last;
            c.ioi_pos = (c.ioi_pos + 1) % static_cast<int>(c.ioi_ring.size());
            if (c.ioi_cnt < static_cast<int>(c.ioi_ring.size())) ++c.ioi_cnt;
            if (c.ioi_cnt >= 3) {
                std::array<double, 16> tmp = c.ioi_ring;
                std::sort(tmp.begin(), tmp.begin() + c.ioi_cnt);
                const double med_ioi = tmp[static_cast<size_t>(c.ioi_cnt / 2)];
                double bpm = 60.0 / std::max(med_ioi, 0.25);
                while (bpm < 70.0) bpm *= 2.0;
                while (bpm > 180.0) bpm *= 0.5;
                c.est_bpm = clamp_f(static_cast<float>(0.8 * c.est_bpm + 0.2 * bpm), 60.0f, 200.0f);
            }
        }
        c.last_onset_sec = c.time_sec;
    }

    // M04: Sample-rate-adaptive YIN CMNDF fundamental pitch estimator (60..1200 Hz across 44.1/48/96/192/384 kHz)
    const double sig_e = simd_sum_squares(linear_mono.data(), kFftN) / static_cast<double>(kFftN);
    if (sig_e < 1.0e-6) {
        c.est_pitch_hz = 0.0f;
        return;
    }

    // Decimate to ~22-24 kHz effective rate via boxcar anti-aliasing average
    const int decim = std::max(1, sr / 22000);
    const double eff_sr = static_cast<double>(sr) / static_cast<double>(decim);
    const int tau_min = std::max(8, static_cast<int>(std::floor(eff_sr / 1250.0)));
    const int tau_max_want = static_cast<int>(std::ceil(eff_sr / 60.0));

    constexpr int kMaxDecimBuf = 1024;
    const int avail_raw = static_cast<int>(std::min<int64_t>(c.total_samples, kPitchRingN));
    const int avail_decim = std::min(kMaxDecimBuf, avail_raw / decim);
    const int win_len = std::min(480, avail_decim / 2 - 2);
    const int tau_max = std::min({ tau_max_want, avail_decim - win_len - 2, 480 });
    if (win_len < 64 || tau_max <= tau_min + 2) {
        c.est_pitch_hz = 0.0f;
        return;
    }

    const int use_decim = win_len + tau_max + 2;
    const int raw_needed = use_decim * decim;
    const int raw_start = (c.mono_wr - raw_needed) & (kPitchRingN - 1);

    std::array<float, kMaxDecimBuf> dec{};
    const float inv_decim = 1.0f / static_cast<float>(decim);
    for (int i = 0; i < use_decim; ++i) {
        float acc = 0.0f;
        const int base = (raw_start + i * decim) & (kPitchRingN - 1);
        for (int d = 0; d < decim; ++d) {
            acc += sc.mono_ring[static_cast<size_t>((base + d) & (kPitchRingN - 1))];
        }
        dec[static_cast<size_t>(i)] = acc * inv_decim;
    }

    // Compute CMNDF cleanly for lags 1 .. tau_max + 1
    std::array<float, 512> cmndf{};
    cmndf[0] = 1.0f;
    double running_sum = 0.0;
    const int max_eval = std::min(tau_max + 1, 511);

    for (int tau = 1; tau <= max_eval; ++tau) {
        double diff_sq = 0.0;
        for (int j = 0; j < win_len; ++j) {
            const double d = static_cast<double>(dec[static_cast<size_t>(j)])
                           - static_cast<double>(dec[static_cast<size_t>(j + tau)]);
            diff_sq += d * d;
        }
        running_sum += diff_sq;
        cmndf[static_cast<size_t>(tau)] = (running_sum > 1.0e-12)
                                              ? static_cast<float>(diff_sq * static_cast<double>(tau) / running_sum)
                                              : 1.0f;
    }

    // Strictly separate first-below-threshold dip from fallback global minimum (fixes octave-doubling hijack!)
    int   chosen_tau = -1;
    float chosen_val = 1.0f;

    for (int tau = tau_min; tau <= tau_max; ++tau) {
        if (cmndf[static_cast<size_t>(tau)] < 0.18f) {
            while (tau + 1 <= tau_max && cmndf[static_cast<size_t>(tau + 1)] < cmndf[static_cast<size_t>(tau)]) {
                ++tau;
            }
            chosen_tau = tau;
            chosen_val = cmndf[static_cast<size_t>(tau)];
            break;
        }
    }

    if (chosen_tau < 0) {
        int   global_tau = -1;
        float global_val = 1.0f;
        for (int tau = tau_min; tau <= tau_max; ++tau) {
            const float v = cmndf[static_cast<size_t>(tau)];
            if (v < global_val) {
                global_val = v;
                global_tau = tau;
            }
        }
        if (global_tau >= tau_min && global_val < 0.25f) {
            chosen_tau = global_tau;
            chosen_val = global_val;
        }
    }

    if (chosen_tau >= tau_min && chosen_tau <= tau_max && chosen_val < 0.25f) {
        double better_tau = static_cast<double>(chosen_tau);
        if (chosen_tau > tau_min && chosen_tau + 1 <= max_eval) {
            const double s0 = cmndf[static_cast<size_t>(chosen_tau - 1)];
            const double s1 = cmndf[static_cast<size_t>(chosen_tau)];
            const double s2 = cmndf[static_cast<size_t>(chosen_tau + 1)];
            const double denom = 2.0 * (s0 - 2.0 * s1 + s2);
            if (std::fabs(denom) > 1.0e-9) {
                better_tau += clamp_d((s0 - s2) / denom, -0.5, 0.5);
            }
        }
        c.est_pitch_hz = clamp_f(static_cast<float>(eff_sr / better_tau), 55.0f, 1300.0f);
    } else {
        c.est_pitch_hz = 0.0f;
    }
}

void AudioLiveBusHub::ingest_block(
    const float*             l,
    const float*             r,
    int                      n,
    int                      sample_rate,
    uint64_t                 frame_id,
    const DynamicsTelemetry* dyn_opt,
    int64_t                  stream_id,
    int64_t                  filter_id,
    int64_t                  sample_index) noexcept
{
    if (!is_audiokit_enabled() || !l || n <= 0) return;
    const int sr = clamp_sr(sample_rate);
    const bool stereo = (r != nullptr);

    std::lock_guard<std::mutex> lk(m_write_mtx);
    StreamContext* sc_ptr = get_or_create_stream_locked(stream_id, sr);
    if (!sc_ptr) return;
    StreamContext& sc = *sc_ptr;

    // M02: Full reset on sample-rate change
    if (sr != sc.last_sr) {
        sc.reset_all(sr);
    }

    // M19: Sync reset generation if peak/LUFS reset occurred
    const uint64_t cur_gen = lufs_reset_generation();
    if (sc.reset_gen != cur_gen) {
        sc.lufs_meter.reset_accumulators_keep_filters();
        sc.core.lufs_m    = -70.0f;
        sc.core.lufs_s    = -70.0f;
        sc.core.lufs_i    = -70.0f;
        sc.core.tp_dbtp   = -144.0f;
        sc.core.dr_lu     = 0.0f;
        sc.has_checkpoint = false;
        sc.reset_gen      = cur_gen;
    }

    // M02: Interval deduplication for chained filters & clean reset on seek/discontinuity
    if (sample_index >= 0) {
        const int64_t seg_start = sample_index;
        const int64_t seg_end   = sample_index + static_cast<int64_t>(n);

        if (sc.has_interval && seg_start == sc.last_start && seg_end == sc.last_end && sc.has_checkpoint) {
            // Same interval re-submitted (e.g. downstream filter in EQ -> Dynamics chain):
            // rollback to pre-interval checkpoint so time advances by n/sr, NOT 2n/sr!
            sc.core      = sc.prev_core;
            sc.mono_ring = sc.prev_mono_ring;
            sc.lufs_meter.rollback_block(sc.prev_lufs_cp);
            sc.last_filter_id = filter_id;
        } else if (!sc.has_interval || seg_start == sc.last_end) {
            // Contiguous forward progression on this stream
            sc.prev_core      = sc.core;
            sc.prev_mono_ring = sc.mono_ring;
            sc.lufs_meter.begin_block(sc.prev_lufs_cp);
            sc.has_checkpoint = true;
            sc.last_start     = seg_start;
            sc.last_end       = seg_end;
            sc.last_filter_id = filter_id;
            sc.has_interval   = true;
        } else {
            // Backward seek, jump, or partial overlap discontinuity -> clean reset!
            sc.reset_all(sr);
            sc.prev_core      = sc.core;
            sc.prev_mono_ring = sc.mono_ring;
            sc.lufs_meter.begin_block(sc.prev_lufs_cp);
            sc.has_checkpoint = true;
            sc.last_start     = seg_start;
            sc.last_end       = seg_end;
            sc.last_filter_id = filter_id;
            sc.has_interval   = true;
        }
    }

    auto& c = sc.core;
    double sq = simd_sum_squares(l, n);
    if (stereo) sq = 0.5 * (sq + simd_sum_squares(r, n));
    const float rms_lin = static_cast<float>(std::sqrt(sq / static_cast<double>(n)));

    float peak_lin = 0.0f;
    for (int i = 0; i < n; ++i) {
        const float sl   = sanitize_sample(l[i]);
        const float sr_v = stereo ? sanitize_sample(r[i]) : sl;
        peak_lin = std::max({ peak_lin, std::fabs(sl), std::fabs(sr_v) });

        // M06: Unified ITU-R BS.1770-4 400ms overlapping + absolute/relative gated LUFS
        sc.lufs_meter.process_sample(static_cast<double>(sl), static_cast<double>(sr_v), stereo);

        // M03: Incremental exact-hop (256 samples) Live MIR processing & exact sample clock
        sc.mono_ring[static_cast<size_t>(c.mono_wr)] = 0.5f * (sl + sr_v);
        c.mono_wr = (c.mono_wr + 1) & (kPitchRingN - 1);
        ++c.mono_since;
        ++c.total_samples;
        if (c.mono_since >= kMirHop) {
            c.mono_since -= kMirHop;
            const double hop_dt = static_cast<double>(kMirHop) / static_cast<double>(sr);
            c.time_sec = static_cast<double>(c.total_samples) / static_cast<double>(sr);
            analyze_fft_and_pitch(sc, sr, hop_dt);
        }
    }
    c.time_sec = static_cast<double>(c.total_samples) / static_cast<double>(sr);

    // 4x True-Peak over block in 256-sample chunks (zero heap allocs!)
    const auto& tbl = get_bs1770_true_peak_table();
    float tp_max = peak_lin;
    for (int off = 0; off < n; off += 256) {
        const int cnt = std::min(256, n - off);
        std::memcpy(m_tp_pad.data(), c.tp_hist_l.data(), 11u * sizeof(float));
        std::memcpy(m_tp_pad.data() + 11u, l + off, static_cast<size_t>(cnt) * sizeof(float));
        std::memcpy(c.tp_hist_l.data(), m_tp_pad.data() + cnt, 11u * sizeof(float));
        simd_true_peak_4x_fir12_block(m_tp_pad.data(), cnt, tbl.phase1, tbl.phase2, tbl.phase3, m_tp_pk.data());
        for (int k = 0; k < cnt; ++k) tp_max = std::max(tp_max, m_tp_pk[static_cast<size_t>(k)]);

        if (stereo) {
            std::memcpy(m_tp_pad.data(), c.tp_hist_r.data(), 11u * sizeof(float));
            std::memcpy(m_tp_pad.data() + 11u, r + off, static_cast<size_t>(cnt) * sizeof(float));
            std::memcpy(c.tp_hist_r.data(), m_tp_pad.data() + cnt, 11u * sizeof(float));
            simd_true_peak_4x_fir12_block(m_tp_pad.data(), cnt, tbl.phase1, tbl.phase2, tbl.phase3, m_tp_pk.data());
            for (int k = 0; k < cnt; ++k) tp_max = std::max(tp_max, m_tp_pk[static_cast<size_t>(k)]);
        }
    }

    c.lufs_m  = static_cast<float>(sc.lufs_meter.momentary_lufs());
    c.lufs_s  = static_cast<float>(sc.lufs_meter.short_term_lufs());
    c.lufs_i  = static_cast<float>(sc.lufs_meter.integrated_lufs());
    c.dr_lu   = static_cast<float>(sc.lufs_meter.dynamic_range_lu());
    c.tp_dbtp = static_cast<float>(lin_to_db(static_cast<double>(tp_max)));

    if (dyn_opt) {
        c.gr_db = static_cast<float>(dyn_opt->gain_reduction_db);
        // Dynamics already metered the exact final post-normalization/post-limiter output PCM (M06)
        if (dyn_opt->momentary_lufs > -69.5) c.lufs_m = static_cast<float>(dyn_opt->momentary_lufs);
        if (dyn_opt->short_term_lufs > -69.5) c.lufs_s = static_cast<float>(dyn_opt->short_term_lufs);
        if (dyn_opt->integrated_lufs > -69.5) c.lufs_i = static_cast<float>(dyn_opt->integrated_lufs);
        if (dyn_opt->dynamic_range_lu > 0.0) c.dr_lu = static_cast<float>(dyn_opt->dynamic_range_lu);
    } else {
        c.gr_db *= 0.85f;
    }

    // Update True-Peak Hold (under m_write_mtx)
    if (c.tp_dbtp > m_tp_hold_dbtp) {
        m_tp_hold_dbtp = c.tp_dbtp;
    }

    Aul2AudioLiveBus snap{};
    snap.struct_size    = static_cast<uint32_t>(sizeof(Aul2AudioLiveBus));
    snap.frame_id       = frame_id;
    snap.rms            = rms_lin;
    snap.peak           = peak_lin;
    snap.lufs_momentary = c.lufs_m;
    snap.lufs_short     = c.lufs_s;
    snap.bass           = c.bass;
    snap.mid            = c.mid;
    snap.treble         = c.treble;
    snap.beat           = clamp_f(static_cast<float>(c.beat_env), 0.0f, 1.0f);
    snap.onset          = c.onset;
    snap.bpm            = c.est_bpm;
    snap.pitch_hz       = c.est_pitch_hz;
    snap.reserved[0]    = c.lufs_i;
    snap.reserved[1]    = c.tp_dbtp;
    snap.reserved[2]    = c.gr_db;
    snap.reserved[3]    = c.dr_lu;
    snap.reserved[4]    = m_tp_hold_dbtp;

    publish_snapshot_locked(snap);
}

bool AudioLiveBusHub::read_snapshot(Aul2AudioLiveBus& out) const noexcept {
    if (!is_audiokit_enabled()) {
        out = make_idle_live_bus();
        return false;
    }
    for (int tries = 0; tries < 8; ++tries) {
        std::unique_lock<std::mutex> lk(m_pub_mtx, std::try_to_lock);
        if (lk.owns_lock()) {
            out = m_pub;
            out.struct_size = static_cast<uint32_t>(sizeof(Aul2AudioLiveBus));
            return true;
        }
        _mm_pause();
    }
    return false;
}

AudioLiveBusHub& get_live_bus_hub() noexcept {
    static AudioLiveBusHub* g_hub = new AudioLiveBusHub();
    return *g_hub;
}

} // namespace saudio

extern "C" bool AudioKit_GetLiveBus(Aul2AudioLiveBus* out_bus) {
    if (!out_bus) return false;
    if (out_bus->struct_size != 0u && out_bus->struct_size < static_cast<uint32_t>(sizeof(Aul2AudioLiveBus))) {
        return false;
    }
    return saudio::get_live_bus_hub().read_snapshot(*out_bus);
}
