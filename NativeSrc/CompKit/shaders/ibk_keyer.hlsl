// CompKit.aux2 - IBK Pro Chroma Keyer w/ Auto-Iterative Clean-Plate, Edge-Extend & True Separable Gaussian BG Light-Wrap (cs_5_0)
//   cs_ibk_cleanplate_init  : Classifies confident screen pixels as spatially-varying clean-plate seeds
//   cs_ibk_cleanplate_stack : Multi-scale jump-flood hole-fill generating per-pixel uneven lighting clean-plate
//   cs_ibk_matte            : Per-pixel clean-plate IBK screen subtraction + luminance-preserving Oklab despill
//   cs_ibk_edge_extend      : Opaque interior foreground RGB bleed into semi-transparent edges (eliminates fringe)
//   cs_ibk_gauss_h          : True separable 17-tap Gaussian horizontal blur for real BG plate / wrap halo
//   cs_ibk_gauss_v          : True separable 17-tap Gaussian vertical blur for real BG plate / wrap halo
//   cs_ibk_refine_wrap      : Edge choke + softness + true Gaussian BG light-wrap composite + 5 diagnostic views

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
    float g_clean_plate_amt;
    float g_edge_extend;
    uint  g_step_px;
    uint  g_has_bg_plate;
    uint  g_pad0;
};

Texture2D<float4>   g_src_tex   : register(t0);
Texture2D<float4>   g_clean_tex : register(t1);
Texture2D<float4>   g_bg_plate  : register(t2);
Texture2D<float4>   g_wrap_blur : register(t3);
SamplerState        g_samp_lin  : register(s0);

RWTexture2D<float4> g_dst_tex   : register(u0);

float3 get_default_screen_col() {
    if (g_screen_type == 1u) return float3(0.05, 0.15, 0.90);
    if (g_screen_type == 2u) return max(float3(g_screen_r, g_screen_g, g_screen_b), float3(1e-4, 1e-4, 1e-4));
    return float3(0.05, 0.90, 0.05);
}

[numthreads(16, 16, 1)]
void cs_ibk_cleanplate_init(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_width || gid.y >= g_height) return;

    float4 src = au2_sanitize_hdr_color(g_src_tex.Load(int3((int)gid.x, (int)gid.y, 0)));
    float3 rgb = au2_unpremul(src);
    float  bal = saturate(g_screen_balance);

    bool is_screen = false;
    if (g_screen_type == 0u) {
        float limit = lerp(max(rgb.r, rgb.b), 0.5 * (rgb.r + rgb.b), bal);
        float exc   = rgb.g - limit;
        is_screen = (src.a > 0.5) && (rgb.g > 0.06) && (exc > max(rgb.g * 0.22, 0.04));
    } else if (g_screen_type == 1u) {
        float limit = lerp(max(rgb.r, rgb.g), 0.5 * (rgb.r + rgb.g), bal);
        float exc   = rgb.b - limit;
        is_screen = (src.a > 0.5) && (rgb.b > 0.06) && (exc > max(rgb.b * 0.22, 0.04));
    } else {
        float3 lab_px  = au2_rgb_to_oklab(rgb);
        float3 lab_key = au2_rgb_to_oklab(get_default_screen_col());
        float  d_chrm  = length(lab_px.yz - lab_key.yz);
        is_screen = (src.a > 0.5) && (d_chrm < 0.14);
    }

    g_dst_tex[gid.xy] = is_screen ? au2_sanitize_hdr_color(float4(rgb, 1.0)) : float4(0.0, 0.0, 0.0, 0.0);
}

[numthreads(16, 16, 1)]
void cs_ibk_cleanplate_stack(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_width || gid.y >= g_height) return;

    int cx   = (int)gid.x;
    int cy   = (int)gid.y;
    int maxx = max((int)g_width  - 1, 0);
    int maxy = max((int)g_height - 1, 0);
    int st   = (int)max(g_step_px, 1u);

    float4 self_c = au2_sanitize_hdr_color(g_clean_tex.Load(int3(cx, cy, 0)));
    if (self_c.a >= 0.99) {
        g_dst_tex[gid.xy] = self_c;
        return;
    }

    float3 col_acc = self_c.rgb * (self_c.a * 4.0);
    float  w_acc   = self_c.a * 4.0;
    float  a_max   = self_c.a;

    [unroll]
    for (int dy = -1; dy <= 1; ++dy) {
        [unroll]
        for (int dx = -1; dx <= 1; ++dx) {
            if (dx == 0 && dy == 0) continue;
            int sx = clamp(cx + dx * st, 0, maxx);
            int sy = clamp(cy + dy * st, 0, maxy);
            float4 nc = au2_sanitize_hdr_color(g_clean_tex.Load(int3(sx, sy, 0)));
            if (nc.a > 0.01) {
                float diag_w = (dx != 0 && dy != 0) ? 0.70710678 : 1.0;
                float w      = nc.a * diag_w;
                col_acc += nc.rgb * w;
                w_acc   += w;
                a_max    = max(a_max, nc.a * 0.95);
            }
        }
    }

    if (w_acc > 1e-5) {
        g_dst_tex[gid.xy] = au2_sanitize_hdr_color(float4(col_acc / w_acc, saturate(a_max)));
    } else {
        g_dst_tex[gid.xy] = float4(0.0, 0.0, 0.0, 0.0);
    }
}

[numthreads(16, 16, 1)]
void cs_ibk_matte(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_width || gid.y >= g_height) return;

    int cx = (int)gid.x;
    int cy = (int)gid.y;
    float4 src = au2_sanitize_hdr_color(g_src_tex.Load(int3(cx, cy, 0)));
    float3 rgb = au2_unpremul(src);

    float3 default_sc = get_default_screen_col();
    float4 cp_sample  = au2_sanitize_hdr_color(g_clean_tex.Load(int3(cx, cy, 0)));
    float  cp_mix     = saturate(g_clean_plate_amt) * saturate(cp_sample.a * 2.0);
    float3 clean_col  = lerp(default_sc, max(cp_sample.rgb, float3(1e-4, 1e-4, 1e-4)), cp_mix);

    if (g_view_mode == 4u) {
        g_dst_tex[gid.xy] = au2_sanitize_hdr_color(float4(clean_col, 1.0));
        return;
    }

    float  raw_alpha = 1.0;
    float3 despilled = rgb;
    float  bal       = saturate(g_screen_balance);
    float  gain      = max(g_screen_gain, 0.25);

    if (g_screen_type == 0u) {
        float sec_max  = max(rgb.r, rgb.b);
        float sec_avg  = 0.5 * (rgb.r + rgb.b);
        float limit    = lerp(sec_max, sec_avg, bal);
        float excess   = max(rgb.g - limit, 0.0);

        // Per-pixel IBK clean-plate green dominance denominator handles uneven screen illumination!
        float cp_limit = lerp(max(clean_col.r, clean_col.b), 0.5 * (clean_col.r + clean_col.b), bal);
        float cp_dom   = max(clean_col.g - cp_limit, 0.08);
        float ibk_a    = saturate(1.0 - (excess / cp_dom) * (gain * 0.85));

        float local_norm  = max(rgb.g + limit, 0.12);
        float norm_excess = excess / local_norm;
        float lum_gate    = saturate((rgb.g - 0.02) * 8.0);
        float classic_a   = saturate(1.0 - norm_excess * gain * 1.45 * lum_gate);

        raw_alpha = lerp(classic_a, min(ibk_a, classic_a * 1.08), cp_mix);

        // Luminance-preserving Rec.709/Oklab green despill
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
        float sec_max  = max(rgb.r, rgb.g);
        float sec_avg  = 0.5 * (rgb.r + rgb.g);
        float limit    = lerp(sec_max, sec_avg, bal);
        float excess   = max(rgb.b - limit, 0.0);

        float cp_limit = lerp(max(clean_col.r, clean_col.g), 0.5 * (clean_col.r + clean_col.g), bal);
        float cp_dom   = max(clean_col.b - cp_limit, 0.08);
        float ibk_a    = saturate(1.0 - (excess / cp_dom) * (gain * 0.85));

        float local_norm  = max(rgb.b + limit, 0.12);
        float norm_excess = excess / local_norm;
        float lum_gate    = saturate((rgb.b - 0.02) * 8.0);
        float classic_a   = saturate(1.0 - norm_excess * gain * 1.45 * lum_gate);

        raw_alpha = lerp(classic_a, min(ibk_a, classic_a * 1.08), cp_mix);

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
        float3 lab_px  = au2_rgb_to_oklab(rgb);
        float3 lab_key = au2_rgb_to_oklab(clean_col);
        float  d_chrm  = length(lab_px.yz - lab_key.yz);
        float  d_luma  = abs(lab_px.x - lab_key.x) * 0.35;
        float  dist    = sqrt(d_chrm * d_chrm + d_luma * d_luma);
        float  tol     = 0.24 / max(gain * 0.7, 0.25);
        raw_alpha      = saturate((dist - tol * 0.5) / max(tol, 0.04));

        if (g_despill > 0.001) {
            float2 k_dir  = lab_key.yz;
            float  k_len  = max(length(k_dir), 1e-4);
            float2 k_n    = k_dir / k_len;
            float  proj   = max(dot(lab_px.yz, k_n), 0.0);
            float2 ab_new = lab_px.yz - k_n * (proj * saturate(g_despill) * (1.0 - saturate(dist * 2.5)));
            despilled     = max(au2_oklab_to_rgb(float3(lab_px.x, ab_new.x, ab_new.y)), 0.0);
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
void cs_ibk_edge_extend(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_width || gid.y >= g_height) return;

    int cx   = (int)gid.x;
    int cy   = (int)gid.y;
    int maxx = max((int)g_width  - 1, 0);
    int maxy = max((int)g_height - 1, 0);

    float4 mid = au2_sanitize_hdr_color(g_src_tex.Load(int3(cx, cy, 0)));
    float  ext = saturate(g_edge_extend);
    if (ext <= 0.001 || mid.a <= 0.002 || mid.a >= 0.97) {
        g_dst_tex[gid.xy] = mid;
        return;
    }

    // Gather higher-opacity interior foreground colors outward into semi-transparent fringe
    float3 rgb_acc = float3(0.0, 0.0, 0.0);
    float  w_acc   = 0.0;

    [unroll]
    for (int dy = -2; dy <= 2; ++dy) {
        [unroll]
        for (int dx = -2; dx <= 2; ++dx) {
            if (dx == 0 && dy == 0) continue;
            int sx = clamp(cx + dx * 2, 0, maxx);
            int sy = clamp(cy + dy * 2, 0, maxy);
            float4 ns = au2_sanitize_hdr_color(g_src_tex.Load(int3(sx, sy, 0)));
            if (ns.a > mid.a + 0.08) {
                float r2 = (float)(dx * dx + dy * dy);
                float w  = (ns.a * ns.a) * exp(-r2 * 0.25);
                rgb_acc += ns.rgb * w;
                w_acc   += w;
            }
        }
    }

    float3 out_rgb = mid.rgb;
    if (w_acc > 1e-5) {
        float3 interior_rgb = rgb_acc / w_acc;
        float  blend_w      = ext * saturate((0.97 - mid.a) * 1.45);
        out_rgb = lerp(mid.rgb, interior_rgb, blend_w);
    }

    g_dst_tex[gid.xy] = au2_sanitize_hdr_color(float4(out_rgb, mid.a));
}

[numthreads(16, 16, 1)]
void cs_ibk_gauss_h(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_width || gid.y >= g_height) return;

    float2 dims    = max(float2((float)g_width, (float)g_height), float2(1.0, 1.0));
    float2 inv_dim = 1.0 / dims;
    float2 p_c     = float2(gid.xy) + 0.5;
    float  rad     = clamp(g_wrap_radius, 1.0, 32.0);
    float  sigma   = max(rad * 0.45, 0.75);
    float  inv_2s2 = 0.5 / (sigma * sigma);
    float  step_px = max(rad / 8.0, 0.5);

    float3 wrap_tint = max(float3(g_wrap_r, g_wrap_g, g_wrap_b), 0.0);
    float4 acc       = float4(0.0, 0.0, 0.0, 0.0);
    float  w_sum     = 0.0;

    [unroll]
    for (int i = -8; i <= 8; ++i) {
        float  off = (float)i * step_px;
        float  w   = exp(-(off * off) * inv_2s2);
        float2 uv  = saturate((p_c + float2(off, 0.0)) * inv_dim);

        float  na  = saturate(au2_sanitize_scalar(g_src_tex.SampleLevel(g_samp_lin, uv, 0.0).a));
        float  bg_mask = 1.0 - na;

        float3 bg_col = wrap_tint;
        if (g_has_bg_plate != 0u) {
            float4 bp = au2_sanitize_hdr_color(g_bg_plate.SampleLevel(g_samp_lin, uv, 0.0));
            bg_col = au2_unpremul(bp);
        }

        acc   += float4(bg_col * bg_mask, bg_mask) * w;
        w_sum += w;
    }

    g_dst_tex[gid.xy] = au2_sanitize_hdr_color(acc / max(w_sum, 1e-5));
}

[numthreads(16, 16, 1)]
void cs_ibk_gauss_v(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_width || gid.y >= g_height) return;

    float2 dims    = max(float2((float)g_width, (float)g_height), float2(1.0, 1.0));
    float2 inv_dim = 1.0 / dims;
    float2 p_c     = float2(gid.xy) + 0.5;
    float  rad     = clamp(g_wrap_radius, 1.0, 32.0);
    float  sigma   = max(rad * 0.45, 0.75);
    float  inv_2s2 = 0.5 / (sigma * sigma);
    float  step_px = max(rad / 8.0, 0.5);

    float4 acc   = float4(0.0, 0.0, 0.0, 0.0);
    float  w_sum = 0.0;

    [unroll]
    for (int i = -8; i <= 8; ++i) {
        float  off = (float)i * step_px;
        float  w   = exp(-(off * off) * inv_2s2);
        float2 uv  = saturate((p_c + float2(0.0, off)) * inv_dim);
        float4 s   = au2_sanitize_hdr_color(g_wrap_blur.SampleLevel(g_samp_lin, uv, 0.0));
        acc   += s * w;
        w_sum += w;
    }

    g_dst_tex[gid.xy] = au2_sanitize_hdr_color(acc / max(w_sum, 1e-5));
}

[numthreads(16, 16, 1)]
void cs_ibk_refine_wrap(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_width || gid.y >= g_height) return;

    int maxx = max((int)g_width  - 1, 0);
    int maxy = max((int)g_height - 1, 0);
    int cx   = (int)gid.x;
    int cy   = (int)gid.y;

    float4 mid = au2_sanitize_hdr_color(g_src_tex.Load(int3(cx, cy, 0)));
    if (g_view_mode == 4u) {
        g_dst_tex[gid.xy] = au2_sanitize_hdr_color(float4(mid.rgb, 1.0));
        return;
    }
    float3 rgb = mid.rgb;
    float  a   = mid.a;

    float abs_choke = clamp(abs(g_choke), 0.0, 6.0);
    if (abs_choke > 1e-4) {
        int   r0     = clamp((int)floor(abs_choke), 0, 6);
        int   r1     = clamp((int)ceil(abs_choke),  0, 6);
        float frac_w = saturate(abs_choke - (float)r0);
        bool  erode  = (g_choke > 0.0);

        float ext_r0 = a;
        float ext_r1 = a;
        [loop]
        for (int dy = -r1; dy <= r1; ++dy) {
            int sy  = clamp(cy + dy, 0, maxy);
            int ady = abs(dy);
            [loop]
            for (int dx = -r1; dx <= r1; ++dx) {
                int sx   = clamp(cx + dx, 0, maxx);
                int cheb = max(abs(dx), ady);
                float na = saturate(g_src_tex.Load(int3(sx, sy, 0)).a);
                if (erode) {
                    ext_r1 = min(ext_r1, na);
                    if (cheb <= r0) ext_r0 = min(ext_r0, na);
                } else {
                    ext_r1 = max(ext_r1, na);
                    if (cheb <= r0) ext_r0 = max(ext_r0, na);
                }
            }
        }
        a = (r1 == r0) ? ext_r0 : lerp(ext_r0, ext_r1, frac_w);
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
        float a_blur  = a_sum / max(w_sum, 1.0);
        float is_edge = 1.0 - abs(2.0 * a - 1.0);
        a = lerp(a, a_blur, saturate(g_edge_softness * 0.2) * saturate(is_edge * 2.0 + 0.15));
    }

    a = saturate(a);

    // Composite true separable Gaussian background light-wrap onto foreground silhouette
    if (g_light_wrap > 0.001 && a > 0.01) {
        float4 wrap_g = au2_sanitize_hdr_color(g_wrap_blur.Load(int3(cx, cy, 0)));
        float  wrap_s = clamp(g_light_wrap, 0.0, 2.0) * 1.45;
        rgb = rgb + wrap_g.rgb * (a * wrap_s);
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
