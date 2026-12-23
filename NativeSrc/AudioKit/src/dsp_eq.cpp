#include "dsp_eq.hpp"
#include "audio_simd.hpp"

namespace saudio {

void EqChannelChain::reset() noexcept {
    hpf1.reset();
    hpf2.reset();
    lpf1.reset();
    lpf2.reset();
    sub_shelf.reset();
    low_mid_peak.reset();
    mid_peak.reset();
    presence_peak.reset();
    air_shelf.reset();
    tilt_low.reset();
    tilt_high.reset();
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

    const double q_mid  = clamp_d(p.mid_q, 0.3, 10.0);
    const double q_pres = clamp_d(p.mid_q * 1.2, 0.3, 10.0);

    sub_shelf.set_lowshelf(sr, 80.0, 0.70710678, clamp_d(p.sub_db, -18.0, 18.0));
    low_mid_peak.set_peaking(sr, 250.0, q_mid, clamp_d(p.low_mid_db, -18.0, 18.0));
    mid_peak.set_peaking(sr, 1000.0, q_mid, clamp_d(p.mid_db, -18.0, 18.0));
    presence_peak.set_peaking(sr, 3500.0, q_pres, clamp_d(p.presence_db, -18.0, 18.0));
    air_shelf.set_highshelf(sr, std::min(10000.0, sr * 0.44), 0.70710678, clamp_d(p.air_db, -18.0, 18.0));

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
    if (n <= 0) return;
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
