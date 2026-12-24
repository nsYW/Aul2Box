#pragma once

#include "common_audio.hpp"

namespace saudio {

// Isolated AVX2+FMA3 kernels (compiled ONLY inside audio_simd_avx2.cpp with /arch:AVX2)
namespace avx2 {
    void sanitize_input_buffer(float* buf, int n) noexcept;
    void apply_gain_and_sanitize_output(float* buf, int n, float gain, bool soft_clip) noexcept;
    void apply_stereo_width(float* l, float* r, int n, float width) noexcept;
    double sum_squares(const float* buf, int n) noexcept;
    void apply_hann_window(const float* src, const float* win, float* dst_re, float* dst_im, int n) noexcept;
    void complex_mac(float* acc_re, float* acc_im,
                     const float* x_re, const float* x_im,
                     const float* h_re, const float* h_im, int count) noexcept;
    float dot_product(const float* a, const float* b, int count) noexcept;
    void true_peak_4x_fir12_block(const float* padded_src, int n,
                                  const float* p1, const float* p2, const float* p3,
                                  float* out_peaks) noexcept;
} // namespace avx2

// Runtime-dispatched SSE2/AVX2 wrappers (safe on SSE2-only CPUs!)
inline void simd_sanitize_input(float* buf, int n) noexcept {
    if (!buf || n <= 0) return;
    if (cpu_has_avx2_fma() && n >= 16) {
        avx2::sanitize_input_buffer(buf, n);
        return;
    }
    for (int i = 0; i < n; ++i) {
        buf[i] = sanitize_sample(buf[i]);
    }
}

inline float soft_clip_scalar(float x) noexcept {
    constexpr float kKnee = 0.90f;
    constexpr float kHead = 0.095f;
    float ax = std::fabs(x);
    if (ax <= kKnee) return x;
    float excess = (ax - kKnee) / kHead;
    float t = std::tanh(std::min(excess, 12.0f));
    float out = kKnee + kHead * t;
    return (x >= 0.0f) ? out : -out;
}

inline void simd_gain_and_sanitize_output(float* buf, int n, float gain, bool soft_clip) noexcept {
    if (!buf || n <= 0) return;
    if (cpu_has_avx2_fma() && n >= 16) {
        avx2::apply_gain_and_sanitize_output(buf, n, gain, soft_clip);
        return;
    }
    for (int i = 0; i < n; ++i) {
        float y = sanitize_sample(buf[i]) * gain;
        if (soft_clip) y = soft_clip_scalar(y);
        buf[i] = sanitize_output_sample(y);
    }
}

inline void simd_stereo_width(float* l, float* r, int n, float width) noexcept {
    if (!l || !r || n <= 0) return;
    if (cpu_has_avx2_fma() && n >= 16) {
        avx2::apply_stereo_width(l, r, n, width);
        return;
    }
    for (int i = 0; i < n; ++i) {
        float m = 0.5f * (l[i] + r[i]);
        float s = 0.5f * (l[i] - r[i]) * width;
        l[i] = m + s;
        r[i] = m - s;
    }
}

inline double simd_sum_squares(const float* buf, int n) noexcept {
    if (!buf || n <= 0) return 0.0;
    if (cpu_has_avx2_fma() && n >= 32) {
        return avx2::sum_squares(buf, n);
    }
    double acc = 0.0;
    for (int i = 0; i < n; ++i) {
        double v = static_cast<double>(sanitize_sample(buf[i]));
        acc += v * v;
    }
    return acc;
}

inline void simd_apply_hann_window(const float* src, const float* win, float* dst_re, float* dst_im, int n) noexcept {
    if (!src || !win || !dst_re || !dst_im || n <= 0) return;
    if (cpu_has_avx2_fma() && n >= 16) {
        avx2::apply_hann_window(src, win, dst_re, dst_im, n);
        return;
    }
    for (int i = 0; i < n; ++i) {
        dst_re[i] = sanitize_sample(src[i]) * win[i];
        dst_im[i] = 0.0f;
    }
}

inline void simd_complex_mac(float* acc_re, float* acc_im,
                             const float* x_re, const float* x_im,
                             const float* h_re, const float* h_im, int count) noexcept {
    if (!acc_re || !acc_im || !x_re || !x_im || !h_re || !h_im || count <= 0) return;
    if (cpu_has_avx2_fma() && count >= 16) {
        avx2::complex_mac(acc_re, acc_im, x_re, x_im, h_re, h_im, count);
        return;
    }
    for (int i = 0; i < count; ++i) {
        const float xr = x_re[i], xi = x_im[i];
        const float hr = h_re[i], hi = h_im[i];
        acc_re[i] += xr * hr - xi * hi;
        acc_im[i] += xr * hi + xi * hr;
    }
}

inline float simd_dot_product(const float* a, const float* b, int count) noexcept {
    if (!a || !b || count <= 0) return 0.0f;
    if (cpu_has_avx2_fma() && count >= 16) {
        return avx2::dot_product(a, b, count);
    }
    float acc = 0.0f;
    for (int i = 0; i < count; ++i) {
        acc += a[i] * b[i];
    }
    return acc;
}

// padded_src has (n + 11) samples: [hist_11 | cur_n]; evaluates exact 4-phase 12-tap FIR max abs peak per sample
inline void simd_true_peak_4x_fir12_block(const float* padded_src, int n,
                                          const float* p1, const float* p2, const float* p3,
                                          float* out_peaks) noexcept {
    if (!padded_src || !p1 || !p2 || !p3 || !out_peaks || n <= 0) return;
    if (cpu_has_avx2_fma() && n >= 16) {
        avx2::true_peak_4x_fir12_block(padded_src, n, p1, p2, p3, out_peaks);
        return;
    }
    for (int i = 0; i < n; ++i) {
        const float* s = padded_src + i;
        float a0 = std::fabs(s[5]);
        float y1 = 0.0f, y2 = 0.0f, y3 = 0.0f;
        for (int k = 0; k < 12; ++k) {
            const float x = s[k];
            y1 += x * p1[k];
            y2 += x * p2[k];
            y3 += x * p3[k];
        }
        float pk = std::max(a0, std::fabs(y1));
        pk = std::max(pk, std::fabs(y2));
        pk = std::max(pk, std::fabs(y3));
        out_peaks[i] = pk;
    }
}

}
