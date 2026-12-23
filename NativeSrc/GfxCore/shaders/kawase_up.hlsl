// GfxCore.aux2 - Jimenez (SIGGRAPH 2014) 9-Tap Tent Progressive Bloom Upsample
#include "gfxcore_common.hlsli"

cbuffer CBKawaseUp : register(b0) {
    uint  g_dst_w;
    uint  g_dst_h;
    uint  g_src_w;
    uint  g_src_h;

    uint  g_is_final;
    float g_radius;
    float g_scatter;
    float g_alpha_boost;

    float4 g_tint;
};

Texture2D<float4>   g_low        : register(t0);
Texture2D<float4>   g_high       : register(t1);
SamplerState        g_samp_clamp : register(s0);
RWTexture2D<float4> g_dst        : register(u0);

[numthreads(8, 8, 1)]
void csmain(uint3 tid : SV_DispatchThreadID) {
    if (tid.x >= g_dst_w || tid.y >= g_dst_h) {
        return;
    }

    float2 uv = (float2(tid.xy) + 0.5f) / float2((float)max(g_dst_w, 1u), (float)max(g_dst_h, 1u));
    float2 r  = float2(1.0f / (float)max(g_src_w, 1u), 1.0f / (float)max(g_src_h, 1u)) * clamp(g_radius, 0.25f, 4.0f);

    float4 sum =
        au2_sanitize_hdr_color(g_low.SampleLevel(g_samp_clamp, uv + float2(-r.x,  r.y), 0.0f))
      + au2_sanitize_hdr_color(g_low.SampleLevel(g_samp_clamp, uv + float2( 0.0f,  r.y), 0.0f)) * 2.0f
      + au2_sanitize_hdr_color(g_low.SampleLevel(g_samp_clamp, uv + float2( r.x,  r.y), 0.0f))
      + au2_sanitize_hdr_color(g_low.SampleLevel(g_samp_clamp, uv + float2(-r.x,  0.0f), 0.0f)) * 2.0f
      + au2_sanitize_hdr_color(g_low.SampleLevel(g_samp_clamp, uv,                       0.0f)) * 4.0f
      + au2_sanitize_hdr_color(g_low.SampleLevel(g_samp_clamp, uv + float2( r.x,  0.0f), 0.0f)) * 2.0f
      + au2_sanitize_hdr_color(g_low.SampleLevel(g_samp_clamp, uv + float2(-r.x, -r.y), 0.0f))
      + au2_sanitize_hdr_color(g_low.SampleLevel(g_samp_clamp, uv + float2( 0.0f, -r.y), 0.0f)) * 2.0f
      + au2_sanitize_hdr_color(g_low.SampleLevel(g_samp_clamp, uv + float2( r.x, -r.y), 0.0f));

    float4 up = sum * 0.0625f;
    float4 hi = au2_sanitize_hdr_color(g_high.Load(int3(tid.xy, 0)));

    if (g_is_final != 0u) {
        float3 bloom_rgb = max(up.rgb, 0.0f) * g_tint.rgb * g_scatter;
        float3 out_rgb = hi.rgb + bloom_rgb;
        float bloom_lum = au2_luma(bloom_rgb);
        float out_a = saturate(hi.a + saturate(bloom_lum * g_alpha_boost) * (1.0f - hi.a));
        g_dst[tid.xy] = au2_sanitize_hdr_color(float4(out_rgb, out_a));
    } else {
        float4 blended = lerp(hi, up, saturate(g_scatter));
        g_dst[tid.xy] = au2_sanitize_hdr_color(blended);
    }
}
