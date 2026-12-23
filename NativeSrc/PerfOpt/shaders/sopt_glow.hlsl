// PerfOpt.aux2 - Fast HDR Glow (Karis Anti-Firefly Soft-Knee Extract + Pyramid Accumulate/Composite)
// Entry points: cs_glow_extract, cs_glow_compose

#include "sopt_common.hlsli"

cbuffer CBGlow : register(b0) {
    uint  g_dst_w;
    uint  g_dst_h;
    uint  g_src_w;
    uint  g_src_h;
    float g_threshold;
    float g_soft_knee;
    float g_intensity;
    float g_scatter;
    uint  g_blend_mode;
    float g_aniso_x;
    float g_aniso_y;
    float g_pad0;
    float4 g_tint;
};

Texture2D<float4>   g_src   : register(t0);
Texture2D<float4>   g_bloom : register(t1);
RWTexture2D<float4> g_dst   : register(u0);
SamplerState        g_samp  : register(s0);

float3 soft_knee_extract(float3 rgb, float threshold, float soft_knee) {
    float br   = max(rgb.r, max(rgb.g, rgb.b));
    float knee = max(threshold * soft_knee, 1e-4);
    float soft = clamp(br - threshold + knee, 0.0, 2.0 * knee);
    soft = (soft * soft) / max(4.0 * knee, 1e-5);
    float contrib = max(soft, br - threshold) / max(br, 1e-5);
    return rgb * max(contrib, 0.0);
}

[numthreads(16, 16, 1)]
void cs_glow_extract(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_dst_w || gid.y >= g_dst_h) return;

    float2 inv_dst = float2(1.0 / max((float)g_dst_w, 1.0), 1.0 / max((float)g_dst_h, 1.0));
    float2 inv_src = float2(1.0 / max((float)g_src_w, 1.0), 1.0 / max((float)g_src_h, 1.0));
    float2 uv      = (float2(gid.xy) + 0.5) * inv_dst;

    // Karis-weighted 5-tap anti-firefly downscale + soft-knee bright-pass extraction
    float2 off = inv_src * float2(g_aniso_x, g_aniso_y);

    float4 s0 = au2_sanitize_hdr_color(g_src.SampleLevel(g_samp, uv, 0.0));
    float4 s1 = au2_sanitize_hdr_color(g_src.SampleLevel(g_samp, uv + float2(-off.x, -off.y), 0.0));
    float4 s2 = au2_sanitize_hdr_color(g_src.SampleLevel(g_samp, uv + float2( off.x, -off.y), 0.0));
    float4 s3 = au2_sanitize_hdr_color(g_src.SampleLevel(g_samp, uv + float2(-off.x,  off.y), 0.0));
    float4 s4 = au2_sanitize_hdr_color(g_src.SampleLevel(g_samp, uv + float2( off.x,  off.y), 0.0));

    float3 b0 = soft_knee_extract(s0.rgb, g_threshold, g_soft_knee);
    float3 b1 = soft_knee_extract(s1.rgb, g_threshold, g_soft_knee);
    float3 b2 = soft_knee_extract(s2.rgb, g_threshold, g_soft_knee);
    float3 b3 = soft_knee_extract(s3.rgb, g_threshold, g_soft_knee);
    float3 b4 = soft_knee_extract(s4.rgb, g_threshold, g_soft_knee);

    // Karis weights suppress single-pixel HDR fireflies while preserving smooth area energy
    float w0 = 2.0 / (1.0 + au2_luma(b0));
    float w1 = 1.0 / (1.0 + au2_luma(b1));
    float w2 = 1.0 / (1.0 + au2_luma(b2));
    float w3 = 1.0 / (1.0 + au2_luma(b3));
    float w4 = 1.0 / (1.0 + au2_luma(b4));
    float wsum = max(w0 + w1 + w2 + w3 + w4, SOPT_EPS);

    float3 avg_rgb = (b0 * w0 + b1 * w1 + b2 * w2 + b3 * w3 + b4 * w4) / wsum;
    float  avg_a   = saturate(au2_luma(avg_rgb));
    g_dst[gid.xy]  = au2_sanitize_hdr_color(float4(avg_rgb, avg_a));
}

[numthreads(16, 16, 1)]
void cs_glow_compose(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_dst_w || gid.y >= g_dst_h) return;

    float2 inv_dst = float2(1.0 / max((float)g_dst_w, 1.0), 1.0 / max((float)g_dst_h, 1.0));
    float2 uv      = (float2(gid.xy) + 0.5) * inv_dst;

    if (g_blend_mode == 3u) {
        float2 hp = inv_dst * float2(g_aniso_x, g_aniso_y);
        float4 base_c = au2_sanitize_hdr_color(g_src.Load(int3(gid.xy, 0)));
        float4 u0 = au2_sanitize_hdr_color(g_bloom.SampleLevel(g_samp, uv + float2(-hp.x, -hp.y), 0.0));
        float4 u1 = au2_sanitize_hdr_color(g_bloom.SampleLevel(g_samp, uv + float2( hp.x, -hp.y), 0.0));
        float4 u2 = au2_sanitize_hdr_color(g_bloom.SampleLevel(g_samp, uv + float2(-hp.x,  hp.y), 0.0));
        float4 u3 = au2_sanitize_hdr_color(g_bloom.SampleLevel(g_samp, uv + float2( hp.x,  hp.y), 0.0));
        float4 up = (u0 + u1 + u2 + u3) * 0.25;
        float4 merged = lerp(base_c, up, saturate(g_scatter));
        g_dst[gid.xy] = au2_sanitize_hdr_color(merged);
        return;
    }

    float4 orig  = au2_sanitize_hdr_color(g_src.Load(int3(gid.xy, 0)));
    float4 bloom = au2_sanitize_hdr_color(g_bloom.SampleLevel(g_samp, uv, 0.0));
    float3 glow  = bloom.rgb * g_tint.rgb * g_intensity;
    float  glow_a = saturate(au2_luma(glow) * g_tint.a);

    float4 out_c;
    if (g_blend_mode == 2u) {
        out_c = float4(glow, saturate(max(glow_a, max(glow.r, max(glow.g, glow.b)))));
    } else if (g_blend_mode == 1u) {
        float3 scr = orig.rgb + glow - (min(orig.rgb, 1.0) * min(glow, 1.0));
        out_c = float4(scr, saturate(max(orig.a, orig.a + glow_a * (1.0 - orig.a))));
    } else {
        out_c = float4(orig.rgb + glow, saturate(orig.a + glow_a * (1.0 - orig.a)));
    }

    g_dst[gid.xy] = au2_sanitize_hdr_color(out_c);
}
