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

// Exact IEEE-754 binary32 -> binary16 Round-to-Nearest-Even (bit-identical to F16C _MM_FROUND_TO_NEAREST_INT)
inline uint16_t scalar_fp32_to_fp16(float f) noexcept {
    uint32_t x = 0;
    std::memcpy(&x, &f, sizeof(x));
    const uint32_t sign = (x >> 16) & 0x8000u;
    const uint32_t exp  = (x >> 23) & 0xFFu;
    const uint32_t mant = x & 0x7FFFFFu;
    if (exp == 0xFFu) {
        if (mant == 0u) return static_cast<uint16_t>(sign | 0x7C00u);
        return static_cast<uint16_t>(sign | 0x7E00u | (mant >> 13));
    }
    const int new_exp = static_cast<int>(exp) - 127 + 15;
    if (new_exp >= 31) {
        return static_cast<uint16_t>(sign | 0x7C00u);
    }
    if (new_exp <= 0) {
        if (new_exp < -10) return static_cast<uint16_t>(sign);
        const uint32_t full_mant = mant | 0x800000u;
        const uint32_t shift     = static_cast<uint32_t>(14 - new_exp); // [14..24]
        uint32_t h_mant          = full_mant >> shift;
        const uint32_t half_bit  = 1u << (shift - 1u);
        const uint32_t rem_mask  = (1u << shift) - 1u;
        const uint32_t rem       = full_mant & rem_mask;
        if (rem > half_bit || (rem == half_bit && (h_mant & 1u) != 0u)) {
            ++h_mant;
        }
        return static_cast<uint16_t>(sign | h_mant);
    }
    const uint32_t h_mant = mant >> 13;
    const uint32_t rem    = mant & 0x1FFFu;
    uint32_t h_bits       = (static_cast<uint32_t>(new_exp) << 10) + h_mant;
    if (rem > 0x1000u || (rem == 0x1000u && (h_mant & 1u) != 0u)) {
        ++h_bits;
    }
    return static_cast<uint16_t>(sign | h_bits);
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

// Map BOTH NaN and +/-Inf to 0.0f, then clamp finite values to [-65000, 65000] (exact parity with scalar_sanitize)
inline __m256 avx2_sanitize_ps(__m256 f, __m256 v_sign_mask, __m256 v_inf, __m256 v_lo, __m256 v_hi, __m256 v_zero) noexcept {
    __m256 abs_f       = _mm256_andnot_ps(v_sign_mask, f);
    __m256 finite_mask = _mm256_cmp_ps(abs_f, v_inf, _CMP_LT_OQ);
    f = _mm256_blendv_ps(v_zero, f, finite_mask);
    return _mm256_min_ps(_mm256_max_ps(f, v_lo), v_hi);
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

void convert_fp32_to_fp16_scalar(const float* src, uint16_t* dst, size_t count) noexcept {
    if (!src || !dst || count == 0) return;
    for (size_t i = 0; i < count; ++i) {
        dst[i] = scalar_fp32_to_fp16(scalar_sanitize(src[i]));
    }
}

void convert_fp32_to_fp16_simd(const float* src, uint16_t* dst, size_t count) noexcept {
    if (!src || !dst || count == 0) return;

    size_t i = 0;
    if (cpu_supports_avx2_f16c()) {
        const __m256 v_sign_mask = _mm256_set1_ps(-0.0f);
        const __m256 v_inf       = _mm256_set1_ps(std::numeric_limits<float>::infinity());
        const __m256 v_lo        = _mm256_set1_ps(-65000.0f);
        const __m256 v_hi        = _mm256_set1_ps(65000.0f);
        const __m256 v_zero      = _mm256_setzero_ps();

        for (; i + 8 <= count; i += 8) {
            __m256 f = _mm256_loadu_ps(src + i);
            f = avx2_sanitize_ps(f, v_sign_mask, v_inf, v_lo, v_hi, v_zero);
            __m128i h = _mm256_cvtps_ph(f, _MM_FROUND_TO_NEAREST_INT);
            _mm_storeu_si128(reinterpret_cast<__m128i*>(dst + i), h);
        }
    }

    for (; i < count; ++i) {
        dst[i] = scalar_fp32_to_fp16(scalar_sanitize(src[i]));
    }
}

void convert_fp16_to_fp32_sanitize_scalar(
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
    for (size_t i = 0; i < count; ++i) {
        const float v = scalar_sanitize(scalar_fp16_to_fp32(src[i]));
        dst[i] = v;
        vmin = (std::min)(vmin, v);
        vmax = (std::max)(vmax, v);
    }

    out_min = (vmin <= vmax) ? vmin : 0.0f;
    out_max = (vmin <= vmax) ? vmax : 1.0f;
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
        const __m256 v_sign_mask = _mm256_set1_ps(-0.0f);
        const __m256 v_inf       = _mm256_set1_ps(std::numeric_limits<float>::infinity());
        const __m256 v_lo        = _mm256_set1_ps(-65000.0f);
        const __m256 v_hi        = _mm256_set1_ps(65000.0f);
        const __m256 v_zero      = _mm256_setzero_ps();
        __m256 acc_min = _mm256_set1_ps(65000.0f);
        __m256 acc_max = _mm256_set1_ps(-65000.0f);

        for (; i + 8 <= count; i += 8) {
            __m128i h = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src + i));
            __m256  f = _mm256_cvtph_ps(h);
            f = avx2_sanitize_ps(f, v_sign_mask, v_inf, v_lo, v_hi, v_zero);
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

void sanitize_fp32_minmax_scalar(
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
    for (size_t i = 0; i < count; ++i) {
        const float v = scalar_sanitize(src[i]);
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
        const __m256 v_sign_mask = _mm256_set1_ps(-0.0f);
        const __m256 v_inf       = _mm256_set1_ps(std::numeric_limits<float>::infinity());
        const __m256 v_lo        = _mm256_set1_ps(-65000.0f);
        const __m256 v_hi        = _mm256_set1_ps(65000.0f);
        const __m256 v_zero      = _mm256_setzero_ps();
        __m256 acc_min = _mm256_set1_ps(65000.0f);
        __m256 acc_max = _mm256_set1_ps(-65000.0f);

        for (; i + 8 <= count; i += 8) {
            __m256 f = _mm256_loadu_ps(src + i);
            f = avx2_sanitize_ps(f, v_sign_mask, v_inf, v_lo, v_hi, v_zero);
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
    uint32_t sampled = 0;

    if (count <= 8192) {
        for (size_t i = 0; i < count; ++i) {
            const float v = data[i];
            const int bin = static_cast<int>(std::clamp((v - raw_min) * scale, 0.0f, 255.0f));
            ++hist[static_cast<size_t>(bin)];
            ++sampled;
        }
    } else {
        // Golden-ratio Weyl sampling avoids power-of-two column/row striping aliasing (V15)
        for (uint64_t k = 1; k <= 4096ULL; ++k) {
            const size_t idx = static_cast<size_t>(((k * 0x9E3779B97F4A7C15ULL) >> 32) % count);
            const float v = data[idx];
            const int bin = static_cast<int>(std::clamp((v - raw_min) * scale, 0.0f, 255.0f));
            ++hist[static_cast<size_t>(bin)];
            ++sampled;
        }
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

    std::array<float, 4096> samples{};
    size_t n = 0;
    float vmin = (std::numeric_limits<float>::max)();
    float vmax = -(std::numeric_limits<float>::max)();

    if (count <= samples.size()) {
        for (size_t i = 0; i < count; ++i) {
            const float v = scalar_sanitize(scalar_fp16_to_fp32(data[i]));
            samples[n++] = v;
            vmin = (std::min)(vmin, v);
            vmax = (std::max)(vmax, v);
        }
    } else {
        for (uint64_t k = 1; k <= samples.size(); ++k) {
            const size_t idx = static_cast<size_t>(((k * 0x9E3779B97F4A7C15ULL) >> 32) % count);
            const float v = scalar_sanitize(scalar_fp16_to_fp32(data[idx]));
            samples[n++] = v;
            vmin = (std::min)(vmin, v);
            vmax = (std::max)(vmax, v);
        }
    }

    compute_robust_percentiles_fp32(samples.data(), n, vmin, vmax, out_p02, out_p98);
}

} // namespace sai
