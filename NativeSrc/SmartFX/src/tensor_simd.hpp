#pragma once

#include <cstddef>
#include <cstdint>

namespace sai {

// Runtime-dispatched AVX2 + F16C SIMD tensor conversion & robust percentile range helpers.
// Strictly isolated: all /arch:AVX2 codegen lives ONLY in tensor_simd_avx2.cpp;
// non-AVX2 CPUs automatically take clean IEEE-754 scalar paths!
bool cpu_supports_avx2_f16c() noexcept;

void convert_fp32_to_fp16_simd(const float* src, uint16_t* dst, size_t count) noexcept;
void convert_fp32_to_fp16_scalar(const float* src, uint16_t* dst, size_t count) noexcept;

void convert_fp16_to_fp32_sanitize_simd(
    const uint16_t* src,
    float* dst,
    size_t count,
    float& out_min,
    float& out_max) noexcept;

void convert_fp16_to_fp32_sanitize_scalar(
    const uint16_t* src,
    float* dst,
    size_t count,
    float& out_min,
    float& out_max) noexcept;

void sanitize_fp32_minmax_simd(
    const float* src,
    float* dst,
    size_t count,
    float& out_min,
    float& out_max) noexcept;

void sanitize_fp32_minmax_scalar(
    const float* src,
    float* dst,
    size_t count,
    float& out_min,
    float& out_max) noexcept;

// Fast 256-bin histogram 2nd / 98th percentile estimator (outlier-immune replacement for raw min/max!)
void compute_robust_percentiles_fp32(
    const float* data,
    size_t count,
    float raw_min,
    float raw_max,
    float& out_p02,
    float& out_p98) noexcept;

void compute_robust_percentiles_fp16(
    const uint16_t* data,
    size_t count,
    float& out_p02,
    float& out_p98) noexcept;

} // namespace sai
