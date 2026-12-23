#include "common_gfxcore.hpp"
#include "command_queue.hpp"
#include "gpu_engine.hpp"

// Zero-Copy HDR .auf2 Filters hosted inside GfxCore.aux2:
//  1. GfxCore::Dispatch       (Hidden Lua-to-GPU zero-copy dispatch bridge, FLAG_HIDEMENU gated >= 2011000)
//  2. GfxCore HDR Radiance GI (Flagship user-facing JFA + 2D Radiance Cascades GI filter)
//  3. GfxCore HDR Cinematic Post (Flagship user-facing Kawase Bloom + Cauchy Dispersion + AgX + 3D LUT)

namespace gfxcore {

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
    AU2_FILTER_TRY
    if (!video || !video->get_image_texture2d || !g_cmd_queue || !g_gpu_engine) {
        return true;
    }

    int32_t tok = parse_dispatch_token();
    if (tok <= 0) {
        return true;
    }

    GpuCommand cmd{};
    if (!g_cmd_queue->consume(tok, cmd)) {
        return true;
    }

    ID3D11Texture2D* tex = video->get_image_texture2d();
    if (!tex) {
        return true;
    }

    int frame = (video->object) ? video->object->frame : 0;
    g_gpu_engine->execute_command(tex, frame, cmd);
    return true;
    AU2_FILTER_CATCH(true)
}

FILTER_ITEM_TRACK g_rc_gi_intensity   = { L"GI Intensity",   1.25, 0.0, 8.0,  0.01 };
FILTER_ITEM_TRACK g_rc_emission_boost = { L"Emission Boost", 2.00, 0.0, 16.0, 0.05 };
FILTER_ITEM_TRACK g_rc_cascades       = { L"Cascades",       5.0,  2.0, 6.0,  1.0  };
FILTER_ITEM_TRACK g_rc_interval       = { L"Interval Base",  2.5,  0.5, 16.0, 0.1  };
FILTER_ITEM_TRACK g_rc_absorption     = { L"Absorption",     1.0,  0.0, 4.0,  0.05 };
FILTER_ITEM_TRACK g_rc_threshold      = { L"Threshold",      0.20, 0.0, 8.0,  0.01 };
FILTER_ITEM_COLOR g_rc_sky_color      = { L"Sky Ambient",    0x0A101C };
FILTER_ITEM_TRACK g_rc_sky_strength   = { L"Sky Strength",   0.15, 0.0, 4.0,  0.01 };

void* g_rc_items[] = {
    &g_rc_gi_intensity,
    &g_rc_emission_boost,
    &g_rc_cascades,
    &g_rc_interval,
    &g_rc_absorption,
    &g_rc_threshold,
    &g_rc_sky_color,
    &g_rc_sky_strength,
    nullptr
};

bool proc_video_radiance_gi(FILTER_PROC_VIDEO* video) {
    AU2_FILTER_TRY
    if (!video || !video->get_image_texture2d || !g_gpu_engine) return true;
    ID3D11Texture2D* tex = video->get_image_texture2d();
    if (!tex) return true;

    GpuCommand cmd{};
    cmd.op = GpuOp::RadianceCascades;
    cmd.rc.gi_intensity   = safe_finite_f(g_rc_gi_intensity.value, 1.25f);
    cmd.rc.emission_boost = safe_finite_f(g_rc_emission_boost.value, 2.0f);
    cmd.rc.num_cascades   = clamp_i(static_cast<int>(std::llround(safe_finite(g_rc_cascades.value, 5.0))), 2, 6);
    cmd.rc.interval_base  = safe_finite_f(g_rc_interval.value, 2.5f);
    cmd.rc.absorption     = safe_finite_f(g_rc_absorption.value, 1.0f);
    cmd.rc.luma_threshold = safe_finite_f(g_rc_threshold.value, 0.20f);
    cmd.rc.ambient_r      = static_cast<float>(g_rc_sky_color.value.r) / 255.0f;
    cmd.rc.ambient_g      = static_cast<float>(g_rc_sky_color.value.g) / 255.0f;
    cmd.rc.ambient_b      = static_cast<float>(g_rc_sky_color.value.b) / 255.0f;
    cmd.rc.sky_strength   = safe_finite_f(g_rc_sky_strength.value, 0.15f);

    int frame = (video->object) ? video->object->frame : 0;
    g_gpu_engine->execute_command(tex, frame, cmd);
    return true;
    AU2_FILTER_CATCH(true)
}

FILTER_ITEM_SELECT::ITEM g_post_tonemap_opts[] = {
    { L"Linear HDR (Off)",    0 },
    { L"AgX Default",         1 },
    { L"AgX Punchy",          2 },
    { L"Khronos PBR Neutral", 3 },
    { nullptr,                0 }
};

FILTER_ITEM_TRACK  g_post_bloom_int    = { L"Bloom Intensity", 0.65,  0.0,  4.0,  0.01  };
FILTER_ITEM_TRACK  g_post_bloom_thresh = { L"Bloom Threshold", 0.85,  0.0,  16.0, 0.05  };
FILTER_ITEM_TRACK  g_post_bloom_radius = { L"Bloom Radius",    1.00,  0.25, 4.0,  0.05  };
FILTER_ITEM_TRACK  g_post_dispersion   = { L"Dispersion",      0.008, 0.0,  0.1,  0.001 };
FILTER_ITEM_TRACK  g_post_exposure     = { L"Exposure (EV)",   0.00, -6.0,  6.0,  0.05  };
FILTER_ITEM_TRACK  g_post_contrast     = { L"Contrast",        1.00,  0.2,  2.5,  0.01  };
FILTER_ITEM_TRACK  g_post_saturation   = { L"Saturation",      1.00,  0.0,  2.5,  0.01  };
FILTER_ITEM_TRACK  g_post_vignette     = { L"Vignette",        0.15,  0.0,  1.5,  0.01  };
FILTER_ITEM_TRACK  g_post_grain        = { L"Film Grain",      0.02,  0.0,  0.5,  0.005 };
FILTER_ITEM_SELECT g_post_tonemap      = { L"Tonemap",         2,     g_post_tonemap_opts };
FILTER_ITEM_TRACK  g_post_lut_slot     = { L"LUT Slot",        0.0,   0.0,  15.0, 1.0   };
FILTER_ITEM_TRACK  g_post_lut_strength = { L"LUT Strength",    0.0,   0.0,  1.0,  0.01  };

void* g_post_items[] = {
    &g_post_bloom_int,
    &g_post_bloom_thresh,
    &g_post_bloom_radius,
    &g_post_dispersion,
    &g_post_exposure,
    &g_post_contrast,
    &g_post_saturation,
    &g_post_vignette,
    &g_post_grain,
    &g_post_tonemap,
    &g_post_lut_slot,
    &g_post_lut_strength,
    nullptr
};

bool proc_video_cinematic_post(FILTER_PROC_VIDEO* video) {
    AU2_FILTER_TRY
    if (!video || !video->get_image_texture2d || !g_gpu_engine) return true;
    ID3D11Texture2D* tex = video->get_image_texture2d();
    if (!tex) return true;

    GpuCommand cmd{};
    cmd.op = GpuOp::CinematicPost;
    cmd.cinematic.bloom.intensity    = safe_finite_f(g_post_bloom_int.value, 0.65f);
    cmd.cinematic.bloom.threshold    = safe_finite_f(g_post_bloom_thresh.value, 0.85f);
    cmd.cinematic.bloom.radius       = safe_finite_f(g_post_bloom_radius.value, 1.0f);
    cmd.cinematic.bloom.mip_levels   = 5;
    cmd.cinematic.bloom.scatter      = 0.72f;
    cmd.cinematic.bloom.soft_knee    = 0.50f;

    cmd.cinematic.post.dispersion    = safe_finite_f(g_post_dispersion.value, 0.008f);
    cmd.cinematic.post.exposure_ev   = safe_finite_f(g_post_exposure.value, 0.0f);
    cmd.cinematic.post.contrast      = safe_finite_f(g_post_contrast.value, 1.0f);
    cmd.cinematic.post.saturation    = safe_finite_f(g_post_saturation.value, 1.0f);
    cmd.cinematic.post.vignette      = safe_finite_f(g_post_vignette.value, 0.15f);
    cmd.cinematic.post.grain         = safe_finite_f(g_post_grain.value, 0.02f);
    cmd.cinematic.post.enable_agx    = clamp_i(g_post_tonemap.value, 0, 3);
    cmd.cinematic.post.halation      = 0.12f;
    cmd.cinematic.post.halation_tail = 0.55f;
    cmd.cinematic.post.lut_slot      = clamp_i(static_cast<int>(std::llround(safe_finite(g_post_lut_slot.value, 0.0))), 0, GpuEngine::kMaxLutSlots - 1);
    cmd.cinematic.post.lut_strength  = safe_finite_f(g_post_lut_strength.value, 0.0f);

    int frame = (video->object) ? video->object->frame : 0;
    g_gpu_engine->execute_command(tex, frame, cmd);
    return true;
    AU2_FILTER_CATCH(true)
}

}

FILTER_PLUGIN_TABLE g_filter_dispatch = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER, // FLAG_HIDEMENU OR'd in RegisterPlugin if host >= 2011000
    L"GfxCore::Dispatch",
    L"GfxCore",
    L"GfxCore Zero-Copy HDR GPU Dispatch Bridge v1.0.0",
    g_disp_items,
    &proc_video_dispatch,
    nullptr,
    nullptr,
    nullptr
};

FILTER_PLUGIN_TABLE g_filter_radiance_gi = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER,
    L"GfxCore HDR Radiance GI",
    L"GfxCore",
    L"GfxCore Zero-Copy 2D Radiance Cascades Global Illumination + JFA SDF v1.0.0",
    g_rc_items,
    &proc_video_radiance_gi,
    nullptr,
    nullptr,
    nullptr
};

FILTER_PLUGIN_TABLE g_filter_cinematic_post = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER,
    L"GfxCore HDR Cinematic Post",
    L"GfxCore",
    L"GfxCore Zero-Copy Kawase HDR Bloom + Cauchy Dispersion + AgX + 3D Tetrahedral LUT v1.0.0",
    g_post_items,
    &proc_video_cinematic_post,
    nullptr,
    nullptr,
    nullptr
};

}
