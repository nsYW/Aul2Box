// Isolated /arch:AVX2 translation unit (automatically marked by SmartFX/CMakeLists.txt *_avx2.cpp glob).
// Provides hardware F16C (_mm256_cvtps_ph / _mm256_cvtph_ps) + AVX2 tensor conversion & stats
// for the async staging fallback path when D3D11<->D3D12 zero-copy interop is unavailable (e.g. WARP).

#include "tensor_simd.hpp"

#include <immintrin.h>
#include <intrin.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <limits>

namespace sai {

namespace {

inline uint16_t scalar_fp32_to_fp16(float f) noexcept {
    uint32_t x = 0;
    std::memcpy(&x, &f, sizeof(x));
    uint32_t sign = (x >> 16) & 0x8000u;
    uint32_t exp  = (x >> 23) & 0xFFu;
    uint32_t mant = x & 0x7FFFFFu;
    if (exp == 0xFFu) return static_cast<uint16_t>(sign | 0x7C00u | (mant ? 0x0200u : 0u));
    int new_exp = static_cast<int>(exp) - 127 + 15;
    if (new_exp >= 31) return static_cast<uint16_t>(sign | 0x7BFFu);
    if (new_exp <= 0) {
        if (new_exp < -10) return static_cast<uint16_t>(sign);
        mant |= 0x800000u;
        uint32_t shift = static_cast<uint32_t>(14 - new_exp);
        return static_cast<uint16_t>(sign | (mant >> shift));
    }
    return static_cast<uint16_t>(sign | (static_cast<uint32_t>(new_exp) << 10) | (mant >> 13));
}

inline float scalar_fp16_to_fp32(uint16_t h) noexcept {
    uint32_t sign = static_cast<uint32_t>(h & 0x8000u) << 16;
    uint32_t exp  = (h >> 10) & 0x1Fu;
    uint32_t mant = h & 0x03FFu;
    uint32_t out  = 0;
    if (exp == 0) {
        if (mant == 0) {
            out = sign;
        } else {
            exp = 127 - 14;
            while ((mant & 0x0400u) == 0) {
                mant <<= 1;
                --exp;
            }
            mant &= 0x03FFu;
            out = sign | (exp << 23) | (mant << 13);
        }
    } else if (exp == 31) {
        out = sign | 0x7F800000u | (mant << 13);
    } else {
        out = sign | ((exp + 127 - 15) << 23) | (mant << 13);
    }
    float f = 0.0f;
    std::memcpy(&f, &out, sizeof(f));
    return f;
}

inline float scalar_sanitize(float v) noexcept {
    return std::isfinite(v) ? std::clamp(v, -65000.0f, 65000.0f) : 0.0f;
}

bool probe_cpu_avx2_f16c() noexcept {
    int regs[4] = {};
    __cpuid(regs, 0);
    if (regs[0] < 7) return false;

    __cpuid(regs, 1);
    const bool osxsave = (regs[2] & (1 << 27)) != 0;
    const bool avx     = (regs[2] & (1 << 28)) != 0;
    const bool f16c    = (regs[2] & (1 << 29)) != 0;
    if (!osxsave || !avx || !f16c) return false;

    const unsigned long long xcr0 = _xgetbv(0);
    if ((xcr0 & 0x6ULL) != 0x6ULL) return false;

    __cpuidex(regs, 7, 0);
    const bool avx2 = (regs[1] & (1 << 5)) != 0;
    return avx2;
}

} // namespace

bool cpu_supports_avx2_f16c() noexcept {
    static std::atomic<int> cached{ -1 };
    int v = cached.load(std::memory_order_relaxed);
    if (v < 0) {
        v = probe_cpu_avx2_f16c() ? 1 : 0;
        cached.store(v, std::memory_order_relaxed);
    }
    return v == 1;
}

void convert_fp32_to_fp16_simd(const float* src, uint16_t* dst, size_t count) noexcept {
    if (!src || !dst || count == 0) return;

    size_t i = 0;
    if (cpu_supports_avx2_f16c()) {
        const __m256 v_lo = _mm256_set1_ps(-65000.0f);
        const __m256 v_hi = _mm256_set1_ps(65000.0f);
        const __m256 v_zero = _mm256_setzero_ps();

        for (; i + 8 <= count; i += 8) {
            __m256 f = _mm256_loadu_ps(src + i);
            // Replace NaN with 0.0f and clamp to FP16 finite range
            __m256 finite_mask = _mm256_cmp_ps(f, f, _CMP_ORD_Q);
            f = _mm256_blendv_ps(v_zero, f, finite_mask);
            f = _mm256_min_ps(_mm256_max_ps(f, v_lo), v_hi);
            __m128i h = _mm256_cvtps_ph(f, _MM_FROUND_TO_NEAREST_INT);
            _mm_storeu_si128(reinterpret_cast<__m128i*>(dst + i), h);
        }
    }

    for (; i < count; ++i) {
        dst[i] = scalar_fp32_to_fp16(scalar_sanitize(src[i]));
    }
}

void convert_fp16_to_fp32_sanitize_simd(
    const uint16_t* src,
    float* dst,
    size_t count,
    float& out_min,
    float& out_max) noexcept {
    if (!src || !dst || count == 0) {
        out_min = 0.0f;
        out_max = 1.0f;
        return;
    }

    float vmin = (std::numeric_limits<float>::max)();
    float vmax = -(std::numeric_limits<float>::max)();
    size_t i = 0;

    if (cpu_supports_avx2_f16c() && count >= 8) {
        const __m256 v_lo   = _mm256_set1_ps(-65000.0f);
        const __m256 v_hi   = _mm256_set1_ps(65000.0f);
        const __m256 v_zero = _mm256_setzero_ps();
        __m256 acc_min = _mm256_set1_ps(65000.0f);
        __m256 acc_max = _mm256_set1_ps(-65000.0f);

        for (; i + 8 <= count; i += 8) {
            __m128i h = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src + i));
            __m256  f = _mm256_cvtph_ps(h);
            __m256 ord = _mm256_cmp_ps(f, f, _CMP_ORD_Q);
            f = _mm256_blendv_ps(v_zero, f, ord);
            f = _mm256_min_ps(_mm256_max_ps(f, v_lo), v_hi);
            _mm256_storeu_ps(dst + i, f);
            acc_min = _mm256_min_ps(acc_min, f);
            acc_max = _mm256_max_ps(acc_max, f);
        }

        alignas(32) float tmp_min[8];
        alignas(32) float tmp_max[8];
        _mm256_store_ps(tmp_min, acc_min);
        _mm256_store_ps(tmp_max, acc_max);
        for (int k = 0; k < 8; ++k) {
            vmin = (std::min)(vmin, tmp_min[k]);
            vmax = (std::max)(vmax, tmp_max[k]);
        }
    }

    for (; i < count; ++i) {
        float v = scalar_sanitize(scalar_fp16_to_fp32(src[i]));
        dst[i] = v;
        vmin = (std::min)(vmin, v);
        vmax = (std::max)(vmax, v);
    }

    out_min = (vmin <= vmax) ? vmin : 0.0f;
    out_max = (vmin <= vmax) ? vmax : 1.0f;
}

void sanitize_fp32_minmax_simd(
    const float* src,
    float* dst,
    size_t count,
    float& out_min,
    float& out_max) noexcept {
    if (!src || !dst || count == 0) {
        out_min = 0.0f;
        out_max = 1.0f;
        return;
    }

    float vmin = (std::numeric_limits<float>::max)();
    float vmax = -(std::numeric_limits<float>::max)();
    size_t i = 0;

    if (cpu_supports_avx2_f16c() && count >= 8) {
        const __m256 v_lo   = _mm256_set1_ps(-65000.0f);
        const __m256 v_hi   = _mm256_set1_ps(65000.0f);
        const __m256 v_zero = _mm256_setzero_ps();
        __m256 acc_min = _mm256_set1_ps(65000.0f);
        __m256 acc_max = _mm256_set1_ps(-65000.0f);

        for (; i + 8 <= count; i += 8) {
            __m256 f = _mm256_loadu_ps(src + i);
            __m256 ord = _mm256_cmp_ps(f, f, _CMP_ORD_Q);
            f = _mm256_blendv_ps(v_zero, f, ord);
            f = _mm256_min_ps(_mm256_max_ps(f, v_lo), v_hi);
            _mm256_storeu_ps(dst + i, f);
            acc_min = _mm256_min_ps(acc_min, f);
            acc_max = _mm256_max_ps(acc_max, f);
        }

        alignas(32) float tmp_min[8];
        alignas(32) float tmp_max[8];
        _mm256_store_ps(tmp_min, acc_min);
        _mm256_store_ps(tmp_max, acc_max);
        for (int k = 0; k < 8; ++k) {
            vmin = (std::min)(vmin, tmp_min[k]);
            vmax = (std::max)(vmax, tmp_max[k]);
        }
    }

    for (; i < count; ++i) {
        float v = scalar_sanitize(src[i]);
        dst[i] = v;
        vmin = (std::min)(vmin, v);
        vmax = (std::max)(vmax, v);
    }

    out_min = (vmin <= vmax) ? vmin : 0.0f;
    out_max = (vmin <= vmax) ? vmax : 1.0f;
}

void compute_robust_percentiles_fp32(
    const float* data,
    size_t count,
    float raw_min,
    float raw_max,
    float& out_p02,
    float& out_p98) noexcept {
    if (!data || count == 0 || !std::isfinite(raw_min) || !std::isfinite(raw_max) || raw_max - raw_min < 1e-5f) {
        out_p02 = std::isfinite(raw_min) ? raw_min : 0.0f;
        out_p98 = std::isfinite(raw_max) && (raw_max > out_p02 + 1e-5f) ? raw_max : (out_p02 + 1.0f);
        return;
    }

    std::array<uint32_t, 256> hist{};
    const float span = raw_max - raw_min;
    const float scale = 255.0f / span;
    const size_t stride = (count > 8192) ? (count / 4096) : 1;
    uint32_t sampled = 0;

    for (size_t i = 0; i < count; i += stride) {
        float v = data[i];
        int bin = static_cast<int>(std::clamp((v - raw_min) * scale, 0.0f, 255.0f));
        ++hist[static_cast<size_t>(bin)];
        ++sampled;
    }

    if (sampled == 0) {
        out_p02 = raw_min;
        out_p98 = raw_max;
        return;
    }

    const uint32_t target_lo = (std::max)(1u, sampled / 50u);       // 2%
    const uint32_t target_hi = (std::max)(target_lo, (sampled * 49u) / 50u); // 98%
    uint32_t acc = 0;
    uint32_t bin_lo = 0;
    uint32_t bin_hi = 255;
    bool got_lo = false;
    bool got_hi = false;

    for (uint32_t b = 0; b < 256u; ++b) {
        acc += hist[b];
        if (!got_lo && acc >= target_lo) { bin_lo = b; got_lo = true; }
        if (!got_hi && acc >= target_hi) { bin_hi = b; got_hi = true; }
    }

    out_p02 = raw_min + (static_cast<float>(bin_lo) / 255.0f) * span;
    out_p98 = raw_min + (static_cast<float>(bin_hi) / 255.0f) * span;
    if (out_p98 - out_p02 < 1e-4f) {
        out_p02 = raw_min;
        out_p98 = raw_max;
    }
}

void compute_robust_percentiles_fp16(
    const uint16_t* data,
    size_t count,
    float& out_p02,
    float& out_p98) noexcept {
    if (!data || count == 0) {
        out_p02 = 0.0f;
        out_p98 = 1.0f;
        return;
    }

    const size_t stride = (count > 8192) ? (count / 4096) : 1;
    std::array<float, 4096> samples{};
    size_t n = 0;
    float vmin = (std::numeric_limits<float>::max)();
    float vmax = -(std::numeric_limits<float>::max)();

    for (size_t i = 0; i < count && n < samples.size(); i += stride) {
        float v = scalar_sanitize(scalar_fp16_to_fp32(data[i]));
        samples[n++] = v;
        vmin = (std::min)(vmin, v);
        vmax = (std::max)(vmax, v);
    }

    compute_robust_percentiles_fp32(samples.data(), n, vmin, vmax, out_p02, out_p98);
}

} // namespace sai
