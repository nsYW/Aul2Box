#include "dsp_pitch_vocal.hpp"
#include "audio_simd.hpp"

namespace saudio {

PitchVocalState::PitchVocalState() {
    reset(48000);
}

void PitchVocalState::init_wsola_window(int sample_rate) {
    const int sr = clamp_sr(sample_rate);
    int w = (sr >= 88200) ? 2048 : ((sr <= 24000) ? 512 : 1024);
    win_len_   = w;
    hop_s_     = w / 2;
    delta_max_ = w / 8;

    hann_.resize(static_cast<size_t>(w));
    for (int i = 0; i < w; ++i) {
        hann_[static_cast<size_t>(i)] = static_cast<float>(0.5 * (1.0 - std::cos(kTwoPi * static_cast<double>(i) / static_cast<double>(w))));
    }
}

void PitchVocalState::reset(int sample_rate) {
    init_wsola_window(sample_rate);
    in_l_.assign(static_cast<size_t>(delta_max_), 0.0f);
    in_r_.assign(static_cast<size_t>(delta_max_), 0.0f);
    ola_l_.assign(static_cast<size_t>(win_len_), 0.0f);
    ola_r_.assign(static_cast<size_t>(win_len_), 0.0f);
    prev_tpl_.assign(static_cast<size_t>(win_len_), 0.0f);
    in_cursor_    = static_cast<double>(delta_max_);
    ola_ready_    = 0;
    resamp_phase_ = 0.0;
    wsola_primed_ = false;

    for (int c = 0; c < 2; ++c) {
        voc_xover_[c].reset();
        sub_extract_[c].reset();
        sub_hpf_[c].reset();
        sub_lpf_[c].reset();
    }
    mid_pow_  = 0.0;
    side_pow_ = 0.0;
}

static inline float catmull_rom(const std::vector<float>& buf, double pos) noexcept {
    const size_t n = buf.size();
    if (n == 0) return 0.0f;
    int i1 = static_cast<int>(std::floor(pos));
    float t = static_cast<float>(pos - static_cast<double>(i1));
    auto at = [&](int idx) noexcept -> float {
        if (idx < 0) return buf[0];
        if (static_cast<size_t>(idx) >= n) return buf[n - 1];
        return buf[static_cast<size_t>(idx)];
    };
    float y0 = at(i1 - 1);
    float y1 = at(i1);
    float y2 = at(i1 + 1);
    float y3 = at(i1 + 2);
    float a = -0.5f * y0 + 1.5f * y1 - 1.5f * y2 + 0.5f * y3;
    float b =         y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
    float c = -0.5f * y0             + 0.5f * y2;
    return ((a * t + b) * t + c) * t + y1;
}

void PitchVocalState::process_wsola(float* l, float* r, int n, double ratio, bool stereo) {
    const size_t old_sz = in_l_.size();
    in_l_.resize(old_sz + static_cast<size_t>(n));
    in_r_.resize(old_sz + static_cast<size_t>(n));
    std::memcpy(in_l_.data() + old_sz, l, static_cast<size_t>(n) * sizeof(float));
    if (stereo) {
        std::memcpy(in_r_.data() + old_sz, r, static_cast<size_t>(n) * sizeof(float));
    } else {
        std::memcpy(in_r_.data() + old_sz, l, static_cast<size_t>(n) * sizeof(float));
    }

    // Cap input backlog to prevent unbounded memory growth under sustained large blocks
    const size_t max_in_backlog = std::clamp<size_t>(
        static_cast<size_t>(win_len_) * 32u + static_cast<size_t>(n) * 2u,
        32768u, 4194304u);
    if (in_l_.size() > max_in_backlog) {
        const size_t excess = in_l_.size() - max_in_backlog;
        in_l_.erase(in_l_.begin(), in_l_.begin() + static_cast<std::ptrdiff_t>(excess));
        in_r_.erase(in_r_.begin(), in_r_.begin() + static_cast<std::ptrdiff_t>(excess));
        in_cursor_ = std::max(static_cast<double>(delta_max_), in_cursor_ - static_cast<double>(excess));
    }

    const double ha = static_cast<double>(hop_s_) / ratio;
    const size_t need_ola = static_cast<size_t>(std::ceil(resamp_phase_ + static_cast<double>(n) * ratio)) + 8u;

    // Synthesize WSOLA time-stretched frames; scale guard proportionally to block size n
    const int max_guard = std::clamp(
        static_cast<int>(std::ceil((static_cast<double>(n) * ratio) / static_cast<double>(std::max(1, hop_s_)))) + 16,
        64, 8192);
    int guard = 0;
    while (ola_ready_ < need_ola && guard++ < max_guard) {
        const int nominal = static_cast<int>(std::llround(in_cursor_));
        if (nominal < 0) break;
        if (static_cast<size_t>(nominal + delta_max_ + win_len_) > in_l_.size()) {
            break;
        }

        int best_d = 0;
        if (wsola_primed_) {
            double tpl_energy = 0.0;
            for (int i = 0; i < win_len_; i += 4) {
                double v = static_cast<double>(prev_tpl_[static_cast<size_t>(i)]);
                tpl_energy += v * v;
            }
            if (tpl_energy > 1.0e-10) {
                int lo_d = std::max(-delta_max_, -nominal);
                int hi_d = delta_max_;
                auto eval_ncc = [&](int d, int stride) noexcept -> double {
                    const int base = nominal + d;
                    double dot = 0.0, ene = 0.0;
                    for (int i = 0; i < win_len_; i += stride) {
                        double s = 0.5 * (static_cast<double>(in_l_[static_cast<size_t>(base + i)])
                                        + static_cast<double>(in_r_[static_cast<size_t>(base + i)]));
                        double t = static_cast<double>(prev_tpl_[static_cast<size_t>(i)]);
                        dot += s * t;
                        ene += s * s;
                    }
                    if (ene <= 1.0e-12) return -1.0;
                    return dot / std::sqrt(ene * tpl_energy);
                };

                double best_score = -2.0;
                for (int d = lo_d; d <= hi_d; d += 4) {
                    double sc = eval_ncc(d, 4);
                    if (sc > best_score) {
                        best_score = sc;
                        best_d = d;
                    }
                }
                int fine_lo = std::max(lo_d, best_d - 3);
                int fine_hi = std::min(hi_d, best_d + 3);
                best_score = -2.0;
                for (int d = fine_lo; d <= fine_hi; ++d) {
                    double sc = eval_ncc(d, 2);
                    if (sc > best_score) {
                        best_score = sc;
                        best_d = d;
                    }
                }
            }
        }

        const int best_pos = std::max(0, nominal + best_d);
        if (ola_l_.size() < ola_ready_ + static_cast<size_t>(win_len_) + static_cast<size_t>(hop_s_)) {
            const size_t target_sz = ola_ready_ + static_cast<size_t>(win_len_) + static_cast<size_t>(hop_s_);
            ola_l_.resize(target_sz, 0.0f);
            ola_r_.resize(target_sz, 0.0f);
        }

        for (int i = 0; i < win_len_; ++i) {
            const float w = hann_[static_cast<size_t>(i)];
            ola_l_[ola_ready_ + static_cast<size_t>(i)] += in_l_[static_cast<size_t>(best_pos + i)] * w;
            ola_r_[ola_ready_ + static_cast<size_t>(i)] += in_r_[static_cast<size_t>(best_pos + i)] * w;
        }
        ola_ready_ += static_cast<size_t>(hop_s_);

        const size_t nat_pos = static_cast<size_t>(best_pos + hop_s_);
        for (int i = 0; i < win_len_; ++i) {
            size_t idx = nat_pos + static_cast<size_t>(i);
            if (idx < in_l_.size()) {
                prev_tpl_[static_cast<size_t>(i)] = 0.5f * (in_l_[idx] + in_r_[idx]);
            } else {
                prev_tpl_[static_cast<size_t>(i)] = 0.0f;
            }
        }
        wsola_primed_ = true;
        in_cursor_ += ha;

        const int keep_margin = delta_max_ + win_len_;
        if (in_cursor_ > static_cast<double>(keep_margin + 2048)) {
            const size_t drop = static_cast<size_t>(std::floor(in_cursor_)) - static_cast<size_t>(keep_margin);
            if (drop > 0 && drop < in_l_.size()) {
                in_l_.erase(in_l_.begin(), in_l_.begin() + static_cast<std::ptrdiff_t>(drop));
                in_r_.erase(in_r_.begin(), in_r_.begin() + static_cast<std::ptrdiff_t>(drop));
                in_cursor_ -= static_cast<double>(drop);
            }
        }
    }

    for (int i = 0; i < n; ++i) {
        if (ola_ready_ >= 4u && resamp_phase_ + 2.0 < static_cast<double>(ola_ready_)) {
            l[i] = sanitize_output_sample(catmull_rom(ola_l_, resamp_phase_));
            if (stereo) {
                r[i] = sanitize_output_sample(catmull_rom(ola_r_, resamp_phase_));
            }
            resamp_phase_ += ratio;
        } else {
            l[i] = 0.0f;
            if (stereo) r[i] = 0.0f;
        }
    }

    if (resamp_phase_ > 2048.0) {
        const size_t drop = static_cast<size_t>(std::floor(resamp_phase_)) - 4u;
        if (drop > 0 && drop <= ola_ready_ && drop < ola_l_.size()) {
            ola_l_.erase(ola_l_.begin(), ola_l_.begin() + static_cast<std::ptrdiff_t>(drop));
            ola_r_.erase(ola_r_.begin(), ola_r_.begin() + static_cast<std::ptrdiff_t>(drop));
            ola_ready_    -= drop;
            resamp_phase_ -= static_cast<double>(drop);
        }
    }
}

void PitchVocalState::process_block(float* l, float* r, int n, int sample_rate, const PitchVocalParams& p) {
    if (!l || n <= 0) return;
    const int sr = clamp_sr(sample_rate);
    const double fs = static_cast<double>(sr);
    const bool stereo = (r != nullptr);

    simd_sanitize_input(l, n);
    if (stereo) simd_sanitize_input(r, n);

    if (stereo && p.vocal_mode != VocalMode::Off) {
        const double f_lo = clamp_d(p.vocal_low_hz, 60.0, 400.0);
        const double f_hi = clamp_d(p.vocal_high_hz, 3000.0, std::min(16000.0, fs * 0.45));
        const double str  = clamp_d(p.vocal_strength, 0.0, 1.0);
        const double env_c = std::exp(-1.0 / (0.006 * fs));

        voc_xover_[0].configure(sr, f_lo, f_hi);
        voc_xover_[1].configure(sr, f_lo, f_hi);

        for (int i = 0; i < n; ++i) {
            const double xl = static_cast<double>(l[i]);
            const double xr = static_cast<double>(r[i]);

            double sub_l = 0.0, voc_l = 0.0, air_l = 0.0;
            double sub_r = 0.0, voc_r = 0.0, air_r = 0.0;
            voc_xover_[0].split(xl, sub_l, voc_l, air_l);
            voc_xover_[1].split(xr, sub_r, voc_r, air_r);

            const double mid  = 0.5 * (voc_l + voc_r);
            const double side = 0.5 * (voc_l - voc_r);

            mid_pow_  = flush_denormal_d(env_c * mid_pow_  + (1.0 - env_c) * (mid * mid));
            side_pow_ = flush_denormal_d(env_c * side_pow_ + (1.0 - env_c) * (side * side));

            double out_l = xl, out_r = xr;
            if (p.vocal_mode == VocalMode::Isolate) {
                const double c_ratio = mid_pow_ / (mid_pow_ + side_pow_ + 1.0e-12);
                const double gate    = (c_ratio >= 0.15) ? 1.0 : (c_ratio / 0.15);
                const double mask    = (1.0 - str) + str * gate;
                const double iso_mid = mid * mask;
                const double iso_sid = side * (1.0 - str);
                const double oob_att = 1.0 - 0.85 * str;
                out_l = (iso_mid + iso_sid) + (sub_l + air_l) * oob_att;
                out_r = (iso_mid - iso_sid) + (sub_r + air_r) * oob_att;
            } else if (p.vocal_mode == VocalMode::Karaoke) {
                const double kar_mid = mid * (1.0 - str);
                const double kar_voc_l = kar_mid + side;
                const double kar_voc_r = kar_mid - side;
                double sub_out_l = sub_l;
                double sub_out_r = sub_r;
                if (p.keep_subbass) {
                    const double sub_mono = 0.5 * (sub_l + sub_r);
                    sub_out_l = sub_mono;
                    sub_out_r = sub_mono;
                } else {
                    const double sub_s = 0.5 * (sub_l - sub_r);
                    sub_out_l = sub_s;
                    sub_out_r = -sub_s;
                }
                const double air_s = 0.5 * (air_l - air_r);
                const double air_m = 0.5 * (air_l + air_r) * (1.0 - 0.5 * str);
                out_l = sub_out_l + kar_voc_l + (air_m + air_s);
                out_r = sub_out_r + kar_voc_r + (air_m - air_s);
            }

            l[i] = sanitize_output_sample(static_cast<float>(out_l));
            r[i] = sanitize_output_sample(static_cast<float>(out_r));
        }
    }

    // 2. WSOLA Pitch Shifting (±12 semitones + fine detune)
    const double semi  = clamp_d(p.semitones, -12.0, 12.0) + clamp_d(p.cents, -100.0, 100.0) * 0.01;
    const double ratio = clamp_d(std::pow(2.0, semi / 12.0), 0.5, 2.0);
    if (std::fabs(ratio - 1.0) > 1.0e-4) {
        process_wsola(l, r, n, ratio, stereo);
    }

    const double excite = clamp_d(p.sub_excite, 0.0, 1.0);
    if (excite > 1.0e-4) {
        constexpr double kInvSqrt2 = 0.7071067811865475;
        for (int c = 0; c < (stereo ? 2 : 1); ++c) {
            sub_extract_[c].set_lowpass(fs, 100.0, kInvSqrt2);
            sub_hpf_[c].set_highpass(fs, 40.0, kInvSqrt2);
            sub_lpf_[c].set_lowpass(fs, 280.0, kInvSqrt2);
        }
        const double blend = excite * 0.65;
        for (int i = 0; i < n; ++i) {
            auto run_ch = [&](float& samp, int c) noexcept {
                const double x   = static_cast<double>(samp);
                const double sub = sub_extract_[c].process(x);
                const double drv = 3.0 * sub;
                const double sat = std::tanh(drv + 0.35 * drv * drv) - sub;
                const double harm = sub_lpf_[c].process(sub_hpf_[c].process(sat));
                samp = sanitize_output_sample(static_cast<float>(x + blend * harm));
            };
            run_ch(l[i], 0);
            if (stereo) run_ch(r[i], 1);
        }
    }
}

}
