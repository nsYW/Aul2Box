#include "common_smartfx.hpp"
#include "../../PublicSDK/rgb_item.hpp"
#include "../../PublicSDK/aul2box_bus.hpp"
#include "../../PublicSDK/aul2_dispatch.hpp"
#include "command_queue.hpp"
#include "gpu_engine.hpp"

// Zero-Copy HDR AI .auf2 Filters hosted inside SmartFX.aux2 v1.0.0:
//  1. SmartFX::Dispatch            (Hidden Lua-to-GPU zero-copy bridge, FLAG_HIDEMENU gated >= 2011000)
//  2. SmartFX Anime4K-v4 SuperRes  (2-Layer Compact CNN + 512px Overlap-Tile 4K/8K Hanning SR + Zero-Copy DML)
//  3. SmartFX Depth & 3D Relight   (Monocular Depth + Temporal EMA/Bilateral Stab + Normals + 2.5D PBR Relight)
//  4. SmartFX Smart Matting        (Trimap-Free / SAM2 Anchor Prompt / RVM Recurrent + Guided Filter + Temporal Stab)
//  5. SmartFX Joint Denoise        (Edge-Preserving 3x3-Patch NLM + Joint Bilateral + Tiled ONNX/DirectML)
//  6. SmartFX RIFE Frame Interp    (2-Frame Optical-Flow Frame Synthesis: img0 + img1 + timestep)
//  7. SmartFX LaMa Inpaint         (Dual Image + Mask Neural Inpainting with Multi-Scale GPU Diffusion Fallback)

namespace sai {

namespace {

static const wchar_t kOnnxFileFilter[] = L"ONNX Model (*.onnx)\0*.onnx\0All Files (*.*)\0*.*\0";

FILTER_ITEM_TRACK  g_disp_token     = { L"token",     0.0, 0.0, 2147483647.0, 1.0 };
FILTER_ITEM_STRING g_disp_token_str = { L"token_str", L"" };
void* g_disp_items[] = { &g_disp_token, &g_disp_token_str, nullptr };

int32_t parse_dispatch_token() noexcept {
    if (g_disp_token_str.value && g_disp_token_str.value[0] != L'\0') {
        wchar_t* endp = nullptr;
        long long parsed = std::wcstoll(g_disp_token_str.value, &endp, 0);
        if (endp != g_disp_token_str.value && !*endp && parsed > 0 && parsed <= 0x7FFFFFFFLL) {
            return static_cast<int32_t>(parsed);
        }
        return 0;
    }
    double v = safe_finite(g_disp_token.value, 0.0);
    if (v >= 1.0 && v <= 2147483647.0) {
        return static_cast<int32_t>(std::llround(v));
    }
    return 0;
}

bool proc_video_dispatch(FILTER_PROC_VIDEO* video) {
    SAI_FILTER_TRY
    if (!video) return true;

    int32_t tok = parse_dispatch_token();
    if (tok <= 0) return true;
    aul2_dispatch::Receipt receipt(tok);

    if (!g_cfg_enabled.load(std::memory_order_relaxed)) {
        if (g_cmd_queue) {
            AiCommand discarded{};
            g_cmd_queue->consume(tok, discarded);
        }
        receipt.status = aul2_dispatch::unavailable;
        return true;
    }
    if (!video->get_image_texture2d || !g_cmd_queue || !g_gpu_engine) {
        receipt.status = aul2_dispatch::unavailable;
        return true;
    }

    AiCommand cmd{};
    if (!g_cmd_queue->consume(tok, cmd)) {
        receipt.status = aul2_dispatch::unavailable;
        return true;
    }

    ID3D11Texture2D* tex = video->get_image_texture2d();
    if (!tex) {
        receipt.status = aul2_dispatch::unavailable;
        return true;
    }

    int frame = (video->object) ? video->object->frame : 0;
    receipt.status = aul2_dispatch::failed;
    aul2box_bus::RenderScope render_scope(video, g_host_version.load(std::memory_order_relaxed));
    receipt.complete(g_gpu_engine->execute_command(tex, frame, cmd, video->object ? video->object->effect_id : 0));
    return true;
    SAI_FILTER_CATCH(true)
}

// --- 2. Anime4K-v4 / 4K Overlap-Tiled Super-Resolution ---
FILTER_ITEM_TRACK g_a4k_strength  = { L"Restore Strength", 1.00,  0.0,  3.0, 0.05 };
FILTER_ITEM_TRACK g_a4k_line_thin = { L"Line Thinning",    0.35,  0.0,  1.5, 0.02 };
FILTER_ITEM_TRACK g_a4k_deblur    = { L"Deblur Gain",      0.75,  0.0,  2.0, 0.05 };
FILTER_ITEM_TRACK g_a4k_anti_ring = { L"Anti-Ringing",     0.80,  0.0,  1.0, 0.02 };
FILTER_ITEM_TRACK g_a4k_passes    = { L"CNN Passes",       1.0,   1.0,  2.0, 1.0  };
FILTER_ITEM_TRACK g_a4k_tile_sz   = { L"SR Tile Size",     512.0, 128.0, 1024.0, 64.0 };
FILTER_ITEM_TRACK g_a4k_tile_ov   = { L"Tile Overlap",     64.0,  0.0,  128.0, 16.0 };
FILTER_ITEM_FILE  g_a4k_onnx      = { L"ONNX Model",       L"",   kOnnxFileFilter };

void* g_a4k_items[] = {
    &g_a4k_strength,
    &g_a4k_line_thin,
    &g_a4k_deblur,
    &g_a4k_anti_ring,
    &g_a4k_passes,
    &g_a4k_tile_sz,
    &g_a4k_tile_ov,
    &g_a4k_onnx,
    nullptr
};

bool proc_video_anime4k(FILTER_PROC_VIDEO* video) {
    SAI_FILTER_TRY
    if (!g_cfg_enabled.load(std::memory_order_relaxed)) return true;
    if (!video || !video->get_image_texture2d || !g_gpu_engine) return true;
    ID3D11Texture2D* tex = video->get_image_texture2d();
    if (!tex) return true;

    AiCommand cmd{};
    cmd.op                   = AiOp::Anime4K;
    cmd.anime4k.strength     = safe_finite_f(g_a4k_strength.value, 1.0f);
    cmd.anime4k.line_thin    = safe_finite_f(g_a4k_line_thin.value, 0.35f);
    cmd.anime4k.deblur       = safe_finite_f(g_a4k_deblur.value, 0.75f);
    cmd.anime4k.anti_ring    = safe_finite_f(g_a4k_anti_ring.value, 0.80f);
    cmd.anime4k.passes       = clamp_i(static_cast<int>(std::llround(safe_finite(g_a4k_passes.value, 1.0))), 1, 2);
    cmd.anime4k.tile_size    = clamp_i(static_cast<int>(std::llround(safe_finite(g_a4k_tile_sz.value, 512.0))), 128, 1024);
    cmd.anime4k.tile_overlap = clamp_i(static_cast<int>(std::llround(safe_finite(g_a4k_tile_ov.value, 64.0))), 0, 128);
    if (g_a4k_onnx.value && g_a4k_onnx.value[0] != L'\0') {
        cmd.anime4k.onnx_path = g_a4k_onnx.value;
    }

    int frame = (video->object) ? video->object->frame : 0;
    aul2box_bus::RenderScope render_scope(video, g_host_version.load(std::memory_order_relaxed));
    g_gpu_engine->execute_command(tex, frame, cmd, video->object ? video->object->effect_id : 0);
    return true;
    SAI_FILTER_CATCH(true)
}

// --- 3. Depth & 3D Relight (with Temporal EMA + Bilateral Anti-Flicker) ---
FILTER_ITEM_SELECT::ITEM g_depth_mode_opts[] = {
    { L"3D Relight + Depth Fog", 0 },
    { L"Depth Map [0..1]",       1 },
    { L"Surface Normal Map",     2 },
    { L"Depth Fog Only",         3 },
    { nullptr,                   0 }
};

FILTER_ITEM_SELECT g_dep_mode      = { L"Output Mode",     0,     g_depth_mode_opts };
FILTER_ITEM_TRACK  g_dep_scale     = { L"Depth Scale",     1.00,  0.1,  4.0,  0.05 };
FILTER_ITEM_TRACK  g_dep_norm_str  = { L"Normal Strength", 3.00,  0.0, 12.0,  0.10 };
FILTER_ITEM_TRACK  g_dep_lx        = { L"Light X",         0.40, -2.5,  2.5,  0.02 };
FILTER_ITEM_TRACK  g_dep_ly        = { L"Light Y",        -0.35, -2.5,  2.5,  0.02 };
FILTER_ITEM_TRACK  g_dep_lz        = { L"Light Z",         1.10,  0.1,  4.0,  0.02 };
aul2box::RgbItem  g_dep_lcol      = { L"Light Color",     0xFFF2DC };
FILTER_ITEM_TRACK  g_dep_lint      = { L"Light Intensity", 1.60,  0.0,  6.0,  0.05 };
FILTER_ITEM_TRACK  g_dep_rim       = { L"Rim Light",       0.45,  0.0,  3.0,  0.02 };
FILTER_ITEM_TRACK  g_dep_ambient   = { L"Ambient Floor",   0.35,  0.0,  1.5,  0.02 };
FILTER_ITEM_TRACK  g_dep_fog_dens  = { L"Fog Density",     0.25,  0.0,  2.0,  0.02 };
aul2box::RgbItem  g_dep_fog_col   = { L"Fog Color",       0x6E8EB8 };
FILTER_ITEM_TRACK  g_dep_tstab     = { L"Temporal Stab",   0.65,  0.0,  0.9,  0.02 };
FILTER_ITEM_FILE   g_dep_onnx      = { L"ONNX Model",      L"",   kOnnxFileFilter };

void* g_dep_items[] = {
    &g_dep_mode,
    &g_dep_scale,
    &g_dep_norm_str,
    &g_dep_lx,
    &g_dep_ly,
    &g_dep_lz,
    &g_dep_lcol,
    &g_dep_lint,
    &g_dep_rim,
    &g_dep_ambient,
    &g_dep_fog_dens,
    &g_dep_fog_col,
    &g_dep_tstab,
    &g_dep_onnx,
    nullptr
};

bool proc_video_depth_relight(FILTER_PROC_VIDEO* video) {
    SAI_FILTER_TRY
    if (!g_cfg_enabled.load(std::memory_order_relaxed)) return true;
    if (!video || !video->get_image_texture2d || !g_gpu_engine) return true;
    ID3D11Texture2D* tex = video->get_image_texture2d();
    if (!tex) return true;

    AiCommand cmd{};
    cmd.op                    = AiOp::DepthRelight;
    cmd.depth.output_mode     = clamp_i(g_dep_mode.value, 0, 3);
    cmd.depth.depth_scale     = safe_finite_f(g_dep_scale.value, 1.0f);
    cmd.depth.normal_strength = safe_finite_f(g_dep_norm_str.value, 3.0f);
    cmd.depth.light_x         = safe_finite_f(g_dep_lx.value, 0.40f);
    cmd.depth.light_y         = safe_finite_f(g_dep_ly.value, -0.35f);
    cmd.depth.light_z         = safe_finite_f(g_dep_lz.value, 1.10f);
    cmd.depth.light_r         = static_cast<float>(g_dep_lcol.value.r) / 255.0f;
    cmd.depth.light_g         = static_cast<float>(g_dep_lcol.value.g) / 255.0f;
    cmd.depth.light_b         = static_cast<float>(g_dep_lcol.value.b) / 255.0f;
    cmd.depth.light_intensity = safe_finite_f(g_dep_lint.value, 1.60f);
    cmd.depth.rim_light       = safe_finite_f(g_dep_rim.value, 0.45f);
    cmd.depth.ambient_floor   = safe_finite_f(g_dep_ambient.value, 0.35f);
    cmd.depth.fog_density     = safe_finite_f(g_dep_fog_dens.value, 0.25f);
    cmd.depth.fog_r           = static_cast<float>(g_dep_fog_col.value.r) / 255.0f;
    cmd.depth.fog_g           = static_cast<float>(g_dep_fog_col.value.g) / 255.0f;
    cmd.depth.fog_b           = static_cast<float>(g_dep_fog_col.value.b) / 255.0f;
    cmd.depth.temporal_stab   = safe_finite_f(g_dep_tstab.value, 0.65f);
    if (g_dep_onnx.value && g_dep_onnx.value[0] != L'\0') {
        cmd.depth.onnx_path = g_dep_onnx.value;
    }

    int frame = (video->object) ? video->object->frame : 0;
    aul2box_bus::RenderScope render_scope(video, g_host_version.load(std::memory_order_relaxed));
    g_gpu_engine->execute_command(tex, frame, cmd, video->object ? video->object->effect_id : 0);
    return true;
    SAI_FILTER_CATCH(true)
}

// --- 4. Smart Matting (RVM Recurrent + SAM2 Interactive Prompt + Temporal Stab) ---
FILTER_ITEM_SELECT::ITEM g_matte_mode_opts[] = {
    { L"Foreground RGBA",  0 },
    { L"Alpha Matte",      1 },
    { L"Portrait BG Blur", 2 },
    { nullptr,             0 }
};

FILTER_ITEM_SELECT g_mat_mode   = { L"Output Mode",   0,    g_matte_mode_opts };
FILTER_ITEM_TRACK  g_mat_sens   = { L"Sensitivity",   1.00, 0.1,  4.0,  0.05 };
FILTER_ITEM_TRACK  g_mat_thresh = { L"Threshold",     0.38, 0.02, 0.95, 0.01 };
FILTER_ITEM_TRACK  g_mat_soft   = { L"Softness",      0.18, 0.01, 0.80, 0.01 };
FILTER_ITEM_TRACK  g_mat_radius = { L"Guided Radius", 4.0,  1.0,  6.0,  1.0  };
FILTER_ITEM_TRACK  g_mat_refine = { L"Edge Refine",   0.85, 0.0,  1.0,  0.02 };
FILTER_ITEM_TRACK  g_mat_center = { L"Center Prior",  0.25, 0.0,  1.0,  0.02 };
FILTER_ITEM_TRACK  g_mat_decon  = { L"Decontaminate", 0.65, 0.0,  1.0,  0.02 };
FILTER_ITEM_TRACK  g_mat_tstab  = { L"Temporal Stab", 0.60, 0.0,  0.9,  0.02 };
FILTER_ITEM_CHECK  g_mat_use_pr = { L"Prompt Anchor", false };
FILTER_ITEM_TRACK  g_mat_px     = { L"Prompt X",      0.50, 0.0,  1.0,  0.01 };
FILTER_ITEM_TRACK  g_mat_py     = { L"Prompt Y",      0.50, 0.0,  1.0,  0.01 };
FILTER_ITEM_FILE   g_mat_onnx   = { L"ONNX Model",    L"",  kOnnxFileFilter };

void* g_mat_items[] = {
    &g_mat_mode,
    &g_mat_sens,
    &g_mat_thresh,
    &g_mat_soft,
    &g_mat_radius,
    &g_mat_refine,
    &g_mat_center,
    &g_mat_decon,
    &g_mat_tstab,
    &g_mat_use_pr,
    &g_mat_px,
    &g_mat_py,
    &g_mat_onnx,
    nullptr
};

bool proc_video_matting(FILTER_PROC_VIDEO* video) {
    SAI_FILTER_TRY
    if (!g_cfg_enabled.load(std::memory_order_relaxed)) return true;
    if (!video || !video->get_image_texture2d || !g_gpu_engine) return true;
    ID3D11Texture2D* tex = video->get_image_texture2d();
    if (!tex) return true;

    AiCommand cmd{};
    cmd.op                    = AiOp::SmartMatting;
    cmd.matting.output_mode   = clamp_i(g_mat_mode.value, 0, 2);
    cmd.matting.sensitivity   = safe_finite_f(g_mat_sens.value, 1.0f);
    cmd.matting.threshold     = safe_finite_f(g_mat_thresh.value, 0.38f);
    cmd.matting.softness      = safe_finite_f(g_mat_soft.value, 0.18f);
    cmd.matting.guided_radius = clamp_i(static_cast<int>(std::llround(safe_finite(g_mat_radius.value, 4.0))), 1, 6);
    cmd.matting.edge_refine   = safe_finite_f(g_mat_refine.value, 0.85f);
    cmd.matting.center_prior  = safe_finite_f(g_mat_center.value, 0.25f);
    cmd.matting.decontaminate = safe_finite_f(g_mat_decon.value, 0.65f);
    cmd.matting.temporal_stab = safe_finite_f(g_mat_tstab.value, 0.60f);
    cmd.matting.use_prompt    = g_mat_use_pr.value;
    cmd.matting.prompt_x      = safe_finite_f(g_mat_px.value, 0.50f);
    cmd.matting.prompt_y      = safe_finite_f(g_mat_py.value, 0.50f);
    if (g_mat_onnx.value && g_mat_onnx.value[0] != L'\0') {
        cmd.matting.onnx_path = g_mat_onnx.value;
    }

    int frame = (video->object) ? video->object->frame : 0;
    aul2box_bus::RenderScope render_scope(video, g_host_version.load(std::memory_order_relaxed));
    g_gpu_engine->execute_command(tex, frame, cmd, video->object ? video->object->effect_id : 0);
    return true;
    SAI_FILTER_CATCH(true)
}

// --- 5. Joint Denoise ---
FILTER_ITEM_TRACK g_den_strength = { L"Denoise Strength", 0.75, 0.0,  3.0, 0.02 };
FILTER_ITEM_TRACK g_den_luma     = { L"Luma Sigma",       0.12, 0.01, 1.0, 0.01 };
FILTER_ITEM_TRACK g_den_chroma   = { L"Chroma Sigma",     0.22, 0.01, 1.5, 0.01 };
FILTER_ITEM_TRACK g_den_radius   = { L"Spatial Radius",   3.0,  1.0,  3.0, 1.0  };
FILTER_ITEM_TRACK g_den_detail   = { L"Detail Preserve",  0.25, 0.0,  1.0, 0.02 };
FILTER_ITEM_FILE  g_den_onnx     = { L"ONNX Model",       L"",  kOnnxFileFilter };

void* g_den_items[] = {
    &g_den_strength,
    &g_den_luma,
    &g_den_chroma,
    &g_den_radius,
    &g_den_detail,
    &g_den_onnx,
    nullptr
};

bool proc_video_denoise(FILTER_PROC_VIDEO* video) {
    SAI_FILTER_TRY
    if (!g_cfg_enabled.load(std::memory_order_relaxed)) return true;
    if (!video || !video->get_image_texture2d || !g_gpu_engine) return true;
    ID3D11Texture2D* tex = video->get_image_texture2d();
    if (!tex) return true;

    AiCommand cmd{};
    cmd.op                      = AiOp::JointDenoise;
    cmd.denoise.strength        = safe_finite_f(g_den_strength.value, 0.75f);
    cmd.denoise.sigma_luma      = safe_finite_f(g_den_luma.value, 0.12f);
    cmd.denoise.sigma_chroma    = safe_finite_f(g_den_chroma.value, 0.22f);
    cmd.denoise.search_radius   = clamp_i(static_cast<int>(std::llround(safe_finite(g_den_radius.value, 3.0))), 1, 3);
    cmd.denoise.detail_preserve = safe_finite_f(g_den_detail.value, 0.25f);
    if (g_den_onnx.value && g_den_onnx.value[0] != L'\0') {
        cmd.denoise.onnx_path = g_den_onnx.value;
    }

    int frame = (video->object) ? video->object->frame : 0;
    aul2box_bus::RenderScope render_scope(video, g_host_version.load(std::memory_order_relaxed));
    g_gpu_engine->execute_command(tex, frame, cmd, video->object ? video->object->effect_id : 0);
    return true;
    SAI_FILTER_CATCH(true)
}

// --- 6. RIFE Optical-Flow Frame Interpolation ---
FILTER_ITEM_TRACK g_rife_timestep = { L"Timestep",     0.50, 0.0, 1.0, 0.01 };
FILTER_ITEM_CHECK g_rife_reset    = { L"Reset History", false };
FILTER_ITEM_FILE  g_rife_onnx     = { L"ONNX Model",   L"",  kOnnxFileFilter };

void* g_rife_items[] = {
    &g_rife_timestep,
    &g_rife_reset,
    &g_rife_onnx,
    nullptr
};

bool proc_video_frame_interp(FILTER_PROC_VIDEO* video) {
    SAI_FILTER_TRY
    if (!g_cfg_enabled.load(std::memory_order_relaxed)) return true;
    if (!video || !video->get_image_texture2d || !g_gpu_engine) return true;
    ID3D11Texture2D* tex = video->get_image_texture2d();
    if (!tex) return true;

    AiCommand cmd{};
    cmd.op                   = AiOp::FrameInterp;
    cmd.interp.timestep      = safe_finite_f(g_rife_timestep.value, 0.50f);
    cmd.interp.reset_history = g_rife_reset.value;
    if (g_rife_onnx.value && g_rife_onnx.value[0] != L'\0') {
        cmd.interp.onnx_path = g_rife_onnx.value;
    }

    int frame = (video->object) ? video->object->frame : 0;
    aul2box_bus::RenderScope render_scope(video, g_host_version.load(std::memory_order_relaxed));
    g_gpu_engine->execute_command(tex, frame, cmd, video->object ? video->object->effect_id : 0);
    return true;
    SAI_FILTER_CATCH(true)
}

// --- 7. LaMa Neural Inpainting ---
FILTER_ITEM_SELECT::ITEM g_inp_mask_opts[] = {
    { L"Alpha Hole (1-Alpha)", 0 },
    { L"Prompt Box Region",    1 },
    { L"SmartFX Shared Matte", 2 },
    { nullptr,                 0 }
};

FILTER_ITEM_SELECT g_inp_mode  = { L"Mask Source", 0,    g_inp_mask_opts };
FILTER_ITEM_TRACK  g_inp_bx    = { L"Box Center X", 0.50, 0.0, 1.0, 0.01 };
FILTER_ITEM_TRACK  g_inp_by    = { L"Box Center Y", 0.50, 0.0, 1.0, 0.01 };
FILTER_ITEM_TRACK  g_inp_bw    = { L"Box Width",    0.25, 0.01, 1.0, 0.01 };
FILTER_ITEM_TRACK  g_inp_bh    = { L"Box Height",   0.25, 0.01, 1.0, 0.01 };
FILTER_ITEM_TRACK  g_inp_iters = { L"Refine Iters", 4.0,  1.0, 8.0, 1.0  };
FILTER_ITEM_FILE   g_inp_onnx  = { L"ONNX Model",   L"",  kOnnxFileFilter };

void* g_inp_items[] = {
    &g_inp_mode,
    &g_inp_bx,
    &g_inp_by,
    &g_inp_bw,
    &g_inp_bh,
    &g_inp_iters,
    &g_inp_onnx,
    nullptr
};

bool proc_video_inpaint(FILTER_PROC_VIDEO* video) {
    SAI_FILTER_TRY
    if (!g_cfg_enabled.load(std::memory_order_relaxed)) return true;
    if (!video || !video->get_image_texture2d || !g_gpu_engine) return true;
    ID3D11Texture2D* tex = video->get_image_texture2d();
    if (!tex) return true;

    AiCommand cmd{};
    cmd.op                   = AiOp::Inpaint;
    cmd.inpaint.mask_mode    = clamp_i(g_inp_mode.value, 0, 2);
    cmd.inpaint.box_x        = safe_finite_f(g_inp_bx.value, 0.50f);
    cmd.inpaint.box_y        = safe_finite_f(g_inp_by.value, 0.50f);
    cmd.inpaint.box_w        = safe_finite_f(g_inp_bw.value, 0.25f);
    cmd.inpaint.box_h        = safe_finite_f(g_inp_bh.value, 0.25f);
    cmd.inpaint.refine_iters = clamp_i(static_cast<int>(std::llround(safe_finite(g_inp_iters.value, 4.0))), 1, 8);
    if (g_inp_onnx.value && g_inp_onnx.value[0] != L'\0') {
        cmd.inpaint.onnx_path = g_inp_onnx.value;
    }

    int frame = (video->object) ? video->object->frame : 0;
    aul2box_bus::RenderScope render_scope(video, g_host_version.load(std::memory_order_relaxed));
    g_gpu_engine->execute_command(tex, frame, cmd, video->object ? video->object->effect_id : 0);
    return true;
    SAI_FILTER_CATCH(true)
}

} // namespace

FILTER_PLUGIN_TABLE g_filter_dispatch = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER,
    L"SmartFX::Dispatch",
    L"GfxCore",
    L"SmartFX Zero-Copy GPU AI Dispatch Bridge v1.0.0",
    g_disp_items,
    &proc_video_dispatch,
    nullptr,
    nullptr,
    nullptr
};

FILTER_PLUGIN_TABLE g_filter_anime4k = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER,
    L"SmartFX Anime4K-v4 SuperRes",
    L"GfxCore",
    L"SmartFX Anime4K-v4 CNN & 512px Overlap-Tile 4K/8K Hanning Super-Resolution (+ Zero-Copy DirectML) v1.0.0",
    g_a4k_items,
    &proc_video_anime4k,
    nullptr,
    nullptr,
    nullptr
};

FILTER_PLUGIN_TABLE g_filter_depth_relight = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER,
    L"SmartFX Depth & 3D Relight",
    L"GfxCore",
    L"SmartFX Monocular Depth + Temporal Anti-Flicker + Normals + 2.5D PBR Relighting (+ Zero-Copy DirectML) v1.0.0",
    g_dep_items,
    &proc_video_depth_relight,
    nullptr,
    nullptr,
    nullptr
};

FILTER_PLUGIN_TABLE g_filter_matting = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER,
    L"SmartFX Smart Matting",
    L"GfxCore",
    L"SmartFX RVM Recurrent / SAM2 Prompt / Color Guided Matting + Temporal Stabilization v1.0.0",
    g_mat_items,
    &proc_video_matting,
    nullptr,
    nullptr,
    nullptr
};

FILTER_PLUGIN_TABLE g_filter_denoise = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER,
    L"SmartFX Joint Denoise",
    L"GfxCore",
    L"SmartFX Edge-Preserving 3x3-Patch NLM + Joint Bilateral GPU Denoiser (+ Tiled DirectML) v1.0.0",
    g_den_items,
    &proc_video_denoise,
    nullptr,
    nullptr,
    nullptr
};

FILTER_PLUGIN_TABLE g_filter_frame_interp = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER,
    L"SmartFX RIFE Frame Interp",
    L"GfxCore",
    L"SmartFX Dual-Frame Optical-Flow Frame Interpolation (RIFE ONNX Zero-Copy DirectML + GPU Fallback) v1.0.0",
    g_rife_items,
    &proc_video_frame_interp,
    nullptr,
    nullptr,
    nullptr
};

FILTER_PLUGIN_TABLE g_filter_inpaint = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER,
    L"SmartFX LaMa Inpaint",
    L"GfxCore",
    L"SmartFX Dual Image+Mask Neural Inpainting (LaMa ONNX Zero-Copy DirectML + Multi-Scale GPU Diffusion) v1.0.0",
    g_inp_items,
    &proc_video_inpaint,
    nullptr,
    nullptr,
    nullptr
};

} // namespace sai
