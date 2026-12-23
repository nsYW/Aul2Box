// CompKit.aux2 - IBK Pro Chroma Keyer w/ Luminance-Preserving Oklab Despill & Background Light-Wrap (cs_5_0)
// Entry points:
//   cs_ibk_matte       : Screen-color model (Green/Blue/Custom) + local screen-luminance normalization
//                        + Dual Core/Edge Matte + Oklab luminance-preserving spill suppression
//   cs_ibk_refine_wrap : Edge choke/erode + Gaussian edge softness + Background Light-Wrap + Status/Matte debug view

#include "compkit_common.hlsli"

cbuffer CBIbkKeyer : register(b0) {
    uint  g_width;
    uint  g_height;
    uint  g_screen_type;
    uint  g_view_mode;
    float g_screen_r;
    float g_screen_g;
    float g_screen_b;
    float g_screen_balance;
    float g_screen_gain;
    float g_clip_black;
    float g_clip_white;
    float g_edge_softness;
    float g_despill;
    float g_choke;
    float g_light_wrap;
    float g_wrap_radius;
    float g_wrap_r;
    float g_wrap_g;
    float g_wrap_b;
    float g_pad0;
};

Texture2D<float4>   g_src_tex : register(t0);
RWTexture2D<float4> g_dst_tex : register(u0);

[numthreads(16, 16, 1)]
void cs_ibk_matte(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_width || gid.y >= g_height) return;

    int cx = (int)gid.x;
    int cy = (int)gid.y;
    float4 src = au2_sanitize_hdr_color(g_src_tex.Load(int3(cx, cy, 0)));
    float3 rgb = au2_unpremul(src);

    float3 screen_col = float3(0.05, 0.90, 0.05);
    if (g_screen_type == 1u) {
        screen_col = float3(0.05, 0.15, 0.90);
    } else if (g_screen_type == 2u) {
        screen_col = max(float3(g_screen_r, g_screen_g, g_screen_b), float3(1e-4, 1e-4, 1e-4));
    }

    // 1. Local Screen-Luminance Normalized Screen Excess & Oklab Chroma Matte
    float raw_alpha = 1.0;
    float3 despilled = rgb;
    float bal = saturate(g_screen_balance);
    float gain = max(g_screen_gain, 0.25);

    if (g_screen_type == 0u) {
        float sec_max = max(rgb.r, rgb.b);
        float sec_avg = 0.5 * (rgb.r + rgb.b);
        float limit   = lerp(sec_max, sec_avg, bal);
        float excess  = max(rgb.g - limit, 0.0);

        float local_norm = max(rgb.g + limit, 0.12);
        float norm_excess = excess / local_norm;

        float lum_gate = saturate((rgb.g - 0.02) * 8.0);
        raw_alpha = saturate(1.0 - norm_excess * gain * 1.45 * lum_gate);

        // Luminance-preserving Oklab/Rec.709 despill (suppresses green spill without graying edges or re-adding green!)
        if (g_despill > 0.001 && excess > 0.0) {
            float  spill_cut = excess * saturate(g_despill);
            float  g_new     = max(rgb.g - spill_cut, 0.0);
            float  luma_lost = 0.7152 * (rgb.g - g_new);
            float2 rb_w      = float2(rgb.r + 0.15, rgb.b + 0.15);
            float  rb_norm   = max(0.2126 * rb_w.x + 0.0722 * rb_w.y, 0.05);
            float  luma_comp = min(luma_lost * 0.45 / rb_norm, 0.85);
            despilled        = max(float3(rgb.r + rb_w.x * luma_comp, g_new, rgb.b + rb_w.y * luma_comp), 0.0);
        }
    } else if (g_screen_type == 1u) {
        float sec_max = max(rgb.r, rgb.g);
        float sec_avg = 0.5 * (rgb.r + rgb.g);
        float limit   = lerp(sec_max, sec_avg, bal);
        float excess  = max(rgb.b - limit, 0.0);

        float local_norm = max(rgb.b + limit, 0.12);
        float norm_excess = excess / local_norm;
        float lum_gate = saturate((rgb.b - 0.02) * 8.0);
        raw_alpha = saturate(1.0 - norm_excess * gain * 1.45 * lum_gate);

        if (g_despill > 0.001 && excess > 0.0) {
            float  spill_cut = excess * saturate(g_despill);
            float  b_new     = max(rgb.b - spill_cut, 0.0);
            float  luma_lost = 0.0722 * (rgb.b - b_new);
            float2 rg_w      = float2(rgb.r + 0.15, rgb.g + 0.15);
            float  rg_norm   = max(0.2126 * rg_w.x + 0.7152 * rg_w.y, 0.05);
            float  luma_comp = min(luma_lost * 0.65 / rg_norm, 0.65);
            despilled        = max(float3(rgb.r + rg_w.x * luma_comp, rgb.g + rg_w.y * luma_comp, b_new), 0.0);
        }
    } else {
        // Custom Screen Color: Oklab luminance-normalized chroma distance + projection spill removal
        float3 lab_px  = au2_rgb_to_oklab(rgb);
        float3 lab_key = au2_rgb_to_oklab(screen_col);
        float  d_chrm  = length(lab_px.yz - lab_key.yz);
        float  d_luma  = abs(lab_px.x - lab_key.x) * 0.35;
        float  dist    = sqrt(d_chrm * d_chrm + d_luma * d_luma);
        float  tol     = 0.24 / max(gain * 0.7, 0.25);
        raw_alpha      = saturate((dist - tol * 0.5) / max(tol, 0.04));

        if (g_despill > 0.001) {
            // Pull chroma away from key chromaticity while preserving Oklab lightness L
            float2 k_dir = lab_key.yz;
            float  k_len = max(length(k_dir), 1e-4);
            float2 k_n   = k_dir / k_len;
            float  proj  = max(dot(lab_px.yz, k_n), 0.0);
            float2 ab_new = lab_px.yz - k_n * (proj * saturate(g_despill) * (1.0 - saturate(dist * 2.5)));
            despilled    = max(au2_oklab_to_rgb(float3(lab_px.x, ab_new.x, ab_new.y)), 0.0);
        }
    }

    float cb = clamp(g_clip_black, 0.0, 0.95);
    float cw = clamp(g_clip_white, cb + 0.01, 1.0);

    float core_matte = saturate((raw_alpha - cb) / max(cw - cb, 1e-4));
    float soft_t     = core_matte * core_matte * (3.0 - 2.0 * core_matte);
    float soft_mix   = saturate(g_edge_softness * 0.15);
    float final_a    = lerp(core_matte, soft_t, soft_mix) * src.a;

    g_dst_tex[gid.xy] = au2_sanitize_hdr_color(float4(despilled, final_a));
}

[numthreads(16, 16, 1)]
void cs_ibk_refine_wrap(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_width || gid.y >= g_height) return;

    int maxx = max((int)g_width  - 1, 0);
    int maxy = max((int)g_height - 1, 0);
    int cx   = (int)gid.x;
    int cy   = (int)gid.y;

    float4 mid = au2_sanitize_hdr_color(g_src_tex.Load(int3(cx, cy, 0)));
    float3 rgb = mid.rgb;
    float  a   = mid.a;

    if (abs(g_choke) > 0.01) {
        int rad = clamp((int)ceil(abs(g_choke)), 1, 4);
        float ext_a = (g_choke > 0.0) ? 1.0 : 0.0;
        [unroll]
        for (int dy = -4; dy <= 4; ++dy) {
            [unroll]
            for (int dx = -4; dx <= 4; ++dx) {
                if (abs(dx) <= rad && abs(dy) <= rad) {
                    float na = saturate(g_src_tex.Load(int3(clamp(cx + dx, 0, maxx), clamp(cy + dy, 0, maxy), 0)).a);
                    ext_a = (g_choke > 0.0) ? min(ext_a, na) : max(ext_a, na);
                }
            }
        }
        float frac_w = saturate(abs(g_choke));
        a = lerp(a, ext_a, frac_w);
    }

    if (g_edge_softness > 0.25) {
        float step_f = clamp(g_edge_softness * 0.4, 0.5, 3.0);
        int   st     = max((int)round(step_f), 1);
        float a_sum  = 0.0;
        float w_sum  = 0.0;
        [unroll]
        for (int dy = -1; dy <= 1; ++dy) {
            [unroll]
            for (int dx = -1; dx <= 1; ++dx) {
                float w = (dx == 0 && dy == 0) ? 4.0 : ((dx == 0 || dy == 0) ? 2.0 : 1.0);
                a_sum += saturate(g_src_tex.Load(int3(clamp(cx + dx * st, 0, maxx), clamp(cy + dy * st, 0, maxy), 0)).a) * w;
                w_sum += w;
            }
        }
        float a_blur = a_sum / max(w_sum, 1.0);
        float is_edge = 1.0 - abs(2.0 * a - 1.0);
        a = lerp(a, a_blur, saturate(g_edge_softness * 0.2) * saturate(is_edge * 2.0 + 0.15));
    }

    a = saturate(a);

    if (g_light_wrap > 0.001 && a > 0.01) {
        int wr = clamp((int)round(g_wrap_radius * 0.5), 1, 6);
        float inv_a_sum = 0.0;
        float w_tot     = 0.0;
        [unroll]
        for (int dy = -2; dy <= 2; ++dy) {
            [unroll]
            for (int dx = -2; dx <= 2; ++dx) {
                float r2 = (float)(dx * dx + dy * dy);
                float w  = exp(-r2 * 0.35);
                float na = saturate(g_src_tex.Load(int3(clamp(cx + dx * wr, 0, maxx), clamp(cy + dy * wr, 0, maxy), 0)).a);
                inv_a_sum += (1.0 - na) * w;
                w_tot     += w;
            }
        }
        float bg_halo = saturate((inv_a_sum / max(w_tot, 1e-5)) * 1.65);
        float wrap_amt = bg_halo * a * clamp(g_light_wrap, 0.0, 2.0);
        float3 wrap_col = max(float3(g_wrap_r, g_wrap_g, g_wrap_b), 0.0);
        rgb = rgb + wrap_col * wrap_amt;
    }

    if (g_view_mode == 1u) {
        g_dst_tex[gid.xy] = float4(a, a, a, 1.0);
        return;
    }
    if (g_view_mode == 2u) {
        float3 status_col = float3(1.0, 0.45, 0.1);
        if (a <= 0.015)      status_col = float3(0.05, 0.65, 0.15);
        else if (a >= 0.985) status_col = float3(0.95, 0.95, 0.95);
        g_dst_tex[gid.xy] = float4(status_col, 1.0);
        return;
    }
    if (g_view_mode == 3u) {
        g_dst_tex[gid.xy] = au2_sanitize_hdr_color(float4(rgb, 1.0));
        return;
    }

    g_dst_tex[gid.xy] = au2_sanitize_hdr_color(float4(rgb * a, a));
}
