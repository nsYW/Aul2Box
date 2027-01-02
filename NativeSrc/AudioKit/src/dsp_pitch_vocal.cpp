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
    // Four windows, power of two. No allocation or shifting on the audio path.
    const size_t capacity = size_t(win_len_) * 4;
    in_l_.assign(capacity, 0.0f);
    in_r_.assign(capacity, 0.0f);
    ola_l_.assign(capacity, 0.0f);
    ola_r_.assign(capacity, 0.0f);
    prev_tpl_.assign(size_t(hop_s_), 0.0f);
    input_count_        = 0;
    ola_ready_          = 0;
    resamp_phase_       = 0.0;
    wsola_primed_       = false;
    wsola_active_       = false;
    last_wsola_ratio_   = 1.0;
    wsola_xfade_rem_    = 0;
    wsola_xfade_tot_    = 1;
    wsola_xfade_to_wet_ = false;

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
    const int64_t i1 = static_cast<int64_t>(std::floor(pos));
    const float t = static_cast<float>(pos - double(i1));
    auto at = [&](int64_t i) noexcept { return buf[size_t(i) & (buf.size()-1)]; };
    float y0 = at(i1 - 1);
    float y1 = at(i1);
    float y2 = at(i1 + 1);
    float y3 = at(i1 + 2);
    float a = -0.5f * y0 + 1.5f * y1 - 1.5f * y2 + 0.5f * y3;
    float b =         y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
    float c = -0.5f * y0             + 0.5f * y2;
    return ((a * t + b) * t + c) * t + y1;
}

void PitchVocalState::clear_wsola_output_state() noexcept {
    std::fill(ola_l_.begin(), ola_l_.end(), 0.0f);
    std::fill(ola_r_.begin(), ola_r_.end(), 0.0f);
    std::fill(prev_tpl_.begin(), prev_tpl_.end(), 0.0f);
    ola_ready_    = 0;
    resamp_phase_ = 0.0;
    wsola_primed_ = false;
}

void PitchVocalState::process_wsola_sample(float in_l_s, float in_r_s, double ratio, bool stereo,
                                           float& out_l_s, float& out_r_s) noexcept {
    const size_t mask = in_l_.size() - 1;
    const size_t write = static_cast<size_t>(input_count_) & mask;
    in_l_[write] = in_l_s;
    in_r_[write] = stereo ? in_r_s : in_l_s;
    const int64_t now = input_count_++ - latency_samples();
    if (now < 0) {
        out_l_s = 0.0f;
        out_r_s = 0.0f;
        return;
    }
    // Emit only complete overlap regions. The two additional samples
    // belong to the Catmull-Rom interpolator, not the next host block.
    while (resamp_phase_ + 2 >= static_cast<double>(ola_ready_)) {
        const int64_t nominal = now + std::llround((static_cast<double>(ola_ready_) - resamp_phase_) / ratio);
        int offset = 0;
        if (wsola_primed_) {
            const auto ncc = [&](int d, int stride) noexcept {
                double dot = 0.0, aa = 0.0, bb = 0.0;
                for (int j = 0; j < hop_s_; j += stride) {
                    const size_t k = static_cast<size_t>(nominal + d + j) & mask;
                    const double a = 0.5 * (in_l_[k] + in_r_[k]), b = prev_tpl_[static_cast<size_t>(j)];
                    dot += a * b;
                    aa  += a * a;
                    bb  += b * b;
                }
                return aa * bb > 1.0e-20 ? dot / std::sqrt(aa * bb) : 0.0;
            };
            for (int stride : {4, 1}) {
                const int radius = (stride == 4) ? delta_max_ : 3;
                const int lo = std::max(-delta_max_, offset - radius);
                const int hi = std::min(delta_max_, offset + radius);
                double best = ncc(offset, stride);
                for (int d = lo; d <= hi; d += stride) {
                    const double score = ncc(d, stride);
                    if (score > best) { offset = d; best = score; }
                }
            }
        }
        for (int j = 0; j < win_len_; ++j) {
            const size_t src = static_cast<size_t>(nominal + offset + j) & mask;
            const size_t dst = (ola_ready_ + static_cast<size_t>(j)) & mask;
            const float w = hann_[static_cast<size_t>(j)];
            if (j < hop_s_) {
                ola_l_[dst] += w * in_l_[src];
                ola_r_[dst] += w * in_r_[src];
            } else {
                ola_l_[dst] = w * in_l_[src];
                ola_r_[dst] = w * in_r_[src];
                prev_tpl_[static_cast<size_t>(j - hop_s_)] = 0.5f * (in_l_[src] + in_r_[src]);
            }
        }
        wsola_primed_ = true;
        ola_ready_ += static_cast<size_t>(hop_s_);
    }
    out_l_s = sanitize_output_sample(catmull_rom(ola_l_, resamp_phase_));
    out_r_s = stereo ? sanitize_output_sample(catmull_rom(ola_r_, resamp_phase_)) : out_l_s;
    resamp_phase_ += ratio;
}

void PitchVocalState::process_wsola(float* l, float* r, int n, double ratio, bool stereo) {
    for (int i = 0; i < n; ++i) {
        const float dry_l = l[i];
        const float dry_r = stereo ? r[i] : dry_l;
        float wet_l = 0.0f, wet_r = 0.0f;
        process_wsola_sample(dry_l, dry_r, ratio, stereo, wet_l, wet_r);
        if (wsola_xfade_rem_ > 0 && wsola_xfade_to_wet_) {
            const float t = 1.0f - static_cast<float>(wsola_xfade_rem_) / static_cast<float>(wsola_xfade_tot_);
            l[i] = sanitize_output_sample(dry_l * (1.0f - t) + wet_l * t);
            if (stereo) r[i] = sanitize_output_sample(dry_r * (1.0f - t) + wet_r * t);
            --wsola_xfade_rem_;
        } else {
            l[i] = wet_l;
            if (stereo) r[i] = wet_r;
        }
    }
}

void PitchVocalState::process_block(float* l, float* r, int n, int sample_rate, const PitchVocalParams& p) {
    if (!is_audiokit_enabled() || !l || n <= 0) return;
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

    // 2. WSOLA Pitch Shifting (±12 semitones + fine detune) with continuous bypass history sync & crossfade (M13)
    const double semi  = clamp_d(p.semitones, -12.0, 12.0) + clamp_d(p.cents, -100.0, 100.0) * 0.01;
    const double ratio = clamp_d(std::pow(2.0, semi / 12.0), 0.5, 2.0);
    constexpr int kWsolaXfade = 64;

    if (std::fabs(ratio - 1.0) > 1.0e-4) {
        if (!wsola_active_) {
            clear_wsola_output_state();
            wsola_active_ = true;
            if (input_count_ > 0) {
                wsola_xfade_rem_    = kWsolaXfade;
                wsola_xfade_tot_    = kWsolaXfade;
                wsola_xfade_to_wet_ = true;
            } else {
                wsola_xfade_rem_ = 0;
            }
        } else if (wsola_xfade_rem_ > 0 && !wsola_xfade_to_wet_) {
            wsola_xfade_to_wet_ = true;
        }
        last_wsola_ratio_ = ratio;
        process_wsola(l, r, n, ratio, stereo);
    } else {
        // 0-semitone bypass: smoothly disengage active WSOLA, clear OLA/template, and keep input history synced!
        if (wsola_active_ && (wsola_xfade_rem_ == 0 || wsola_xfade_to_wet_)) {
            wsola_xfade_rem_    = kWsolaXfade;
            wsola_xfade_tot_    = kWsolaXfade;
            wsola_xfade_to_wet_ = false;
        }
        const size_t mask = in_l_.size() - 1;
        for (int i = 0; i < n; ++i) {
            const float dry_l = l[i];
            const float dry_r = stereo ? r[i] : dry_l;
            if (wsola_active_ && wsola_xfade_rem_ > 0 && !wsola_xfade_to_wet_) {
                float wet_l = 0.0f, wet_r = 0.0f;
                process_wsola_sample(dry_l, dry_r, last_wsola_ratio_, stereo, wet_l, wet_r);
                const float t = static_cast<float>(wsola_xfade_rem_) / static_cast<float>(wsola_xfade_tot_);
                l[i] = sanitize_output_sample(dry_l * (1.0f - t) + wet_l * t);
                if (stereo) r[i] = sanitize_output_sample(dry_r * (1.0f - t) + wet_r * t);
                --wsola_xfade_rem_;
                if (wsola_xfade_rem_ == 0) {
                    clear_wsola_output_state();
                    wsola_active_ = false;
                }
            } else {
                const size_t write = static_cast<size_t>(input_count_++) & mask;
                in_l_[write] = dry_l;
                in_r_[write] = dry_r;
            }
        }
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
