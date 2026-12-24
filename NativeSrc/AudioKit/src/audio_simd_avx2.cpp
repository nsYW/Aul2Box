// Isolated AVX2+FMA3 Audio DSP Kernels for AudioKit.aux2
// Compiled EXCLUSIVELY with /arch:AVX2; dispatched only after CPUID AVX2+FMA3+OSXSAVE check.

#include <immintrin.h>
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace saudio {
namespace avx2 {

static inline __m256 sanitize_vec8(__m256 x) noexcept {
    const __m256 sign_mask = _mm256_set1_ps(-0.0f);
    const __m256 ax        = _mm256_andnot_ps(sign_mask, x);
    const __m256 floor_v   = _mm256_set1_ps(1.0e-24f);
    const __m256 max_fin   = _mm256_set1_ps(1.0e30f);
    const __m256 ge_floor  = _mm256_cmp_ps(ax, floor_v, _CMP_GE_OQ);
    const __m256 lt_inf    = _mm256_cmp_ps(ax, max_fin, _CMP_LT_OQ);
    const __m256 valid     = _mm256_and_ps(ge_floor, lt_inf);
    return _mm256_and_ps(x, valid);
}

static inline __m256 fast_tanh_pos8(__m256 u) noexcept {
    const __m256 u_c = _mm256_min_ps(u, _mm256_set1_ps(6.0f));
    const __m256 u2  = _mm256_mul_ps(u_c, u_c);
    __m256 num = _mm256_fmadd_ps(u2, _mm256_set1_ps(1.0f), _mm256_set1_ps(378.0f));
    num = _mm256_fmadd_ps(u2, num, _mm256_set1_ps(17325.0f));
    num = _mm256_fmadd_ps(u2, num, _mm256_set1_ps(135135.0f));
    num = _mm256_mul_ps(u_c, num);

    __m256 den = _mm256_fmadd_ps(u2, _mm256_set1_ps(28.0f), _mm256_set1_ps(3150.0f));
    den = _mm256_fmadd_ps(u2, den, _mm256_set1_ps(62370.0f));
    den = _mm256_fmadd_ps(u2, den, _mm256_set1_ps(135135.0f));
    __m256 t = _mm256_div_ps(num, den);
    return _mm256_min_ps(t, _mm256_set1_ps(0.99999f));
}

void sanitize_input_buffer(float* buf, int n) noexcept {
    int i = 0;
    for (; i + 8 <= n; i += 8) {
        __m256 v = _mm256_loadu_ps(buf + i);
        _mm256_storeu_ps(buf + i, sanitize_vec8(v));
    }
    for (; i < n; ++i) {
        float x = buf[i];
        if (!std::isfinite(x) || std::fabs(x) < 1.0e-24f) x = 0.0f;
        buf[i] = x;
    }
}

void apply_gain_and_sanitize_output(float* buf, int n, float gain, bool soft_clip) noexcept {
    const __m256 vgain     = _mm256_set1_ps(gain);
    const __m256 sign_mask = _mm256_set1_ps(-0.0f);
    const __m256 ceil_pos  = _mm256_set1_ps(8.0f);
    const __m256 ceil_neg  = _mm256_set1_ps(-8.0f);
    const __m256 knee      = _mm256_set1_ps(0.90f);
    const __m256 head      = _mm256_set1_ps(0.095f);
    const __m256 inv_head  = _mm256_set1_ps(1.0f / 0.095f);

    int i = 0;
    for (; i + 8 <= n; i += 8) {
        __m256 v = sanitize_vec8(_mm256_loadu_ps(buf + i));
        v = _mm256_mul_ps(v, vgain);
        v = sanitize_vec8(v);
        if (soft_clip) {
            __m256 ax   = _mm256_andnot_ps(sign_mask, v);
            __m256 sgn  = _mm256_and_ps(sign_mask, v);
            __m256 over = _mm256_cmp_ps(ax, knee, _CMP_GT_OQ);
            if (_mm256_movemask_ps(over) != 0) {
                __m256 exc  = _mm256_mul_ps(_mm256_max_ps(_mm256_sub_ps(ax, knee), _mm256_setzero_ps()), inv_head);
                __m256 sat  = _mm256_fmadd_ps(head, fast_tanh_pos8(exc), knee);
                __m256 res  = _mm256_or_ps(sgn, sat);
                v = _mm256_blendv_ps(v, res, over);
            }
        }
        v = _mm256_min_ps(_mm256_max_ps(v, ceil_neg), ceil_pos);
        _mm256_storeu_ps(buf + i, v);
    }

    for (; i < n; ++i) {
        float x = buf[i];
        if (!std::isfinite(x) || std::fabs(x) < 1.0e-24f) x = 0.0f;
        float y = x * gain;
        if (!std::isfinite(y) || std::fabs(y) < 1.0e-24f) y = 0.0f;
        if (soft_clip) {
            float ax = std::fabs(y);
            if (ax > 0.90f) {
                float t = std::tanh(std::min((ax - 0.90f) / 0.095f, 12.0f));
                float s = 0.90f + 0.095f * t;
                y = (y >= 0.0f) ? s : -s;
            }
        }
        y = std::clamp(y, -8.0f, 8.0f);
        buf[i] = y;
    }
}

void apply_stereo_width(float* l, float* r, int n, float width) noexcept {
    const __m256 half = _mm256_set1_ps(0.5f);
    const __m256 vw   = _mm256_set1_ps(width);
    int i = 0;
    for (; i + 8 <= n; i += 8) {
        __m256 vl = _mm256_loadu_ps(l + i);
        __m256 vr = _mm256_loadu_ps(r + i);
        __m256 m  = _mm256_mul_ps(half, _mm256_add_ps(vl, vr));
        __m256 s  = _mm256_mul_ps(vw, _mm256_mul_ps(half, _mm256_sub_ps(vl, vr)));
        _mm256_storeu_ps(l + i, _mm256_add_ps(m, s));
        _mm256_storeu_ps(r + i, _mm256_sub_ps(m, s));
    }
    for (; i < n; ++i) {
        float m = 0.5f * (l[i] + r[i]);
        float s = 0.5f * (l[i] - r[i]) * width;
        l[i] = m + s;
        r[i] = m - s;
    }
}

double sum_squares(const float* buf, int n) noexcept {
    __m256d acc0 = _mm256_setzero_pd();
    __m256d acc1 = _mm256_setzero_pd();
    int i = 0;
    for (; i + 8 <= n; i += 8) {
        __m256 vf = sanitize_vec8(_mm256_loadu_ps(buf + i));
        __m256d d0 = _mm256_cvtps_pd(_mm256_castps256_ps128(vf));
        __m256d d1 = _mm256_cvtps_pd(_mm256_extractf128_ps(vf, 1));
        acc0 = _mm256_fmadd_pd(d0, d0, acc0);
        acc1 = _mm256_fmadd_pd(d1, d1, acc1);
    }
    __m256d sum4 = _mm256_add_pd(acc0, acc1);
    alignas(32) double tmp[4];
    _mm256_store_pd(tmp, sum4);
    double total = (tmp[0] + tmp[1]) + (tmp[2] + tmp[3]);
    for (; i < n; ++i) {
        float x = buf[i];
        if (!std::isfinite(x) || std::fabs(x) < 1.0e-24f) x = 0.0f;
        double d = static_cast<double>(x);
        total += d * d;
    }
    return total;
}

void apply_hann_window(const float* src, const float* win, float* dst_re, float* dst_im, int n) noexcept {
    const __m256 zero = _mm256_setzero_ps();
    int i = 0;
    for (; i + 8 <= n; i += 8) {
        __m256 s = sanitize_vec8(_mm256_loadu_ps(src + i));
        __m256 w = _mm256_loadu_ps(win + i);
        _mm256_storeu_ps(dst_re + i, _mm256_mul_ps(s, w));
        _mm256_storeu_ps(dst_im + i, zero);
    }
    for (; i < n; ++i) {
        float x = src[i];
        if (!std::isfinite(x) || std::fabs(x) < 1.0e-24f) x = 0.0f;
        dst_re[i] = x * win[i];
        dst_im[i] = 0.0f;
    }
}

void complex_mac(float* acc_re, float* acc_im,
                 const float* x_re, const float* x_im,
                 const float* h_re, const float* h_im, int count) noexcept {
    int i = 0;
    for (; i + 8 <= count; i += 8) {
        __m256 ar = _mm256_loadu_ps(acc_re + i);
        __m256 ai = _mm256_loadu_ps(acc_im + i);
        __m256 xr = _mm256_loadu_ps(x_re + i);
        __m256 xi = _mm256_loadu_ps(x_im + i);
        __m256 hr = _mm256_loadu_ps(h_re + i);
        __m256 hi = _mm256_loadu_ps(h_im + i);

        // acc_re += xr * hr - xi * hi
        ar = _mm256_fmadd_ps(xr, hr, ar);
        ar = _mm256_fnmadd_ps(xi, hi, ar);
        // acc_im += xr * hi + xi * hr
        ai = _mm256_fmadd_ps(xr, hi, ai);
        ai = _mm256_fmadd_ps(xi, hr, ai);

        _mm256_storeu_ps(acc_re + i, ar);
        _mm256_storeu_ps(acc_im + i, ai);
    }
    for (; i < count; ++i) {
        const float xr = x_re[i], xi = x_im[i];
        const float hr = h_re[i], hi = h_im[i];
        acc_re[i] += xr * hr - xi * hi;
        acc_im[i] += xr * hi + xi * hr;
    }
}

float dot_product(const float* a, const float* b, int count) noexcept {
    __m256 acc0 = _mm256_setzero_ps();
    __m256 acc1 = _mm256_setzero_ps();
    int i = 0;
    for (; i + 16 <= count; i += 16) {
        acc0 = _mm256_fmadd_ps(_mm256_loadu_ps(a + i),     _mm256_loadu_ps(b + i),     acc0);
        acc1 = _mm256_fmadd_ps(_mm256_loadu_ps(a + i + 8), _mm256_loadu_ps(b + i + 8), acc1);
    }
    for (; i + 8 <= count; i += 8) {
        acc0 = _mm256_fmadd_ps(_mm256_loadu_ps(a + i), _mm256_loadu_ps(b + i), acc0);
    }
    acc0 = _mm256_add_ps(acc0, acc1);
    alignas(32) float tmp[8];
    _mm256_store_ps(tmp, acc0);
    float total = ((tmp[0] + tmp[1]) + (tmp[2] + tmp[3])) + ((tmp[4] + tmp[5]) + (tmp[6] + tmp[7]));
    for (; i < count; ++i) {
        total += a[i] * b[i];
    }
    return total;
}

// 4x Oversampled ITU-R BS.1770-4 Annex 2 48-tap (12 taps/phase) Polyphase FIR True-Peak Block Detector
void true_peak_4x_fir12_block(const float* padded_src, int n,
                              const float* p1, const float* p2, const float* p3,
                              float* out_peaks) noexcept {
    const __m256 sign_mask = _mm256_set1_ps(-0.0f);
    __m256 c1[12], c2[12], c3[12];
    for (int k = 0; k < 12; ++k) {
        c1[k] = _mm256_set1_ps(p1[k]);
        c2[k] = _mm256_set1_ps(p2[k]);
        c3[k] = _mm256_set1_ps(p3[k]);
    }

    int i = 0;
    for (; i + 8 <= n; i += 8) {
        __m256 pk = _mm256_andnot_ps(sign_mask, _mm256_loadu_ps(padded_src + i + 5));
        __m256 y1 = _mm256_setzero_ps();
        __m256 y2 = _mm256_setzero_ps();
        __m256 y3 = _mm256_setzero_ps();
        for (int k = 0; k < 12; ++k) {
            __m256 x = _mm256_loadu_ps(padded_src + i + k);
            y1 = _mm256_fmadd_ps(x, c1[k], y1);
            y2 = _mm256_fmadd_ps(x, c2[k], y2);
            y3 = _mm256_fmadd_ps(x, c3[k], y3);
        }
        pk = _mm256_max_ps(pk, _mm256_andnot_ps(sign_mask, y1));
        pk = _mm256_max_ps(pk, _mm256_andnot_ps(sign_mask, y2));
        pk = _mm256_max_ps(pk, _mm256_andnot_ps(sign_mask, y3));
        _mm256_storeu_ps(out_peaks + i, pk);
    }
    for (; i < n; ++i) {
        const float* s = padded_src + i;
        float pk = std::fabs(s[5]);
        float y1 = 0.0f, y2 = 0.0f, y3 = 0.0f;
        for (int k = 0; k < 12; ++k) {
            const float x = s[k];
            y1 += x * p1[k];
            y2 += x * p2[k];
            y3 += x * p3[k];
        }
        pk = std::max(pk, std::fabs(y1));
        pk = std::max(pk, std::fabs(y2));
        pk = std::max(pk, std::fabs(y3));
        out_peaks[i] = pk;
    }
}

} // namespace avx2
}
