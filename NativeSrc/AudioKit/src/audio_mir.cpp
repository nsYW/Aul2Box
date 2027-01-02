#include "audio_mir.hpp"
#include "audio_simd.hpp"

namespace saudio {

namespace {

std::atomic<int>  g_mir_bpm_min{ 60 };
std::atomic<int>  g_mir_bpm_max{ 220 };
std::atomic<bool> g_mir_prefer_high_bpm{ false };
std::atomic<int>  g_mir_beat_sensitivity{ 100 };
std::atomic<int>  g_mir_cache_limit_mb{ 16 };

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

double eval_comb_tempo(const std::vector<float>& osf, const std::vector<float>& osf_low,
                       double f_hop, double bpm, double& out_phase_hops) noexcept {
    const int n = static_cast<int>(osf.size());
    const bool has_low = (osf_low.size() == osf.size());
    const double period = f_hop * 60.0 / bpm;
    if (period < 4.0 || n < static_cast<int>(period * 2.0)) {
        out_phase_hops = 0.0;
        return -1.0;
    }

    const int n_steps = std::max(16, static_cast<int>(std::ceil(period)));
    const double dphi = period / static_cast<double>(n_steps);

    auto score_phase = [&](double phi) noexcept -> double {
        double on_sum = 0.0, low_sum = 0.0;
        int    on_cnt = 0;
        for (double t = phi; t < static_cast<double>(n) - 0.5; t += period) {
            on_sum += eval_osf_smooth(osf, t);
            if (has_low) low_sum += eval_osf_smooth(osf_low, t);
            ++on_cnt;
        }
        double off_sum = 0.0;
        int    off_cnt = 0;
        for (double t = phi + 0.5 * period; t < static_cast<double>(n) - 0.5; t += period) {
            off_sum += eval_osf_smooth(osf, t);
            ++off_cnt;
        }
        double q_sum = 0.0;
        int    q_cnt = 0;
        for (double t = phi + 0.25 * period; t < static_cast<double>(n) - 0.5; t += 0.5 * period) {
            q_sum += eval_osf_smooth(osf, t);
            ++q_cnt;
        }
        double tri_sum = 0.0;
        int    tri_cnt = 0;
        for (double t = phi; t < static_cast<double>(n) - 0.5; t += period) {
            if (t + period * (1.0 / 3.0) < static_cast<double>(n) - 0.5) {
                tri_sum += eval_osf_smooth(osf, t + period * (1.0 / 3.0));
                ++tri_cnt;
            }
            if (t + period * (2.0 / 3.0) < static_cast<double>(n) - 0.5) {
                tri_sum += eval_osf_smooth(osf, t + period * (2.0 / 3.0));
                ++tri_cnt;
            }
        }
        const double on_mean  = (on_cnt  > 0) ? (on_sum  / static_cast<double>(on_cnt))  : 0.0;
        const double low_mean = (on_cnt  > 0) ? (low_sum / static_cast<double>(on_cnt))  : 0.0;
        const double off_mean = (off_cnt > 0) ? (off_sum / static_cast<double>(off_cnt)) : 0.0;
        const double q_mean   = (q_cnt   > 0) ? (q_sum   / static_cast<double>(q_cnt))   : 0.0;
        const double tri_mean = (tri_cnt > 0) ? (tri_sum / static_cast<double>(tri_cnt)) : 0.0;
        // Penalize 1/3-tempo subharmonic aliases (e.g. 62 BPM locking onto every 3rd beat of a 186 BPM track)
        const double tri_pen  = std::max(0.0, tri_mean - 0.40 * on_mean);
        // 8th-note-safe & kick-anchored contrast: strong on-beats & bass kicks, quiet 16th-note gaps,
        // and gentle off-beat preference so loud 8th-note hi-hats never break quarter-note tracking.
        return on_mean + 0.22 * low_mean - 0.18 * off_mean - 0.35 * q_mean - 0.55 * tri_pen;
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

namespace {

bool load_wav_mono_pcm_ex(const std::wstring& path, std::vector<float>& out_mono, int& out_sample_rate,
                          double* out_true_duration_sec) {
    out_mono.clear();
    out_sample_rate = 0;
    if (out_true_duration_sec) *out_true_duration_sec = 0.0;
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
    const size_t true_frames = data_size / frame_bytes;
    const size_t n_frames = std::min(true_frames, kMaxSamples);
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
    if (out_true_duration_sec) {
        *out_true_duration_sec = static_cast<double>(true_frames) / static_cast<double>(sr);
    }
    return true;
}

bool decode_audio_media_mono_ex(const std::wstring& path, int track, CACHE_HANDLE* cache,
                                std::vector<float>& out_mono, int& out_sample_rate,
                                double* out_true_duration_sec) {
    out_mono.clear();
    out_sample_rate = 0;
    if (out_true_duration_sec) *out_true_duration_sec = 0.0;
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
                if (got <= 0) {
                    // M20: Mid-stream read failure before declared length -> do NOT treat partial prefix as complete!
                    out_mono.clear();
                    out_sample_rate = 0;
                    return false;
                }
                const int use = std::min(got, want);
                for (int i = 0; i < use; ++i) {
                    float l = sanitize_sample(b0[static_cast<size_t>(i)]);
                    float r = (ai.channel >= 2) ? sanitize_sample(b1[static_cast<size_t>(i)]) : l;
                    out_mono[static_cast<size_t>(pos + i)] = 0.5f * (l + r);
                }
                pos += use;
            }
            if (pos == total) {
                out_sample_rate = ai.rate;
                if (out_true_duration_sec) {
                    const double sample_dur = static_cast<double>(ai.sample_num) / static_cast<double>(ai.rate);
                    *out_true_duration_sec = (ai.total_time > 0.0 && std::isfinite(ai.total_time))
                                                 ? std::max(ai.total_time, sample_dur)
                                                 : sample_dur;
                }
                return true;
            }
            out_mono.clear();
            out_sample_rate = 0;
            return false;
        }
    }

    return load_wav_mono_pcm_ex(path, out_mono, out_sample_rate, out_true_duration_sec);
}

} // namespace

bool load_wav_mono_pcm(const std::wstring& path, std::vector<float>& out_mono, int& out_sample_rate) {
    return load_wav_mono_pcm_ex(path, out_mono, out_sample_rate, nullptr);
}

bool decode_audio_media_mono(const std::wstring& path, int track, CACHE_HANDLE* cache,
                             std::vector<float>& out_mono, int& out_sample_rate) {
    return decode_audio_media_mono_ex(path, track, cache, out_mono, out_sample_rate, nullptr);
}

namespace {
// Frame power from the same Hann FFT used for spectral flux. The extra
// mid-band maximum distinguishes tonal attacks from broad snare noise.
struct BandPower {
    float low{}, mid{}, high{}, mid_peak{};
};

struct MediaAnalysis {
    BeatAnalysisResult events;
    std::vector<BandPower> power;
    double hops_per_sec = 0;
    double analyzed_duration_sec = 0;
};

using Chroma = std::array<double, 12>;

void estimate_key(const Chroma& chroma, BeatAnalysisResult& out) {
    // Correlation with the major and minor Krumhansl-Kessler profiles.
    static constexpr double profiles[2][12] = {
        {6.35,2.23,3.48,2.33,4.38,4.09,2.52,5.19,2.39,3.66,2.29,2.88},
        {6.33,2.68,3.52,5.38,2.60,3.53,2.54,4.75,3.98,2.69,3.34,3.17}
    };
    double mean = 0;
    for (double x : chroma) mean += x / 12.;
    int active = 0;
    for (double x : chroma) if (x > .55 * mean) ++active;
    if (active < 3 || mean <= 1.e-9) return;
    double best = -1., second = -1.;
    int winner = -1;
    for (int key = 0; key < 24; ++key) {
        const auto& profile = profiles[key / 12];
        double pm = 0, xy = 0, xx = 0, yy = 0;
        for (double v : profile) pm += v / 12.;
        for (int i = 0; i < 12; ++i) {
            const double x = chroma[(key + i) % 12] - mean;
            const double y = profile[i] - pm;
            xy += x*y;
            xx += x*x;
            yy += y*y;
        }
        const double r = xy / std::sqrt(xx*yy + 1.e-20);
        if (r > best) { second = best; best = r; winner = key; }
        else if (r > second) second = r;
    }
    if (winner >= 0 && best > .5 && best - second > .025) {
        out.key_root = winner % 12;
        out.key_minor = winner >= 12;
        out.key_confidence = best * std::min(1., 4. * (best - second));
    }
}

// Compare the energy after an attack with its local background. Independent
// decisions allow a kick and closed hat at exactly the same time.
void classify_attack(MediaAnalysis& media, int t, double sec) {
    const auto& bands = media.power;
    const int n = static_cast<int>(bands.size());
    const int step = std::max(1, static_cast<int>(std::lround(.010 * media.hops_per_sec)));
    auto average = [&](int start, int end) {
        BandPower b{};
        start = std::max(start, 0);
        end = std::min(end, n);
        for (int j = start; j < end; ++j) {
            b.low += bands[j].low;
            b.mid += bands[j].mid;
            b.high += bands[j].high;
            b.mid_peak += bands[j].mid_peak;
        }
        const float scale = 1.f / static_cast<float>(std::max(1, end-start));
        return BandPower{b.low*scale, b.mid*scale, b.high*scale, b.mid_peak*scale};
    };
    const auto pre = average(t - 5*step, t - step);
    const auto hit = average(t + step, t + 4*step);
    const auto tail = average(t + 5*step, t + 8*step);
    const float low = std::max(0.f, hit.low - pre.low);
    const float mid = std::max(0.f, hit.mid - pre.mid);
    const float high = std::max(0.f, hit.high - pre.high);
    const float total = low + mid + high;
    if (total < 1.e-8f || total < .02f * (pre.low + pre.mid + pre.high)) return;
    auto append = [sec](std::vector<double>& events, double separation) {
        if (events.empty() || sec - events.back() >= separation) events.push_back(sec);
    };
    auto& events = media.events;
    const bool kick = low > .10f*total && low > .65f*pre.low && tail.low < .90f*hit.low;
    if (kick)
        append(events.kick_times, .080);
    const bool noisy = hit.mid_peak < .48f*hit.mid;
    if (mid > .07f*total && mid > .6f*pre.mid && tail.mid < .85f*hit.mid &&
        (noisy || (!kick && high > .04f*mid)))
        append(events.snare_times, .065);
    if (high > .008f*total && (high > 10.f*mid || (kick && !noisy)) && high > .8f*pre.high && tail.high < .85f*hit.high)
        append(events.hat_times, .035);
}

void project_frames(BeatAnalysisResult& r, double fps) {
    const double rate = clamp_d(fps, 1., 240.);
    auto project = [rate](const std::vector<double>& times, std::vector<int>& frames) {
        frames.reserve(times.size());
        for (double t : times) frames.push_back(static_cast<int>(std::llround(t * rate)));
    };
    project(r.beat_times, r.beat_frames);
    project(r.onset_times, r.onset_frames);
    project(r.kick_times, r.kick_frames);
    project(r.snare_times, r.snare_frames);
    project(r.hat_times, r.hat_frames);
}

TempoSummary summarize_tempo(const BeatAnalysisResult& source);

MediaAnalysis analyze_media_samples(const float* mono, size_t count, int sample_rate,
                                    double true_duration_override = 0.0) {
    MediaAnalysis media{};
    auto& res = media.events;
    if (!mono || count < 1024) return media;

    const int sr = clamp_sr(sample_rate);
    res.sample_rate           = sr;
    const double analyzed_dur = static_cast<double>(count) / static_cast<double>(sr);
    media.analyzed_duration_sec = analyzed_dur;
    res.analyzed_duration_sec   = analyzed_dur;
    res.duration_sec            = (true_duration_override > analyzed_dur && std::isfinite(true_duration_override))
                                      ? true_duration_override
                                      : analyzed_dur;

    int fft_size = 256;
    while (fft_size < sr / 30) fft_size *= 2;
    const int hop_size = fft_size / 4;
    const int half_fft = fft_size / 2;
    const int n_bins   = half_fft + 1;
    const double f_hop = static_cast<double>(sr) / static_cast<double>(hop_size);

    const size_t n_frames = (count + static_cast<size_t>(hop_size) - 1u) / static_cast<size_t>(hop_size);
    media.power.resize(n_frames);
    media.hops_per_sec = f_hop;
    Chroma chroma{};
    const float scale = 2.f / (.375f * static_cast<float>(fft_size*(fft_size-1)));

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

    const int split_low = hz_to_bin(145.);
    const int split_high = hz_to_bin(3000.);
    std::vector<float> magnitudes(n_bins);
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
            magnitudes[k] = mag;
            const float power = mag * mag * scale;
            auto& p = media.power[t];
            if (k <= split_low) p.low += power;
            else if (k <= split_high) {
                p.mid += power;
                p.mid_peak = std::max(p.mid_peak, power);
            } else p.high += power;
            const float lmag = std::log1p(kLogGamma * mag);
            const float diff = std::max(0.0f, lmag - prev_mag[static_cast<size_t>(k)]);
            prev_mag[static_cast<size_t>(k)] = lmag;

            if (k >= b_bass_lo && k <= b_bass_hi) fb += diff;
            if (k >= b_mid_lo  && k <= b_mid_hi)  fm += diff;
            if (k >= b_hi_lo   && k <= b_hi_hi)   fh += diff;
        }
        // Interpolate isolated tonal peaks to reduce coarse-bin pitch bias.
        if (t % 4 == 0) {
            const float threshold = .18f * *std::max_element(magnitudes.begin(), magnitudes.end());
            for (int k = hz_to_bin(200.); k < hz_to_bin(2500.); ++k) {
                const float a = magnitudes[k-1], b = magnitudes[k], c = magnitudes[k+1];
                if (b < threshold || b <= a || b <= c || b < .001f) continue;
                const double hz = (k + .5*(a-c)/(a-2.*b+c)) * sr / fft_size;
                const int midi = static_cast<int>(std::lround(69. + 12.*std::log2(hz/440.)));
                chroma[midi%12] += b;
            }
        }
        flux_bass[t] = fb;
        flux_mid[t]  = fm;
        flux_high[t] = fh;
    }

    estimate_key(chroma, res);
    normalize_flux_band(flux_bass);
    normalize_flux_band(flux_mid);
    normalize_flux_band(flux_high);

    std::vector<float> osf_beat(n_frames);
    std::vector<float> osf_attack(n_frames);
    for (size_t t = 0; t < n_frames; ++t) {
        osf_beat[t] = 1.5f * flux_bass[t] + 1.0f * flux_mid[t] + 0.4f * flux_high[t];
        osf_attack[t]   = 1.6f * flux_bass[t] + flux_mid[t] + flux_high[t];
    }

    {
        double mean_ks = 0.0;
        for (float v : osf_attack) mean_ks += static_cast<double>(v);
        mean_ks /= static_cast<double>(n_frames);
        double var_ks = 0.0;
        for (float v : osf_attack) {
            double d = static_cast<double>(v) - mean_ks;
            var_ks += d * d;
        }
        const float sd_ks = static_cast<float>(std::sqrt(var_ks / static_cast<double>(n_frames)));
        const int sens = std::clamp(g_mir_beat_sensitivity.load(std::memory_order_relaxed), 50, 200);
        const float sens_scale = (sens == 100) ? 1.0f : (100.0f / static_cast<float>(sens));
        const float delta = std::max(0.50f, 1.25f * sd_ks) * sens_scale;
        const float med_mul = (sens == 100) ? 1.45f : (1.0f + 0.45f * sens_scale);
        const int med_half = std::max(6, static_cast<int>(std::lround(0.080 * f_hop)));
        const int min_ioi  = std::max(4, static_cast<int>(std::lround(0.040 * f_hop)));
        const int loc_rad  = 3;

        std::vector<float> med_scratch;
        med_scratch.reserve(static_cast<size_t>(med_half * 2 + 2));
        int last_peak = -min_ioi - 1;

        for (int t = 0; t < static_cast<int>(n_frames); ++t) {
            const float val = osf_attack[static_cast<size_t>(t)];
            if (val <= 0.0f) continue;

            bool is_max = true;
            for (int k = std::max(0, t - loc_rad); k <= std::min(static_cast<int>(n_frames) - 1, t + loc_rad); ++k) {
                if (k == t) continue;
                if (osf_attack[static_cast<size_t>(k)] > val || (k < t && osf_attack[static_cast<size_t>(k)] == val)) {
                    is_max = false;
                    break;
                }
            }
            if (!is_max) continue;

            const float med = window_median(osf_attack, t, med_half, med_scratch);
            if (val > med * med_mul + delta && (t - last_peak) >= min_ioi) {
                double fine_t = static_cast<double>(t);
                if (t > 0 && t + 1 < static_cast<int>(n_frames)) {
                    double y0 = osf_attack[static_cast<size_t>(t - 1)];
                    double y1 = osf_attack[static_cast<size_t>(t)];
                    double y2 = osf_attack[static_cast<size_t>(t + 1)];
                    double denom = y0 - 2.0 * y1 + y2;
                    if (std::fabs(denom) > 1.0e-9) {
                        double shift = clamp_d(0.5 * (y0 - y2) / denom, -0.5, 0.5);
                        fine_t += shift;
                    }
                }
                const double sec = t == 0 ? 0. : std::min(analyzed_dur, (fine_t + 1.) / f_hop);
                res.onset_times.push_back(sec);
                classify_attack(media, t, sec);
                last_peak = t;
            }
        }
    }

    if (res.onset_times.size() < 3 || n_frames < 16) {
        res.ok = !res.onset_times.empty();
        return media;
    }

    {
        // Local-median whitening strips continuous -6 LUFS wall-of-sound DC floor before tempo tracking
        const int wh_half = std::max(5, static_cast<int>(std::lround(0.11 * f_hop)));
        std::vector<float> osf_clean(n_frames, 0.0f);
        std::vector<float> osf_low(n_frames, 0.0f);
        std::vector<float> scratch;
        scratch.reserve(static_cast<size_t>(wh_half * 2 + 2));
        for (int t = 0; t < static_cast<int>(n_frames); ++t) {
            const float mb = window_median(osf_beat, t, wh_half, scratch);
            osf_clean[static_cast<size_t>(t)] = std::max(0.0f, osf_beat[static_cast<size_t>(t)] - mb);
            const float ml = window_median(flux_bass, t, wh_half, scratch);
            osf_low[static_cast<size_t>(t)] = std::max(0.0f, flux_bass[static_cast<size_t>(t)] - ml);
        }
        normalize_flux_band(osf_clean);
        normalize_flux_band(osf_low);

        // Fallback to raw osf_beat if whitening zeroed out a sparse click track
        double clean_e = 0.0;
        for (float v : osf_clean) clean_e += static_cast<double>(v);
        if (clean_e < 1.0e-5) osf_clean = osf_beat;

        double mean_b = 0.0;
        for (float v : osf_clean) mean_b += static_cast<double>(v);
        mean_b /= static_cast<double>(n_frames);
        std::vector<double> x(n_frames);
        for (size_t i = 0; i < n_frames; ++i) {
            x[i] = static_cast<double>(osf_clean[i]) - mean_b;
        }

        const int cfg_min = std::clamp(g_mir_bpm_min.load(std::memory_order_relaxed), 40, 120);
        const int cfg_max = std::clamp(g_mir_bpm_max.load(std::memory_order_relaxed), 140, 280);
        const double bpm_lo = static_cast<double>(cfg_min);
        const double bpm_hi = static_cast<double>(std::max(cfg_min + 20, cfg_max));
        const bool prefer_high = g_mir_prefer_high_bpm.load(std::memory_order_relaxed);

        // Compute ACF up to 4x bar lag (down to ~25 BPM) for multi-harmonic comb periodicity
        const int lag_min = std::max(4, static_cast<int>(std::floor(f_hop * 60.0 / std::max(235.0, bpm_hi + 15.0))));
        const int lag_hi  = std::min(static_cast<int>(n_frames) / 2, static_cast<int>(std::ceil(f_hop * 60.0 / std::min(56.0, bpm_lo - 4.0))));
        const int lag_ext = std::min(static_cast<int>(n_frames) * 2 / 3, static_cast<int>(std::ceil(f_hop * 60.0 / 26.0)));

        std::vector<double> acf(static_cast<size_t>(std::max(lag_ext, lag_hi) + 2), 0.0);
        for (int lag = std::max(2, lag_min / 2); lag <= std::max(lag_ext, lag_hi); ++lag) {
            if (lag >= static_cast<int>(n_frames) - 1) break;
            double acc = 0.0;
            const size_t lim = n_frames - static_cast<size_t>(lag);
            for (size_t i = 0; i < lim; ++i) {
                acc += x[i] * x[i + static_cast<size_t>(lag)];
            }
            acf[static_cast<size_t>(lag)] = acc / static_cast<double>(std::max<size_t>(1, lim));
        }

        double acf_max = 1.0e-12;
        for (int lag = lag_min; lag <= lag_hi; ++lag) {
            if (acf[static_cast<size_t>(lag)] > acf_max) acf_max = acf[static_cast<size_t>(lag)];
        }

        auto acf_interp = [&](double lag_f) noexcept -> double {
            const int l0 = static_cast<int>(std::floor(lag_f));
            if (l0 < 2 || l0 + 1 >= static_cast<int>(acf.size())) return 0.0;
            const double fr = lag_f - static_cast<double>(l0);
            return ((1.0 - fr) * acf[static_cast<size_t>(l0)] + fr * acf[static_cast<size_t>(l0 + 1)]) / acf_max;
        };

        auto tempo_prior = [prefer_high](double bpm) noexcept -> double {
            // Broad flat-top plateau across [85, 185] BPM so modern anime/pop/EDM/OtoMAD
            // tracks at 160-195 BPM are never unfairly pulled down toward 120 BPM.
            double base = 1.0;
            if (bpm < 85.0) {
                const double d = (85.0 - bpm) / 25.0;
                base = 0.90 + 0.10 * std::exp(-0.5 * d * d);
            } else if (bpm > 185.0) {
                const double d = (bpm - 185.0) / 35.0;
                base = 0.90 + 0.10 * std::exp(-0.5 * d * d);
            }
            if (prefer_high) {
                if (bpm >= 120.0 && bpm <= 220.0) base *= 1.08;
                else if (bpm < 110.0) base *= 0.92;
            }
            return base;
        };

        auto eval_candidate = [&](double bpm, double& phase_hops) noexcept -> double {
            const double comb = eval_comb_tempo(osf_clean, osf_low, f_hop, bpm, phase_hops);
            const double T = f_hop * 60.0 / bpm;
            // Multi-harmonic comb periodicity: true beat period aligns with T, 2T (half-note), 4T (bar)
            const double acf_t   = std::max(0.0, acf_interp(T));
            const double acf_t3  = std::max(0.0, acf_interp(T / 3.0));
            const double h_acf = 1.00 * acf_t
                               + 0.55 * std::max(0.0, acf_interp(2.0 * T))
                               + 0.25 * std::max(0.0, acf_interp(4.0 * T))
                               + 0.15 * std::max(0.0, acf_interp(0.5 * T))
                               - 0.18 * std::max(0.0, acf_interp(1.5 * T))
                               - 0.45 * std::max(0.0, acf_t3 - 0.45 * acf_t);
            return (comb + 0.45 * h_acf) * tempo_prior(bpm);
        };

        double best_bpm   = clamp_d(120.0, bpm_lo, bpm_hi);
        double best_phase = 0.0;
        double best_total = -1.0e30;

        // Coarse search across configured [bpm_lo, bpm_hi] at 0.5 BPM steps
        const int bi_lo = static_cast<int>(std::lround(bpm_lo * 2.0));
        const int bi_hi = static_cast<int>(std::lround(bpm_hi * 2.0));
        for (int bi = bi_lo; bi <= bi_hi; ++bi) {
            const double bpm = static_cast<double>(bi) * 0.5;
            double ph = 0.0;
            const double sc = eval_candidate(bpm, ph);
            if (sc > best_total) {
                best_total = sc;
                best_bpm   = bpm;
                best_phase = ph;
            }
        }

        // Explicit metrical octave/harmonic disambiguation (0.5x, 2x, 1.5x, 0.667x, 3x, 1/3x)
        const double mults[] = { 0.5, 2.0, 1.5, 2.0 / 3.0, 3.0, 1.0 / 3.0 };
        const double seed_bpm = best_bpm;
        for (double m : mults) {
            const double cand = seed_bpm * m;
            if (cand < bpm_lo || cand > bpm_hi) continue;
            double ph = 0.0;
            const double sc = eval_candidate(cand, ph);
            if (sc > best_total) {
                best_total = sc;
                best_bpm   = cand;
                best_phase = ph;
            }
        }

        // Stage 1 fine refinement: +-1.0 BPM at 0.05 BPM step
        double refined_bpm   = best_bpm;
        double refined_phase = best_phase;
        double refined_sc    = best_total;
        for (int k = -20; k <= 20; ++k) {
            const double bpm = clamp_d(best_bpm + static_cast<double>(k) * 0.05, bpm_lo, bpm_hi);
            double ph = 0.0;
            const double sc = eval_candidate(bpm, ph);
            if (sc > refined_sc) {
                refined_sc    = sc;
                refined_bpm   = bpm;
                refined_phase = ph;
            }
        }

        // Stage 2 ultra-fine refinement: +-0.15 BPM at 0.01 BPM step (prevents long-track drift!)
        const double stage1_bpm = refined_bpm;
        for (int k = -15; k <= 15; ++k) {
            const double bpm = clamp_d(stage1_bpm + static_cast<double>(k) * 0.01, bpm_lo, bpm_hi);
            double ph = 0.0;
            const double sc = eval_candidate(bpm, ph);
            if (sc > refined_sc) {
                refined_sc    = sc;
                refined_bpm   = bpm;
                refined_phase = ph;
            }
        }

        eval_comb_tempo(osf_clean, osf_low, f_hop, refined_bpm, refined_phase);

        res.bpm       = refined_bpm;
        const double beat_period_sec = 60.0 / refined_bpm;
        double phase_sec = (refined_phase + 1.) / f_hop;
        while (phase_sec >= beat_period_sec) phase_sec -= beat_period_sec;
        if (phase_sec < 0.0) phase_sec = 0.0;
        if (beat_period_sec - phase_sec < 0.012 || phase_sec < .012) {
            phase_sec = 0.0;
        }
        res.phase_sec = phase_sec;

        for (double t = res.phase_sec; t < analyzed_dur - 0.005; t += beat_period_sec) {
            res.beat_times.push_back(t);
        }
        res.ok = !res.beat_times.empty();
    }


    res.support = summarize_tempo(res).support;
    if (res.support > 0.) {
        std::array<double, 4> accents{};
        std::array<int, 4> counts{};
        for (size_t i=0; i<res.beat_times.size(); ++i) {
            const int center = static_cast<int>(std::lround(res.beat_times[i] * f_hop));
            float strength = 0;
            for (int j=std::max(0,center-5); j<=std::min(static_cast<int>(n_frames)-1,center+5); ++j)
                strength = std::max(strength, osf_beat[j]);
            accents[i%4] += strength;
            counts[i%4]++;
        }
        for (int i=0; i<4; ++i) accents[i] /= std::max(1,counts[i]);
        for (int i=1; i<4; ++i)
            if (accents[i] > accents[res.downbeat_offset]*1.10) res.downbeat_offset = i;
    }
    return media;
}

struct TempoEntry {
    std::wstring file;
    int track;
    WIN32_FILE_ATTRIBUTE_DATA attributes;
    std::shared_ptr<const MediaAnalysis> data;
    size_t estimated_bytes = 0;
};
std::mutex tempo_mutex;
std::deque<TempoEntry> tempo_entries;
uint64_t tempo_revision = 0;
std::atomic<size_t> g_last_peak_decode_bytes{ 0 };

size_t estimate_entry_bytes(const MediaAnalysis& m, const std::wstring& path) noexcept {
    const auto& e = m.events;
    size_t bytes = sizeof(MediaAnalysis);
    bytes += m.power.capacity() * sizeof(BandPower);
    bytes += (e.beat_times.capacity() + e.onset_times.capacity()
            + e.kick_times.capacity() + e.snare_times.capacity()
            + e.hat_times.capacity()) * sizeof(double);
    bytes += (e.beat_frames.capacity() + e.onset_frames.capacity()
            + e.kick_frames.capacity() + e.snare_frames.capacity()
            + e.hat_frames.capacity()) * sizeof(int);
    bytes += path.capacity() * sizeof(wchar_t);
    return bytes;
}

void enforce_cache_budget_locked(size_t budget_bytes) noexcept {
    size_t total_bytes = 0;
    for (const auto& entry : tempo_entries) {
        total_bytes += entry.estimated_bytes;
    }
    while (tempo_entries.size() > 32 || (total_bytes > budget_bytes && !tempo_entries.empty())) {
        total_bytes -= tempo_entries.back().estimated_bytes;
        tempo_entries.pop_back();
    }
}

std::shared_ptr<const MediaAnalysis> cached_media(const std::wstring& path, int track, CACHE_HANDLE* cache) {
    if (!is_audiokit_enabled()) return {};
    WIN32_FILE_ATTRIBUTE_DATA attrs{};
    if (path.empty()) return {};
    const bool cacheable = GetFileAttributesExW(path.c_str(),GetFileExInfoStandard,&attrs) &&
                           !(attrs.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY);
    uint64_t revision;
    {
        std::lock_guard<std::mutex> lock(tempo_mutex);
        revision = tempo_revision;
        for (auto it = tempo_entries.begin(); it != tempo_entries.end(); ++it) {
            if (cacheable && it->track == track && it->file == path &&
                it->attributes.nFileSizeHigh == attrs.nFileSizeHigh &&
                it->attributes.nFileSizeLow == attrs.nFileSizeLow &&
                CompareFileTime(&it->attributes.ftLastWriteTime,&attrs.ftLastWriteTime) == 0) {
                auto hit = it->data;
                if (it != tempo_entries.begin()) {
                    TempoEntry moved = std::move(*it);
                    tempo_entries.erase(it);
                    tempo_entries.push_front(std::move(moved));
                }
                return hit;
            }
        }
    }
    // No mutex across host decoder callbacks or signal processing.
    std::vector<float> mono;
    int sr = 0;
    double true_dur = 0.0;
    if (!decode_audio_media_mono_ex(path, track, cache, mono, sr, &true_dur)) return {};
    g_last_peak_decode_bytes.store(mono.capacity() * sizeof(float), std::memory_order_relaxed);
    auto data = std::make_shared<MediaAnalysis>(analyze_media_samples(mono.data(), mono.size(), sr, true_dur));
    const size_t entry_bytes = estimate_entry_bytes(*data, path);
    std::lock_guard<std::mutex> lock(tempo_mutex);
    if (cacheable && revision == tempo_revision) {
        std::erase_if(tempo_entries,[&](const TempoEntry& e) { return e.track==track && e.file==path; });
        const size_t limit_mb = static_cast<size_t>(std::clamp(g_mir_cache_limit_mb.load(std::memory_order_relaxed), 1, 64));
        const size_t budget_bytes = limit_mb * 1024ULL * 1024ULL;
        if (entry_bytes > budget_bytes) {
            // Single entry exceeds budget: evict all other entries and do NOT pin oversized entry.
            tempo_entries.clear();
        } else {
            tempo_entries.push_front({path, track, attrs, data, entry_bytes});
            enforce_cache_budget_locked(budget_bytes);
        }
    }
    return data;
}

TempoSummary summarize_tempo(const BeatAnalysisResult& source) {
    if (!source.ok || source.beat_times.size() < 4 || source.onset_times.size() < 3 ||
        !std::isfinite(source.bpm) || source.bpm < 35.0 || source.bpm > 300.0) return {};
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

void get_cache_stats(size_t& resident_bytes, size_t& entries, size_t& last_decode_bytes) noexcept {
    std::lock_guard<std::mutex> lock(tempo_mutex);
    size_t total = 0;
    for (const auto& entry : tempo_entries) {
        total += entry.estimated_bytes;
    }
    resident_bytes    = total;
    entries           = tempo_entries.size();
    last_decode_bytes = g_last_peak_decode_bytes.load(std::memory_order_relaxed);
}

void set_mir_settings(const MirSettings& s) noexcept {
    const int  new_min  = std::clamp(s.bpm_min, 40, 120);
    const int  new_max  = std::clamp(s.bpm_max, 140, 280);
    const bool new_hi   = s.prefer_high_bpm;
    const int  new_sens = std::clamp(s.beat_sensitivity, 50, 200);
    const int  new_mb   = std::clamp(s.cache_limit_mb, 1, 64);

    // Apply the complete preset before deciding whether the analysis cache is stale.
    bool analysis_changed = g_mir_bpm_min.exchange(new_min, std::memory_order_relaxed) != new_min;
    analysis_changed |= g_mir_bpm_max.exchange(new_max, std::memory_order_relaxed) != new_max;
    analysis_changed |= g_mir_prefer_high_bpm.exchange(new_hi, std::memory_order_relaxed) != new_hi;
    analysis_changed |= g_mir_beat_sensitivity.exchange(new_sens, std::memory_order_relaxed) != new_sens;
    g_mir_cache_limit_mb.store(new_mb, std::memory_order_relaxed);

    if (analysis_changed) {
        clear_tempo_cache();
    } else {
        std::lock_guard<std::mutex> lock(tempo_mutex);
        enforce_cache_budget_locked(static_cast<size_t>(new_mb) * 1024ULL * 1024ULL);
    }
}

MirSettings get_mir_settings() noexcept {
    MirSettings s{};
    s.bpm_min          = g_mir_bpm_min.load(std::memory_order_relaxed);
    s.bpm_max          = g_mir_bpm_max.load(std::memory_order_relaxed);
    s.prefer_high_bpm  = g_mir_prefer_high_bpm.load(std::memory_order_relaxed);
    s.beat_sensitivity = g_mir_beat_sensitivity.load(std::memory_order_relaxed);
    s.cache_limit_mb   = g_mir_cache_limit_mb.load(std::memory_order_relaxed);
    return s;
}

TempoSummary cached_tempo(const std::wstring& path, int track, CACHE_HANDLE* cache) {
    if (!is_audiokit_enabled()) return {};
    auto media = cached_media(path, track, cache);
    if (!media) return {};
    const auto& r = media->events;
    if (!r.support) return {0., 0., r.duration_sec, 0.};
    return {r.bpm, r.phase_sec, r.duration_sec, r.support};
}

BeatAnalysisResult analyze_media_beats(const std::wstring& path, int track, CACHE_HANDLE* cache, double fps) {
    if (!is_audiokit_enabled()) return {};
    auto media = cached_media(path, track, cache);
    if (!media) return {};
    auto res = media->events;
    project_frames(res, fps);
    return res;
}

BeatAnalysisResult analyze_pcm_beats(const float* mono, size_t count, int sample_rate, double fps) {
    auto res = analyze_media_samples(mono, count, sample_rate).events;
    project_frames(res, fps);
    return res;
}

MediaAudioPoint media_audio_at(const std::wstring& path, double sec, int track, double speed, CACHE_HANDLE* cache) {
    MediaAudioPoint point;
    if (!is_audiokit_enabled()) return point;
    auto media = cached_media(path, track, cache);
    if (!media || media->power.empty() || !std::isfinite(sec) || sec < 0 || sec >= media->events.duration_sec)
        return point;
    const auto& r = media->events;
    point.ok = true;
    point.key_root = r.key_root;
    point.key_minor = r.key_minor;
    point.key_confidence = r.key_confidence;
    point.tempo.duration = r.duration_sec;
    if (sec < media->analyzed_duration_sec) {
        const auto& b = media->power[std::min(media->power.size() - 1, static_cast<size_t>(std::llround(sec * media->hops_per_sec)))];
        point.rms    = std::sqrt(std::min(1.f, b.low + b.mid + b.high));
        point.bass   = std::sqrt(std::min(1.f, b.low));
        point.mid    = std::sqrt(std::min(1.f, b.mid));
        point.treble = std::sqrt(std::min(1.f, b.high));
    }
    // Stateless lookup also works for non-sequential renders and reverse clips.
    const bool reverse = speed < 0.;
    const double width = .16 * std::max(.001, std::abs(speed));
    auto pulse = [&](const std::vector<double>& times, int* index = nullptr) {
        auto it = reverse ? std::lower_bound(times.begin(),times.end(),sec)
                          : std::upper_bound(times.begin(),times.end(),sec);
        if (reverse) {
            if (it == times.end()) return 0.;
        } else {
            if (it == times.begin()) return 0.;
            --it;
        }
        if (index) *index = static_cast<int>(it - times.begin());
        return std::max(0., 1. - std::abs(sec-*it) / width);
    };
    point.onset = pulse(r.onset_times);
    point.kick = pulse(r.kick_times);
    point.snare = pulse(r.snare_times);
    point.hat = pulse(r.hat_times);
    if (r.support > 0) {
        point.tempo = {r.bpm, r.phase_sec, r.duration_sec, r.support};
        point.beat = pulse(r.beat_times, &point.beat_index);
        if (point.beat_index >= 0) {
            point.beat_in_bar = (point.beat_index + 4 - r.downbeat_offset)%4 + 1;
            if (point.beat_in_bar == 1) point.downbeat = point.beat;
        }
    }
    return point;
}

// YIN on a decimated mono block. Use the first sufficiently deep minimum,
// leaving unvoiced and short blocks at zero rather than guessing a note.
double estimate_pitch_hz(const std::vector<double>& pcm, int sr) {
    const int stride = std::max(1, sr / 12000);
    const int count = static_cast<int>(pcm.size()) / stride;
    const double rate = double(sr) / stride;
    const int length = std::min(count / 2, static_cast<int>(rate * .025));
    const int max_lag = std::min(length, static_cast<int>(rate / 55.));
    const int min_lag = static_cast<int>(rate / 1300.);
    if (max_lag < min_lag+2) return 0;
    std::vector<double> x(length+max_lag);
    for (int i=0; i<length+max_lag; ++i) {
        for (int k=0; k<stride; ++k) x[i] += pcm[i*stride+k] / stride;
    }
    double acc = 0., prev = 1., prev2 = 1.;
    for (int lag=1; lag<=max_lag; ++lag) {
        double diff = 0.;
        for (int i=0; i<length; ++i) {
            const double d = x[i] - x[i+lag];
            diff += d*d;
        }
        acc += diff;
        const double norm = acc > 1.e-8 ? diff * lag / acc : 1.;
        if (lag > min_lag && prev < .18 && prev < prev2 && prev <= norm) {
            const double shift = .5 * (prev2-norm)/(prev2-2.*prev+norm);
            return rate / (lag-1 + shift);
        }
        prev2 = prev;
        prev = norm;
    }
    return 0.;
}

}
