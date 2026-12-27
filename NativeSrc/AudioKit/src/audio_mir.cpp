#include "audio_mir.hpp"
#include "audio_simd.hpp"

namespace saudio {

namespace {

inline uint16_t read_u16_le(const uint8_t* p) noexcept {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

inline uint32_t read_u32_le(const uint8_t* p) noexcept {
    return static_cast<uint32_t>(p[0])
         | (static_cast<uint32_t>(p[1]) << 8)
         | (static_cast<uint32_t>(p[2]) << 16)
         | (static_cast<uint32_t>(p[3]) << 24);
}

// Uses shared saudio::fft_radix2_inplace from common_audio.hpp

void normalize_flux_band(std::vector<float>& v) noexcept {
    if (v.empty()) return;
    double mean = 0.0;
    for (float x : v) mean += static_cast<double>(x);
    mean /= static_cast<double>(v.size());
    double var = 0.0;
    for (float x : v) {
        double d = static_cast<double>(x) - mean;
        var += d * d;
    }
    double sd = std::sqrt(var / static_cast<double>(v.size()));
    if (sd < 1.0e-7) {
        std::fill(v.begin(), v.end(), 0.0f);
        return;
    }
    const float inv = static_cast<float>(1.0 / sd);
    for (float& x : v) {
        x = std::max(0.0f, x * inv);
    }
}

float window_median(const std::vector<float>& src, int center, int half_w, std::vector<float>& scratch) {
    const int n = static_cast<int>(src.size());
    const int lo = std::max(0, center - half_w);
    const int hi = std::min(n - 1, center + half_w);
    scratch.clear();
    for (int i = lo; i <= hi; ++i) {
        scratch.push_back(src[static_cast<size_t>(i)]);
    }
    if (scratch.empty()) return 0.0f;
    const size_t mid = scratch.size() / 2;
    std::nth_element(scratch.begin(), scratch.begin() + static_cast<std::ptrdiff_t>(mid), scratch.end());
    return scratch[mid];
}

double eval_osf_smooth(const std::vector<float>& osf, double pos) noexcept {
    const int n = static_cast<int>(osf.size());
    const int c = static_cast<int>(std::llround(pos));
    double sum = 0.0;
    double wsum = 0.0;
    constexpr double kInvTwoSig2 = 1.0 / (2.0 * 1.25 * 1.25);
    for (int k = c - 3; k <= c + 3; ++k) {
        if (k < 0 || k >= n) continue;
        double d = static_cast<double>(k) - pos;
        double w = std::exp(-d * d * kInvTwoSig2);
        sum  += static_cast<double>(osf[static_cast<size_t>(k)]) * w;
        wsum += w;
    }
    return (wsum > 1.0e-9) ? (sum / wsum) : 0.0;
}

double eval_comb_tempo(const std::vector<float>& osf, double f_hop, double bpm, double& out_phase_hops) noexcept {
    const int n = static_cast<int>(osf.size());
    const double period = f_hop * 60.0 / bpm;
    if (period < 4.0 || n < static_cast<int>(period * 2.0)) {
        out_phase_hops = 0.0;
        return -1.0;
    }

    const int n_steps = std::max(16, static_cast<int>(std::ceil(period)));
    const double dphi = period / static_cast<double>(n_steps);

    auto score_phase = [&](double phi) noexcept -> double {
        double on_sum = 0.0;
        int    on_cnt = 0;
        for (double t = phi; t < static_cast<double>(n) - 0.5; t += period) {
            on_sum += eval_osf_smooth(osf, t);
            ++on_cnt;
        }
        double off_sum = 0.0;
        int    off_cnt = 0;
        for (double t = phi + 0.5 * period; t < static_cast<double>(n) - 0.5; t += period) {
            off_sum += eval_osf_smooth(osf, t);
            ++off_cnt;
        }
        const double on_mean  = (on_cnt > 0) ? (on_sum / static_cast<double>(on_cnt)) : 0.0;
        const double off_mean = (off_cnt > 0) ? (off_sum / static_cast<double>(off_cnt)) : 0.0;
        // Contrast score: beats must be strong AND midpoints between beats must be weaker!
        // Simultaneously suppresses half-tempo (2T where off_mean ~= on_mean) & double-tempo (T/2 where on_mean halves)!
        return on_mean - 0.55 * off_mean;
    };

    double best_sc  = -1.0e30;
    double best_phi = 0.0;
    for (int s = 0; s < n_steps; ++s) {
        double phi = static_cast<double>(s) * dphi;
        double sc = score_phase(phi);
        if (sc > best_sc) {
            best_sc  = sc;
            best_phi = phi;
        }
    }

    double ref_best_sc  = best_sc;
    double ref_best_phi = best_phi;
    for (int k = -15; k <= 15; ++k) {
        double phi = best_phi + static_cast<double>(k) * 0.1;
        while (phi < 0.0) phi += period;
        while (phi >= period) phi -= period;
        double sc = score_phase(phi);
        if (sc > ref_best_sc) {
            ref_best_sc  = sc;
            ref_best_phi = phi;
        }
    }

    out_phase_hops = ref_best_phi;
    return ref_best_sc;
}

}

bool load_wav_mono_pcm(const std::wstring& path, std::vector<float>& out_mono, int& out_sample_rate) {
    out_mono.clear();
    out_sample_rate = 0;
    if (path.empty()) return false;

    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;

    LARGE_INTEGER fsz{};
    if (!GetFileSizeEx(h, &fsz) || fsz.QuadPart < 44 || fsz.QuadPart > 512LL * 1024LL * 1024LL) {
        CloseHandle(h);
        return false;
    }

    const size_t total_bytes = static_cast<size_t>(fsz.QuadPart);
    std::vector<uint8_t> raw(total_bytes);
    size_t read_total = 0;
    while (read_total < total_bytes) {
        DWORD chunk = static_cast<DWORD>(std::min<size_t>(total_bytes - read_total, 16u * 1024u * 1024u));
        DWORD got = 0;
        if (!ReadFile(h, raw.data() + read_total, chunk, &got, nullptr) || got == 0) {
            CloseHandle(h);
            return false;
        }
        read_total += got;
    }
    CloseHandle(h);

    if (std::memcmp(raw.data(), "RIFF", 4) != 0 || std::memcmp(raw.data() + 8, "WAVE", 4) != 0) {
        return false;
    }

    uint16_t audio_fmt = 0;
    uint16_t channels  = 0;
    uint32_t sr        = 0;
    uint16_t bps       = 0;
    bool     have_fmt  = false;
    const uint8_t* data_ptr  = nullptr;
    size_t         data_size = 0;

    size_t pos = 12;
    while (pos + 8 <= total_bytes) {
        const uint8_t* hdr = raw.data() + pos;
        uint32_t csz = read_u32_le(hdr + 4);
        pos += 8;
        if (pos + csz > total_bytes) {
            csz = static_cast<uint32_t>(total_bytes - pos);
        }
        if (std::memcmp(hdr, "fmt ", 4) == 0 && csz >= 16) {
            const uint8_t* f = raw.data() + pos;
            audio_fmt = read_u16_le(f + 0);
            channels  = read_u16_le(f + 2);
            sr        = read_u32_le(f + 4);
            bps       = read_u16_le(f + 14);
            if (audio_fmt == 0xFFFEu && csz >= 40) {
                audio_fmt = read_u16_le(f + 24);
            }
            have_fmt = true;
        } else if (std::memcmp(hdr, "data", 4) == 0) {
            data_ptr  = raw.data() + pos;
            data_size = csz;
            break;
        }
        pos += csz + (csz & 1u);
    }

    if (!have_fmt || !data_ptr || data_size == 0 || channels == 0 || channels > 16 || sr < 8000 || sr > 384000) {
        return false;
    }
    if (audio_fmt != 1 && audio_fmt != 3) return false;

    const size_t bytes_per_sample = bps / 8u;
    if (bytes_per_sample == 0 || (audio_fmt == 3 && bps != 32 && bps != 64)
        || (audio_fmt == 1 && bps != 8 && bps != 16 && bps != 24 && bps != 32)) {
        return false;
    }

    const size_t frame_bytes = bytes_per_sample * channels;
    constexpr size_t kMaxSamples = 48000u * 60u * 15u;
    const size_t n_frames = std::min(data_size / frame_bytes, kMaxSamples);
    if (n_frames == 0) return false;

    out_mono.resize(n_frames);
    const float inv_ch = 1.0f / static_cast<float>(channels);

    for (size_t i = 0; i < n_frames; ++i) {
        const uint8_t* fp = data_ptr + i * frame_bytes;
        float acc = 0.0f;
        for (uint16_t c = 0; c < channels; ++c) {
            const uint8_t* sp = fp + static_cast<size_t>(c) * bytes_per_sample;
            float s = 0.0f;
            if (audio_fmt == 1) {
                if (bps == 8) {
                    s = (static_cast<float>(sp[0]) - 128.0f) * (1.0f / 128.0f);
                } else if (bps == 16) {
                    int16_t v = static_cast<int16_t>(read_u16_le(sp));
                    s = static_cast<float>(v) * (1.0f / 32768.0f);
                } else if (bps == 24) {
                    int32_t v = static_cast<int32_t>(sp[0])
                              | (static_cast<int32_t>(sp[1]) << 8)
                              | (static_cast<int32_t>(sp[2]) << 16);
                    if (v & 0x800000) v |= ~0xFFFFFF;
                    s = static_cast<float>(v) * (1.0f / 8388608.0f);
                } else if (bps == 32) {
                    int32_t v = static_cast<int32_t>(read_u32_le(sp));
                    s = static_cast<float>(static_cast<double>(v) / 2147483648.0);
                }
            } else if (audio_fmt == 3) {
                if (bps == 32) {
                    std::memcpy(&s, sp, sizeof(float));
                } else if (bps == 64) {
                    double d = 0.0;
                    std::memcpy(&d, sp, sizeof(double));
                    s = static_cast<float>(d);
                }
            }
            acc += sanitize_sample(s);
        }
        out_mono[i] = acc * inv_ch;
    }

    out_sample_rate = static_cast<int>(sr);
    return true;
}

bool decode_audio_media_mono(const std::wstring& path, int track, CACHE_HANDLE* cache,
                             std::vector<float>& out_mono, int& out_sample_rate) {
    out_mono.clear();
    out_sample_rate = 0;
    if (path.empty()) return false;

    if (g_host_ver.load(std::memory_order_relaxed) >= kVerCacheAudioFile
        && cache && cache->get_audio_file_info && cache->get_audio_file_data) {
        AUDIO_INFO ai{};
        if (cache->get_audio_file_info(path.c_str(), &ai, static_cast<int>(sizeof(ai)))
            && ai.sample_num > 0 && ai.rate >= 8000 && ai.rate <= 384000) {
            constexpr int64_t kMaxSamples = 48000LL * 60LL * 15LL;
            const int64_t total = std::min<int64_t>(ai.sample_num, kMaxSamples);
            const int safe_track = std::max(0, track);
            out_mono.resize(static_cast<size_t>(total));

            constexpr int kChunk = 32768;
            std::vector<float> b0(static_cast<size_t>(kChunk));
            std::vector<float> b1(static_cast<size_t>(kChunk));

            int64_t pos = 0;
            while (pos < total) {
                const int want = static_cast<int>(std::min<int64_t>(kChunk, total - pos));
                const int got  = cache->get_audio_file_data(path.c_str(), safe_track, pos, want, b0.data(), b1.data());
                if (got <= 0) break;
                const int use = std::min(got, want);
                for (int i = 0; i < use; ++i) {
                    float l = sanitize_sample(b0[static_cast<size_t>(i)]);
                    float r = (ai.channel >= 2) ? sanitize_sample(b1[static_cast<size_t>(i)]) : l;
                    out_mono[static_cast<size_t>(pos + i)] = 0.5f * (l + r);
                }
                pos += use;
            }
            if (pos > 0) {
                out_mono.resize(static_cast<size_t>(pos));
                out_sample_rate = ai.rate;
                return true;
            }
        }
    }

    return load_wav_mono_pcm(path, out_mono, out_sample_rate);
}

BeatAnalysisResult analyze_pcm_beats(const float* mono, size_t count, int sample_rate, double fps) {
    BeatAnalysisResult res{};
    if (!mono || count < 1024) return res;

    const int sr = clamp_sr(sample_rate);
    const double safe_fps = clamp_d(fps, 1.0, 240.0);
    res.sample_rate  = sr;
    res.duration_sec = static_cast<double>(count) / static_cast<double>(sr);

    const int fft_size = (sr >= 88200) ? 2048 : 1024;
    const int hop_size = fft_size / 4;
    const int half_fft = fft_size / 2;
    const int n_bins   = half_fft + 1;
    const double f_hop = static_cast<double>(sr) / static_cast<double>(hop_size);

    const size_t n_frames = (count + static_cast<size_t>(hop_size) - 1u) / static_cast<size_t>(hop_size);
    if (n_frames < 16) return res;

    std::vector<float> hann(static_cast<size_t>(fft_size));
    for (int i = 0; i < fft_size; ++i) {
        hann[static_cast<size_t>(i)] = static_cast<float>(
            0.5 * (1.0 - std::cos(kTwoPi * static_cast<double>(i) / static_cast<double>(fft_size - 1))));
    }

    auto hz_to_bin = [&](double hz) noexcept -> int {
        int b = static_cast<int>(std::lround(hz * static_cast<double>(fft_size) / static_cast<double>(sr)));
        return std::clamp(b, 1, n_bins - 1);
    };
    const int b_bass_lo = hz_to_bin(30.0);
    const int b_bass_hi = hz_to_bin(180.0);
    const int b_mid_lo  = std::max(b_bass_hi, hz_to_bin(180.0));
    const int b_mid_hi  = hz_to_bin(2500.0);
    const int b_hi_lo   = std::max(b_mid_hi, hz_to_bin(2500.0));
    const int b_hi_hi   = hz_to_bin(std::min(12000.0, static_cast<double>(sr) * 0.48));

    std::vector<float> frame_buf(static_cast<size_t>(fft_size));
    std::vector<float> re(static_cast<size_t>(fft_size));
    std::vector<float> im(static_cast<size_t>(fft_size));
    std::vector<float> prev_mag(static_cast<size_t>(n_bins), 0.0f);

    std::vector<float> flux_bass(n_frames, 0.0f);
    std::vector<float> flux_mid(n_frames, 0.0f);
    std::vector<float> flux_high(n_frames, 0.0f);

    constexpr float kLogGamma = 100.0f;

    for (size_t t = 0; t < n_frames; ++t) {
        const int64_t center = static_cast<int64_t>(t) * static_cast<int64_t>(hop_size);
        const int64_t start  = center - static_cast<int64_t>(half_fft);

        if (start >= 0 && start + fft_size <= static_cast<int64_t>(count)) {
            simd_apply_hann_window(mono + start, hann.data(), re.data(), im.data(), fft_size);
        } else {
            for (int i = 0; i < fft_size; ++i) {
                const int64_t idx = start + i;
                frame_buf[static_cast<size_t>(i)] =
                    (idx >= 0 && idx < static_cast<int64_t>(count)) ? mono[static_cast<size_t>(idx)] : 0.0f;
            }
            simd_apply_hann_window(frame_buf.data(), hann.data(), re.data(), im.data(), fft_size);
        }

        fft_radix2_inplace(re.data(), im.data(), fft_size);

        float fb = 0.0f, fm = 0.0f, fh = 0.0f;
        for (int k = 1; k < n_bins; ++k) {
            const float mag = std::sqrt(re[static_cast<size_t>(k)] * re[static_cast<size_t>(k)]
                                      + im[static_cast<size_t>(k)] * im[static_cast<size_t>(k)]);
            const float lmag = std::log1p(kLogGamma * mag);
            const float diff = std::max(0.0f, lmag - prev_mag[static_cast<size_t>(k)]);
            prev_mag[static_cast<size_t>(k)] = lmag;

            if (k >= b_bass_lo && k <= b_bass_hi) fb += diff;
            if (k >= b_mid_lo  && k <= b_mid_hi)  fm += diff;
            if (k >= b_hi_lo   && k <= b_hi_hi)   fh += diff;
        }
        flux_bass[t] = fb;
        flux_mid[t]  = fm;
        flux_high[t] = fh;
    }

    normalize_flux_band(flux_bass);
    normalize_flux_band(flux_mid);
    normalize_flux_band(flux_high);

    std::vector<float> osf_beat(n_frames);
    std::vector<float> osf_ks(n_frames);
    for (size_t t = 0; t < n_frames; ++t) {
        osf_beat[t] = 1.5f * flux_bass[t] + 1.0f * flux_mid[t] + 0.4f * flux_high[t];
        osf_ks[t]   = 1.6f * flux_bass[t] + 1.0f * flux_mid[t];
    }

    {
        double mean_ks = 0.0;
        for (float v : osf_ks) mean_ks += static_cast<double>(v);
        mean_ks /= static_cast<double>(n_frames);
        double var_ks = 0.0;
        for (float v : osf_ks) {
            double d = static_cast<double>(v) - mean_ks;
            var_ks += d * d;
        }
        const float sd_ks = static_cast<float>(std::sqrt(var_ks / static_cast<double>(n_frames)));
        const float delta = std::max(0.50f, 1.25f * sd_ks);
        const int med_half = std::max(6, static_cast<int>(std::lround(0.080 * f_hop)));
        const int min_ioi  = std::max(4, static_cast<int>(std::lround(0.095 * f_hop)));
        const int loc_rad  = 3;

        std::vector<float> med_scratch;
        med_scratch.reserve(static_cast<size_t>(med_half * 2 + 2));
        int last_peak = -min_ioi - 1;

        for (int t = 0; t < static_cast<int>(n_frames); ++t) {
            const float val = osf_ks[static_cast<size_t>(t)];
            if (val <= 0.0f) continue;

            bool is_max = true;
            for (int k = std::max(0, t - loc_rad); k <= std::min(static_cast<int>(n_frames) - 1, t + loc_rad); ++k) {
                if (k == t) continue;
                if (osf_ks[static_cast<size_t>(k)] > val || (k < t && osf_ks[static_cast<size_t>(k)] == val)) {
                    is_max = false;
                    break;
                }
            }
            if (!is_max) continue;

            const float med = window_median(osf_ks, t, med_half, med_scratch);
            if (val > med * 1.45f + delta && (t - last_peak) >= min_ioi) {
                double fine_t = static_cast<double>(t);
                if (t > 0 && t + 1 < static_cast<int>(n_frames)) {
                    double y0 = osf_ks[static_cast<size_t>(t - 1)];
                    double y1 = osf_ks[static_cast<size_t>(t)];
                    double y2 = osf_ks[static_cast<size_t>(t + 1)];
                    double denom = y0 - 2.0 * y1 + y2;
                    if (std::fabs(denom) > 1.0e-9) {
                        double shift = clamp_d(0.5 * (y0 - y2) / denom, -0.5, 0.5);
                        fine_t += shift;
                    }
                }
                const double sec = std::max(0.0, fine_t / f_hop);
                res.onset_times.push_back(sec);
                res.onset_frames.push_back(static_cast<int>(std::llround(sec * safe_fps)));
                last_peak = t;
            }
        }
    }

    {
        double mean_b = 0.0;
        for (float v : osf_beat) mean_b += static_cast<double>(v);
        mean_b /= static_cast<double>(n_frames);
        std::vector<double> x(n_frames);
        for (size_t i = 0; i < n_frames; ++i) {
            x[i] = static_cast<double>(osf_beat[i]) - mean_b;
        }

        const int lag_min = std::max(4, static_cast<int>(std::floor(f_hop * 60.0 / 205.0)));
        const int lag_max = std::min(static_cast<int>(n_frames) / 2, static_cast<int>(std::ceil(f_hop * 60.0 / 58.0)));

        std::vector<double> acf(static_cast<size_t>(lag_max + 2), 0.0);
        for (int lag = lag_min; lag <= lag_max; ++lag) {
            double acc = 0.0;
            const size_t lim = n_frames - static_cast<size_t>(lag);
            for (size_t i = 0; i < lim; ++i) {
                acc += x[i] * x[i + static_cast<size_t>(lag)];
            }
            acf[static_cast<size_t>(lag)] = acc / static_cast<double>(std::max<size_t>(1, lim));
        }

        double acf_max = 1.0e-12;
        for (int lag = lag_min; lag <= lag_max; ++lag) {
            if (acf[static_cast<size_t>(lag)] > acf_max) acf_max = acf[static_cast<size_t>(lag)];
        }

        double best_bpm   = 120.0;
        double best_phase = 0.0;
        double best_total = -1.0e30;

        auto eval_candidate = [&](double bpm, double& phase_hops) noexcept -> double {
            double comb = eval_comb_tempo(osf_beat, f_hop, bpm, phase_hops);
            const double lag_f = f_hop * 60.0 / bpm;
            const int l0 = static_cast<int>(std::floor(lag_f));
            double acf_val = 0.0;
            if (l0 >= lag_min && l0 + 1 <= lag_max) {
                const double frac = lag_f - static_cast<double>(l0);
                acf_val = ((1.0 - frac) * acf[static_cast<size_t>(l0)] + frac * acf[static_cast<size_t>(l0 + 1)]) / acf_max;
            }
            const double log_dev = std::log2(bpm / 120.0);
            const double prior   = 0.88 + 0.12 * std::exp(-0.5 * (log_dev / 1.1) * (log_dev / 1.1));
            return (comb + 0.25 * std::max(0.0, acf_val)) * prior;
        };

        for (int bi = 120; bi <= 400; ++bi) {
            const double bpm = static_cast<double>(bi) * 0.5;
            double ph = 0.0;
            const double sc = eval_candidate(bpm, ph);
            if (sc > best_total) {
                best_total = sc;
                best_bpm   = bpm;
                best_phase = ph;
            }
        }

        double refined_bpm   = best_bpm;
        double refined_phase = best_phase;
        double refined_sc    = best_total;
        for (int k = -20; k <= 20; ++k) {
            const double bpm = clamp_d(best_bpm + static_cast<double>(k) * 0.05, 60.0, 200.0);
            double ph = 0.0;
            const double sc = eval_candidate(bpm, ph);
            if (sc > refined_sc) {
                refined_sc    = sc;
                refined_bpm   = bpm;
                refined_phase = ph;
            }
        }

        eval_comb_tempo(osf_beat, f_hop, refined_bpm, refined_phase);

        res.bpm       = refined_bpm;
        const double beat_period_sec = 60.0 / refined_bpm;
        double phase_sec = refined_phase / f_hop;
        while (phase_sec >= beat_period_sec) phase_sec -= beat_period_sec;
        if (phase_sec < 0.0) phase_sec = 0.0;
        if (beat_period_sec - phase_sec < 0.012) {
            phase_sec = 0.0;
        }
        res.phase_sec = phase_sec;

        for (double t = res.phase_sec; t < res.duration_sec - 0.005; t += beat_period_sec) {
            res.beat_times.push_back(t);
            res.beat_frames.push_back(static_cast<int>(std::llround(t * safe_fps)));
        }
        res.ok = !res.beat_times.empty();
    }

    return res;
}

BeatAnalysisResult analyze_media_beats(const std::wstring& path, int track, CACHE_HANDLE* cache, double fps) {
    std::vector<float> mono;
    int sr = 0;
    if (!decode_audio_media_mono(path, track, cache, mono, sr)) {
        return {};
    }
    return analyze_pcm_beats(mono.data(), mono.size(), sr, fps);
}

namespace {
struct TempoEntry {
    std::wstring file;
    int track;
    WIN32_FILE_ATTRIBUTE_DATA attributes;
    TempoSummary summary;
};
std::mutex tempo_mutex;
std::deque<TempoEntry> tempo_entries;
uint64_t tempo_revision = 0;

TempoSummary summarize_tempo(const BeatAnalysisResult& source) {
    if (!source.ok || source.beat_times.size() < 4 || source.onset_times.size() < 3 ||
        !std::isfinite(source.bpm) || source.bpm < 60 || source.bpm > 200) return {};
    // Count distinct beats supported by a nearby onset, not the number of
    // synthetic beat markers generated by the winning tempo candidate.
    size_t supported = 0;
    auto onset = source.onset_times.begin();
    const double window = std::min(.075, .13 * 60. / source.bpm);
    for (double beat : source.beat_times) {
        while (onset != source.onset_times.end() && *onset < beat-window) ++onset;
        if (onset != source.onset_times.end() && *onset <= beat+window) ++supported;
    }
    const double support = double(supported) / double(source.beat_times.size());
    if (supported < 3 || support < .2) return {};
    return {source.bpm, source.phase_sec, source.duration_sec, support};
}
}

void clear_tempo_cache() noexcept {
    std::lock_guard<std::mutex> lock(tempo_mutex);
    ++tempo_revision;
    tempo_entries.clear();
}

TempoSummary cached_tempo(const std::wstring& path, int track, CACHE_HANDLE* cache) {
    WIN32_FILE_ATTRIBUTE_DATA attrs{};
    if (path.empty() || !GetFileAttributesExW(path.c_str(),GetFileExInfoStandard,&attrs) ||
        (attrs.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) return {};
    uint64_t revision;
    {
        std::lock_guard<std::mutex> lock(tempo_mutex);
        revision = tempo_revision;
        for (const auto& entry : tempo_entries) {
            if (entry.track == track && entry.file == path &&
                entry.attributes.nFileSizeHigh == attrs.nFileSizeHigh &&
                entry.attributes.nFileSizeLow == attrs.nFileSizeLow &&
                CompareFileTime(&entry.attributes.ftLastWriteTime,&attrs.ftLastWriteTime) == 0)
                return entry.summary;
        }
    }
    // No mutex across callbacks to the host's audio decoder.
    const auto summary = summarize_tempo(analyze_media_beats(path,track,cache,60.0));
    std::lock_guard<std::mutex> lock(tempo_mutex);
    if (revision == tempo_revision) {
        std::erase_if(tempo_entries,[&](const TempoEntry& e) { return e.track==track && e.file==path; });
        tempo_entries.push_front({path,track,attrs,summary});
        if (tempo_entries.size()>32) tempo_entries.pop_back();
    }
    return summary;
}

}
