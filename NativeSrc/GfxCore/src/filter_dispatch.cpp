#include "common_gfxcore.hpp"
#include "../../PublicSDK/rgb_item.hpp"
#include "../../PublicSDK/aul2_dispatch.hpp"
#include "../../PublicSDK/automatic_output.hpp"
#include "../../PublicSDK/aul2box_bus.hpp"
#include "command_queue.hpp"
#include "gpu_engine.hpp"
#include "builtin_image.hpp"
#include "builtin_geometry.hpp"
#include "render_plan.hpp"
#include "../../PublicSDK/gfxcore_render.hpp"
#include <cstdint>
#include <cwchar>

// Zero-Copy HDR .auf2 Filters hosted inside GfxCore.aux2:
//  1. GfxCore::Dispatch          (Hidden Lua-to-GPU zero-copy dispatch bridge, FLAG_HIDEMENU gated >= 2011000)
//  2. GfxCore HDR Radiance GI    (Flagship user-facing JFA + 2D Radiance Cascades GI filter, up to 8 cascades)
//  3. GfxCore HDR Cinematic Post (Flagship Kawase Bloom + Customizable Film Halation + Complete Film Stock Emulation + AgX + 3D LUT)

namespace gfxcore {
bool draw_script_polys(FILTER_PROC_VIDEO*,const GpuCommand&);

namespace {

FILTER_ITEM_TRACK  g_disp_token     = { L"token",     0.0, 0.0, 2147483647.0, 1.0 };
FILTER_ITEM_STRING g_disp_token_str = { L"token_str", L"" };
void* g_disp_items[] = { &g_disp_token, &g_disp_token_str, nullptr };

int32_t parse_dispatch_token(const wchar_t* text) noexcept {
    if (text && *text) {
        // A normal final GPU command is token@effect_id. The registered
        // dispatch adapter owns its final presentation and receipt.
        uint32_t token=0;
        int64_t owner=0;
        if (aul2box::read_final_owner(text,token,owner)) return static_cast<int32_t>(token);
        wchar_t* endp = nullptr;
        long long parsed = std::wcstoll(text, &endp, 0);
        if (endp != text && !*endp && parsed > 0 && parsed <= 0x7FFFFFFFLL) {
            return static_cast<int32_t>(parsed);
        }
        // A malformed string command must never consume a stale track token.
        return 0;
    }
    double v = safe_finite(g_disp_token.value, 0.0);
    if (v >= 1.0 && v <= 2147483647.0) {
        return static_cast<int32_t>(std::llround(v));
    }
    return 0;
}

int64_t parse_present_id(const wchar_t* text) noexcept {
    if (*text<L'1' || *text>L'9') return 0;
    int64_t id=0;
    for (; *text; ++text) {
        if (*text<L'0' || *text>L'9') return 0;
        const int digit=*text-L'0';
        if (id>(INT64_MAX-digit)/10) return 0;
        id=id*10+digit;
    }
    return id;
}

bool finish_script_output(FILTER_PROC_VIDEO* video,int64_t effect_id) {
    if (!effect_id || !video->set_image_data ||
        g_host_version.load(std::memory_order_relaxed)<2011800) return true;
    // Both entry points use the same final-effect ownership checks. The
    // running callback already owns the provider module for this call.
    auto* api=GfxCore_GetRenderAPI(1,sizeof(GfxCoreRenderAPIv1));
    if (api) {
        if (!api->finish_script || !api->finish_script(video,effect_id)) return true;
    } else {
        using Finish = bool (*)(FILTER_PROC_VIDEO*,int64_t) noexcept;
        auto finish=aul2box_bus::resolve_symbol<Finish>(
            aul2box_bus::kModMesh3D,"Mesh3D_FinishScriptV1");
        if (!finish || finish(video,effect_id)) return true;
    }
    // A nested obj.effect can return to the caller's draw. Suppress the
    // duplicate only after the final draw was accepted.
    const PIXEL_RGBA empty{};
    video->set_image_data(&empty,1,1);
    return false;
}

bool proc_video_dispatch(FILTER_PROC_VIDEO* video) {
    AU2_FILTER_TRY
    if (!video) return true;
    const wchar_t* text=g_disp_token_str.value;
    const bool enabled = g_gfxcore_enabled.load(std::memory_order_relaxed);
    if (text && !std::wcsncmp(text,L"plan1:",6))
        return enabled ? plan::execute(video,text+6) : true;
    constexpr wchar_t prefix[]=L"present@";
    constexpr size_t prefix_len=sizeof(prefix)/sizeof(*prefix)-1;
    if (text && std::wcsncmp(text,prefix,prefix_len)==0)
        return enabled ? finish_script_output(video,parse_present_id(text+prefix_len)) : true;

    int32_t tok = parse_dispatch_token(text);
    if (tok <= 0) {
        return true;
    }
    aul2_dispatch::Receipt receipt(tok);

    if (!enabled) {
        if (g_cmd_queue) {
            GpuCommand discarded{};
            g_cmd_queue->consume(tok, discarded);
        }
        receipt.status = aul2_dispatch::unavailable;
        return true;
    }
    if (!video->get_image_texture2d || !g_cmd_queue || !g_gpu_engine) {
        receipt.status = aul2_dispatch::unavailable;
        return true;
    }

    GpuCommand cmd{};
    if (!g_cmd_queue->consume(tok, cmd)) {
        receipt.status = aul2_dispatch::unavailable;
        return true;
    }

    if (cmd.op==GpuOp::ScriptDraw) {
        // A script can issue many draws with the same source. Keep it intact
        // and only set draw_state in Lua on a matching successful receipt.
        if (!video->param || !video->object || video->object->is_filter_object() ||
            video->object->effect_layer!=video->object->layer ||
            g_host_version.load(std::memory_order_relaxed)<2011800) return true;
        const auto& a=cmd.draw;
        auto v=*video;
        auto m=*video->param;
        v.param=&m;
        m.x+=a.x; m.y+=a.y; m.z+=a.z;
        m.rx+=a.rx; m.ry+=a.ry; m.rz+=a.rz;
        m.sx*=a.zoom; m.sy*=a.zoom; m.sz*=a.zoom;
        m.alpha*=a.alpha;
        if (draw_script_polys(&v,cmd)) receipt.complete(true);
        return true;
    }
    if (cmd.op==GpuOp::Canvas) {
        if (g_gpu_engine->resize_canvas(video,cmd)) receipt.complete(true);
        return true;
    }
    if (cmd.op==GpuOp::Blur || cmd.op==GpuOp::BlurFixed || cmd.op==GpuOp::LensBlur) {
        if (g_gpu_engine->blur_image(video,cmd.border_x,cmd.border_y,cmd.op)) receipt.complete(true);
        return true;
    }
    if (cmd.op==GpuOp::Geometry) {
        if (dispatch_geometry(*g_gpu_engine,video,cmd)) receipt.complete(true);
        return true;
    }
    if (cmd.op==GpuOp::Mosaic || cmd.op==GpuOp::ChannelShift ||
        cmd.op==GpuOp::DirectionalBlur || cmd.op==GpuOp::RadialBlur) {
        if (dispatch_pattern(*g_gpu_engine,video,cmd)) receipt.complete(true);
        return true;
    }

    if (cmd.op==GpuOp::ScriptShader) {
        // All results remain private until the last copy. A rejected pass
        // can still execute through Script2 with the original input.
        if (cmd.shader && g_gpu_engine->execute_script(video,*cmd.shader)) {
            receipt.complete(true);
            // Only an explicitly final object pass may present. No extra
            // obj.effect invocation and no change to the project's effects.
            return finish_script_output(video,cmd.shader->final_effect);
        }
        return true;
    }

    if (cmd.op==GpuOp::SpriteBatch || cmd.op==GpuOp::HostSpriteBatch) {
        if (g_host_version.load(std::memory_order_relaxed)<2011500 ||
            bool(cmd.colors)==bool(cmd.quads)) return true;
        if (cmd.draw.owner) {
            if (draw_script_polys(video,cmd)) {
                sprite_draws.fetch_add(1,std::memory_order_relaxed);
                receipt.complete(true);
            } else sprite_fallbacks.fetch_add(1,std::memory_order_relaxed);
            return true; // Only Lua may retry the original framebuffer draw.
        }
        if (cmd.op==GpuOp::SpriteBatch && g_gpu_engine->draw_sprites(video,cmd)) {
            sprite_draws.fetch_add(1,std::memory_order_relaxed);
            receipt.complete(true);
            return true;
        }
        if (cmd.image || cmd.sprite_blend || cmd.sprite_sampler || cmd.sprite_cull) return true; // No write: retry the original Script2 draw once.
        sprite_fallbacks.fetch_add(1,std::memory_order_relaxed);
        if (!video->draw_poly_to_resource) return true;
        const auto draw=video->draw_poly_to_resource;
        if (cmd.colors) {
            const auto type=cmd.triangles ? VERTEX_TYPE::TRIANGLE_COLOR : VERTEX_TYPE::QUAD_COLOR;
            if (draw(L"tempbuffer",type,cmd.colors->data(),int(cmd.colors->size()),nullptr))
                receipt.complete(true);
        } else {
            const auto type=cmd.triangles ? VERTEX_TYPE::TRIANGLE_TEXTURE : VERTEX_TYPE::QUAD_TEXTURE;
            if (draw(L"tempbuffer",type,cmd.quads->data(),int(cmd.quads->size()),L"object"))
                receipt.complete(true);
        }
        return true;
    }
    if (cmd.op==GpuOp::TileBatch) {
        if (!cmd.quads || cmd.quads->empty() || g_host_version.load(std::memory_order_relaxed)<2011500) return true;
        const int n=static_cast<int>(cmd.quads->size());
        const auto type=VERTEX_TYPE::QUAD_TEXTURE;
        if (!video->draw_poly || (video->object && video->object->is_filter_object())) return true;
        if (!video->draw_poly(type,cmd.quads->data(),n,L"object")) return true;
        receipt.complete(true);
        if (video->set_default_anchor && video->object)
            video->set_default_anchor(video->object->width,video->object->height);
        // The script suppresses its normal object output once the batch is drawn.
        return false;
    }

    ID3D11Texture2D* tex = video->get_image_texture2d();
    if (!tex) {
        return true;
    }

    int frame = (video->object) ? video->object->frame : 0;
    receipt.status = aul2_dispatch::failed;
    const bool rendered=g_gpu_engine->execute_command(tex, frame, cmd);
    // A missing AudioKit, busy context or exhausted scratch pool leaves
    // the input untouched. Let the script use its own pixel shader.
    if (!rendered && cmd.op==GpuOp::Spectrum) receipt.status=aul2_dispatch::unavailable;
    else receipt.complete(rendered);
    return true;
    AU2_FILTER_CATCH(true)
}

FILTER_ITEM_TRACK g_rc_gi_intensity   = { L"GI Intensity",   1.25, 0.0, 8.0,  0.01 };
FILTER_ITEM_TRACK g_rc_emission_boost = { L"Emission Boost", 2.00, 0.0, 16.0, 0.05 };
FILTER_ITEM_TRACK g_rc_cascades       = { L"Cascades",       6.0,  2.0, 8.0,  1.0  };
FILTER_ITEM_TRACK g_rc_interval       = { L"Interval Base",  2.5,  0.5, 16.0, 0.1  };
FILTER_ITEM_TRACK g_rc_absorption     = { L"Absorption",     1.0,  0.0, 4.0,  0.05 };
FILTER_ITEM_TRACK g_rc_threshold      = { L"Threshold",      0.20, 0.0, 8.0,  0.01 };
aul2box::RgbItem g_rc_sky_color      = { L"Sky Ambient",    0x0A101C };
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
    if (!g_gfxcore_enabled.load(std::memory_order_relaxed)) return true;
    if (!video || !video->get_image_texture2d || !g_gpu_engine) return true;
    ID3D11Texture2D* tex = video->get_image_texture2d();
    if (!tex) return true;

    GpuCommand cmd{};
    cmd.op = GpuOp::RadianceCascades;
    cmd.rc.gi_intensity   = safe_finite_f(g_rc_gi_intensity.value, 1.25f);
    cmd.rc.emission_boost = safe_finite_f(g_rc_emission_boost.value, 2.0f);
    cmd.rc.num_cascades   = clamp_i(static_cast<int>(std::llround(safe_finite(g_rc_cascades.value, 6.0))), 2, 8);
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

FILTER_ITEM_SELECT::ITEM g_post_film_stock_opts[] = {
    { L"Off (Digital Clean)",      0 },
    { L"Kodak 2383 Cinema Print",  1 },
    { L"Fuji 3513 Cinema Print",   2 },
    { L"Classic 35mm Neutral",     3 },
    { nullptr,                     0 }
};

FILTER_ITEM_TRACK  g_post_bloom_int     = { L"Bloom Intensity",    0.65,  0.0,  4.0,  0.01  };
FILTER_ITEM_TRACK  g_post_bloom_thresh  = { L"Bloom Threshold",    0.85,  0.0,  16.0, 0.05  };
FILTER_ITEM_TRACK  g_post_bloom_radius  = { L"Bloom Radius",       1.00,  0.25, 4.0,  0.05  };
FILTER_ITEM_TRACK  g_post_hal_strength  = { L"Halation Strength",  0.15,  0.0,  2.0,  0.01  };
FILTER_ITEM_TRACK  g_post_hal_thresh    = { L"Halation Threshold", 0.85,  0.0,  16.0, 0.05  };
FILTER_ITEM_TRACK  g_post_hal_radius    = { L"Halation Radius",    1.20,  0.25, 4.0,  0.05  };
aul2box::RgbItem  g_post_hal_tint      = { L"Halation Tint",      0xFF5C08                 };
FILTER_ITEM_SELECT g_post_film_stock    = { L"Film Stock",         1,     g_post_film_stock_opts };
FILTER_ITEM_TRACK  g_post_gate_weave    = { L"Gate Weave",         0.04,  0.0,  1.0,  0.01  };
FILTER_ITEM_TRACK  g_post_dispersion    = { L"Dispersion",         0.008, 0.0,  0.1,  0.001 };
FILTER_ITEM_TRACK  g_post_exposure      = { L"Exposure (EV)",      0.00, -6.0,  6.0,  0.05  };
FILTER_ITEM_TRACK  g_post_contrast      = { L"Contrast",           1.00,  0.2,  2.5,  0.01  };
FILTER_ITEM_TRACK  g_post_saturation    = { L"Saturation",         1.00,  0.0,  2.5,  0.01  };
FILTER_ITEM_TRACK  g_post_vignette      = { L"Vignette",           0.15,  0.0,  1.5,  0.01  };
FILTER_ITEM_TRACK  g_post_grain         = { L"Film Grain",         0.02,  0.0,  0.5,  0.005 };
FILTER_ITEM_SELECT g_post_tonemap       = { L"Tonemap",            2,     g_post_tonemap_opts };
FILTER_ITEM_TRACK  g_post_lut_slot      = { L"LUT Slot",           0.0,   0.0,  15.0, 1.0   };
FILTER_ITEM_TRACK  g_post_lut_strength  = { L"LUT Strength",       0.0,   0.0,  1.0,  0.01  };

void* g_post_items[] = {
    &g_post_bloom_int,
    &g_post_bloom_thresh,
    &g_post_bloom_radius,
    &g_post_hal_strength,
    &g_post_hal_thresh,
    &g_post_hal_radius,
    &g_post_hal_tint,
    &g_post_film_stock,
    &g_post_gate_weave,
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
    if (!g_gfxcore_enabled.load(std::memory_order_relaxed)) return true;
    if (!video || !video->get_image_texture2d || !g_gpu_engine) return true;
    ID3D11Texture2D* tex = video->get_image_texture2d();
    if (!tex) return true;

    GpuCommand cmd{};
    cmd.op = GpuOp::CinematicPost;
    cmd.cinematic.bloom.intensity        = safe_finite_f(g_post_bloom_int.value, 0.65f);
    cmd.cinematic.bloom.threshold        = safe_finite_f(g_post_bloom_thresh.value, 0.85f);
    cmd.cinematic.bloom.radius           = safe_finite_f(g_post_bloom_radius.value, 1.0f);
    cmd.cinematic.bloom.mip_levels       = 5;
    cmd.cinematic.bloom.scatter          = 0.72f;
    cmd.cinematic.bloom.soft_knee        = 0.50f;

    cmd.cinematic.post.dispersion         = safe_finite_f(g_post_dispersion.value, 0.008f);
    cmd.cinematic.post.exposure_ev        = safe_finite_f(g_post_exposure.value, 0.0f);
    cmd.cinematic.post.contrast           = safe_finite_f(g_post_contrast.value, 1.0f);
    cmd.cinematic.post.saturation         = safe_finite_f(g_post_saturation.value, 1.0f);
    cmd.cinematic.post.vignette           = safe_finite_f(g_post_vignette.value, 0.15f);
    cmd.cinematic.post.grain              = safe_finite_f(g_post_grain.value, 0.02f);
    cmd.cinematic.post.enable_agx         = clamp_i(g_post_tonemap.value, 0, 3);
    cmd.cinematic.post.halation           = clamp_f(safe_finite_f(g_post_hal_strength.value, 0.15f), 0.0f, 4.0f);
    cmd.cinematic.post.halation_tail      = 0.55f;
    cmd.cinematic.post.halation_threshold = clamp_f(safe_finite_f(g_post_hal_thresh.value, 0.85f), 0.0f, 16.0f);
    cmd.cinematic.post.halation_radius    = clamp_f(safe_finite_f(g_post_hal_radius.value, 1.20f), 0.25f, 4.0f);
    cmd.cinematic.post.halation_tint_r    = static_cast<float>(g_post_hal_tint.value.r) / 255.0f;
    cmd.cinematic.post.halation_tint_g    = static_cast<float>(g_post_hal_tint.value.g) / 255.0f;
    cmd.cinematic.post.halation_tint_b    = static_cast<float>(g_post_hal_tint.value.b) / 255.0f;
    cmd.cinematic.post.film_stock         = clamp_i(g_post_film_stock.value, 0, 3);
    cmd.cinematic.post.gate_weave         = clamp_f(safe_finite_f(g_post_gate_weave.value, 0.04f), 0.0f, 1.0f);
    cmd.cinematic.post.lut_slot           = clamp_i(static_cast<int>(std::llround(safe_finite(g_post_lut_slot.value, 0.0))), 0, GpuEngine::kMaxLutSlots - 1);
    cmd.cinematic.post.lut_strength       = safe_finite_f(g_post_lut_strength.value, 0.0f);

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
    L"GfxCore Zero-Copy 8-Cascade 2D Radiance Cascades Global Illumination + Fast Exterior JFA SDF v1.0.0",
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
    L"GfxCore Zero-Copy Kawase HDR Bloom + Film Halation + Cinema Film Stock Emulation + AgX + 3D LUT v1.0.0",
    g_post_items,
    &proc_video_cinematic_post,
    nullptr,
    nullptr,
    nullptr
};

}
