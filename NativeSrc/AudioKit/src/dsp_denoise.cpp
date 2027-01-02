#include "dsp_denoise.hpp"
#include "audio_simd.hpp"

namespace saudio {

SpectralDenoiseState::SpectralDenoiseState() {
    // Periodic sqrt-Hann analysis/synthesis window (exact COLA sum = 2.0 at 75% overlap)
    for (int i = 0; i < kFftN; ++i) {
        const double h = 0.5 * (1.0 - std::cos(kTwoPi * static_cast<double>(i) / static_cast<double>(kFftN)));
        win_[static_cast<size_t>(i)] = static_cast<float>(std::sqrt(std::max(h, 0.0)));
    }
    reset(48000);
}

void SpectralDenoiseState::reset(int ) noexcept {
    ch_[0].reset();
    ch_[1].reset();
    fifo_pos_ = 0;
}

void SpectralDenoiseState::process_stft_frame(Channel& ch, const SpectralDenoiseParams& p) noexcept {
    simd_apply_hann_window(ch.in_fifo.data(), win_.data(), fft_re_.data(), fft_im_.data(), kFftN);
    fft_radix2_inplace(fft_re_.data(), fft_im_.data(), kFftN, false);

    const float red_db   = clamp_f(static_cast<float>(p.reduction_db), 0.0f, 36.0f);
    const float alpha    = clamp_f(static_cast<float>(p.sensitivity), 0.5f, 4.0f);
    const float floor_g  = std::max(db_to_lin_f(-red_db), db_to_lin_f(clamp_d(p.floor_db, -60.0, -6.0)));
    const float dd_alpha = clamp_f(static_cast<float>(p.smooth), 0.0f, 0.98f);

    if (red_db < 0.05f) {
        // Bit-transparent COLA pass-through when reduction == 0 dB
        ch.cur_gain.fill(1.0f);
    } else {
        std::array<float, kBins> psd{};
        for (int k = 0; k < kBins; ++k) {
            const float re = fft_re_[static_cast<size_t>(k)];
            const float im = fft_im_[static_cast<size_t>(k)];
            psd[static_cast<size_t>(k)] = re * re + im * im;
        }

        if (!ch.noise_init) {
            // Bootstrap unbiased noise PSD from 9-bin local spectral median * 1/ln(2) (exact exponential-distribution bias fix!)
            // so narrowband tonal peaks do not contaminate the broadband noise estimate.
            for (int k = 0; k < kBins; ++k) {
                float nb[9];
                int cnt = 0;
                for (int j = std::max(0, k - 4); j <= std::min(kBins - 1, k + 4); ++j) {
                    nb[cnt++] = psd[static_cast<size_t>(j)];
                }
                std::sort(nb, nb + cnt);
                const float est = std::max(nb[cnt / 2] * 1.4427f, 1.0e-12f);
                ch.smooth_psd[static_cast<size_t>(k)]    = psd[static_cast<size_t>(k)];
                ch.noise_psd[static_cast<size_t>(k)]     = est;
                ch.min_psd[static_cast<size_t>(k)]       = est;
                ch.prev_post_psd[static_cast<size_t>(k)] = psd[static_cast<size_t>(k)];
                ch.prev_gain[static_cast<size_t>(k)]     = 1.0f;
            }
            ch.noise_init = true;
            ch.min_track_frames = 0;
        } else {
            bool reset_min = false;
            if (p.learn_noise) {
                ch.min_track_frames = 0;
            } else {
                ++ch.min_track_frames;
                reset_min = (ch.min_track_frames >= 180); // ~0.96s rolling minimum-statistics window
                if (reset_min) ch.min_track_frames = 0;
            }

            for (int k = 0; k < kBins; ++k) {
                const float pk = psd[static_cast<size_t>(k)];
                // Smooth periodogram first (reduces chi^2_2 Rayleigh variance by ~9x so tracker is unbiased!)
                const float sp = 0.80f * ch.smooth_psd[static_cast<size_t>(k)] + 0.20f * pk;
                ch.smooth_psd[static_cast<size_t>(k)] = sp;

                float nk = ch.noise_psd[static_cast<size_t>(k)];
                if (p.learn_noise) {
                    nk = 0.85f * nk + 0.15f * sp;
                    ch.min_psd[static_cast<size_t>(k)] = nk;
                } else {
                    // Martin (2001) bias-compensated Minimum-Statistics tracker on smoothed PSD
                    if (sp < nk) {
                        nk = 0.94f * nk + 0.06f * sp;
                    } else if (sp < nk * 2.5f) {
                        nk = 0.94f * nk + 0.06f * sp;
                    } else {
                        nk = 0.9995f * nk + 0.0005f * std::min(sp, nk * 4.0f);
                    }
                    // M09: Consume the completed 180-frame window minimum BEFORE resetting for the next window!
                    const float win_min = std::min(ch.min_psd[static_cast<size_t>(k)], sp);
                    if (reset_min) {
                        // Bias factor B_min ~ 1.55 compensates minimum-of-window downward bias on stationary noise
                        nk = std::min(nk, std::max(win_min * 1.55f, 1.0e-12f));
                        ch.min_psd[static_cast<size_t>(k)] = sp;
                    } else {
                        ch.min_psd[static_cast<size_t>(k)] = win_min;
                    }
                }
                ch.noise_psd[static_cast<size_t>(k)] = std::max(nk, 1.0e-12f);
            }
        }

        // Ephraim-Malah Decision-Directed Wiener Gain with over-subtraction sensitivity
        std::array<float, kBins> raw_gain{};
        for (int k = 0; k < kBins; ++k) {
            const float pk    = psd[static_cast<size_t>(k)];
            const float nk    = std::max(ch.noise_psd[static_cast<size_t>(k)], 1.0e-12f);
            const float gamma = pk / nk; // a posteriori SNR
            const float prev_clean = ch.prev_gain[static_cast<size_t>(k)] * ch.prev_gain[static_cast<size_t>(k)]
                                   * ch.prev_post_psd[static_cast<size_t>(k)];
            const float xi    = dd_alpha * (prev_clean / nk)
                              + (1.0f - dd_alpha) * std::max(gamma - 1.0f, 0.0f);
            // Spectral Wiener gain with sensitivity factor alpha
            const float g     = xi / (xi + alpha);
            raw_gain[static_cast<size_t>(k)] = std::clamp(g, floor_g, 1.0f);
        }

        // 3-bin frequency smoothing to suppress musical-noise spectral islands
        ch.cur_gain[0]         = 0.75f * raw_gain[0] + 0.25f * raw_gain[1];
        ch.cur_gain[kBins - 1] = 0.75f * raw_gain[kBins - 1] + 0.25f * raw_gain[kBins - 2];
        for (int k = 1; k < kBins - 1; ++k) {
            ch.cur_gain[static_cast<size_t>(k)] =
                0.20f * raw_gain[static_cast<size_t>(k - 1)]
              + 0.60f * raw_gain[static_cast<size_t>(k)]
              + 0.20f * raw_gain[static_cast<size_t>(k + 1)];
        }

        for (int k = 0; k < kBins; ++k) {
            const float g = ch.cur_gain[static_cast<size_t>(k)];
            fft_re_[static_cast<size_t>(k)] *= g;
            fft_im_[static_cast<size_t>(k)] *= g;
            ch.prev_gain[static_cast<size_t>(k)]     = g;
            ch.prev_post_psd[static_cast<size_t>(k)] = psd[static_cast<size_t>(k)];
        }
    }

    // Mirror Hermitian symmetry for bins [N/2+1 .. N-1]
    for (int k = 1; k < kFftN / 2; ++k) {
        fft_re_[static_cast<size_t>(kFftN - k)] =  fft_re_[static_cast<size_t>(k)];
        fft_im_[static_cast<size_t>(kFftN - k)] = -fft_im_[static_cast<size_t>(k)];
    }

    fft_radix2_inplace(fft_re_.data(), fft_im_.data(), kFftN, true);

    // Synthesis sqrt-Hann window / COLA(2.0) overlap-add
    constexpr float kInvCola = 0.5f;
    for (int i = 0; i < kFftN; ++i) {
        ch.ola_acc[static_cast<size_t>(i)] += fft_re_[static_cast<size_t>(i)] * win_[static_cast<size_t>(i)] * kInvCola;
    }

    std::memcpy(ch.out_hop.data(), ch.ola_acc.data(), static_cast<size_t>(kHop) * sizeof(float));
    std::memmove(ch.ola_acc.data(), ch.ola_acc.data() + kHop, static_cast<size_t>(kFftN - kHop) * sizeof(float));
    std::fill(ch.ola_acc.begin() + (kFftN - kHop), ch.ola_acc.end(), 0.0f);
}

void SpectralDenoiseState::process_block(float* l, float* r, int n, int , const SpectralDenoiseParams& p) noexcept {
    if (!is_audiokit_enabled() || !l || n <= 0) return;
    const bool stereo = (r != nullptr);
    simd_sanitize_input(l, n);
    if (stereo) simd_sanitize_input(r, n);

    const float wet = clamp_f(static_cast<float>(p.wet_mix), 0.0f, 1.0f);
    const float dry = 1.0f - wet;

    for (int i = 0; i < n; ++i) {
        const float in_l = l[i];
        const float in_r = stereo ? r[i] : in_l;

        // Latency-aligned dry delay line (kDryLag = 1024 samples matching exact wet STFT/COLA latency)
        const float dl = ch_[0].dry_delay[static_cast<size_t>(ch_[0].dry_pos)];
        ch_[0].dry_delay[static_cast<size_t>(ch_[0].dry_pos)] = in_l;
        ch_[0].dry_pos = (ch_[0].dry_pos + 1) % kDryLag;

        float dr = dl;
        if (stereo) {
            dr = ch_[1].dry_delay[static_cast<size_t>(ch_[1].dry_pos)];
            ch_[1].dry_delay[static_cast<size_t>(ch_[1].dry_pos)] = in_r;
            ch_[1].dry_pos = (ch_[1].dry_pos + 1) % kDryLag;
        }

        // Write into top hop of kFftN input FIFO
        const int wr = (kFftN - kHop) + fifo_pos_;
        ch_[0].in_fifo[static_cast<size_t>(wr)] = in_l;
        if (stereo) ch_[1].in_fifo[static_cast<size_t>(wr)] = in_r;

        const float wl = ch_[0].out_hop[static_cast<size_t>(fifo_pos_)];
        const float wr_s = stereo ? ch_[1].out_hop[static_cast<size_t>(fifo_pos_)] : wl;

        l[i] = sanitize_output_sample(dry * dl + wet * wl);
        if (stereo) r[i] = sanitize_output_sample(dry * dr + wet * wr_s);

        ++fifo_pos_;
        if (fifo_pos_ >= kHop) {
            process_stft_frame(ch_[0], p);
            std::memmove(ch_[0].in_fifo.data(), ch_[0].in_fifo.data() + kHop, static_cast<size_t>(kFftN - kHop) * sizeof(float));
            if (stereo) {
                process_stft_frame(ch_[1], p);
                std::memmove(ch_[1].in_fifo.data(), ch_[1].in_fifo.data() + kHop, static_cast<size_t>(kFftN - kHop) * sizeof(float));
            }
            fifo_pos_ = 0;
        }
    }
}

}
