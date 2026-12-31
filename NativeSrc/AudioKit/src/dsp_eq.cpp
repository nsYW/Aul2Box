#include "dsp_eq.hpp"
#include "audio_simd.hpp"

namespace saudio {

void SmoothedBiquadD::apply_coeffs(double sr, EqBandType type, double freq_hz, double q, double gain_db) noexcept {
    const double f = clamp_d(freq_hz, 20.0, std::min(20000.0, sr * 0.48));
    const double cq = clamp_d(q, 0.1, 18.0);
    const double cg = clamp_d(gain_db, -24.0, 24.0);

    switch (type) {
        case EqBandType::Bell:
            if (std::fabs(cg) < 1.0e-4) { bq.set_bypass(); bypass_ = true; return; }
            bq.set_peaking(sr, f, cq, cg);
            bypass_ = false;
            break;
        case EqBandType::LowShelf:
            if (std::fabs(cg) < 1.0e-4) { bq.set_bypass(); bypass_ = true; return; }
            bq.set_lowshelf(sr, f, cq, cg);
            bypass_ = false;
            break;
        case EqBandType::HighShelf:
            if (std::fabs(cg) < 1.0e-4) { bq.set_bypass(); bypass_ = true; return; }
            bq.set_highshelf(sr, f, cq, cg);
            bypass_ = false;
            break;
        case EqBandType::HighPass:
            if (f <= 20.5) { bq.set_bypass(); bypass_ = true; return; }
            bq.set_highpass(sr, f, cq);
            bypass_ = false;
            break;
        case EqBandType::LowPass:
            if (f >= std::min(19950.0, sr * 0.475)) { bq.set_bypass(); bypass_ = true; return; }
            bq.set_lowpass(sr, f, cq);
            bypass_ = false;
            break;
    }
}

void SmoothedBiquadD::set_target(double sr, const EqBandParams& bp, bool snap) noexcept {
    sr_ = sr;
    const double f   = clamp_d(bp.freq_hz, 20.0, std::min(20000.0, sr * 0.48));
    const double lf  = std::log(f);
    const double cq  = clamp_d(bp.q, 0.1, 18.0);
    const double cg  = clamp_d(bp.gain_db, -24.0, 24.0);

    if (snap || !initialized_ || bp.type != cur_type) {
        cur_type    = bp.type;
        tgt_type    = bp.type;
        cur_logf    = tgt_logf    = lf;
        cur_q       = tgt_q       = cq;
        cur_gain_db = tgt_gain_db = cg;
        step_logf   = step_q = step_gain_db = 0.0;
        ramp_rem    = 0;
        sub_ctr     = 0;
        initialized_ = true;
        apply_coeffs(sr, cur_type, f, cq, cg);
        return;
    }

    const bool changed = (std::fabs(lf - tgt_logf) > 1.0e-5) ||
                         (std::fabs(cq - tgt_q) > 1.0e-4) ||
                         (std::fabs(cg - tgt_gain_db) > 1.0e-4);
    if (!changed) return;

    tgt_type    = bp.type;
    tgt_logf    = lf;
    tgt_q       = cq;
    tgt_gain_db = cg;

    // 6 ms smooth ramp (~288 samples @ 48 kHz) eliminates zipper noise & clicks on automation sweeps
    const int ramp_n = std::clamp(static_cast<int>(std::lround(sr * 0.006)), 16, 512);
    const double inv = 1.0 / static_cast<double>(ramp_n);
    step_logf    = (tgt_logf - cur_logf) * inv;
    step_q       = (tgt_q - cur_q) * inv;
    step_gain_db = (tgt_gain_db - cur_gain_db) * inv;
    ramp_rem     = ramp_n;
    sub_ctr      = 0;
    bypass_      = false;
}

void EqChannelChain::reset() noexcept {
    hpf1.reset();
    hpf2.reset();
    lpf1.reset();
    lpf2.reset();
    for (auto& b : bands) b.reset();
    tilt_low.reset();
    tilt_high.reset();
    need_snap = true;
}

void EqChannelChain::configure(int sample_rate, const ParametricEqParams& p) noexcept {
    const double sr = static_cast<double>(clamp_sr(sample_rate));

    constexpr double kBwQ1 = 0.5411961001461970;
    constexpr double kBwQ2 = 1.3065629648763766;

    const double hpf = clamp_d(p.hpf_hz, 20.0, 500.0);
    if (hpf > 20.5 && hpf < sr * 0.45) {
        hpf1.set_highpass(sr, hpf, kBwQ1);
        hpf2.set_highpass(sr, hpf, kBwQ2);
    } else {
        hpf1.set_bypass();
        hpf2.set_bypass();
    }

    const double lpf = clamp_d(p.lpf_hz, 1000.0, 22000.0);
    if (lpf < 21900.0 && lpf < sr * 0.47) {
        lpf1.set_lowpass(sr, lpf, kBwQ1);
        lpf2.set_lowpass(sr, lpf, kBwQ2);
    } else {
        lpf1.set_bypass();
        lpf2.set_bypass();
    }

    for (int i = 0; i < kNumBands; ++i) {
        bands[static_cast<size_t>(i)].set_target(sr, p.bands[static_cast<size_t>(i)], need_snap);
    }
    need_snap = false;

    const double tilt = clamp_d(p.tilt_db_oct, -6.0, 6.0);
    if (std::fabs(tilt) > 1.0e-3) {
        tilt_low.set_lowshelf(sr, 400.0, 0.45, -tilt * 1.6);
        tilt_high.set_highshelf(sr, 2500.0, 0.45, tilt * 1.6);
    } else {
        tilt_low.set_bypass();
        tilt_high.set_bypass();
    }
}

void ParametricEqState::reset(int ) noexcept {
    ch_[0].reset();
    ch_[1].reset();
}

void ParametricEqState::process_block(float* l, float* r, int n, int sample_rate, const ParametricEqParams& p) noexcept {
    if (!is_audiokit_enabled() || n <= 0) return;
    const int sr = clamp_sr(sample_rate);
    ch_[0].configure(sr, p);
    ch_[1].configure(sr, p);

    const float out_gain = db_to_lin_f(clamp_d(p.output_db, -24.0, 24.0));

    if (l) {
        simd_sanitize_input(l, n);
        for (int i = 0; i < n; ++i) {
            l[i] = ch_[0].process(l[i]);
        }
        simd_gain_and_sanitize_output(l, n, out_gain, p.soft_clip);
    }
    if (r) {
        simd_sanitize_input(r, n);
        for (int i = 0; i < n; ++i) {
            r[i] = ch_[1].process(r[i]);
        }
        simd_gain_and_sanitize_output(r, n, out_gain, p.soft_clip);
    }
}

}
