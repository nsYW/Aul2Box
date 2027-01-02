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

Texture2D<float4>   g_src       : register(t0);
Texture2D<float4>   g_bg_stats  : register(t1);
RWTexture2D<float4> g_dst       : register(u0);

groupshared float4 s_ok_sum[256];
groupshared float4 s_rgb_sum[256];
groupshared float4 s_top_sum[256];
groupshared float4 s_bot_sum[256];
groupshared float  s_ok_sq[256];

[numthreads(256, 1, 1)]
void cs_matte_border_stats(uint3 gtid : SV_GroupThreadID) {
    uint tid  = gtid.x;
    uint side = tid >> 6u;
    uint pos  = tid & 63u;
    float frac_p = ((float)pos + 0.5) / 64.0;

    int maxx = max((int)g_width - 1, 0);
    int maxy = max((int)g_height - 1, 0);
    int sx = 0;
    int sy = 0;

    if (side == 0u) {
        sx = clamp((int)(frac_p * (float)maxx), 0, maxx);
        sy = min(1, maxy);
    } else if (side == 1u) {
        sx = clamp((int)(frac_p * (float)maxx), 0, maxx);
        sy = max(maxy - 1, 0);
    } else if (side == 2u) {
        sx = min(1, maxx);
        sy = clamp((int)(frac_p * (float)maxy), 0, maxy);
    } else {
        sx = max(maxx - 1, 0);
        sy = clamp((int)(frac_p * (float)maxy), 0, maxy);
    }

    float4 c  = au2_sanitize_hdr_color(g_src.Load(int3(sx, sy, 0)));
    float3 ok = sai_rgb_to_oklab_approx(c.rgb);

    s_ok_sum[tid]  = float4(ok, 1.0);
    s_rgb_sum[tid] = float4(c.rgb, c.a);
    s_ok_sq[tid]   = dot(ok, ok);
    s_top_sum[tid] = (side == 0u) ? float4(ok, 1.0) : float4(0.0, 0.0, 0.0, 0.0);
    s_bot_sum[tid] = (side == 1u) ? float4(ok, 1.0) : float4(0.0, 0.0, 0.0, 0.0);

    GroupMemoryBarrierWithGroupSync();

    [unroll]
    for (uint stride = 128u; stride >= 1u; stride >>= 1u) {
        if (tid < stride) {
            s_ok_sum[tid]  += s_ok_sum[tid + stride];
            s_rgb_sum[tid] += s_rgb_sum[tid + stride];
            s_ok_sq[tid]   += s_ok_sq[tid + stride];
            s_top_sum[tid] += s_top_sum[tid + stride];
            s_bot_sum[tid] += s_bot_sum[tid + stride];
        }
        GroupMemoryBarrierWithGroupSync();
    }

    if (tid == 0u) {
        float inv_n  = 1.0 / 256.0;
        float3 m_ok  = s_ok_sum[0].xyz * inv_n;
        float4 m_rgb = s_rgb_sum[0] * inv_n;
        float  var   = max(s_ok_sq[0] * inv_n - dot(m_ok, m_ok), 0.0);
        float  sd    = sqrt(var);

        float3 m_top = s_top_sum[0].xyz / max(s_top_sum[0].w, 1.0);
        float3 m_bot = s_bot_sum[0].xyz / max(s_bot_sum[0].w, 1.0);

        g_dst[uint2(0u, 0u)] = au2_sanitize_hdr(float4(m_ok, sd));
        g_dst[uint2(1u, 0u)] = au2_sanitize_hdr(m_rgb);
        g_dst[uint2(2u, 0u)] = au2_sanitize_hdr(float4(m_top, 1.0));
        g_dst[uint2(3u, 0u)] = au2_sanitize_hdr(float4(m_bot, 1.0));
    }
}

// Pass 2: Trimap-Free Multi-Scale Salience Map (Oklab border contrast + vertical gradient bg model + soft center prior)
[numthreads(16, 16, 1)]
void cs_matte_salience(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_width || gid.y >= g_height) return;

    float4 src_c = au2_sanitize_hdr_color(g_src.Load(int3(gid.xy, 0)));
    if (src_c.a < 1e-3) {
        g_dst[gid.xy] = float4(0.0, 0.0, 0.0, 0.0);
        return;
    }

    float4 st0 = au2_sanitize_hdr(g_bg_stats.Load(int3(0, 0, 0)));
    float4 st2 = au2_sanitize_hdr(g_bg_stats.Load(int3(2, 0, 0)));
    float4 st3 = au2_sanitize_hdr(g_bg_stats.Load(int3(3, 0, 0)));

    float3 bg_global = st0.xyz;
    float  bg_std    = max(st0.w, 0.025);
    float3 bg_top    = st2.xyz;
    float3 bg_bot    = st3.xyz;

    float2 uv = (float2(gid.xy) + 0.5) / max(float2((float)g_width, (float)g_height), float2(1.0, 1.0));
    float3 bg_grad = lerp(bg_top, bg_bot, uv.y);

    float3 ok = sai_rgb_to_oklab_approx(src_c.rgb);

    float3 d0 = ok - bg_global;
    float3 d1 = ok - bg_grad;
    float3 w_ok = float3(1.0, 1.65, 1.65);
    float dist0 = sqrt(dot(d0 * w_ok, d0 * w_ok));
    float dist1 = sqrt(dot(d1 * w_ok, d1 * w_ok));
    float dist_bg = min(dist0, dist1);

    float norm_dist = (dist_bg / (bg_std + 0.14)) * max(g_sensitivity, 0.05);

    float2 centered = (uv - 0.5) * 2.0;
    float  r2 = dot(centered, centered);
    float  center_boost = exp(-r2 * 1.15) * saturate(g_center_prior) * 0.25;

    float prompt_boost = 0.0;
    if (g_prompt_active > 0.5) {
        int px = clamp((int)round(saturate(g_prompt_x) * max((float)g_width - 1.0, 0.0)), 0, max((int)g_width - 1, 0));
        int py = clamp((int)round(saturate(g_prompt_y) * max((float)g_height - 1.0, 0.0)), 0, max((int)g_height - 1, 0));
        float3 prompt_ok = sai_rgb_to_oklab_approx(au2_sanitize_hdr_color(g_src.Load(int3(px, py, 0))).rgb);
        float3 dp = (ok - prompt_ok) * w_ok;
        float  color_sim = exp(-dot(dp, dp) * 5.5);
        float2 d_xy = (uv - float2(saturate(g_prompt_x), saturate(g_prompt_y))) / max(g_prompt_radius, 0.08);
        float  spatial_sim = exp(-dot(d_xy, d_xy) * 0.85);
        float  prompt_mag  = (0.35 * color_sim + 0.25 * spatial_sim) * color_sim;
        // V08: label >= 0.5 (1=fg) increases foreground score; label < 0.5 (0=bg) decreases it
        float  prompt_sign = (g_prompt_label >= 0.5) ? 1.0 : -1.0;
        prompt_boost = prompt_sign * prompt_mag;
    }

    float score = saturate(norm_dist * 0.62 + center_boost + prompt_boost);

    float soft = max(g_softness, 0.01);
    float lo   = clamp(g_threshold - soft, 0.0, 0.99);
    float hi   = clamp(g_threshold + soft, lo + 0.01, 1.0);
    // V09: Output pure conditional foreground probability m in [0,1] (do NOT multiply by src_c.a here;
    // cs_guided_apply applies src_c.a once, matching the ONNX matte path!)
    float matte = smoothstep(lo, hi, score);

    g_dst[gid.xy] = float4(saturate(matte), saturate(norm_dist), saturate(ok.x), src_c.a);
}
