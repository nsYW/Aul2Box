#include "dsp_dynamics.hpp"
#include "audio_simd.hpp"

namespace saudio {

void KWeightFilter::configure(int sample_rate) noexcept {
    const int sr = clamp_sr(sample_rate);
    if (sr == 48000) {
        // Exact ITU-R BS.1770-4 Table 1 & Table 2 coefficients at 48 kHz
        stage1.set_coeffs(
            1.53512485958697,
           -2.69169618940638,
            1.19839281085285,
           -1.69065929318241,
            0.73248077421585);
        stage2.set_coeffs(
            1.0,
           -2.0,
            1.0,
           -1.99004745483398,
            0.99007225036621);
        return;
    }

    const double fs = static_cast<double>(sr);
    {
        constexpr double f0 = 1681.974450955533;
        constexpr double G  = 3.999843853973347;
        constexpr double Q  = 0.7071752369554196;
        const double K  = std::tan(kPi * f0 / fs);
        const double Vh = std::pow(10.0, G / 20.0);
        const double Vb = std::pow(Vh, 0.4996667741545416);
        const double a0 = 1.0 + K / Q + K * K;
        stage1.set_coeffs(
            (Vh + Vb * K / Q + K * K) / a0,
            2.0 * (K * K - Vh) / a0,
            (Vh - Vb * K / Q + K * K) / a0,
            2.0 * (K * K - 1.0) / a0,
            (1.0 - K / Q + K * K) / a0);
    }
    {
        constexpr double f0 = 38.13547087602444;
        constexpr double Q  = 0.5003270373238773;
        const double K  = std::tan(kPi * f0 / fs);
        const double a0 = 1.0 + K / Q + K * K;
        stage2.set_coeffs(
            1.0,
           -2.0,
            1.0,
            2.0 * (K * K - 1.0) / a0,
            (1.0 - K / Q + K * K) / a0);
    }
}

static double compute_bs1770_gated_lufs(const std::vector<double>& block_z) noexcept {
    if (block_z.empty()) return -70.0;

    const double abs_thresh = std::pow(10.0, (-70.0 + 0.691) / 10.0);
    double sum_abs = 0.0;
    size_t cnt_abs = 0;
    for (double z : block_z) {
        if (z > abs_thresh) {
            sum_abs += z;
            ++cnt_abs;
        }
    }
    if (cnt_abs == 0) return -70.0;
    const double mean_abs = sum_abs / static_cast<double>(cnt_abs);

    const double rel_thresh = mean_abs * 0.1;
    double sum_rel = 0.0;
    size_t cnt_rel = 0;
    for (double z : block_z) {
        if (z > abs_thresh && z > rel_thresh) {
            sum_rel += z;
            ++cnt_rel;
        }
    }
    if (cnt_rel == 0) {
        return -0.691 + 10.0 * std::log10(std::max(mean_abs, 1.0e-12));
    }
    const double mean_rel = sum_rel / static_cast<double>(cnt_rel);
    return -0.691 + 10.0 * std::log10(std::max(mean_rel, 1.0e-12));
}

double measure_lufs_mono(const float* samples, size_t count, int sample_rate) {
    if (!samples || count == 0) return -70.0;
    const int sr = clamp_sr(sample_rate);
    KWeightFilter kw;
    kw.configure(sr);

    const size_t block_len = static_cast<size_t>(std::max(1, (sr * 4) / 10));
    const size_t hop_len   = static_cast<size_t>(std::max(1, sr / 10));

    if (count < block_len) {
        double sum_sq = 0.0;
        for (size_t i = 0; i < count; ++i) {
            double y = kw.process(static_cast<double>(sanitize_sample(samples[i])));
            sum_sq += y * y;
        }
        double z = sum_sq / static_cast<double>(count);
        if (z <= 1.0e-12) return -70.0;
        return -0.691 + 10.0 * std::log10(z);
    }

    std::vector<double> hop_e;
    hop_e.reserve(count / hop_len + 1);
    for (size_t pos = 0; pos + hop_len <= count; pos += hop_len) {
        double e = 0.0;
        for (size_t i = 0; i < hop_len; ++i) {
            double y = kw.process(static_cast<double>(sanitize_sample(samples[pos + i])));
            e += y * y;
        }
        hop_e.push_back(e / static_cast<double>(hop_len));
    }
    if (hop_e.size() < 4) {
        double avg = 0.0;
        for (double v : hop_e) avg += v;
        avg /= static_cast<double>(std::max<size_t>(1, hop_e.size()));
        if (avg <= 1.0e-12) return -70.0;
        return -0.691 + 10.0 * std::log10(avg);
    }

    std::vector<double> block_z;
    block_z.reserve(hop_e.size() - 3);
    for (size_t i = 0; i + 4 <= hop_e.size(); ++i) {
        block_z.push_back(0.25 * (hop_e[i] + hop_e[i + 1] + hop_e[i + 2] + hop_e[i + 3]));
    }
    return compute_bs1770_gated_lufs(block_z);
}

double measure_lufs_stereo(const float* left, const float* right, size_t count, int sample_rate) {
    if (!left || count == 0) return -70.0;
    if (!right) return measure_lufs_mono(left, count, sample_rate);

    const int sr = clamp_sr(sample_rate);
    KWeightFilter kw_l, kw_r;
    kw_l.configure(sr);
    kw_r.configure(sr);

    const size_t block_len = static_cast<size_t>(std::max(1, (sr * 4) / 10));
    const size_t hop_len   = static_cast<size_t>(std::max(1, sr / 10));

    if (count < block_len) {
        double sum_sq = 0.0;
        for (size_t i = 0; i < count; ++i) {
            double yl = kw_l.process(static_cast<double>(sanitize_sample(left[i])));
            double yr = kw_r.process(static_cast<double>(sanitize_sample(right[i])));
            sum_sq += yl * yl + yr * yr;
        }
        double z = sum_sq / static_cast<double>(count);
        if (z <= 1.0e-12) return -70.0;
        return -0.691 + 10.0 * std::log10(z);
    }

    std::vector<double> hop_e;
    hop_e.reserve(count / hop_len + 1);
    for (size_t pos = 0; pos + hop_len <= count; pos += hop_len) {
        double e = 0.0;
        for (size_t i = 0; i < hop_len; ++i) {
            double yl = kw_l.process(static_cast<double>(sanitize_sample(left[pos + i])));
            double yr = kw_r.process(static_cast<double>(sanitize_sample(right[pos + i])));
            e += yl * yl + yr * yr;
        }
        hop_e.push_back(e / static_cast<double>(hop_len));
    }
    if (hop_e.size() < 4) {
        double avg = 0.0;
        for (double v : hop_e) avg += v;
        avg /= static_cast<double>(std::max<size_t>(1, hop_e.size()));
        if (avg <= 1.0e-12) return -70.0;
        return -0.691 + 10.0 * std::log10(avg);
    }

    std::vector<double> block_z;
    block_z.reserve(hop_e.size() - 3);
    for (size_t i = 0; i + 4 <= hop_e.size(); ++i) {
        block_z.push_back(0.25 * (hop_e[i] + hop_e[i + 1] + hop_e[i + 2] + hop_e[i + 3]));
    }
    return compute_bs1770_gated_lufs(block_z);
}

void Lr4ThreeBand::configure(int sample_rate, double f_low, double f_high) noexcept {
    constexpr double kInvSqrt2 = 0.70710678118654752440;
    const double sr = static_cast<double>(clamp_sr(sample_rate));
    const double fl = clamp_d(f_low, 40.0, sr * 0.25);
    const double fh = clamp_d(std::max(f_high, fl * 1.5), 200.0, sr * 0.45);

    lp_low1.set_lowpass(sr, fl, kInvSqrt2);
    lp_low2.set_lowpass(sr, fl, kInvSqrt2);
    hp_low1.set_highpass(sr, fl, kInvSqrt2);
    hp_low2.set_highpass(sr, fl, kInvSqrt2);

    ap_low_align.set_allpass(sr, fh, kInvSqrt2);

    lp_high1.set_lowpass(sr, fh, kInvSqrt2);
    lp_high2.set_lowpass(sr, fh, kInvSqrt2);
    hp_high1.set_highpass(sr, fh, kInvSqrt2);
    hp_high2.set_highpass(sr, fh, kInvSqrt2);
}

void Lr4ThreeBand::reset() noexcept {
    lp_low1.reset(); lp_low2.reset();
    hp_low1.reset(); hp_low2.reset();
    ap_low_align.reset();
    lp_high1.reset(); lp_high2.reset();
    hp_high1.reset(); hp_high2.reset();
}

void DynamicsState::reset(int sample_rate) noexcept {
    const int sr = clamp_sr(sample_rate);
    xover_[0].reset();
    xover_[1].reset();
    band_env_db_[0] = -120.0;
    band_env_db_[1] = -120.0;
    band_env_db_[2] = -120.0;

    kw_[0].configure(sr);
    kw_[1].configure(sr);
    kw_[0].reset();
    kw_[1].reset();
    hop_samples_       = std::max(64, sr / 10);
    hop_accum_count_   = 0;
    hop_energy_sum_    = 0.0;
    ring_100ms_.fill(0.0);
    ring_100ms_pos_    = 0;
    ring_100ms_filled_ = 0;
    integ_energy_sum_  = 0.0;
    integ_block_count_ = 0;
    short_term_lufs_   = -70.0;
    integrated_lufs_   = -70.0;
    lufs_gain_lin_     = 1.0;

    la_l_.fill(0.0f);
    la_r_.fill(0.0f);
    la_pk_.fill(0.0f);
    la_pos_      = 0;
    la_len_      = std::clamp(static_cast<int>(std::lround(0.003 * sr)), 1, kMaxLookahead - 1);
    prev_tp_l_[0] = prev_tp_l_[1] = prev_tp_l_[2] = 0.0f;
    prev_tp_r_[0] = prev_tp_r_[1] = prev_tp_r_[2] = 0.0f;
    lim_gain_     = 1.0;
}

// 4x Oversampled Catmull-Rom cubic true-peak detector (catches inter-sample peaks up to +3 dB!)
float DynamicsState::compute_4x_true_peak(float x0, float x1, float x2, float x3) noexcept {
    float peak = std::max(std::fabs(x1), std::fabs(x2));
    const float a = -0.5f * x0 + 1.5f * x1 - 1.5f * x2 + 0.5f * x3;
    const float b =         x0 - 2.5f * x1 + 2.0f * x2 - 0.5f * x3;
    const float c = -0.5f * x0             + 0.5f * x2;
    const float d = x1;
    constexpr float kT[3] = { 0.25f, 0.50f, 0.75f };
    for (int k = 0; k < 3; ++k) {
        const float t = kT[k];
        const float y = ((a * t + b) * t + c) * t + d;
        const float ay = std::fabs(y);
        if (ay > peak) peak = ay;
    }
    return peak;
}

static inline double compute_soft_knee_gain_db(double in_db, double thresh_db, double ratio) noexcept {
    if (ratio <= 1.001) return 0.0;
    constexpr double kKnee = 3.0;
    const double over = in_db - thresh_db;
    if (over <= -kKnee * 0.5) {
        return 0.0;
    } else if (over >= kKnee * 0.5) {
        return over * (1.0 / ratio - 1.0);
    } else {
        const double x = over + kKnee * 0.5;
        return (1.0 / ratio - 1.0) * (x * x) / (2.0 * kKnee);
    }
}

void DynamicsState::process_block(float* l, float* r, int n, int sample_rate, const DynamicsParams& p) noexcept {
    if (!l || n <= 0) return;
    const int sr = clamp_sr(sample_rate);
    const double fs = static_cast<double>(sr);
    const bool stereo = (r != nullptr);

    simd_sanitize_input(l, n);
    if (stereo) simd_sanitize_input(r, n);

    xover_[0].configure(sr, p.xover_low_hz, p.xover_high_hz);
    if (stereo) xover_[1].configure(sr, p.xover_low_hz, p.xover_high_hz);
    kw_[0].configure(sr);
    kw_[1].configure(sr);

    const BandCompParams bands[3] = { p.low, p.mid, p.high };
    double atk_c[3], rel_c[3], makeup_lin[3], thresh[3], ratio[3];
    bool any_mb_active = false;
    for (int b = 0; b < 3; ++b) {
        const double ams = clamp_d(bands[b].attack_ms, 0.5, 200.0);
        const double rms = clamp_d(bands[b].release_ms, 10.0, 1500.0);
        atk_c[b]      = std::exp(-1.0 / (ams * 0.001 * fs));
        rel_c[b]      = std::exp(-1.0 / (rms * 0.001 * fs));
        thresh[b]     = clamp_d(bands[b].thresh_db, -48.0, 0.0);
        ratio[b]      = clamp_d(bands[b].ratio, 1.0, 20.0);
        makeup_lin[b] = db_to_lin(clamp_d(bands[b].makeup_db, -12.0, 18.0));
        if (ratio[b] > 1.001 || std::fabs(bands[b].makeup_db) > 1.0e-3) {
            any_mb_active = true;
        }
    }

    const int desired_la = std::clamp(static_cast<int>(std::lround(clamp_d(p.lookahead_ms, 0.0, 10.0) * 0.001 * fs)), 0, kMaxLookahead - 1);
    if (desired_la != la_len_) {
        la_len_ = desired_la;
        la_l_.fill(0.0f);
        la_r_.fill(0.0f);
        la_pk_.fill(0.0f);
        la_pos_ = 0;
    }
    const double ceiling_lin = db_to_lin(clamp_d(p.ceiling_db, -6.0, 0.0));
    const double lim_rel_c   = std::exp(-1.0 / (0.060 * fs));
    const double lim_atk_c   = (la_len_ > 1) ? std::exp(-3.0 / static_cast<double>(la_len_)) : 0.0;
    const double lufs_slew_c = std::exp(-1.0 / (0.400 * fs));
    const double lufs_target = clamp_d(p.lufs_target, -30.0, -6.0);

    for (int i = 0; i < n; ++i) {
        double xl = static_cast<double>(l[i]);
        double xr = stereo ? static_cast<double>(r[i]) : xl;

        if (any_mb_active) {
            double bl[3], br[3];
            xover_[0].split(xl, bl[0], bl[1], bl[2]);
            if (stereo) {
                xover_[1].split(xr, br[0], br[1], br[2]);
            } else {
                br[0] = bl[0]; br[1] = bl[1]; br[2] = bl[2];
            }

            double sum_l = 0.0, sum_r = 0.0;
            for (int b = 0; b < 3; ++b) {
                double det = std::max(std::fabs(bl[b]), std::fabs(br[b]));
                double det_db = lin_to_db(det);
                double env = band_env_db_[b];
                if (det_db > env) {
                    env = atk_c[b] * env + (1.0 - atk_c[b]) * det_db;
                } else {
                    env = rel_c[b] * env + (1.0 - rel_c[b]) * det_db;
                }
                band_env_db_[b] = std::max(env, -144.0);
                double gr_db = compute_soft_knee_gain_db(band_env_db_[b], thresh[b], ratio[b]);
                double g = db_to_lin(gr_db) * makeup_lin[b];
                sum_l += bl[b] * g;
                sum_r += br[b] * g;
            }
            xl = sum_l;
            xr = sum_r;
        }

        // 2. ITU-R BS.1770-4 K-Weighting Metering & Real-Time LUFS Normalization
        {
            double kl = kw_[0].process(xl);
            double kr = stereo ? kw_[1].process(xr) : 0.0;
            hop_energy_sum_ += stereo ? (kl * kl + kr * kr) : (kl * kl);
            ++hop_accum_count_;
            if (hop_accum_count_ >= hop_samples_) {
                double z = hop_energy_sum_ / static_cast<double>(hop_accum_count_);
                hop_energy_sum_  = 0.0;
                hop_accum_count_ = 0;

                ring_100ms_[static_cast<size_t>(ring_100ms_pos_)] = z;
                ring_100ms_pos_ = (ring_100ms_pos_ + 1) % 30;
                if (ring_100ms_filled_ < 30) ++ring_100ms_filled_;

                double st_sum = 0.0;
                for (int k = 0; k < ring_100ms_filled_; ++k) st_sum += ring_100ms_[static_cast<size_t>(k)];
                double st_z = st_sum / static_cast<double>(ring_100ms_filled_);
                short_term_lufs_ = (st_z > 1.0e-12) ? (-0.691 + 10.0 * std::log10(st_z)) : -70.0;

                const double abs_gate = std::pow(10.0, (-70.0 + 0.691) / 10.0);
                if (z > abs_gate) {
                    integ_energy_sum_ += z;
                    ++integ_block_count_;
                    double iz = integ_energy_sum_ / static_cast<double>(integ_block_count_);
                    integrated_lufs_ = -0.691 + 10.0 * std::log10(std::max(iz, 1.0e-12));
                }
            }

            if (p.lufs_enable) {
                double ref_lufs = (ring_100ms_filled_ >= 4) ? short_term_lufs_ : integrated_lufs_;
                double desired_gain = 1.0;
                if (ref_lufs > -60.0) {
                    double delta_db = clamp_d(lufs_target - ref_lufs, -18.0, 18.0);
                    desired_gain = db_to_lin(delta_db);
                }
                lufs_gain_lin_ = lufs_slew_c * lufs_gain_lin_ + (1.0 - lufs_slew_c) * desired_gain;
                xl *= lufs_gain_lin_;
                xr *= lufs_gain_lin_;
            } else {
                lufs_gain_lin_ = 1.0;
            }
        }

        float out_l = static_cast<float>(xl);
        float out_r = static_cast<float>(xr);

        if (p.limiter_enable) {
            float tp_l = compute_4x_true_peak(prev_tp_l_[0], prev_tp_l_[1], prev_tp_l_[2], out_l);
            prev_tp_l_[0] = prev_tp_l_[1]; prev_tp_l_[1] = prev_tp_l_[2]; prev_tp_l_[2] = out_l;
            float tp_r = stereo ? compute_4x_true_peak(prev_tp_r_[0], prev_tp_r_[1], prev_tp_r_[2], out_r) : tp_l;
            if (stereo) {
                prev_tp_r_[0] = prev_tp_r_[1]; prev_tp_r_[1] = prev_tp_r_[2]; prev_tp_r_[2] = out_r;
            }
            float cur_tp = std::max(tp_l, tp_r);

            float delayed_l = out_l;
            float delayed_r = out_r;
            float window_pk = cur_tp;

            if (la_len_ > 0) {
                delayed_l = la_l_[static_cast<size_t>(la_pos_)];
                delayed_r = la_r_[static_cast<size_t>(la_pos_)];
                la_l_[static_cast<size_t>(la_pos_)]  = out_l;
                la_r_[static_cast<size_t>(la_pos_)]  = out_r;
                la_pk_[static_cast<size_t>(la_pos_)] = cur_tp;
                la_pos_ = (la_pos_ + 1) % la_len_;

                for (int k = 0; k < la_len_; ++k) {
                    if (la_pk_[static_cast<size_t>(k)] > window_pk) {
                        window_pk = la_pk_[static_cast<size_t>(k)];
                    }
                }
            }

            float inst_pk = std::max(std::fabs(delayed_l), std::fabs(delayed_r));
            float eff_pk  = std::max(window_pk, inst_pk);

            double target_gain = (eff_pk > static_cast<float>(ceiling_lin) && eff_pk > 1.0e-12f)
                                     ? (ceiling_lin / static_cast<double>(eff_pk))
                                     : 1.0;

            if (target_gain < lim_gain_) {
                lim_gain_ = lim_atk_c * lim_gain_ + (1.0 - lim_atk_c) * target_gain;
            } else {
                lim_gain_ = lim_rel_c * lim_gain_ + (1.0 - lim_rel_c) * target_gain;
            }

            // Strict ceiling guarantee: never allow delayed sample * lim_gain_ to exceed ceiling_lin
            double max_safe_gain = (inst_pk > static_cast<float>(ceiling_lin) && inst_pk > 1.0e-12f)
                                       ? (ceiling_lin / static_cast<double>(inst_pk))
                                       : 1.0;
            double final_g = std::min(lim_gain_, max_safe_gain);

            out_l = static_cast<float>(static_cast<double>(delayed_l) * final_g);
            out_r = static_cast<float>(static_cast<double>(delayed_r) * final_g);

            const float c_f = static_cast<float>(ceiling_lin);
            out_l = std::clamp(out_l, -c_f, c_f);
            out_r = std::clamp(out_r, -c_f, c_f);
        }

        l[i] = sanitize_output_sample(out_l);
        if (stereo) r[i] = sanitize_output_sample(out_r);
    }
}

}
