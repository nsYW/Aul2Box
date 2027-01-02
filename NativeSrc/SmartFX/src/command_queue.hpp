#pragma once

#include "common_smartfx.hpp"
#include "../../PublicSDK/aul2_queue_ttl.hpp"

namespace sai {

enum class AiOp : uint32_t {
    None = 0,
    Anime4K,
    DepthRelight,
    SmartMatting,
    JointDenoise,
    FrameInterp, // RIFE 2-frame optical-flow synthesis (img0 + img1 + timestep)
    Inpaint,     // LaMa image + mask neural inpainting
};

struct Anime4KParams {
    float strength     = 1.00f;
    float line_thin    = 0.35f;
    float deblur       = 0.75f;
    float anti_ring    = 0.80f;
    int   passes       = 1;
    int   tile_size    = 512;   // 512px overlap-tile size for bounded-VRAM 4K/8K Super-Resolution
    int   tile_overlap = 64;    // Raised-cosine Hanning overlap margin in pixels (0..128)
    bool  force_tiled  = false; // Optional tiled blending mode even for built-in GPU SR / testing
    std::wstring onnx_path;
};

struct DepthRelightParams {
    int   output_mode     = 0;
    float depth_scale     = 1.00f;
    float normal_strength = 3.00f;
    float light_x         = 0.40f;
    float light_y         = -0.35f;
    float light_z         = 1.10f;
    float light_r         = 1.00f;
    float light_g         = 0.95f;
    float light_b         = 0.86f;
    float light_intensity = 1.60f;
    float rim_light       = 0.45f;
    float ambient_floor   = 0.35f;
    float fog_density     = 0.25f;
    float fog_r           = 0.43f;
    float fog_g           = 0.56f;
    float fog_b           = 0.72f;
    float temporal_stab   = 0.65f; // Edge-aware bilateral temporal stabilization + EMA percentile range [0..0.9]
    std::wstring onnx_path;
};

struct SmartMattingParams {
    int   output_mode     = 0;
    float sensitivity     = 1.00f;
    float threshold       = 0.38f;
    float softness        = 0.18f;
    int   guided_radius   = 4;
    float edge_refine     = 0.85f;
    float center_prior    = 0.25f;
    float decontaminate   = 0.65f;
    float temporal_stab   = 0.60f; // Temporal anti-flicker stabilization [0..0.9]
    // Optional SAM2 / RVM interactive prompt & recurrent parameters
    bool  use_prompt      = false;
    float prompt_x        = 0.50f; // Normalized [0..1] foreground point anchor X
    float prompt_y        = 0.50f; // Normalized [0..1] foreground point anchor Y
    float prompt_label    = 1.00f; // 1.0 = positive FG prompt, 0.0 = negative BG prompt
    float prompt_box_w    = 0.00f; // Optional normalized prompt box width (0 = point only)
    float prompt_box_h    = 0.00f; // Optional normalized prompt box height
    float downsample_ratio = 0.25f; // RVM downsample_ratio (auto-adapted if <= 0)
    bool  reset_recurrent = false;
    std::wstring onnx_path;
};

struct JointDenoiseParams {
    float strength        = 0.75f;
    float sigma_luma      = 0.12f;
    float sigma_chroma    = 0.22f;
    int   search_radius   = 3;
    float detail_preserve = 0.25f;
    std::wstring onnx_path;
};

struct FrameInterpParams {
    float timestep        = 0.50f; // Fractional frame interpolation [0.0..1.0]
    float blend_fallback  = 1.00f; // Motion-compensated fallback confidence weight
    bool  reset_history   = false;
    std::wstring onnx_path;
};

struct InpaintParams {
    int   mask_mode       = 0;     // 0=alpha hole (1-a), 1=prompt box rect, 2=shared SmartFX matte SRV
    float box_x           = 0.50f; // Normalized box center X
    float box_y           = 0.50f; // Normalized box center Y
    float box_w           = 0.25f; // Normalized box width
    float box_h           = 0.25f; // Normalized box height
    int   refine_iters    = 4;     // Fallback multi-scale diffusion passes
    std::wstring onnx_path;
};

struct AiCommand {
    AiOp op = AiOp::None;
    Anime4KParams      anime4k;
    DepthRelightParams depth;
    SmartMattingParams matting;
    JointDenoiseParams denoise;
    FrameInterpParams  interp;
    InpaintParams      inpaint;
};

// Bounded, thread-safe generational command queue.
// ZERO D3D11 calls: Lua script module callbacks ONLY enqueue commands here and receive an opaque 31-bit integer token.
// Unconsumed tokens expire automatically after kSlotTtlEnqueues so Lua exceptions never leak slots!
using CommandQueue = aul2_queue::BoundedCommandQueue<AiCommand, 9u, 256ULL>;

} // namespace sai
