#pragma once

#include "common_opt.hpp"
#include "../../PublicSDK/aul2_queue_ttl.hpp"

namespace sopt {

enum class OptOp : uint32_t {
    None = 0,
    FastBlur,
    FastGlow,
    FastOutline,
    ResizeAnime4K,
    OklabKey,
    NoiseGrain,
    ReduceStats,
};

struct FastBlurParams {
    bool legacy_radius = false;
    float radius     = 8.0f;
    float aspect     = 0.0f;
    int   quality    = 0;
    bool  keep_alpha = false;
};

struct FastGlowParams {
    bool legacy_radius = false;
    float threshold   = 0.80f;
    float soft_knee   = 0.50f;
    float intensity   = 1.00f;
    float radius      = 24.0f;
    int   blend_mode  = 0;
    float tint_r      = 1.0f;
    float tint_g      = 1.0f;
    float tint_b      = 1.0f;
    float anamorphic  = 0.0f;
    float alpha_boost = 0.25f;
};

struct FastOutlineParams {
    float outline_width = 6.0f;
    float ol_r          = 1.0f;
    float ol_g          = 1.0f;
    float ol_b          = 1.0f;
    float ol_a          = 1.0f;
    float shadow_off_x  = 8.0f;
    float shadow_off_y  = 8.0f;
    float shadow_blur   = 10.0f;
    float sh_r          = 0.0f;
    float sh_g          = 0.0f;
    float sh_b          = 0.0f;
    float sh_a          = 0.65f;
    float alpha_thresh  = 0.50f;
};

struct ResizeAnime4KParams {
    float scale         = 1.0f;
    int   filter_mode   = 0;     // 0=Lanczos-3, 1=Catmull-Rom, 2=Bilinear/Anime4K-only, 3=FidelityFX CAS (HDR)
    float a4k_strength  = 0.75f;
    float line_thin     = 0.25f;
    float anti_ring     = 0.85f;
    bool  cas_hdr_mode  = true;
};

struct OklabKeyParams {
    float key_r      = 0.0f;
    float key_g      = 1.0f;
    float key_b      = 0.0f;
    float tolerance  = 0.22f;
    float softness   = 0.10f;
    float despill    = 0.85f;
    float feather    = 0.50f;
    float choke      = 0.0f;
    bool  view_matte = false;
};

struct NoiseGrainParams {
    int   mode     = 0;
    float strength = 0.08f;
    float scale    = 32.0f;
    int   octaves  = 4;
    float speed    = 1.0f;
    float chroma   = 0.25f;
    int   seed     = 0;
    // Mode 4. Leave the positional API for the original modes unchanged.
    int   kind        = 0;
    int   output      = 0;
    float roughness   = 0.5f;
    float evolution   = 0.0f;
    int   loop_frames = 0;
    float stretch     = 1.0f;
    float offset_x    = 0.0f;
    float offset_y    = 0.0f;
    float contrast    = 1.0f;
    float threshold   = 0.5f;
    float softness    = 0.0f;
    bool  invert      = false;
};

struct ReduceStatsParams {
    float alpha_threshold = 0.01f;
};

struct OptGpuCommand {
    OptOp op = OptOp::None;
    FastBlurParams      blur;
    FastGlowParams      glow;
    FastOutlineParams   outline;
    ResizeAnime4KParams a4k;
    OklabKeyParams      key;
    NoiseGrainParams    noise;
    ReduceStatsParams   stats;
};

struct GpuStatsResult {
    bool     valid             = false;
    int32_t  min_x             = -1;
    int32_t  min_y             = -1;
    int32_t  max_x             = -1;
    int32_t  max_y             = -1;
    double   mean_luma         = 0.0;
    double   max_luma          = 0.0;
    uint32_t alpha_pixels      = 0;
    uint32_t total_pixels      = 0;
    uint32_t non_finite_pixels = 0;
    std::array<uint32_t, 256> hist{};
};

// Bounded, thread-safe generational command queue (ZERO D3D11 calls!).
// Unconsumed commands auto-expire after kSlotTtlEnqueues so Lua errors never leak tokens.
class OptCommandQueue : public aul2_queue::BoundedCommandQueue<OptGpuCommand, 9u, 256ULL> {};

}
