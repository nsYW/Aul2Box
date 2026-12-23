#include "dsp_reverb.hpp"
#include "audio_simd.hpp"

namespace saudio {

HadamardReverbState::HadamardReverbState()
    : delay_lines_(static_cast<size_t>(kNumLines * kMaxDelayLen), 0.0f),
      pre_l_(static_cast<size_t>(kMaxPreDelay), 0.0f),
      pre_r_(static_cast<size_t>(kMaxPreDelay), 0.0f),
      haas_l_(static_cast<size_t>(kMaxHaasDelay), 0.0f),
      haas_r_(static_cast<size_t>(kMaxHaasDelay), 0.0f) {
    reset(48000);
}

void HadamardReverbState::reset(int ) noexcept {
    std::fill(delay_lines_.begin(), delay_lines_.end(), 0.0f);
    std::fill(pre_l_.begin(), pre_l_.end(), 0.0f);
    std::fill(pre_r_.begin(), pre_r_.end(), 0.0f);
    std::fill(haas_l_.begin(), haas_l_.end(), 0.0f);
    std::fill(haas_r_.begin(), haas_r_.end(), 0.0f);
    write_pos_.fill(0);
    damp_state_.fill(0.0f);
    dc_x1_.fill(0.0f);
    dc_y1_.fill(0.0f);
    pre_pos_  = 0;
    haas_pos_ = 0;
}

// Fast 8x8 Orthogonal Walsh-Hadamard Matrix (H_8 / sqrt(8), spectral norm == 1.0 -> BIBO stable!)
void HadamardReverbState::hadamard8_ortho(float v[8]) noexcept {
    float a0 = v[0] + v[1], a1 = v[0] - v[1];
    float a2 = v[2] + v[3], a3 = v[2] - v[3];
    float a4 = v[4] + v[5], a5 = v[4] - v[5];
    float a6 = v[6] + v[7], a7 = v[6] - v[7];
    float b0 = a0 + a2, b2 = a0 - a2;
    float b1 = a1 + a3, b3 = a1 - a3;
    float b4 = a4 + a6, b6 = a4 - a6;
    float b5 = a5 + a7, b7 = a5 - a7;
    constexpr float kInvSqrt8 = 0.35355339059327376f;
    v[0] = (b0 + b4) * kInvSqrt8;
    v[4] = (b0 - b4) * kInvSqrt8;
    v[1] = (b1 + b5) * kInvSqrt8;
    v[5] = (b1 - b5) * kInvSqrt8;
    v[2] = (b2 + b6) * kInvSqrt8;
    v[6] = (b2 - b6) * kInvSqrt8;
    v[3] = (b3 + b7) * kInvSqrt8;
    v[7] = (b3 - b7) * kInvSqrt8;
}

void HadamardReverbState::process_block(float* l, float* r, int n, int sample_rate, const ReverbParams& p) {
    if (!l || n <= 0) return;
    const int sr = clamp_sr(sample_rate);
    const double fs = static_cast<double>(sr);
    const bool stereo = (r != nullptr);

    simd_sanitize_input(l, n);
    if (stereo) simd_sanitize_input(r, n);

    const float wet = clamp_f(static_cast<float>(p.wet_mix), 0.0f, 1.0f);
    const float dry = 1.0f - wet;
    const double room = clamp_d(p.room_size, 0.25, 2.50);
    const double rt60 = clamp_d(p.rt60_sec, 0.1, 12.0);
    const float damp = clamp_f(static_cast<float>(p.hf_damping), 0.0f, 0.95f);
    const float one_minus_damp = 1.0f - damp;
    const float width = clamp_f(static_cast<float>(p.stereo_width), 0.0f, 2.0f);

    const int pre_delay_samp = std::clamp(
        static_cast<int>(std::lround(clamp_d(p.pre_delay_ms, 0.0, 200.0) * 0.001 * fs)),
        0, kMaxPreDelay - 2);

    const double haas_ms = clamp_d(p.haas_ms, -30.0, 30.0);
    const int haas_l_delay = (haas_ms < 0.0)
        ? std::clamp(static_cast<int>(std::lround(-haas_ms * 0.001 * fs)), 0, kMaxHaasDelay - 2)
        : 0;
    const int haas_r_delay = (haas_ms > 0.0)
        ? std::clamp(static_cast<int>(std::lround(haas_ms * 0.001 * fs)), 0, kMaxHaasDelay - 2)
        : 0;

    static constexpr int kBasePrimes[kNumLines] = {
        1217, 1481, 1747, 2029, 2333, 2659, 3001, 3413
    };
    int delay_len[kNumLines];
    float fb_gain[kNumLines];
    const double sr_scale = (fs / 48000.0) * room;
    for (int k = 0; k < kNumLines; ++k) {
        int m = static_cast<int>(std::lround(static_cast<double>(kBasePrimes[k]) * sr_scale));
        if ((m & 1) == 0) ++m;
        m = std::clamp(m, 65 + k * 16, kMaxDelayLen - 4);
        delay_len[k] = m;
        double g = std::pow(10.0, -3.0 * static_cast<double>(m) / (fs * rt60));
        fb_gain[k] = clamp_f(static_cast<float>(g), 0.0f, 0.992f);
    }

    if (static_cast<int>(wet_l_tmp_.size()) < n) {
        wet_l_tmp_.resize(static_cast<size_t>(n));
        wet_r_tmp_.resize(static_cast<size_t>(n));
    }

    constexpr float kDcR = 0.997f;
    constexpr float kInScale = 0.35355339f;

    for (int i = 0; i < n; ++i) {
        const float in_l = l[i];
        const float in_r = stereo ? r[i] : in_l;

        pre_l_[static_cast<size_t>(pre_pos_)] = in_l;
        pre_r_[static_cast<size_t>(pre_pos_)] = in_r;
        const int pre_rd = (pre_pos_ - pre_delay_samp) & kPreDelayMask;
        const float pd_l = pre_l_[static_cast<size_t>(pre_rd)];
        const float pd_r = pre_r_[static_cast<size_t>(pre_rd)];
        pre_pos_ = (pre_pos_ + 1) & kPreDelayMask;

        float taps[kNumLines];
        for (int k = 0; k < kNumLines; ++k) {
            const float* line = delay_lines_.data() + static_cast<size_t>(k) * kMaxDelayLen;
            const int rd = (write_pos_[static_cast<size_t>(k)] - delay_len[k]) & kDelayMask;
            float s = line[rd];
            float d = one_minus_damp * s + damp * damp_state_[static_cast<size_t>(k)];
            d = sanitize_sample(d);
            damp_state_[static_cast<size_t>(k)] = d;
            float dc = d - dc_x1_[static_cast<size_t>(k)] + kDcR * dc_y1_[static_cast<size_t>(k)];
            dc = sanitize_sample(dc);
            dc_x1_[static_cast<size_t>(k)] = d;
            dc_y1_[static_cast<size_t>(k)] = dc;
            taps[k] = dc * fb_gain[k];
        }

        float wl = 0.35355339f * (taps[0] + taps[2] - taps[4] + taps[6] + 0.35f * (taps[1] - taps[5]));
        float wr = 0.35355339f * (taps[1] - taps[3] + taps[5] + taps[7] + 0.35f * (-taps[2] + taps[4]));
        wet_l_tmp_[static_cast<size_t>(i)] = wl;
        wet_r_tmp_[static_cast<size_t>(i)] = wr;

        // 4. Orthogonal 8x8 Hadamard Mixing Matrix
        hadamard8_ortho(taps);

        const float inj[kNumLines] = {
             (pd_l + 0.25f * pd_r) * kInScale,
             (pd_r + 0.25f * pd_l) * kInScale,
             (pd_l - 0.25f * pd_r) * kInScale,
             (pd_r - 0.25f * pd_l) * kInScale,
            -(pd_l + 0.15f * pd_r) * kInScale,
            -(pd_r + 0.15f * pd_l) * kInScale,
             (pd_l - 0.15f * pd_r) * kInScale,
            -(pd_r - 0.15f * pd_l) * kInScale
        };
        for (int k = 0; k < kNumLines; ++k) {
            float* line = delay_lines_.data() + static_cast<size_t>(k) * kMaxDelayLen;
            int wp = write_pos_[static_cast<size_t>(k)];
            line[wp] = sanitize_output_sample(taps[k] + inj[k]);
            write_pos_[static_cast<size_t>(k)] = (wp + 1) & kDelayMask;
        }
    }

    // 6. Mid/Side Stereo Width on wet signal (AVX2 accelerated!)
    if (stereo && std::fabs(width - 1.0f) > 1.0e-4f) {
        simd_stereo_width(wet_l_tmp_.data(), wet_r_tmp_.data(), n, width);
    }

    for (int i = 0; i < n; ++i) {
        float wl = wet_l_tmp_[static_cast<size_t>(i)];
        float wr = wet_r_tmp_[static_cast<size_t>(i)];

        if (stereo && (haas_l_delay > 0 || haas_r_delay > 0)) {
            haas_l_[static_cast<size_t>(haas_pos_)] = wl;
            haas_r_[static_cast<size_t>(haas_pos_)] = wr;
            wl = haas_l_[static_cast<size_t>((haas_pos_ - haas_l_delay) & kHaasMask)];
            wr = haas_r_[static_cast<size_t>((haas_pos_ - haas_r_delay) & kHaasMask)];
            haas_pos_ = (haas_pos_ + 1) & kHaasMask;
        }

        l[i] = sanitize_output_sample(dry * l[i] + wet * wl);
        if (stereo) {
            r[i] = sanitize_output_sample(dry * r[i] + wet * wr);
        }
    }
}

}
