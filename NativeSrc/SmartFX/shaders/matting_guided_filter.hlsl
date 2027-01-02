#include "smartfx_common.hlsli"

cbuffer CBMatting : register(b0) {
    uint  g_width;
    uint  g_height;
    uint  g_output_mode;
    float g_sensitivity;
    float g_threshold;
    float g_softness;
    float g_guided_radius;
    float g_edge_refine;
    float g_center_prior;
    float g_decontaminate;
    float g_guided_eps;
    float g_prompt_active;
    float g_prompt_x;
    float g_prompt_y;
    float g_prompt_radius;
    float g_prompt_label;
};

Texture2D<float4>   g_src      : register(t0);
Texture2D<float4>   g_matte_in : register(t1);
Texture2D<float4>   g_bg_stats : register(t2);

RWTexture2D<float4> g_out_uav0 : register(u0);
RWTexture2D<float4> g_out_uav1 : register(u1);

float3 guide_rgb(float3 rgb) {
    float3 c = max(rgb, 0.0);
    return c / (1.0 + c * 0.25);
}

[numthreads(16, 16, 1)]
void cs_guided_ab(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_width || gid.y >= g_height) return;

    int cx   = (int)gid.x;
    int cy   = (int)gid.y;
    int maxx = max((int)g_width - 1, 0);
    int maxy = max((int)g_height - 1, 0);
    int rad  = clamp((int)round(g_guided_radius), 1, 6);

    float3 sum_I  = float3(0.0, 0.0, 0.0);
    float  sum_p  = 0.0;
    float3 sum_Ip = float3(0.0, 0.0, 0.0);

    float sum_rr = 0.0, sum_rg = 0.0, sum_rb = 0.0;
    float sum_gg = 0.0, sum_gb = 0.0, sum_bb = 0.0;
    float cnt = 0.0;

    [loop]
    for (int dy = -rad; dy <= rad; ++dy) {
        int sy = clamp(cy + dy, 0, maxy);
        [loop]
        for (int dx = -rad; dx <= rad; ++dx) {
            int sx = clamp(cx + dx, 0, maxx);
            float3 I = guide_rgb(au2_sanitize_hdr_color(g_src.Load(int3(sx, sy, 0))).rgb);
            float  p = saturate(au2_sanitize_scalar(g_matte_in.Load(int3(sx, sy, 0)).r));

            sum_I  += I;
            sum_p  += p;
            sum_Ip += I * p;
            sum_rr += I.r * I.r;
            sum_rg += I.r * I.g;
            sum_rb += I.r * I.b;
            sum_gg += I.g * I.g;
            sum_gb += I.g * I.b;
            sum_bb += I.b * I.b;
            cnt    += 1.0;
        }
    }

    float inv_n   = 1.0 / max(cnt, 1.0);
    float3 mean_I = sum_I * inv_n;
    float  mean_p = sum_p * inv_n;
    float3 cov_Ip = sum_Ip * inv_n - mean_I * mean_p;

    float eps = max(g_guided_eps, 1e-4);
    float v_rr = max(sum_rr * inv_n - mean_I.r * mean_I.r, 0.0) + eps;
    float v_rg = sum_rg * inv_n - mean_I.r * mean_I.g;
    float v_rb = sum_rb * inv_n - mean_I.r * mean_I.b;
    float v_gg = max(sum_gg * inv_n - mean_I.g * mean_I.g, 0.0) + eps;
    float v_gb = sum_gb * inv_n - mean_I.g * mean_I.b;
    float v_bb = max(sum_bb * inv_n - mean_I.b * mean_I.b, 0.0) + eps;

    float c00 = v_gg * v_bb - v_gb * v_gb;
    float c01 = v_rb * v_gb - v_rg * v_bb;
    float c02 = v_rg * v_gb - v_rb * v_gg;
    float c11 = v_rr * v_bb - v_rb * v_rb;
    float c12 = v_rg * v_rb - v_rr * v_gb;
    float c22 = v_rr * v_gg - v_rg * v_rg;

    float det = v_rr * c00 + v_rg * c01 + v_rb * c02;
    float inv_det = (abs(det) > 1e-10) ? (1.0 / det) : 0.0;

    float3 a = float3(
        (c00 * cov_Ip.r + c01 * cov_Ip.g + c02 * cov_Ip.b) * inv_det,
        (c01 * cov_Ip.r + c11 * cov_Ip.g + c12 * cov_Ip.b) * inv_det,
        (c02 * cov_Ip.r + c12 * cov_Ip.g + c22 * cov_Ip.b) * inv_det
    );
    a = clamp(au2_sanitize_hdr(float4(a, 0.0)).rgb, -16.0, 16.0);
    float b = clamp(au2_sanitize_scalar(mean_p - dot(a, mean_I)), -16.0, 16.0);

    g_out_uav0[gid.xy] = float4(a, b);
}

[numthreads(16, 16, 1)]
void cs_guided_apply(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_width || gid.y >= g_height) return;

    int cx   = (int)gid.x;
    int cy   = (int)gid.y;
    int maxx = max((int)g_width - 1, 0);
    int maxy = max((int)g_height - 1, 0);
    int rad  = clamp((int)round(g_guided_radius), 1, 6);

    float4 ab_sum = float4(0.0, 0.0, 0.0, 0.0);
    float  cnt    = 0.0;

    [loop]
    for (int dy = -rad; dy <= rad; ++dy) {
        int sy = clamp(cy + dy, 0, maxy);
        [loop]
        for (int dx = -rad; dx <= rad; ++dx) {
            int sx = clamp(cx + dx, 0, maxx);
            ab_sum += au2_sanitize_hdr(g_matte_in.Load(int3(sx, sy, 0)));
            cnt += 1.0;
        }
    }

    float4 ab_mean = ab_sum / max(cnt, 1.0);
    float4 src_c   = au2_sanitize_hdr_color(g_src.Load(int3(cx, cy, 0)));
    float3 I       = guide_rgb(src_c.rgb);

    float q_alpha = saturate(dot(ab_mean.rgb, I) + ab_mean.w);

    float refine  = saturate(g_edge_refine);
    float crisp   = smoothstep(0.06, 0.94, q_alpha);
    float fg_prob = saturate(lerp(q_alpha, crisp, refine * 0.65));
    float alpha   = fg_prob * src_c.a;

    g_out_uav1[gid.xy] = float4(alpha, alpha, alpha, 1.0);

    if (g_output_mode == 1u) {
        g_out_uav0[gid.xy] = float4(alpha, alpha, alpha, 1.0);
        return;
    }

    if (g_output_mode == 2u) {
        // V10: Never emit non-zero premultiplied RGB when out_a == 0; accumulate premul RGB + alpha cleanly
        // so semi-transparent regions and HDR > 1 values stay exact without clamping RGB to A!
        if (src_c.a <= 1e-5) {
            g_out_uav0[gid.xy] = float4(0.0, 0.0, 0.0, 0.0);
            return;
        }
        float3 bg_blur_rgb = float3(0.0, 0.0, 0.0);
        float  bg_blur_a   = 0.0;
        [unroll]
        for (int by = -2; by <= 2; ++by) {
            int sy = clamp(cy + by * 3, 0, maxy);
            [unroll]
            for (int bx = -2; bx <= 2; ++bx) {
                int sx = clamp(cx + bx * 3, 0, maxx);
                float4 sc = au2_sanitize_hdr_color(g_src.Load(int3(sx, sy, 0)));
                float  w  = 1.0 / (1.0 + (float)(bx * bx + by * by) * 0.35);
                if (sc.a > 1e-5) {
                    bg_blur_rgb += sc.rgb * w;
                    bg_blur_a   += sc.a * w;
                }
            }
        }
        float3 bg_straight = (bg_blur_a > 1e-5) ? (bg_blur_rgb / bg_blur_a) : (src_c.rgb / src_c.a);
        float3 bg_premul   = bg_straight * src_c.a;
        float3 comp        = lerp(bg_premul, src_c.rgb, fg_prob);
        g_out_uav0[gid.xy] = au2_sanitize_hdr_color(float4(comp, src_c.a));
        return;
    }

    float3 src_straight = (src_c.a > 1e-5) ? (src_c.rgb / src_c.a) : float3(0.0, 0.0, 0.0);
    float3 bg_rgb = max(au2_sanitize_hdr(g_bg_stats.Load(int3(1, 0, 0))).rgb, 0.0);
    float  edge_band = alpha * (1.0 - alpha) * 4.0;
    float3 decon = (src_straight - (1.0 - alpha) * bg_rgb) / max(alpha, 0.18);
    decon = max(decon, 0.0);
    float3 fg_rgb = lerp(src_straight, min(decon, src_straight * 1.8 + 0.05), saturate(g_decontaminate) * edge_band);

    g_out_uav0[gid.xy] = au2_sanitize_hdr_color(float4(fg_rgb * alpha, alpha));
}
