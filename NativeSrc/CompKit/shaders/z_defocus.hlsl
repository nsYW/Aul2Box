// CompKit.aux2 - Multi-Layer Depth-Peel Z-Defocus Bokeh w/ Tile CoC Dilation & Cat's-Eye Optical Vignetting (cs_5_0)
//   cs_zdefocus_coc        : Computes (depth, signed_coc) from Mesh3D/SmartFX/Luma/Radial depth
//   cs_zdefocus_tile_coc   : 8x8 LDS tile reduction for exact near-field CoC & depth bounds (no missed thin foreground!)
//   cs_zdefocus_dilate_coc : Multi-scale gapless tile dilation covering full 48px max_coc
//   cs_zdefocus_bokeh      : Separated Far-Field occlusion-weighted gather + Near-Field area-conserving premul gather

#include "compkit_common.hlsli"
#include "../../PublicSDK/aul2_frontier_common.hlsli"

cbuffer CBZDefocus : register(b0) {
    uint  g_width;
    uint  g_height;
    uint  g_depth_mode;
    uint  g_invert_depth;
    float g_focal_depth;
    float g_aperture;
    float g_max_coc;
    float g_blades;
    float g_blade_rot;
    float g_highlight_boost;
    float g_depth_scale;
    uint  g_viz_mode;
    float g_catseye_strength;
    float g_barrel_ratio;
    uint  g_frame_idx;
    uint  g_has_stbn;
    uint  g_tile_w;
    uint  g_tile_h;
    uint  g_dilate_stride;
    uint  g_pad0;
};

Texture2D<float4>   g_src_color    : register(t0);
Texture2D<float4>   g_depth_or_coc : register(t1);
Texture3D<float>    g_stbn_tex     : register(t2);
Texture2D<float4>   g_tile_in      : register(t3);
SamplerState        g_samp_lin     : register(s0);

RWTexture2D<float2> g_out_coc      : register(u0);
RWTexture2D<float4> g_out_color    : register(u1);
RWTexture2D<float4> g_tile_out     : register(u2);

[numthreads(16, 16, 1)]
void cs_zdefocus_coc(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_width || gid.y >= g_height) return;

    float2 dims   = max(float2((float)g_width, (float)g_height), float2(1.0, 1.0));
    float2 uv     = (float2(gid.xy) + 0.5) / dims;
    float  aspect = dims.x / dims.y;

    float depth = 0.5;
    if (g_depth_mode == 1u) {
        float raw_d = max(au2_sanitize_scalar(g_depth_or_coc.SampleLevel(g_samp_lin, uv, 0.0).r), 0.0);
        float piv   = max(g_depth_scale, 0.5);
        depth = saturate(raw_d / (raw_d + piv));
    } else if (g_depth_mode == 2u) {
        // SmartFX encoding 2 publishes reversed normalized depth (1=near, 0=far);
        // normalize to canonical (0=near, 1=far) before applying optional user invert_depth.
        depth = 1.0 - saturate(au2_sanitize_scalar(g_depth_or_coc.SampleLevel(g_samp_lin, uv, 0.0).r));
    } else if (g_depth_mode == 3u) {
        float4 c = au2_sanitize_hdr_color(g_src_color.Load(int3((int)gid.x, (int)gid.y, 0)));
        float  y = au2_luma(c.rgb);
        depth = saturate(y / (1.0 + 0.35 * y));
    } else {
        float2 d = (uv - 0.5) * float2(min(aspect, 1.5), 1.0);
        depth = saturate(length(d) * 1.41421356);
    }

    if (g_invert_depth != 0u) {
        depth = 1.0 - depth;
    }

    float max_r      = clamp(g_max_coc, 0.5, 48.0);
    float signed_coc = clamp((depth - g_focal_depth) * g_aperture * max_r * 2.0, -max_r, max_r);

    g_out_coc[gid.xy] = au2_sanitize_vec2(float2(depth, signed_coc));
}

// 8x8 tile reduction:
//   x = max near-field CoC magnitude (max(-signed_coc, 0))
//   y = min depth of near-field pixels (1.0 if none)
//   z = max absolute CoC in tile
//   w = min depth in tile
groupshared float4 s_coc[64];

[numthreads(8, 8, 1)]
void cs_zdefocus_tile_coc(uint3 gid : SV_DispatchThreadID, uint3 gtid : SV_GroupThreadID, uint3 grpid : SV_GroupID) {
    uint tid = gtid.y * 8u + gtid.x;
    float4 val = float4(0.0, 1.0, 0.0, 1.0);

    if (gid.x < g_width && gid.y < g_height) {
        float2 dc   = au2_sanitize_vec2(g_depth_or_coc.Load(int3((int)gid.x, (int)gid.y, 0)).xy);
        float  d    = saturate(dc.x);
        float  sc   = dc.y;
        float  near_c = max(-sc, 0.0);
        float  near_d = (sc < -0.25) ? d : 1.0;
        val = float4(near_c, near_d, abs(sc), d);
    }

    s_coc[tid] = val;
    GroupMemoryBarrierWithGroupSync();

    [unroll]
    for (uint stride = 32u; stride > 0u; stride >>= 1u) {
        if (tid < stride) {
            float4 a = s_coc[tid];
            float4 b = s_coc[tid + stride];
            s_coc[tid] = float4(
                max(a.x, b.x),
                min(a.y, b.y),
                max(a.z, b.z),
                min(a.w, b.w)
            );
        }
        GroupMemoryBarrierWithGroupSync();
    }

    if (tid == 0u && grpid.x < g_tile_w && grpid.y < g_tile_h) {
        g_tile_out[grpid.xy] = s_coc[0];
    }
}

[numthreads(16, 16, 1)]
void cs_zdefocus_dilate_coc(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_tile_w || gid.y >= g_tile_h) return;

    int tx   = (int)gid.x;
    int ty   = (int)gid.y;
    int maxx = max((int)g_tile_w - 1, 0);
    int maxy = max((int)g_tile_h - 1, 0);
    int st   = (int)max(g_dilate_stride, 1u);

    float4 best = au2_sanitize_hdr(g_tile_in.Load(int3(tx, ty, 0)));

    [unroll]
    for (int dy = -1; dy <= 1; ++dy) {
        [unroll]
        for (int dx = -1; dx <= 1; ++dx) {
            if (dx == 0 && dy == 0) continue;
            int sx = clamp(tx + dx * st, 0, maxx);
            int sy = clamp(ty + dy * st, 0, maxy);
            float4 n = au2_sanitize_hdr(g_tile_in.Load(int3(sx, sy, 0)));
            best.x = max(best.x, n.x);
            best.y = min(best.y, n.y);
            best.z = max(best.z, n.z);
            best.w = min(best.w, n.w);
        }
    }

    g_tile_out[gid.xy] = best;
}

float2 shape_bokeh_polygon(float r, float theta, float blades, float rot) {
    float2 dir = float2(cos(theta), sin(theta));
    if (blades < 3.0) {
        return dir * r;
    }
    float ang    = theta + rot;
    float sec    = SCOMP_TWO_PI / blades;
    float k      = floor(ang / sec);
    float loc    = ang - k * sec - 0.5 * sec;
    float poly_r = cos(0.5 * sec) / max(cos(loc), 0.2);
    return dir * (r * poly_r);
}

[numthreads(16, 16, 1)]
void cs_zdefocus_bokeh(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_width || gid.y >= g_height) return;

    float2 dims    = max(float2((float)g_width, (float)g_height), float2(1.0, 1.0));
    float2 inv_dim = 1.0 / dims;
    float2 p_c     = float2(gid.xy) + 0.5;
    int    cx      = (int)gid.x;
    int    cy      = (int)gid.y;

    float4 c_center = au2_sanitize_hdr_color(g_src_color.Load(int3(cx, cy, 0)));
    float2 dc_c     = au2_sanitize_vec2(g_depth_or_coc.Load(int3(cx, cy, 0)).xy);
    float  depth_c  = saturate(dc_c.x);
    float  coc_c    = dc_c.y;
    float  abs_c    = abs(coc_c);
    float  max_r    = clamp(g_max_coc, 0.5, 48.0);

    if (g_viz_mode == 1u) {
        g_out_color[gid.xy] = float4(depth_c, depth_c, depth_c, 1.0);
        return;
    }
    if (g_viz_mode == 2u) {
        float nr = saturate(-coc_c / max_r);
        float fr = saturate( coc_c / max_r);
        float fc = saturate(1.0 - abs_c * 0.5);
        g_out_color[gid.xy] = float4(fr, fc, nr, 1.0);
        return;
    }

    int    tx = clamp((int)(gid.x >> 3u), 0, max((int)g_tile_w - 1, 0));
    int    ty = clamp((int)(gid.y >> 3u), 0, max((int)g_tile_h - 1, 0));
    float4 tile_dc = au2_sanitize_hdr(g_tile_in.Load(int3(tx, ty, 0)));

    float near_r   = max(tile_dc.x, max(-coc_c, 0.0));
    float far_r    = max(coc_c, 0.0);
    float gather_r = max(near_r, abs_c);

    if (gather_r < 0.4) {
        g_out_color[gid.xy] = c_center;
        return;
    }

    static const uint  kTaps        = 48u;
    static const float kGoldenAngle = 2.399963229728653;

    float ign_ang = au2_stbn_or_ign(g_stbn_tex, g_has_stbn, gid.xy, g_frame_idx) * SCOMP_TWO_PI;
    float blades  = (g_blades >= 3.0) ? clamp(round(g_blades), 3.0, 12.0) : 0.0;
    float h_boost = clamp(g_highlight_boost, 0.0, 4.0);

    // Mechanical Optical Vignetting (Cat's-Eye Clipped-Circle Bokeh)
    float  aspect    = dims.x / max(dims.y, 1.0f);
    float2 uv_c      = p_c * inv_dim;
    float2 field_vec = (uv_c - 0.5f) * float2(aspect, 1.0f);
    float  cat_str   = clamp(g_catseye_strength, 0.0f, 2.5f);
    float  barrel_r  = clamp(g_barrel_ratio, 0.75f, 1.6f);

    // ---- Layer 1: Far-Field (Background + In-Focus) Occlusion-Weighted Gather ----
    float4 bg_col = c_center;
    if (far_r >= 0.4) {
        float  cat_r2  = far_r * barrel_r;
        float2 cat_off = field_vec * (cat_str * far_r);
        float  cat_len = length(cat_off);
        float  cat_max = max(far_r + cat_r2 - 0.25f * far_r, 0.5f);
        if (cat_len > cat_max) cat_off *= (cat_max / max(cat_len, 1e-5f));

        float  w_c0   = 1.0 / max(far_r * far_r, 1.0);
        float4 bg_acc = c_center * w_c0;
        float  bg_w   = w_c0;

        for (uint i = 0u; i < kTaps; ++i) {
            float  r_norm = sqrt(((float)i + 0.5) / (float)kTaps);
            float  theta  = (float)i * kGoldenAngle + ign_ang;
            float2 off_px = shape_bokeh_polygon(r_norm * far_r, theta, blades, g_blade_rot);
            float  cat_m  = (cat_str > 1e-4f)
                ? (1.0f - smoothstep(cat_r2 - 0.75f, cat_r2 + 0.75f, length(off_px - cat_off)))
                : 1.0f;
            float  dist   = length(off_px);
            float2 s_uv   = (p_c + off_px) * inv_dim;

            float4 c_s  = au2_sanitize_hdr_color(g_src_color.SampleLevel(g_samp_lin, s_uv, 0.0));
            float2 dc_s = au2_sanitize_vec2(g_depth_or_coc.SampleLevel(g_samp_lin, s_uv, 0.0).xy);
            float  d_s  = saturate(dc_s.x);
            float  sc_s = dc_s.y;

            // Depth-peel occlusion test: strictly exclude foreground occluders from far-field gather
            // so crisp/near foreground NEVER bleeds dark/bright halos into blurred background!
            float depth_ok = smoothstep(depth_c - 0.025, depth_c - 0.004, d_s) * step(-0.25, sc_s);
            float eff_r    = max(sc_s, 0.0);
            float reach    = smoothstep(min(eff_r, far_r) + 0.75, min(eff_r, far_r) - 0.75, dist);
            float area_w   = 1.0 / max(eff_r * eff_r, 1.0);
            float lum_s    = au2_luma(c_s.rgb);
            float w_hi     = 1.0 + h_boost * saturate((lum_s - 0.75) * 1.5);

            float w = depth_ok * reach * area_w * cat_m * w_hi;
            bg_acc += c_s * w;
            bg_w   += w;
        }
        bg_col = (bg_w > 1e-6) ? (bg_acc / bg_w) : c_center;
    }

    // ---- Layer 2: Near-Field (Foreground) Area-Conserving Premultiplied Gather ----
    float4 out_c = bg_col;
    if (near_r >= 0.4) {
        float  cat_r2  = near_r * barrel_r;
        float2 cat_off = field_vec * (-cat_str * near_r);
        float  cat_len = length(cat_off);
        float  cat_max = max(near_r + cat_r2 - 0.25f * near_r, 0.5f);
        if (cat_len > cat_max) cat_off *= (cat_max / max(cat_len, 1e-5f));

        float4 fg_acc      = float4(0.0, 0.0, 0.0, 0.0);
        float  fg_w_col    = 0.0;
        float  fg_cov_acc  = 0.0;
        float  cat_norm    = 0.0;
        float  near_r2     = max(near_r * near_r, 1.0);

        for (uint i = 0u; i < kTaps; ++i) {
            float  r_norm = sqrt(((float)i + 0.5) / (float)kTaps);
            float  theta  = (float)i * kGoldenAngle + ign_ang + 0.5;
            float2 off_px = shape_bokeh_polygon(r_norm * near_r, theta, blades, g_blade_rot);
            float  cat_m  = (cat_str > 1e-4f)
                ? (1.0f - smoothstep(cat_r2 - 0.75f, cat_r2 + 0.75f, length(off_px - cat_off)))
                : 1.0f;
            cat_norm += cat_m;
            float  dist   = length(off_px);
            float2 s_uv   = (p_c + off_px) * inv_dim;

            float4 c_s  = au2_sanitize_hdr_color(g_src_color.SampleLevel(g_samp_lin, s_uv, 0.0));
            float2 dc_s = au2_sanitize_vec2(g_depth_or_coc.SampleLevel(g_samp_lin, s_uv, 0.0).xy);
            float  sc_s = dc_s.y;

            if (sc_s < -0.35) {
                float abs_s   = -sc_s;
                float in_disc = smoothstep(abs_s + 0.75, abs_s - 0.75, dist) * cat_m;
                // Area-conserving normalization: a solid near-field object of radius abs_s integrates
                // to exact coverage 1.0 inside its interior and silky 0.5 across its silhouette edge!
                float area_norm = clamp(near_r2 / max(abs_s * abs_s, 1.0), 1.0, 16.0);
                float cov_tap   = in_disc * area_norm;

                float lum_s = au2_luma(c_s.rgb);
                float w_hi  = 1.0 + h_boost * saturate((lum_s - 0.75) * 1.5);

                fg_cov_acc += cov_tap;
                fg_acc     += c_s * (cov_tap * w_hi);
                fg_w_col   += cov_tap * w_hi;
            }
        }

        float fg_alpha = saturate(fg_cov_acc / max(cat_norm, 1.0));
        if (fg_w_col > 1e-5 && fg_alpha > 1e-4) {
            float4 fg_col = fg_acc / fg_w_col;
            out_c = lerp(bg_col, fg_col, fg_alpha);
        }
    }

    g_out_color[gid.xy] = au2_sanitize_hdr_color(out_c);
}
