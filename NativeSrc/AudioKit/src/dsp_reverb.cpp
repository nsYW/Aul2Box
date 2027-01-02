#include "dsp_reverb.hpp"
#include "audio_simd.hpp"

namespace saudio {

namespace {

inline uint16_t rev_u16_le(const uint8_t* p) noexcept {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

inline uint32_t rev_u32_le(const uint8_t* p) noexcept {
    return static_cast<uint32_t>(p[0])
         | (static_cast<uint32_t>(p[1]) << 8)
         | (static_cast<uint32_t>(p[2]) << 16)
         | (static_cast<uint32_t>(p[3]) << 24);
}

bool load_wav_stereo_ir(const std::wstring& path, std::vector<float>& out_l, std::vector<float>& out_r, int& out_sr) {
    out_l.clear();
    out_r.clear();
    out_sr = 0;
    if (path.empty()) return false;

    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;

    LARGE_INTEGER fsz{};
    if (!GetFileSizeEx(h, &fsz) || fsz.QuadPart < 44 || fsz.QuadPart > 64LL * 1024LL * 1024LL) {
        CloseHandle(h);
        return false;
    }

    const size_t total_bytes = static_cast<size_t>(fsz.QuadPart);
    std::vector<uint8_t> raw(total_bytes);
    size_t read_total = 0;
    while (read_total < total_bytes) {
        DWORD chunk = static_cast<DWORD>(std::min<size_t>(total_bytes - read_total, 8u * 1024u * 1024u));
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

    uint16_t audio_fmt = 0, channels = 0, bps = 0;
    uint32_t sr = 0;
    bool have_fmt = false;
    const uint8_t* data_ptr = nullptr;
    size_t data_size = 0;

    size_t pos = 12;
    while (pos + 8 <= total_bytes) {
        const uint8_t* hdr = raw.data() + pos;
        uint32_t csz = rev_u32_le(hdr + 4);
        pos += 8;
        if (pos + csz > total_bytes) csz = static_cast<uint32_t>(total_bytes - pos);
        if (std::memcmp(hdr, "fmt ", 4) == 0 && csz >= 16) {
            const uint8_t* f = raw.data() + pos;
            audio_fmt = rev_u16_le(f + 0);
            channels  = rev_u16_le(f + 2);
            sr        = rev_u32_le(f + 4);
            bps       = rev_u16_le(f + 14);
            if (audio_fmt == 0xFFFEu && csz >= 40) audio_fmt = rev_u16_le(f + 24);
            have_fmt = true;
        } else if (std::memcmp(hdr, "data", 4) == 0) {
            data_ptr  = raw.data() + pos;
            data_size = csz;
            break;
        }
        pos += csz + (csz & 1u);
    }

    if (!have_fmt || !data_ptr || data_size == 0 || channels == 0 || channels > 8 || sr < 8000 || sr > 384000) {
        return false;
    }
    if (audio_fmt != 1 && audio_fmt != 3) return false;
    const size_t bytes_per_sample = bps / 8u;
    if (bytes_per_sample == 0 || (audio_fmt == 3 && bps != 32 && bps != 64)
        || (audio_fmt == 1 && bps != 8 && bps != 16 && bps != 24 && bps != 32)) {
        return false;
    }

    const size_t frame_bytes = bytes_per_sample * channels;
    constexpr size_t kMaxIrSamples = static_cast<size_t>(PartitionedIrAsset::kBlockSize) * (PartitionedIrAsset::kMaxPartitions + 1);
    const size_t n_frames = std::min(data_size / frame_bytes, kMaxIrSamples);
    if (n_frames == 0) return false;

    out_l.resize(n_frames);
    out_r.resize(n_frames);

    auto decode_sample = [&](const uint8_t* sp) noexcept -> float {
        float s = 0.0f;
        if (audio_fmt == 1) {
            if (bps == 8) {
                s = (static_cast<float>(sp[0]) - 128.0f) * (1.0f / 128.0f);
            } else if (bps == 16) {
                s = static_cast<float>(static_cast<int16_t>(rev_u16_le(sp))) * (1.0f / 32768.0f);
            } else if (bps == 24) {
                int32_t v = static_cast<int32_t>(sp[0])
                          | (static_cast<int32_t>(sp[1]) << 8)
                          | (static_cast<int32_t>(sp[2]) << 16);
                if (v & 0x800000) v |= ~0xFFFFFF;
                s = static_cast<float>(v) * (1.0f / 8388608.0f);
            } else if (bps == 32) {
                int32_t v = static_cast<int32_t>(rev_u32_le(sp));
                s = static_cast<float>(static_cast<double>(v) / 2147483648.0);
            }
        } else {
            if (bps == 32) {
                std::memcpy(&s, sp, sizeof(float));
            } else {
                double d = 0.0;
                std::memcpy(&d, sp, sizeof(double));
                s = static_cast<float>(d);
            }
        }
        return sanitize_sample(s);
    };

    for (size_t i = 0; i < n_frames; ++i) {
        const uint8_t* fp = data_ptr + i * frame_bytes;
        const float sl = decode_sample(fp);
        const float sr_v = (channels >= 2) ? decode_sample(fp + bytes_per_sample) : sl;
        out_l[i] = sl;
        out_r[i] = sr_v;
    }

    out_sr = static_cast<int>(sr);
    return true;
}

void resample_linear(const std::vector<float>& src, int src_sr, int dst_sr, std::vector<float>& dst) {
    if (src.empty() || src_sr <= 0 || dst_sr <= 0 || src_sr == dst_sr) {
        dst = src;
        return;
    }
    const double ratio = static_cast<double>(dst_sr) / static_cast<double>(src_sr);
    constexpr size_t kMaxIr = static_cast<size_t>(PartitionedIrAsset::kBlockSize) * (PartitionedIrAsset::kMaxPartitions + 1);
    const size_t out_n = std::clamp(static_cast<size_t>(std::llround(static_cast<double>(src.size()) * ratio)),
                                    static_cast<size_t>(1), kMaxIr);
    dst.resize(out_n);
    const double inv_ratio = static_cast<double>(src_sr) / static_cast<double>(dst_sr);
    const size_t last = src.size() - 1;
    for (size_t i = 0; i < out_n; ++i) {
        const double p = static_cast<double>(i) * inv_ratio;
        const size_t i0 = std::min(static_cast<size_t>(p), last);
        const size_t i1 = std::min(i0 + 1, last);
        const float f = static_cast<float>(p - static_cast<double>(i0));
        dst[i] = src[i0] * (1.0f - f) + src[i1] * f;
    }
}

std::shared_ptr<PartitionedIrAsset> build_partitioned_ir(
    const std::vector<float>& ir_l,
    const std::vector<float>& ir_r,
    int sr)
{
    constexpr int B = PartitionedIrAsset::kBlockSize;
    constexpr int N = PartitionedIrAsset::kFftSize;
    constexpr int Bins = PartitionedIrAsset::kBins;
    constexpr int MaxP = PartitionedIrAsset::kMaxPartitions;

    auto asset = std::make_shared<PartitionedIrAsset>();
    asset->sample_rate = sr;
    const size_t max_len = static_cast<size_t>(B) * (static_cast<size_t>(MaxP) + 1u);
    const size_t len = std::min({ ir_l.size(), ir_r.size(), max_len });
    asset->ir_length = static_cast<int>(len);
    asset->head_l_rev.fill(0.0f);
    asset->head_r_rev.fill(0.0f);

    const size_t head_n = std::min(len, static_cast<size_t>(B));
    for (size_t k = 0; k < head_n; ++k) {
        asset->head_l_rev[static_cast<size_t>(B - 1) - k] = sanitize_sample(ir_l[k]);
        asset->head_r_rev[static_cast<size_t>(B - 1) - k] = sanitize_sample(ir_r[k]);
    }

    if (len > static_cast<size_t>(B)) {
        const int tail_samples = static_cast<int>(len) - B;
        const int nparts = std::min((tail_samples + B - 1) / B, MaxP);
        asset->num_tail_parts = nparts;
        const size_t total_bins = static_cast<size_t>(nparts) * static_cast<size_t>(Bins);
        asset->tail_l_re.assign(total_bins, 0.0f);
        asset->tail_l_im.assign(total_bins, 0.0f);
        asset->tail_r_re.assign(total_bins, 0.0f);
        asset->tail_r_im.assign(total_bins, 0.0f);

        std::array<float, N> re{}, im{};
        for (int p = 0; p < nparts; ++p) {
            const size_t src_off = static_cast<size_t>(p + 1) * static_cast<size_t>(B);
            const size_t dst_off = static_cast<size_t>(p) * static_cast<size_t>(Bins);

            re.fill(0.0f);
            im.fill(0.0f);
            for (int k = 0; k < B && src_off + static_cast<size_t>(k) < len; ++k) {
                re[static_cast<size_t>(k)] = sanitize_sample(ir_l[src_off + static_cast<size_t>(k)]);
            }
            fft_radix2_inplace(re.data(), im.data(), N, false);
            std::memcpy(asset->tail_l_re.data() + dst_off, re.data(), static_cast<size_t>(Bins) * sizeof(float));
            std::memcpy(asset->tail_l_im.data() + dst_off, im.data(), static_cast<size_t>(Bins) * sizeof(float));

            re.fill(0.0f);
            im.fill(0.0f);
            for (int k = 0; k < B && src_off + static_cast<size_t>(k) < len; ++k) {
                re[static_cast<size_t>(k)] = sanitize_sample(ir_r[src_off + static_cast<size_t>(k)]);
            }
            fft_radix2_inplace(re.data(), im.data(), N, false);
            std::memcpy(asset->tail_r_re.data() + dst_off, re.data(), static_cast<size_t>(Bins) * sizeof(float));
            std::memcpy(asset->tail_r_im.data() + dst_off, im.data(), static_cast<size_t>(Bins) * sizeof(float));
        }
    }
    return asset;
}

void generate_procedural_stereo_ir(
    ReverbIrPreset preset, int sr, double rt60_sec, double room_size, double hf_damp,
    std::vector<float>& out_l, std::vector<float>& out_r)
{
    double base_rt = 1.8;
    double er_gain = 0.35;
    double base_damp = 0.30;
    double attack_ms = 12.0;

    switch (preset) {
        case ReverbIrPreset::ConcertHall:
            base_rt = 1.85; er_gain = 0.38; base_damp = 0.32; attack_ms = 14.0;
            break;
        case ReverbIrPreset::StudioRoom:
            base_rt = 0.65; er_gain = 0.55; base_damp = 0.25; attack_ms = 4.0;
            break;
        case ReverbIrPreset::VintagePlate:
            base_rt = 1.45; er_gain = 0.22; base_damp = 0.18; attack_ms = 1.0;
            break;
        case ReverbIrPreset::Cathedral:
            base_rt = 2.60; er_gain = 0.30; base_damp = 0.45; attack_ms = 24.0;
            break;
    }

    const double eff_rt = clamp_d(base_rt * (rt60_sec / 2.0) * clamp_d(room_size, 0.3, 2.5), 0.15, 2.0);
    const size_t max_len = static_cast<size_t>(PartitionedIrAsset::kBlockSize) * (PartitionedIrAsset::kMaxPartitions + 1);
    const size_t ir_len  = std::clamp(static_cast<size_t>(std::llround(eff_rt * static_cast<double>(sr))),
                                      static_cast<size_t>(512), max_len);

    out_l.assign(ir_len, 0.0f);
    out_r.assign(ir_len, 0.0f);

    // Deterministic Xorshift64* PRNG for dense, decorrelated stereo acoustic tail
    auto next_rand = [](uint64_t& st) noexcept -> float {
        st ^= st >> 12;
        st ^= st << 25;
        st ^= st >> 27;
        uint64_t r = st * 2685821657736338717ULL;
        // Approximate Gaussian via sum of two uniforms in [-1, 1]
        float u1 = static_cast<float>(static_cast<int32_t>(r & 0xFFFFu) - 32768) / 32768.0f;
        float u2 = static_cast<float>(static_cast<int32_t>((r >> 16) & 0xFFFFu) - 32768) / 32768.0f;
        return 0.5f * (u1 + u2);
    };

    uint64_t seed_l = 0x517CC1B727220A95ULL ^ (static_cast<uint64_t>(preset) + 1ULL) * 0x9E3779B97F4A7C15ULL;
    uint64_t seed_r = 0x94D049BB133111EBULL ^ (static_cast<uint64_t>(preset) + 7ULL) * 0xBF58476D1CE4E5B9ULL;

    const double decay_k = 6.907755278982137 / (eff_rt * static_cast<double>(sr)); // -60 dB at eff_rt
    const double atk_samp = std::max(1.0, attack_ms * 0.001 * static_cast<double>(sr));
    const double lp_a = clamp_d(0.15 + 0.72 * std::max(hf_damp, base_damp), 0.1, 0.92);

    double lp_l = 0.0, lp_r = 0.0;
    for (size_t i = 0; i < ir_len; ++i) {
        const double t = static_cast<double>(i);
        const double env = std::exp(-decay_k * t) * (1.0 - std::exp(-t / atk_samp));
        // Progressive HF damping over time (darker tail as reverb decays!)
        const double prog = t / static_cast<double>(ir_len);
        const double d_a  = clamp_d(lp_a * (0.45 + 0.55 * prog), 0.05, 0.96);

        const double nl = static_cast<double>(next_rand(seed_l));
        const double nr = static_cast<double>(next_rand(seed_r));
        lp_l = (1.0 - d_a) * nl + d_a * lp_l;
        lp_r = (1.0 - d_a) * nr + d_a * lp_r;
        out_l[i] = static_cast<float>(lp_l * env);
        out_r[i] = static_cast<float>(lp_r * env);
    }

    // Early reflections taps (decorrelated stereo image)
    static constexpr double kErTimesMs[8] = { 4.3, 9.7, 15.1, 21.8, 29.4, 38.2, 49.5, 63.0 };
    const double er_scale = clamp_d(room_size, 0.4, 2.0);
    for (int k = 0; k < 8; ++k) {
        const size_t idx_l = static_cast<size_t>(std::llround(kErTimesMs[k] * er_scale * 0.001 * static_cast<double>(sr)));
        const size_t idx_r = static_cast<size_t>(std::llround((kErTimesMs[k] * 1.07 + 1.3) * er_scale * 0.001 * static_cast<double>(sr)));
        const float amp = static_cast<float>(er_gain * std::pow(0.76, k) * ((k & 1) ? -1.0 : 1.0));
        if (idx_l < ir_len) out_l[idx_l] += amp;
        if (idx_r < ir_len) out_r[idx_r] += amp * 0.95f;
    }

    // Normalize L2 energy so procedural presets sit consistently at 0 dB wet gain
    double e_l = 0.0, e_r = 0.0;
    for (size_t i = 0; i < ir_len; ++i) {
        e_l += static_cast<double>(out_l[i]) * out_l[i];
        e_r += static_cast<double>(out_r[i]) * out_r[i];
    }
    const double norm = std::sqrt(0.5 * (e_l + e_r));
    if (norm > 1.0e-6) {
        const float g = static_cast<float>(0.65 / norm);
        for (size_t i = 0; i < ir_len; ++i) {
            out_l[i] *= g;
            out_r[i] *= g;
        }
    }
}

struct IrCacheEntry {
    uint64_t tick = 0;
    std::shared_ptr<PartitionedIrAsset> asset;
};

std::mutex g_ir_cache_mtx;
uint64_t   g_ir_cache_tick = 0;
std::unordered_map<std::wstring, IrCacheEntry> g_ir_cache;

struct QuantizedProcIrParams {
    int    rt_q    = 200;
    int    rm_q    = 100;
    int    dp_q    = 70;
    double rt_sec  = 2.0;
    double rm_size = 1.0;
    double hf_damp = 0.35;
    std::wstring proc_key;
};

QuantizedProcIrParams quantize_proc_ir_params(int sr, const ReverbParams& p) {
    QuantizedProcIrParams q{};
    q.rt_q    = static_cast<int>(std::llround(clamp_d(p.rt60_sec, 0.1, 12.0) * 100.0));
    q.rm_q    = static_cast<int>(std::llround(clamp_d(p.room_size, 0.25, 2.5) * 100.0));
    q.dp_q    = static_cast<int>(std::llround(clamp_d(p.hf_damping, 0.0, 0.95) * 200.0));
    q.rt_sec  = static_cast<double>(q.rt_q) * 0.01;
    q.rm_size = static_cast<double>(q.rm_q) * 0.01;
    q.hf_damp = static_cast<double>(q.dp_q) * 0.005;
    wchar_t buf[128];
    std::swprintf(buf, 128, L"proc|%d|%d|%d|%d|%d",
                  sr, static_cast<int>(p.ir_preset), q.rt_q, q.rm_q, q.dp_q);
    q.proc_key = buf;
    return q;
}

std::shared_ptr<PartitionedIrAsset> lookup_ir_cache(const std::wstring& key) {
    std::lock_guard<std::mutex> lk(g_ir_cache_mtx);
    auto it = g_ir_cache.find(key);
    if (it != g_ir_cache.end() && it->second.asset) {
        it->second.tick = ++g_ir_cache_tick;
        return it->second.asset;
    }
    return nullptr;
}

void store_ir_cache(const std::wstring& key, const std::shared_ptr<PartitionedIrAsset>& asset) {
    std::lock_guard<std::mutex> lk(g_ir_cache_mtx);
    while (g_ir_cache.size() >= 12) {
        auto oldest = g_ir_cache.begin();
        for (auto it = g_ir_cache.begin(); it != g_ir_cache.end(); ++it) {
            if (it->second.tick < oldest->second.tick) oldest = it;
        }
        g_ir_cache.erase(oldest);
    }
    g_ir_cache[key] = { ++g_ir_cache_tick, asset };
}

std::pair<std::shared_ptr<PartitionedIrAsset>, std::wstring> get_or_build_ir_cached(
    const std::wstring& file_key,
    bool                file_exists,
    int                 sr,
    const ReverbParams& p,
    const QuantizedProcIrParams& q)
{
    // 1. Try external WAV IR when path exists (M14: NEVER cache fallback procedural preset under file_key!)
    if (!file_key.empty() && file_exists) {
        if (auto hit = lookup_ir_cache(file_key)) {
            return { std::move(hit), file_key };
        }
        std::vector<float> ir_l, ir_r;
        int wav_sr = 0;
        if (load_wav_stereo_ir(p.ir_wav_path, ir_l, ir_r, wav_sr) && !ir_l.empty()) {
            if (wav_sr != sr) {
                std::vector<float> rl, rr;
                resample_linear(ir_l, wav_sr, sr, rl);
                resample_linear(ir_r, wav_sr, sr, rr);
                ir_l = std::move(rl);
                ir_r = std::move(rr);
            }
            auto asset = build_partitioned_ir(ir_l, ir_r, sr);
            store_ir_cache(file_key, asset);
            return { std::move(asset), file_key };
        }
    }

    // 2. Procedural preset IR using EXACT quantized parameters matching q.proc_key (M14)
    if (auto hit = lookup_ir_cache(q.proc_key)) {
        return { std::move(hit), q.proc_key };
    }
    std::vector<float> ir_l, ir_r;
    generate_procedural_stereo_ir(p.ir_preset, sr, q.rt_sec, q.rm_size, q.hf_damp, ir_l, ir_r);
    auto asset = build_partitioned_ir(ir_l, ir_r, sr);
    store_ir_cache(q.proc_key, asset);
    return { std::move(asset), q.proc_key };
}

} // namespace

uint64_t clear_reverb_ir_cache() noexcept {
    try {
        std::lock_guard<std::mutex> lk(g_ir_cache_mtx);
        uint64_t bytes = 0;
        for (const auto& kv : g_ir_cache) {
            if (kv.second.asset) bytes += kv.second.asset->approx_bytes();
        }
        g_ir_cache.clear();
        return bytes;
    } catch (...) {
        return 0;
    }
}

HadamardReverbState::HadamardReverbState()
    : delay_lines_(static_cast<size_t>(kNumLines * kMinDelayLen), 0.0f),
      pre_l_(static_cast<size_t>(kMinPreDelay), 0.0f),
      pre_r_(static_cast<size_t>(kMinPreDelay), 0.0f),
      haas_l_(static_cast<size_t>(kMinHaasDelay), 0.0f),
      haas_r_(static_cast<size_t>(kMinHaasDelay), 0.0f) {
    reset(48000);
}

void HadamardReverbState::ensure_delay_capacities(int sr) {
    const int safe_sr = clamp_sr(sr);
    const double fs = static_cast<double>(safe_sr);
    const int need_pre   = next_pow2_int(std::max(kMinPreDelay,  static_cast<int>(std::ceil(0.200 * fs)) + 4));
    const int need_haas  = next_pow2_int(std::max(kMinHaasDelay, static_cast<int>(std::ceil(0.030 * fs)) + 4));
    const int need_delay = next_pow2_int(std::max(kMinDelayLen,  static_cast<int>(std::ceil(3413.0 * (fs / 48000.0) * 2.5)) + 8));

    if (need_pre != pre_cap_) {
        pre_l_.assign(static_cast<size_t>(need_pre), 0.0f);
        pre_r_.assign(static_cast<size_t>(need_pre), 0.0f);
        pre_cap_  = need_pre;
        pre_mask_ = need_pre - 1;
        pre_pos_  = 0;
    }
    if (need_haas != haas_cap_) {
        haas_l_.assign(static_cast<size_t>(need_haas), 0.0f);
        haas_r_.assign(static_cast<size_t>(need_haas), 0.0f);
        haas_cap_  = need_haas;
        haas_mask_ = need_haas - 1;
        haas_pos_  = 0;
    }
    if (need_delay != delay_cap_) {
        delay_lines_.assign(static_cast<size_t>(kNumLines) * static_cast<size_t>(need_delay), 0.0f);
        delay_cap_  = need_delay;
        delay_mask_ = need_delay - 1;
        write_pos_.fill(0);
    }
}

void HadamardReverbState::reset_convolver() noexcept {
    conv_block_pos_ = 0;
    fdl_head_       = 0;
    head_hist_l_.fill(0.0f);
    head_hist_r_.fill(0.0f);
    prev_blk_l_.fill(0.0f);
    prev_blk_r_.fill(0.0f);
    cur_blk_l_.fill(0.0f);
    cur_blk_r_.fill(0.0f);
    tail_out_l_.fill(0.0f);
    tail_out_r_.fill(0.0f);
    std::fill(fdl_l_re_.begin(), fdl_l_re_.end(), 0.0f);
    std::fill(fdl_l_im_.begin(), fdl_l_im_.end(), 0.0f);
    std::fill(fdl_r_re_.begin(), fdl_r_re_.end(), 0.0f);
    std::fill(fdl_r_im_.begin(), fdl_r_im_.end(), 0.0f);
}

void HadamardReverbState::reset(int sample_rate) {
    ensure_delay_capacities(sample_rate);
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
    reset_convolver();
}

void HadamardReverbState::ensure_ir_loaded(int sr, const ReverbParams& p) {
    const QuantizedProcIrParams q = quantize_proc_ir_params(sr, p);
    std::wstring file_key;
    bool file_exists = false;

    if (!p.ir_wav_path.empty()) {
        WIN32_FILE_ATTRIBUTE_DATA fad{};
        if (GetFileAttributesExW(p.ir_wav_path.c_str(), GetFileExInfoStandard, &fad)
            && !(fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
            file_exists = true;
            const uint64_t mtime = (static_cast<uint64_t>(fad.ftLastWriteTime.dwHighDateTime) << 32u) | fad.ftLastWriteTime.dwLowDateTime;
            const uint64_t sz    = (static_cast<uint64_t>(fad.nFileSizeHigh) << 32u) | fad.nFileSizeLow;
            wchar_t key_buf[256];
            std::swprintf(key_buf, 256, L"wav|%d|%llu|%llu|", sr,
                          static_cast<unsigned long long>(mtime), static_cast<unsigned long long>(sz));
            file_key = std::wstring(key_buf) + p.ir_wav_path;
        }
    }

    // Fast path: active IR already matches requested file (or procedural preset when no file exists)
    if (active_ir_) {
        if (file_exists && active_ir_key_ == file_key) return;
        if (!file_exists && active_ir_key_ == q.proc_key) return;
    }

    auto [new_asset, resolved_key] = get_or_build_ir_cached(file_key, file_exists, sr, p, q);
    const bool ir_changed = (active_ir_ != nullptr) && (active_ir_ != new_asset || active_ir_key_ != resolved_key);
    active_ir_     = std::move(new_asset);
    active_ir_key_ = std::move(resolved_key);

    const size_t fdl_sz = static_cast<size_t>(kConvMaxParts) * static_cast<size_t>(kConvBins);
    if (fdl_l_re_.size() != fdl_sz) {
        fdl_l_re_.assign(fdl_sz, 0.0f);
        fdl_l_im_.assign(fdl_sz, 0.0f);
        fdl_r_re_.assign(fdl_sz, 0.0f);
        fdl_r_im_.assign(fdl_sz, 0.0f);
    }

    // M15: Reset partition tail_out, FDL & head history on IR switch so old tail never bleeds into new IR!
    if (ir_changed) {
        reset_convolver();
    }
}

void HadamardReverbState::advance_conv_partition(bool stereo) noexcept {
    if (!active_ir_ || active_ir_->num_tail_parts <= 0) {
        tail_out_l_.fill(0.0f);
        tail_out_r_.fill(0.0f);
        prev_blk_l_ = cur_blk_l_;
        prev_blk_r_ = cur_blk_r_;
        return;
    }

    const int nparts = active_ir_->num_tail_parts;
    auto run_channel = [&](const std::array<float, kConvB>& prev_b,
                           const std::array<float, kConvB>& cur_b,
                           std::vector<float>& fdl_re,
                           std::vector<float>& fdl_im,
                           const std::vector<float>& h_re,
                           const std::vector<float>& h_im,
                           std::array<float, kConvB>& out_tail) noexcept {
        // Build 2*B Overlap-Save input frame: [prev_blk | cur_blk]
        std::memcpy(fft_re_.data(),          prev_b.data(), static_cast<size_t>(kConvB) * sizeof(float));
        std::memcpy(fft_re_.data() + kConvB, cur_b.data(),  static_cast<size_t>(kConvB) * sizeof(float));
        fft_im_.fill(0.0f);
        fft_radix2_inplace(fft_re_.data(), fft_im_.data(), kConvN, false);

        const size_t head_off = static_cast<size_t>(fdl_head_) * static_cast<size_t>(kConvBins);
        std::memcpy(fdl_re.data() + head_off, fft_re_.data(), static_cast<size_t>(kConvBins) * sizeof(float));
        std::memcpy(fdl_im.data() + head_off, fft_im_.data(), static_cast<size_t>(kConvBins) * sizeof(float));

        acc_re_.fill(0.0f);
        acc_im_.fill(0.0f);
        for (int p = 0; p < nparts; ++p) {
            int fdl_idx = fdl_head_ - p;
            if (fdl_idx < 0) fdl_idx += kConvMaxParts;
            const size_t x_off = static_cast<size_t>(fdl_idx) * static_cast<size_t>(kConvBins);
            const size_t h_off = static_cast<size_t>(p) * static_cast<size_t>(kConvBins);
            simd_complex_mac(acc_re_.data(), acc_im_.data(),
                             fdl_re.data() + x_off, fdl_im.data() + x_off,
                             h_re.data() + h_off,   h_im.data() + h_off,
                             kConvBins);
        }

        // Reconstruct Hermitian conjugate symmetry for bins [N/2+1 .. N-1]
        std::memcpy(fft_re_.data(), acc_re_.data(), static_cast<size_t>(kConvBins) * sizeof(float));
        std::memcpy(fft_im_.data(), acc_im_.data(), static_cast<size_t>(kConvBins) * sizeof(float));
        for (int k = 1; k < kConvN / 2; ++k) {
            fft_re_[static_cast<size_t>(kConvN - k)] =  acc_re_[static_cast<size_t>(k)];
            fft_im_[static_cast<size_t>(kConvN - k)] = -acc_im_[static_cast<size_t>(k)];
        }
        fft_radix2_inplace(fft_re_.data(), fft_im_.data(), kConvN, true);

        // Valid linear convolution samples lie in the second half [B .. 2B-1]
        std::memcpy(out_tail.data(), fft_re_.data() + kConvB, static_cast<size_t>(kConvB) * sizeof(float));
    };

    run_channel(prev_blk_l_, cur_blk_l_, fdl_l_re_, fdl_l_im_,
                active_ir_->tail_l_re, active_ir_->tail_l_im, tail_out_l_);
    if (stereo) {
        run_channel(prev_blk_r_, cur_blk_r_, fdl_r_re_, fdl_r_im_,
                    active_ir_->tail_r_re, active_ir_->tail_r_im, tail_out_r_);
    } else {
        tail_out_r_ = tail_out_l_;
    }

    fdl_head_ = (fdl_head_ + 1) % kConvMaxParts;
    prev_blk_l_ = cur_blk_l_;
    prev_blk_r_ = cur_blk_r_;
}

void HadamardReverbState::process_fft_convolution(float* l, float* r, int n, int sr, const ReverbParams& p) {
    ensure_ir_loaded(sr, p);
    if (!active_ir_) return;

    const bool stereo = (r != nullptr);
    const double fs   = static_cast<double>(sr);
    const float wet   = clamp_f(static_cast<float>(p.wet_mix), 0.0f, 1.0f);
    const float dry   = 1.0f - wet;
    const float width = clamp_f(static_cast<float>(p.stereo_width), 0.0f, 2.0f);

    const int pre_delay_samp = std::clamp(
        static_cast<int>(std::lround(clamp_d(p.pre_delay_ms, 0.0, 200.0) * 0.001 * fs)),
        0, pre_cap_ - 2);
    const double haas_ms = clamp_d(p.haas_ms, -30.0, 30.0);
    const int haas_l_delay = (haas_ms < 0.0)
        ? std::clamp(static_cast<int>(std::lround(-haas_ms * 0.001 * fs)), 0, haas_cap_ - 2) : 0;
    const int haas_r_delay = (haas_ms > 0.0)
        ? std::clamp(static_cast<int>(std::lround(haas_ms * 0.001 * fs)), 0, haas_cap_ - 2) : 0;

    if (static_cast<int>(wet_l_tmp_.size()) < n) {
        wet_l_tmp_.resize(static_cast<size_t>(n));
        wet_r_tmp_.resize(static_cast<size_t>(n));
    }

    const float* h_l_rev = active_ir_->head_l_rev.data();
    const float* h_r_rev = active_ir_->head_r_rev.data();

    for (int i = 0; i < n; ++i) {
        const float in_l = l[i];
        const float in_r = stereo ? r[i] : in_l;

        pre_l_[static_cast<size_t>(pre_pos_)] = in_l;
        pre_r_[static_cast<size_t>(pre_pos_)] = in_r;
        const int pre_rd = (pre_pos_ - pre_delay_samp) & pre_mask_;
        const float pd_l = pre_l_[static_cast<size_t>(pre_rd)];
        const float pd_r = pre_r_[static_cast<size_t>(pre_rd)];
        pre_pos_ = (pre_pos_ + 1) & pre_mask_;

        // Write into linear 2*B history at slot [B + conv_block_pos_] for zero-latency head FIR dot product
        const int wr = kConvB + conv_block_pos_;
        head_hist_l_[static_cast<size_t>(wr)] = pd_l;
        head_hist_r_[static_cast<size_t>(wr)] = pd_r;
        cur_blk_l_[static_cast<size_t>(conv_block_pos_)] = pd_l;
        cur_blk_r_[static_cast<size_t>(conv_block_pos_)] = pd_r;

        // Head FIR (lags 0..B-1) + Precomputed FFT Tail (lags B..L-1) -> Exact 0-latency linear convolution!
        const int hist_start = wr - (kConvB - 1);
        const float head_l = simd_dot_product(head_hist_l_.data() + hist_start, h_l_rev, kConvB);
        const float head_r = stereo ? simd_dot_product(head_hist_r_.data() + hist_start, h_r_rev, kConvB) : head_l;

        wet_l_tmp_[static_cast<size_t>(i)] = sanitize_output_sample(head_l + tail_out_l_[static_cast<size_t>(conv_block_pos_)]);
        wet_r_tmp_[static_cast<size_t>(i)] = sanitize_output_sample(head_r + tail_out_r_[static_cast<size_t>(conv_block_pos_)]);

        ++conv_block_pos_;
        if (conv_block_pos_ >= kConvB) {
            // Shift second half of head history into first half for next block
            std::memcpy(head_hist_l_.data(), head_hist_l_.data() + kConvB, static_cast<size_t>(kConvB) * sizeof(float));
            std::memcpy(head_hist_r_.data(), head_hist_r_.data() + kConvB, static_cast<size_t>(kConvB) * sizeof(float));
            advance_conv_partition(stereo);
            conv_block_pos_ = 0;
        }
    }

    if (stereo && std::fabs(width - 1.0f) > 1.0e-4f) {
        simd_stereo_width(wet_l_tmp_.data(), wet_r_tmp_.data(), n, width);
    }

    for (int i = 0; i < n; ++i) {
        float wl = wet_l_tmp_[static_cast<size_t>(i)];
        float wr = wet_r_tmp_[static_cast<size_t>(i)];
        if (stereo) {
            // M15: Always write/advance Haas delay ring even when haas_ms == 0 so stale wet audio never replays!
            haas_l_[static_cast<size_t>(haas_pos_)] = wl;
            haas_r_[static_cast<size_t>(haas_pos_)] = wr;
            if (haas_l_delay > 0 || haas_r_delay > 0) {
                wl = haas_l_[static_cast<size_t>((haas_pos_ - haas_l_delay) & haas_mask_)];
                wr = haas_r_[static_cast<size_t>((haas_pos_ - haas_r_delay) & haas_mask_)];
            }
            haas_pos_ = (haas_pos_ + 1) & haas_mask_;
        }
        l[i] = sanitize_output_sample(dry * l[i] + wet * wl);
        if (stereo) {
            r[i] = sanitize_output_sample(dry * r[i] + wet * wr);
        }
    }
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
    if (!is_audiokit_enabled() || !l || n <= 0) return;
    const int sr = clamp_sr(sample_rate);
    const double fs = static_cast<double>(sr);
    const bool stereo = (r != nullptr);

    ensure_delay_capacities(sr);

    simd_sanitize_input(l, n);
    if (stereo) simd_sanitize_input(r, n);

    if (p.engine == ReverbEngine::FftConvolution) {
        process_fft_convolution(l, r, n, sr, p);
        return;
    }

    const float wet = clamp_f(static_cast<float>(p.wet_mix), 0.0f, 1.0f);
    const float dry = 1.0f - wet;
    const double room = clamp_d(p.room_size, 0.25, 2.50);
    const double rt60 = clamp_d(p.rt60_sec, 0.1, 12.0);
    const float damp = clamp_f(static_cast<float>(p.hf_damping), 0.0f, 0.95f);
    const float one_minus_damp = 1.0f - damp;
    const float width = clamp_f(static_cast<float>(p.stereo_width), 0.0f, 2.0f);

    const int pre_delay_samp = std::clamp(
        static_cast<int>(std::lround(clamp_d(p.pre_delay_ms, 0.0, 200.0) * 0.001 * fs)),
        0, pre_cap_ - 2);

    const double haas_ms = clamp_d(p.haas_ms, -30.0, 30.0);
    const int haas_l_delay = (haas_ms < 0.0)
        ? std::clamp(static_cast<int>(std::lround(-haas_ms * 0.001 * fs)), 0, haas_cap_ - 2)
        : 0;
    const int haas_r_delay = (haas_ms > 0.0)
        ? std::clamp(static_cast<int>(std::lround(haas_ms * 0.001 * fs)), 0, haas_cap_ - 2)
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
        m = std::clamp(m, 65 + k * 16, delay_cap_ - 4);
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
        const int pre_rd = (pre_pos_ - pre_delay_samp) & pre_mask_;
        const float pd_l = pre_l_[static_cast<size_t>(pre_rd)];
        const float pd_r = pre_r_[static_cast<size_t>(pre_rd)];
        pre_pos_ = (pre_pos_ + 1) & pre_mask_;

        float taps[kNumLines];
        for (int k = 0; k < kNumLines; ++k) {
            const float* line = delay_lines_.data() + static_cast<size_t>(k) * static_cast<size_t>(delay_cap_);
            const int rd = (write_pos_[static_cast<size_t>(k)] - delay_len[k]) & delay_mask_;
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
            float* line = delay_lines_.data() + static_cast<size_t>(k) * static_cast<size_t>(delay_cap_);
            int wp = write_pos_[static_cast<size_t>(k)];
            line[wp] = sanitize_output_sample(taps[k] + inj[k]);
            write_pos_[static_cast<size_t>(k)] = (wp + 1) & delay_mask_;
        }
    }

    if (stereo && std::fabs(width - 1.0f) > 1.0e-4f) {
        simd_stereo_width(wet_l_tmp_.data(), wet_r_tmp_.data(), n, width);
    }

    for (int i = 0; i < n; ++i) {
        float wl = wet_l_tmp_[static_cast<size_t>(i)];
        float wr = wet_r_tmp_[static_cast<size_t>(i)];

        if (stereo) {
            // M15: Always write/advance Haas delay ring even when haas_ms == 0 so stale wet audio never replays!
            haas_l_[static_cast<size_t>(haas_pos_)] = wl;
            haas_r_[static_cast<size_t>(haas_pos_)] = wr;
            if (haas_l_delay > 0 || haas_r_delay > 0) {
                wl = haas_l_[static_cast<size_t>((haas_pos_ - haas_l_delay) & haas_mask_)];
                wr = haas_r_[static_cast<size_t>((haas_pos_ - haas_r_delay) & haas_mask_)];
            }
            haas_pos_ = (haas_pos_ + 1) & haas_mask_;
        }

        l[i] = sanitize_output_sample(dry * l[i] + wet * wl);
        if (stereo) {
            r[i] = sanitize_output_sample(dry * r[i] + wet * wr);
        }
    }
}

}
