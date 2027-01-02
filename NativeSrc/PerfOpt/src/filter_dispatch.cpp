#include "common_opt.hpp"
#include "../../PublicSDK/rgb_item.hpp"
#include "../../PublicSDK/aul2_dispatch.hpp"
#include "command_queue.hpp"
#include "gpu_engine.hpp"

// Layer 2: 6 Everyday Zero-Copy Precompiled-DXBC cs_5_0 Fast-Path .auf2 Filters + Hidden PerfOpt::Dispatch
//  0. PerfOpt::Dispatch              (Hidden Lua-to-GPU zero-copy bridge, FLAG_HIDEMENU gated >= 2011000)
//  1. PerfOpt Fast Blur              (16x16 groupshared LDS Separable Gaussian + Dual-Kawase Pyramid)
//  2. PerfOpt Fast Glow              (Karis Anti-Firefly Soft-Knee + HDR Pyramid Bloom)
//  3. PerfOpt Fast Outline & Shadow  (JFA+1 O(log N) Exact Euclidean AA Outline + Soft Drop Shadow)
//  4. PerfOpt Fast Resize & Anime4K  (Lanczos-3 / Catmull-Rom + Anime4K-v4 Adaptive Sharpen / Restore-S)
//  5. PerfOpt Fast Oklab Chroma Key  (Perceptual Oklab Chroma Keyer + Luminance-Preserving Edge Despill)
//  6. PerfOpt Fast Noise & Grain     (OpenSimplex2S fBm + PCG/IGN Photographic HDR Film Grain)

namespace sopt {

namespace {

FILTER_ITEM_TRACK  g_disp_token     = { L"token",     0.0, 0.0, 2147483647.0, 1.0 };
FILTER_ITEM_STRING g_disp_token_str = { L"token_str", L"" };
void* g_disp_items[] = { &g_disp_token, &g_disp_token_str, nullptr };

int32_t parse_dispatch_token() noexcept {
    if (g_disp_token_str.value && g_disp_token_str.value[0] != L'\0') {
        wchar_t* endp = nullptr;
        long long parsed = std::wcstoll(g_disp_token_str.value, &endp, 0);
        if (endp != g_disp_token_str.value && parsed > 0 && parsed <= 0x7FFFFFFFLL) {
            return static_cast<int32_t>(parsed);
        }
    }
    double v = safe_finite(g_disp_token.value, 0.0);
    if (v >= 1.0 && v <= 2147483647.0) {
        return static_cast<int32_t>(std::llround(v));
    }
    return 0;
}

bool proc_video_dispatch(FILTER_PROC_VIDEO* video) {
    SOPT_FILTER_TRY
    if (!video || !video->get_image_texture2d || !g_cmd_queue || !g_gpu_engine) return true;
    int32_t tok = parse_dispatch_token();
    if (tok <= 0) return true;
    aul2_dispatch::Receipt receipt(tok);

    OptGpuCommand cmd{};
    if (!g_cmd_queue->consume(tok, cmd)) return true;

    ID3D11Texture2D* tex = video->get_image_texture2d();
    if (!tex) return true;

    int frame = (video->object) ? video->object->frame : 0;
    receipt.status = aul2_dispatch::failed;
    receipt.complete(g_gpu_engine->execute_command(tex, frame, cmd));
    return true;
    SOPT_FILTER_CATCH(true)
}

FILTER_ITEM_SELECT::ITEM g_blur_qual_opts[] = {
    { L"Auto (LDS Gauss / Kawase)", 0 },
    { L"Exact LDS Gaussian",        1 },
    { L"Dual-Kawase Ultra",         2 },
    { nullptr,                      0 }
};

FILTER_ITEM_TRACK  g_blur_radius     = { L"Radius",     8.0,   0.0,  500.0, 0.1  };
FILTER_ITEM_TRACK  g_blur_aspect     = { L"Aspect",     0.0,  -1.0,  1.0,   0.01 };
FILTER_ITEM_SELECT g_blur_quality    = { L"Quality",    0,     g_blur_qual_opts  };
FILTER_ITEM_CHECK  g_blur_keep_alpha = { L"Keep Alpha", false                    };

FILTER_ITEM_CHECK g_blur_legacy = { L"Legacy radius", false };
FILTER_ITEM_CHECK g_glow_legacy = { L"Legacy radius", false };

void* g_blur_items[] = { &g_blur_radius, &g_blur_aspect, &g_blur_quality, &g_blur_keep_alpha, &g_blur_legacy, nullptr };

bool proc_video_fast_blur(FILTER_PROC_VIDEO* video) {
    SOPT_FILTER_TRY
    if (!video || !video->get_image_texture2d || !g_gpu_engine) return true;
    ID3D11Texture2D* tex = video->get_image_texture2d();
    if (!tex) return true;

    OptGpuCommand cmd{};
    cmd.op              = OptOp::FastBlur;
    cmd.blur.radius     = safe_finite_f(g_blur_radius.value, 8.0f);
    cmd.blur.aspect     = safe_finite_f(g_blur_aspect.value, 0.0f);
    cmd.blur.quality    = clamp_i(g_blur_quality.value, 0, 2);
    cmd.blur.legacy_radius = g_blur_legacy.value;
    cmd.blur.keep_alpha = g_blur_keep_alpha.value;

    g_gpu_engine->execute_command(tex, video->object ? video->object->frame : 0, cmd);
    return true;
    SOPT_FILTER_CATCH(true)
}

FILTER_ITEM_SELECT::ITEM g_glow_blend_opts[] = {
    { L"Linear HDR Additive", 0 },
    { L"Soft Screen",         1 },
    { L"Glow Only",           2 },
    { nullptr,                0 }
};

FILTER_ITEM_TRACK  g_glow_thresh  = { L"Threshold",  0.80,  0.0,  16.0,  0.01 };
FILTER_ITEM_TRACK  g_glow_knee    = { L"Soft Knee",  0.50,  0.01, 2.0,   0.01 };
FILTER_ITEM_TRACK  g_glow_int     = { L"Intensity",  1.00,  0.0,  8.0,   0.01 };
FILTER_ITEM_TRACK  g_glow_radius  = { L"Radius",     24.0,  1.0,  200.0, 0.5  };
FILTER_ITEM_SELECT g_glow_blend   = { L"Blend Mode", 0,     g_glow_blend_opts };
aul2box::RgbItem  g_glow_tint    = { L"Tint",       0xFFFFFF                 };
FILTER_ITEM_TRACK  g_glow_anamo   = { L"Anamorphic", 0.0,  -1.0,  1.0,   0.01 };

void* g_glow_items[] = {
    &g_glow_thresh, &g_glow_knee, &g_glow_int, &g_glow_radius,
    &g_glow_blend, &g_glow_tint, &g_glow_anamo, &g_glow_legacy, nullptr
};

bool proc_video_fast_glow(FILTER_PROC_VIDEO* video) {
    SOPT_FILTER_TRY
    if (!video || !video->get_image_texture2d || !g_gpu_engine) return true;
    ID3D11Texture2D* tex = video->get_image_texture2d();
    if (!tex) return true;

    OptGpuCommand cmd{};
    cmd.op              = OptOp::FastGlow;
    cmd.glow.threshold  = safe_finite_f(g_glow_thresh.value, 0.80f);
    cmd.glow.soft_knee  = safe_finite_f(g_glow_knee.value, 0.50f);
    cmd.glow.intensity  = safe_finite_f(g_glow_int.value, 1.00f);
    cmd.glow.legacy_radius = g_glow_legacy.value;
    cmd.glow.radius     = safe_finite_f(g_glow_radius.value, 24.0f);
    cmd.glow.blend_mode = clamp_i(g_glow_blend.value, 0, 2);
    cmd.glow.tint_r     = static_cast<float>(g_glow_tint.value.r) / 255.0f;
    cmd.glow.tint_g     = static_cast<float>(g_glow_tint.value.g) / 255.0f;
    cmd.glow.tint_b     = static_cast<float>(g_glow_tint.value.b) / 255.0f;
    cmd.glow.anamorphic = safe_finite_f(g_glow_anamo.value, 0.0f);

    g_gpu_engine->execute_command(tex, video->object ? video->object->frame : 0, cmd);
    return true;
    SOPT_FILTER_CATCH(true)
}

FILTER_ITEM_TRACK g_ol_width  = { L"Outline Width",   6.0,    0.0,   500.0, 0.1  };
aul2box::RgbItem g_ol_color  = { L"Outline Color",   0xFFFFFF                   };
FILTER_ITEM_TRACK g_ol_alpha  = { L"Outline Alpha",   1.0,    0.0,   1.0,   0.01 };
FILTER_ITEM_TRACK g_sh_off_x  = { L"Shadow Offset X", 8.0,   -500.0, 500.0, 0.5  };
FILTER_ITEM_TRACK g_sh_off_y  = { L"Shadow Offset Y", 8.0,   -500.0, 500.0, 0.5  };
FILTER_ITEM_TRACK g_sh_blur   = { L"Shadow Blur",     10.0,   0.0,   200.0, 0.5  };
aul2box::RgbItem g_sh_color  = { L"Shadow Color",    0x000000                   };
FILTER_ITEM_TRACK g_sh_alpha  = { L"Shadow Alpha",    0.65,   0.0,   1.0,   0.01 };
FILTER_ITEM_TRACK g_ol_thresh = { L"Alpha Threshold", 0.50,   0.01,  0.99,  0.01 };

void* g_outline_items[] = {
    &g_ol_width, &g_ol_color, &g_ol_alpha,
    &g_sh_off_x, &g_sh_off_y, &g_sh_blur, &g_sh_color, &g_sh_alpha,
    &g_ol_thresh, nullptr
};

bool proc_video_fast_outline(FILTER_PROC_VIDEO* video) {
    SOPT_FILTER_TRY
    if (!video || !video->get_image_texture2d || !g_gpu_engine) return true;
    ID3D11Texture2D* tex = video->get_image_texture2d();
    if (!tex) return true;

    OptGpuCommand cmd{};
    cmd.op                    = OptOp::FastOutline;
    cmd.outline.outline_width = safe_finite_f(g_ol_width.value, 6.0f);
    cmd.outline.ol_r          = static_cast<float>(g_ol_color.value.r) / 255.0f;
    cmd.outline.ol_g          = static_cast<float>(g_ol_color.value.g) / 255.0f;
    cmd.outline.ol_b          = static_cast<float>(g_ol_color.value.b) / 255.0f;
    cmd.outline.ol_a          = safe_finite_f(g_ol_alpha.value, 1.0f);
    cmd.outline.shadow_off_x  = safe_finite_f(g_sh_off_x.value, 8.0f);
    cmd.outline.shadow_off_y  = safe_finite_f(g_sh_off_y.value, 8.0f);
    cmd.outline.shadow_blur   = safe_finite_f(g_sh_blur.value, 10.0f);
    cmd.outline.sh_r          = static_cast<float>(g_sh_color.value.r) / 255.0f;
    cmd.outline.sh_g          = static_cast<float>(g_sh_color.value.g) / 255.0f;
    cmd.outline.sh_b          = static_cast<float>(g_sh_color.value.b) / 255.0f;
    cmd.outline.sh_a          = safe_finite_f(g_sh_alpha.value, 0.65f);
    cmd.outline.alpha_thresh  = safe_finite_f(g_ol_thresh.value, 0.50f);

    g_gpu_engine->execute_command(tex, video->object ? video->object->frame : 0, cmd);
    return true;
    SOPT_FILTER_CATCH(true)
}

FILTER_ITEM_SELECT::ITEM g_a4k_filter_opts[] = {
    { L"Lanczos-3 (Anti-Ring)", 0 },
    { L"Catmull-Rom",           1 },
    { L"Bilinear + Anime4K",    2 },
    { L"FidelityFX CAS (HDR)",  3 },
    { nullptr,                  0 }
};

FILTER_ITEM_TRACK  g_a4k_scale     = { L"Scale",            1.00, 0.10, 4.0, 0.01 };
FILTER_ITEM_SELECT g_a4k_mode      = { L"Filter Mode",      0,    g_a4k_filter_opts };
FILTER_ITEM_TRACK  g_a4k_strength  = { L"Anime4K Strength", 0.75, 0.0,  2.0, 0.01 };
FILTER_ITEM_TRACK  g_a4k_line_thin = { L"Line Thin",        0.25, 0.0,  1.0, 0.01 };
FILTER_ITEM_TRACK  g_a4k_anti_ring = { L"Anti-Ring",        0.85, 0.0,  1.0, 0.01 };

void* g_a4k_items[] = {
    &g_a4k_scale, &g_a4k_mode, &g_a4k_strength, &g_a4k_line_thin, &g_a4k_anti_ring, nullptr
};

bool proc_video_resize_anime4k(FILTER_PROC_VIDEO* video) {
    SOPT_FILTER_TRY
    if (!video || !video->get_image_texture2d || !g_gpu_engine) return true;
    ID3D11Texture2D* tex = video->get_image_texture2d();
    if (!tex) return true;

    OptGpuCommand cmd{};
    cmd.op               = OptOp::ResizeAnime4K;
    cmd.a4k.scale        = safe_finite_f(g_a4k_scale.value, 1.0f);
    cmd.a4k.filter_mode  = clamp_i(g_a4k_mode.value, 0, 3);
    cmd.a4k.a4k_strength = safe_finite_f(g_a4k_strength.value, 0.75f);
    cmd.a4k.line_thin    = safe_finite_f(g_a4k_line_thin.value, 0.25f);
    cmd.a4k.anti_ring    = safe_finite_f(g_a4k_anti_ring.value, 0.85f);

    g_gpu_engine->execute_command(tex, video->object ? video->object->frame : 0, cmd);
    return true;
    SOPT_FILTER_CATCH(true)
}

aul2box::RgbItem g_key_color   = { L"Key Color",    0x00FF00               };
FILTER_ITEM_TRACK g_key_tol     = { L"Tolerance",    0.22,  0.01, 1.0, 0.005 };
FILTER_ITEM_TRACK g_key_soft    = { L"Softness",     0.10,  0.001,0.5, 0.005 };
FILTER_ITEM_TRACK g_key_despill = { L"Despill",      0.85,  0.0,  1.0, 0.01  };
FILTER_ITEM_TRACK g_key_feather = { L"Edge Feather", 0.50,  0.0,  8.0, 0.1   };
FILTER_ITEM_TRACK g_key_choke   = { L"Choke",        0.00, -4.0,  4.0, 0.05  };
FILTER_ITEM_CHECK g_key_matte   = { L"View Matte",   false                   };

void* g_key_items[] = {
    &g_key_color, &g_key_tol, &g_key_soft, &g_key_despill,
    &g_key_feather, &g_key_choke, &g_key_matte, nullptr
};

bool proc_video_oklab_key(FILTER_PROC_VIDEO* video) {
    SOPT_FILTER_TRY
    if (!video || !video->get_image_texture2d || !g_gpu_engine) return true;
    ID3D11Texture2D* tex = video->get_image_texture2d();
    if (!tex) return true;

    OptGpuCommand cmd{};
    cmd.op             = OptOp::OklabKey;
    cmd.key.key_r      = static_cast<float>(g_key_color.value.r) / 255.0f;
    cmd.key.key_g      = static_cast<float>(g_key_color.value.g) / 255.0f;
    cmd.key.key_b      = static_cast<float>(g_key_color.value.b) / 255.0f;
    cmd.key.tolerance  = safe_finite_f(g_key_tol.value, 0.22f);
    cmd.key.softness   = safe_finite_f(g_key_soft.value, 0.10f);
    cmd.key.despill    = safe_finite_f(g_key_despill.value, 0.85f);
    cmd.key.feather    = safe_finite_f(g_key_feather.value, 0.50f);
    cmd.key.choke      = safe_finite_f(g_key_choke.value, 0.0f);
    cmd.key.view_matte = g_key_matte.value;

    g_gpu_engine->execute_command(tex, video->object ? video->object->frame : 0, cmd);
    return true;
    SOPT_FILTER_CATCH(true)
}

FILTER_ITEM_SELECT::ITEM g_noise_mode_opts[] = {
    { L"HDR Film Grain (PCG+IGN)",  0 },
    { L"OpenSimplex2S fBm Overlay", 1 },
    { L"OpenSimplex2S fBm Replace", 2 },
    { L"Worley Cellular",           3 },
    { L"Fractal Noise",             4 },
    { nullptr,                      0 }
};

FILTER_ITEM_SELECT::ITEM g_fractal_kinds[] = {
    { L"Simplex", 0 }, { L"Perlin", 1 }, { L"Smooth Value", 2 },
    { L"Ridged", 3 }, { L"Turbulence", 4 }, { L"Cell Distance", 5 },
    { L"Cell Edges", 6 }, { L"Domain Warp", 7 }, { L"Curl Flow", 8 },
    { nullptr, 0 }
};
FILTER_ITEM_SELECT::ITEM g_fractal_outputs[] = {
    { L"Generate Texture", 0 }, { L"Overlay Noise", 1 },
    { L"Luma Mask", 2 }, { L"Threshold Mask", 3 }, { nullptr, 0 }
};

FILTER_ITEM_SELECT g_noise_mode     = { L"Mode",     0,    g_noise_mode_opts   };
FILTER_ITEM_TRACK  g_noise_strength = { L"Strength", 0.08, 0.0,  2.0,    0.005 };
FILTER_ITEM_TRACK  g_noise_scale    = { L"Scale",    32.0, 1.0,  256.0,  0.5   };
FILTER_ITEM_TRACK  g_noise_octaves  = { L"Octaves",  4.0,  1.0,  6.0,    1.0   };
FILTER_ITEM_TRACK  g_noise_speed    = { L"Speed",    1.0,  0.0,  10.0,   0.05  };
FILTER_ITEM_TRACK  g_noise_chroma   = { L"Chroma",   0.25, 0.0,  1.0,    0.01  };
FILTER_ITEM_TRACK  g_noise_seed     = { L"Seed",     0.0,  0.0,  10000.0,1.0   };
FILTER_ITEM_GROUP  g_fractal_group  = { L"Fractal Settings", true };
FILTER_ITEM_SELECT g_noise_kind     = { L"Noise Type", 0, g_fractal_kinds };
FILTER_ITEM_SELECT g_noise_output   = { L"Noise Output", 0, g_fractal_outputs };
FILTER_ITEM_TRACK  g_noise_mix      = { L"Mix", 1.0, 0.0, 1.0, 0.01 };
FILTER_ITEM_TRACK  g_noise_rough    = { L"Roughness", 0.5, 0.0, 1.0, 0.01 };
FILTER_ITEM_TRACK  g_noise_evolve   = { L"Evolution (deg)", 0.0, -36000.0, 36000.0, 0.1 };
FILTER_ITEM_TRACK  g_noise_loop     = { L"Loop Frames", 0.0, 0.0, 100000.0, 1.0 };
FILTER_ITEM_TRACK  g_noise_stretch  = { L"Stretch X", 1.0, 0.125, 8.0, 0.005 };
FILTER_ITEM_TRACK  g_noise_x        = { L"Offset X (px)", 0.0, -16384.0, 16384.0, 0.1 };
FILTER_ITEM_TRACK  g_noise_y        = { L"Offset Y (px)", 0.0, -16384.0, 16384.0, 0.1 };
FILTER_ITEM_TRACK  g_noise_contrast = { L"Contrast", 1.0, 0.0, 8.0, 0.01 };
FILTER_ITEM_TRACK  g_noise_thresh   = { L"Mask Threshold", 0.5, 0.0, 1.0, 0.001 };
FILTER_ITEM_TRACK  g_noise_softness = { L"Mask Feather", 0.0, 0.0, 1.0, 0.001 };
FILTER_ITEM_CHECK  g_noise_invert   = { L"Invert Noise", false };
FILTER_ITEM_GROUP  g_fractal_end    = { L"", true };

using HideOp = FILTER_ITEM_HIDE_RULE::OPERATOR;
FILTER_ITEM_HIDE_RULE g_noise_hide[] = {
    { L"Fractal Settings", L"Mode", HideOp::NOT_EQUAL, 4 },
    { L"Strength", L"Mode", HideOp::EQUAL, 4 },
    { L"Scale", L"Mode", HideOp::EQUAL, 0 },
    { L"Octaves", L"Mode", HideOp::EQUAL, 0 },
    { L"Octaves", L"Mode", HideOp::EQUAL, 3 },
    { L"Speed", L"Mode", HideOp::EQUAL, 0 },
    { L"Chroma", L"Mode", HideOp::GREATER, 2 },
    { L"Mask Threshold", L"Noise Output", HideOp::NOT_EQUAL, 3 },
    { L"Mask Feather", L"Noise Output", HideOp::NOT_EQUAL, 3 }
};

void* g_noise_items[] = {
    &g_noise_mode, &g_noise_strength, &g_noise_scale, &g_noise_octaves,
    &g_noise_speed, &g_noise_chroma, &g_noise_seed,
    &g_fractal_group, &g_noise_kind, &g_noise_output, &g_noise_mix, &g_noise_rough,
    &g_noise_evolve, &g_noise_loop, &g_noise_stretch, &g_noise_x, &g_noise_y,
    &g_noise_contrast, &g_noise_thresh, &g_noise_softness, &g_noise_invert, &g_fractal_end,
    &g_noise_hide[0], &g_noise_hide[1], &g_noise_hide[2], &g_noise_hide[3], &g_noise_hide[4],
    &g_noise_hide[5], &g_noise_hide[6], &g_noise_hide[7], &g_noise_hide[8], nullptr
};

bool proc_video_noise_grain(FILTER_PROC_VIDEO* video) {
    SOPT_FILTER_TRY
    if (!video || !video->get_image_texture2d || !g_gpu_engine) return true;
    ID3D11Texture2D* tex = video->get_image_texture2d();
    if (!tex) return true;

    OptGpuCommand cmd{};
    cmd.op             = OptOp::NoiseGrain;
    cmd.noise.mode     = clamp_i(g_noise_mode.value, 0, 4);
    cmd.noise.strength = safe_finite_f(g_noise_strength.value, 0.08f);
    cmd.noise.scale    = safe_finite_f(g_noise_scale.value, 32.0f);
    cmd.noise.octaves  = clamp_i(static_cast<int>(std::llround(safe_finite(g_noise_octaves.value, 4.0))), 1, 6);
    cmd.noise.speed    = safe_finite_f(g_noise_speed.value, 1.0f);
    cmd.noise.chroma   = safe_finite_f(g_noise_chroma.value, 0.25f);
    cmd.noise.seed     = static_cast<int>(std::llround(safe_finite(g_noise_seed.value, 0.0)));
    if (cmd.noise.mode == 4) {
        auto& n = cmd.noise;
        n.kind        = g_noise_kind.value;
        n.output      = g_noise_output.value;
        n.strength    = safe_finite_f(g_noise_mix.value, 1.0f);
        n.roughness   = safe_finite_f(g_noise_rough.value, n.roughness);
        n.evolution   = safe_finite_f(g_noise_evolve.value, n.evolution);
        n.loop_frames = static_cast<int>(std::llround(safe_finite(g_noise_loop.value, 0.0)));
        n.stretch     = safe_finite_f(g_noise_stretch.value, n.stretch);
        n.offset_x    = safe_finite_f(g_noise_x.value, n.offset_x);
        n.offset_y    = safe_finite_f(g_noise_y.value, n.offset_y);
        n.contrast    = safe_finite_f(g_noise_contrast.value, n.contrast);
        n.threshold   = safe_finite_f(g_noise_thresh.value, n.threshold);
        n.softness    = safe_finite_f(g_noise_softness.value, n.softness);
        n.invert      = g_noise_invert.value;
    }

    g_gpu_engine->execute_command(tex, video->object ? video->object->frame : 0, cmd);
    return true;
    SOPT_FILTER_CATCH(true)
}

}

FILTER_PLUGIN_TABLE g_filter_dispatch = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER, // FLAG_HIDEMENU OR'd in RegisterPlugin if host >= 2011000
    L"PerfOpt::Dispatch",
    L"GfxCore",
    L"PerfOpt Zero-Copy HDR GPU Dispatch Bridge v1.0.0",
    g_disp_items,
    &proc_video_dispatch,
    nullptr, nullptr, nullptr
};

FILTER_PLUGIN_TABLE g_filter_fast_blur = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER,
    L"PerfOpt Fast Blur",
    L"GfxCore",
    L"PerfOpt 16x16 LDS Separable Linear-Light Gaussian + Dual-Kawase Fast Blur v1.0.0",
    g_blur_items,
    &proc_video_fast_blur,
    nullptr, nullptr, nullptr
};

FILTER_PLUGIN_TABLE g_filter_fast_glow = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER,
    L"PerfOpt Fast Glow",
    L"GfxCore",
    L"PerfOpt Karis Anti-Firefly Soft-Knee HDR Pyramid Fast Glow v1.0.0",
    g_glow_items,
    &proc_video_fast_glow,
    nullptr, nullptr, nullptr
};

FILTER_PLUGIN_TABLE g_filter_fast_outline = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER,
    L"PerfOpt Fast Outline & Shadow",
    L"GfxCore",
    L"PerfOpt JFA+1 O(log N) Exact Euclidean AA Outline & Drop Shadow v1.0.0",
    g_outline_items,
    &proc_video_fast_outline,
    nullptr, nullptr, nullptr
};

FILTER_PLUGIN_TABLE g_filter_resize_anime4k = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER,
    L"PerfOpt Fast Resize & Anime4K",
    L"GfxCore",
    L"PerfOpt Lanczos-3 / Catmull-Rom + Anime4K-v4 Restore-S Compute Filter v1.0.0",
    g_a4k_items,
    &proc_video_resize_anime4k,
    nullptr, nullptr, nullptr
};

FILTER_PLUGIN_TABLE g_filter_oklab_key = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER,
    L"PerfOpt Fast Oklab Chroma Key",
    L"GfxCore",
    L"PerfOpt Perceptual Oklab Chroma Keyer + Luminance-Preserving Edge Despill v1.0.0",
    g_key_items,
    &proc_video_oklab_key,
    nullptr, nullptr, nullptr
};

FILTER_PLUGIN_TABLE g_filter_noise_grain = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER,
    L"PerfOpt Fast Noise & Grain",
    L"GfxCore",
    L"PerfOpt OpenSimplex2S fBm + PCG/IGN Photographic HDR Film Grain v1.0.0",
    g_noise_items,
    &proc_video_noise_grain,
    nullptr, nullptr, nullptr
};

}
