#include "live_bus.hpp"
#include "audio_simd.hpp"

namespace saudio {

AudioLiveBusHub::AudioLiveBusHub() {
    for (int i = 0; i < kFftN; ++i) {
        m_hann[static_cast<size_t>(i)] = static_cast<float>(
            0.5 * (1.0 - std::cos(kTwoPi * static_cast<double>(i) / static_cast<double>(kFftN - 1))));
    }
    reset();
}

void AudioLiveBusHub::reset() noexcept {
    std::lock_guard<std::mutex> lk(m_write_mtx);
    m_kw[0].configure(m_last_sr);
    m_kw[1].configure(m_last_sr);
    m_kw[0].reset();
    m_kw[1].reset();
    m_hop_samples    = std::max(64, m_last_sr / 10);
    m_hop_accum_cnt  = 0;
    m_hop_energy_sum = 0.0;
    m_ring_100ms.fill(0.0);
    m_ring_pos       = 0;
    m_ring_filled    = 0;
    m_integ_sum      = 0.0;
    m_integ_cnt      = 0;
    m_tp_hist_l.fill(0.0f);
    m_tp_hist_r.fill(0.0f);
    m_mono_ring.fill(0.0f);
    m_mono_wr        = 0;
    m_mono_since     = 0;
    m_prev_logmag.fill(0.0f);
    m_flux_ema       = 0.0;
    m_beat_env       = 0.0;
    m_time_sec       = 0.0;
    m_last_onset_sec = -10.0;
    m_ioi_ring.fill(0.5);
    m_ioi_pos        = 0;
    m_ioi_cnt        = 0;
    m_est_bpm        = 120.0f;
    m_est_pitch_hz   = 0.0f;
    m_bass = m_mid = m_treble = m_onset = 0.0f;
    m_lufs_m = m_lufs_s = m_lufs_i = -70.0f;
    m_tp_dbtp = -144.0f;
    m_gr_db   = 0.0f;
    m_dr_lu   = 0.0f;
    m_tp_hold_dbtp.store(-144.0f, std::memory_order_relaxed);

    Aul2AudioLiveBus zero{};
    zero.struct_size    = static_cast<uint32_t>(sizeof(Aul2AudioLiveBus));
    zero.lufs_momentary = -70.0f;
    zero.lufs_short     = -70.0f;
    zero.bpm            = 120.0f;
    zero.reserved[0]    = -70.0f;
    zero.reserved[1]    = -144.0f;
    zero.reserved[2]    = 0.0f;
    zero.reserved[3]    = 0.0f;
    zero.reserved[4]    = -144.0f;

    const uint64_t s = m_seq.load(std::memory_order_relaxed);
    m_seq.store(s + 1, std::memory_order_release);
    m_pub = zero;
    m_seq.store(s + 2, std::memory_order_release);
}

void AudioLiveBusHub::reset_peak_hold() noexcept {
    m_tp_hold_dbtp.store(-144.0f, std::memory_order_relaxed);
    std::lock_guard<std::mutex> lk(m_write_mtx);
    m_integ_sum = 0.0;
    m_integ_cnt = 0;
    m_lufs_i    = -70.0f;
    const uint64_t s = m_seq.load(std::memory_order_relaxed);
    m_seq.store(s + 1, std::memory_order_release);
    m_pub.reserved[0] = -70.0f;
    m_pub.reserved[4] = -144.0f;
    m_seq.store(s + 2, std::memory_order_release);
}

void AudioLiveBusHub::analyze_fft_and_pitch(int sr, double block_dt_sec) noexcept {
    // Unwrap rolling mono ring chronologically into windowed FFT buffer
    std::array<float, kFftN> linear_mono{};
    for (int i = 0; i < kFftN; ++i) {
        const int idx = (m_mono_wr + i) & (kFftN - 1);
        linear_mono[static_cast<size_t>(i)] = m_mono_ring[static_cast<size_t>(idx)];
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
        const float re  = m_fft_re[static_cast<size_t>(k)] * inv_n;
        const float im  = m_fft_im[static_cast<size_t>(k)] * inv_n;
        const float mag = std::sqrt(re * re + im * im);
        const float lm  = std::log1p(100.0f * mag);
        const float diff = lm - m_prev_logmag[static_cast<size_t>(k)];
        if (diff > 0.0f && k <= b_hi_hi) {
            flux += static_cast<double>(diff);
        }
        m_prev_logmag[static_cast<size_t>(k)] = lm;

        if (k >= b_bass_lo && k <= b_bass_hi) { e_bass += static_cast<double>(mag) * mag; ++c_bass; }
        else if (k > b_bass_hi && k <= b_mid_hi) { e_mid += static_cast<double>(mag) * mag; ++c_mid; }
        else if (k > b_mid_hi && k <= b_hi_hi) { e_hi += static_cast<double>(mag) * mag; ++c_hi; }
    }

    const float raw_bass = static_cast<float>(std::sqrt(e_bass / static_cast<double>(std::max(1, c_bass))) * 4.0);
    const float raw_mid  = static_cast<float>(std::sqrt(e_mid  / static_cast<double>(std::max(1, c_mid)))  * 6.0);
    const float raw_hi   = static_cast<float>(std::sqrt(e_hi   / static_cast<double>(std::max(1, c_hi)))   * 8.0);
    m_bass   = clamp_f(0.45f * m_bass   + 0.55f * raw_bass, 0.0f, 4.0f);
    m_mid    = clamp_f(0.45f * m_mid    + 0.55f * raw_mid,  0.0f, 4.0f);
    m_treble = clamp_f(0.45f * m_treble + 0.55f * raw_hi,   0.0f, 4.0f);

    const double norm_flux = flux / static_cast<double>(std::max(1, b_hi_hi));
    m_flux_ema = (m_flux_ema <= 1.0e-6) ? norm_flux : (0.90 * m_flux_ema + 0.10 * norm_flux);
    const double onset_ratio = (m_flux_ema > 1.0e-5) ? ((norm_flux - m_flux_ema * 1.15) / (m_flux_ema * 2.5)) : 0.0;
    m_onset = clamp_f(static_cast<float>(onset_ratio), 0.0f, 1.0f);

    // Adaptive beat pulse & online IOI BPM tracker
    m_beat_env *= std::exp(-block_dt_sec / 0.14);
    const double since_last = m_time_sec - m_last_onset_sec;
    if (m_onset > 0.35f && since_last > 0.22) {
        m_beat_env = 1.0;
        if (since_last >= 0.25 && since_last <= 1.50) {
            m_ioi_ring[static_cast<size_t>(m_ioi_pos)] = since_last;
            m_ioi_pos = (m_ioi_pos + 1) % static_cast<int>(m_ioi_ring.size());
            if (m_ioi_cnt < static_cast<int>(m_ioi_ring.size())) ++m_ioi_cnt;
            if (m_ioi_cnt >= 3) {
                std::array<double, 16> tmp = m_ioi_ring;
                std::sort(tmp.begin(), tmp.begin() + m_ioi_cnt);
                double med_ioi = tmp[static_cast<size_t>(m_ioi_cnt / 2)];
                double bpm = 60.0 / std::max(med_ioi, 0.25);
                while (bpm < 70.0) bpm *= 2.0;
                while (bpm > 180.0) bpm *= 0.5;
                m_est_bpm = clamp_f(static_cast<float>(0.8 * m_est_bpm + 0.2 * bpm), 60.0f, 200.0f);
            }
        }
        m_last_onset_sec = m_time_sec;
    }

    // Lightweight YIN CMNDF fundamental pitch estimator (65..1200 Hz)
    const double sig_e = simd_sum_squares(linear_mono.data(), kFftN) / static_cast<double>(kFftN);
    if (sig_e < 1.0e-6) {
        m_est_pitch_hz = 0.0f;
        return;
    }

    const int tau_min = std::max(8, sr / 1200);
    const int tau_max = std::min(kFftN / 2 - 2, sr / 65);
    if (tau_max <= tau_min + 2) {
        m_est_pitch_hz = 0.0f;
        return;
    }

    constexpr int kWin = kFftN / 2;
    std::array<float, kFftN / 2> cmndf{};
    cmndf[0] = 1.0f;
    double running_sum = 0.0;
    int best_tau = -1;
    float best_val = 1.0f;

    for (int tau = 1; tau <= tau_max; ++tau) {
        double diff_sq = 0.0;
        for (int j = 0; j < kWin; j += 2) { // 2x stride keeps real-time YIN under ~40 us!
            const double d = static_cast<double>(linear_mono[static_cast<size_t>(j)])
                           - static_cast<double>(linear_mono[static_cast<size_t>(j + tau)]);
            diff_sq += d * d;
        }
        running_sum += diff_sq;
        const float val = (running_sum > 1.0e-12)
                              ? static_cast<float>(diff_sq * static_cast<double>(tau) / running_sum)
                              : 1.0f;
        cmndf[static_cast<size_t>(tau)] = val;
        if (tau >= tau_min) {
            if (val < 0.18f && best_tau < 0) {
                // Local minimum refinement around first deep dip
                while (tau + 1 <= tau_max) {
                    const int nt = tau + 1;
                    double ds2 = 0.0;
                    for (int j = 0; j < kWin; j += 2) {
                        const double d = static_cast<double>(linear_mono[static_cast<size_t>(j)])
                                       - static_cast<double>(linear_mono[static_cast<size_t>(j + nt)]);
                        ds2 += d * d;
                    }
                    running_sum += ds2;
                    const float nv = (running_sum > 1.0e-12)
                                         ? static_cast<float>(ds2 * static_cast<double>(nt) / running_sum)
                                         : 1.0f;
                    cmndf[static_cast<size_t>(nt)] = nv;
                    if (nv < cmndf[static_cast<size_t>(tau)]) {
                        tau = nt;
                    } else {
                        break;
                    }
                }
                best_tau = tau;
                best_val = cmndf[static_cast<size_t>(tau)];
                break;
            }
            if (val < best_val) {
                best_val = val;
                best_tau = tau;
            }
        }
    }

    if (best_tau >= tau_min && best_tau < tau_max && best_val < 0.25f) {
        // Parabolic interpolation around best_tau
        double better_tau = static_cast<double>(best_tau);
        if (best_tau > tau_min && best_tau + 1 <= tau_max) {
            const double s0 = cmndf[static_cast<size_t>(best_tau - 1)];
            const double s1 = cmndf[static_cast<size_t>(best_tau)];
            const double s2 = cmndf[static_cast<size_t>(best_tau + 1)];
            const double denom = 2.0 * (s0 - 2.0 * s1 + s2);
            if (std::fabs(denom) > 1.0e-9) {
                better_tau += clamp_d((s0 - s2) / denom, -0.5, 0.5);
            }
        }
        m_est_pitch_hz = clamp_f(static_cast<float>(static_cast<double>(sr) / better_tau), 60.0f, 1300.0f);
    } else {
        m_est_pitch_hz = 0.0f;
    }
}

void AudioLiveBusHub::ingest_block(
    const float*             l,
    const float*             r,
    int                      n,
    int                      sample_rate,
    uint64_t                 frame_id,
    const DynamicsTelemetry* dyn_opt) noexcept
{
    if (!is_audiokit_enabled() || !l || n <= 0) return;
    const int sr = clamp_sr(sample_rate);
    const bool stereo = (r != nullptr);

    std::lock_guard<std::mutex> lk(m_write_mtx);
    if (sr != m_last_sr) {
        m_last_sr     = sr;
        m_hop_samples = std::max(64, sr / 10);
        m_kw[0].configure(sr);
        m_kw[1].configure(sr);
        m_kw[0].reset();
        m_kw[1].reset();
    }

    double sq = simd_sum_squares(l, n);
    if (stereo) sq = 0.5 * (sq + simd_sum_squares(r, n));
    const float rms_lin = static_cast<float>(std::sqrt(sq / static_cast<double>(n)));

    float peak_lin = 0.0f;
    for (int i = 0; i < n; ++i) {
        const float sl = sanitize_sample(l[i]);
        const float sr_v = stereo ? sanitize_sample(r[i]) : sl;
        peak_lin = std::max({ peak_lin, std::fabs(sl), std::fabs(sr_v) });

        // Feed K-weighting LUFS accumulator
        const double kl = m_kw[0].process(static_cast<double>(sl));
        const double kr = stereo ? m_kw[1].process(static_cast<double>(sr_v)) : 0.0;
        m_hop_energy_sum += stereo ? (kl * kl + kr * kr) : (kl * kl);
        ++m_hop_accum_cnt;
        if (m_hop_accum_cnt >= m_hop_samples) {
            const double z = m_hop_energy_sum / static_cast<double>(m_hop_accum_cnt);
            m_hop_energy_sum = 0.0;
            m_hop_accum_cnt  = 0;

            m_ring_100ms[static_cast<size_t>(m_ring_pos)] = z;
            m_ring_pos = (m_ring_pos + 1) % 30;
            if (m_ring_filled < 30) ++m_ring_filled;

            const int m_cnt = std::min(4, m_ring_filled);
            double m_sum = 0.0;
            for (int k = 0; k < m_cnt; ++k) {
                m_sum += m_ring_100ms[static_cast<size_t>((m_ring_pos - 1 - k + 30) % 30)];
            }
            const double mz = m_sum / static_cast<double>(std::max(1, m_cnt));
            m_lufs_m = static_cast<float>((mz > 1.0e-12) ? (-0.691 + 10.0 * std::log10(mz)) : -70.0);

            double s_sum = 0.0;
            double lo_lu = 0.0, hi_lu = -70.0;
            int act = 0;
            for (int k = 0; k < m_ring_filled; ++k) {
                const double hz = m_ring_100ms[static_cast<size_t>(k)];
                s_sum += hz;
                if (hz > 1.0e-7) {
                    const double lu = -0.691 + 10.0 * std::log10(hz);
                    if (act == 0) { lo_lu = hi_lu = lu; }
                    else { lo_lu = std::min(lo_lu, lu); hi_lu = std::max(hi_lu, lu); }
                    ++act;
                }
            }
            const double sz = s_sum / static_cast<double>(m_ring_filled);
            m_lufs_s = static_cast<float>((sz > 1.0e-12) ? (-0.691 + 10.0 * std::log10(sz)) : -70.0);
            m_dr_lu  = static_cast<float>((act >= 2) ? clamp_d(hi_lu - lo_lu, 0.0, 40.0) : 0.0);

            const double abs_gate = std::pow(10.0, (-70.0 + 0.691) / 10.0);
            if (z > abs_gate) {
                m_integ_sum += z;
                ++m_integ_cnt;
                const double iz = m_integ_sum / static_cast<double>(m_integ_cnt);
                m_lufs_i = static_cast<float>(-0.691 + 10.0 * std::log10(std::max(iz, 1.0e-12)));
            }
        }

        // Feed rolling 1024-sample mono FFT buffer
        m_mono_ring[static_cast<size_t>(m_mono_wr)] = 0.5f * (sl + sr_v);
        m_mono_wr = (m_mono_wr + 1) & (kFftN - 1);
        ++m_mono_since;
    }

    // 4x True-Peak over block in 256-sample chunks (zero heap allocs!)
    const auto& tbl = get_bs1770_true_peak_table();
    float tp_max = peak_lin;
    for (int off = 0; off < n; off += 256) {
        const int cnt = std::min(256, n - off);
        std::memcpy(m_tp_pad.data(), m_tp_hist_l.data(), 11u * sizeof(float));
        std::memcpy(m_tp_pad.data() + 11u, l + off, static_cast<size_t>(cnt) * sizeof(float));
        std::memcpy(m_tp_hist_l.data(), m_tp_pad.data() + cnt, 11u * sizeof(float));
        simd_true_peak_4x_fir12_block(m_tp_pad.data(), cnt, tbl.phase1, tbl.phase2, tbl.phase3, m_tp_pk.data());
        for (int k = 0; k < cnt; ++k) tp_max = std::max(tp_max, m_tp_pk[static_cast<size_t>(k)]);

        if (stereo) {
            std::memcpy(m_tp_pad.data(), m_tp_hist_r.data(), 11u * sizeof(float));
            std::memcpy(m_tp_pad.data() + 11u, r + off, static_cast<size_t>(cnt) * sizeof(float));
            std::memcpy(m_tp_hist_r.data(), m_tp_pad.data() + cnt, 11u * sizeof(float));
            simd_true_peak_4x_fir12_block(m_tp_pad.data(), cnt, tbl.phase1, tbl.phase2, tbl.phase3, m_tp_pk.data());
            for (int k = 0; k < cnt; ++k) tp_max = std::max(tp_max, m_tp_pk[static_cast<size_t>(k)]);
        }
    }

    m_tp_dbtp = static_cast<float>(lin_to_db(static_cast<double>(tp_max)));
    if (dyn_opt) {
        m_gr_db = static_cast<float>(dyn_opt->gain_reduction_db);
        if (dyn_opt->momentary_lufs > -69.5) m_lufs_m = static_cast<float>(dyn_opt->momentary_lufs);
        if (dyn_opt->short_term_lufs > -69.5) m_lufs_s = static_cast<float>(dyn_opt->short_term_lufs);
        if (dyn_opt->integrated_lufs > -69.5) m_lufs_i = static_cast<float>(dyn_opt->integrated_lufs);
        if (dyn_opt->dynamic_range_lu > 0.0) m_dr_lu = static_cast<float>(dyn_opt->dynamic_range_lu);
    } else {
        m_gr_db *= 0.85f;
    }

    // Update atomic True-Peak Hold
    float cur_hold = m_tp_hold_dbtp.load(std::memory_order_relaxed);
    if (m_tp_dbtp > cur_hold) {
        m_tp_hold_dbtp.store(m_tp_dbtp, std::memory_order_relaxed);
        cur_hold = m_tp_dbtp;
    }

    const double dt = static_cast<double>(n) / static_cast<double>(sr);
    m_time_sec += dt;
    if (m_mono_since >= 256) {
        analyze_fft_and_pitch(sr, dt);
        m_mono_since = 0;
    }

    // Publish tear-free snapshot via seqlock
    Aul2AudioLiveBus snap{};
    snap.struct_size    = static_cast<uint32_t>(sizeof(Aul2AudioLiveBus));
    snap.frame_id       = frame_id;
    snap.rms            = rms_lin;
    snap.peak           = peak_lin;
    snap.lufs_momentary = m_lufs_m;
    snap.lufs_short     = m_lufs_s;
    snap.bass           = m_bass;
    snap.mid            = m_mid;
    snap.treble         = m_treble;
    snap.beat           = clamp_f(static_cast<float>(m_beat_env), 0.0f, 1.0f);
    snap.onset          = m_onset;
    snap.bpm            = m_est_bpm;
    snap.pitch_hz       = m_est_pitch_hz;
    snap.reserved[0]    = m_lufs_i;
    snap.reserved[1]    = m_tp_dbtp;
    snap.reserved[2]    = m_gr_db;
    snap.reserved[3]    = m_dr_lu;
    snap.reserved[4]    = cur_hold;

    const uint64_t s = m_seq.load(std::memory_order_relaxed);
    m_seq.store(s + 1, std::memory_order_release);
    m_pub = snap;
    m_seq.store(s + 2, std::memory_order_release);
}

bool AudioLiveBusHub::read_snapshot(Aul2AudioLiveBus& out) const noexcept {
    if (!is_audiokit_enabled()) {
        out = Aul2AudioLiveBus{};
        out.struct_size    = static_cast<uint32_t>(sizeof(Aul2AudioLiveBus));
        out.lufs_momentary = -70.0f;
        out.lufs_short     = -70.0f;
        out.reserved[0]    = -70.0f;
        out.reserved[1]    = -144.0f;
        out.reserved[4]    = -144.0f;
        return false;
    }
    for (int tries = 0; tries < 8; ++tries) {
        const uint64_t s0 = m_seq.load(std::memory_order_acquire);
        if ((s0 & 1ULL) != 0ULL) continue;
        Aul2AudioLiveBus tmp = m_pub;
        std::atomic_thread_fence(std::memory_order_acquire);
        const uint64_t s1 = m_seq.load(std::memory_order_acquire);
        if (s0 == s1) {
            out = tmp;
            out.struct_size = static_cast<uint32_t>(sizeof(Aul2AudioLiveBus));
            return true;
        }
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
