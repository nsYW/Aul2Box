// GfxCore.aux2 - Jimenez (SIGGRAPH 2014, CoD:AW) 13-Tap 36-Texel Anti-Flicker Bloom Downsample
#include "gfxcore_common.hlsli"
#include "../../PublicSDK/aul2_frontier_common.hlsli"

cbuffer CBKawaseDown : register(b0) {
    uint  g_dst_w;
    uint  g_dst_h;
    uint  g_src_w;
    uint  g_src_h;

    uint  g_pass_index;  // 0 = bright prefilter + 5-block partial Karis average, >0 = 13-tap linear pyramid down
    float g_threshold;
    float g_soft_knee;
    float g_radius;
};

Texture2D<float4>   g_src        : register(t0);
SamplerState        g_samp_clamp : register(s0);
RWTexture2D<float4> g_dst        : register(u0);

float3 karis_prefilter(float3 c) {
    c = max(c, 0.0f);
    float br = max(c.r, max(c.g, c.b));
    float knee = max(g_threshold * g_soft_knee, 1e-4f);
    float soft = clamp(br - g_threshold + knee, 0.0f, 2.0f * knee);
    soft = (soft * soft) / (4.0f * knee + 1e-5f);
    float contrib = max(soft, br - g_threshold) / max(br, 1e-5f);
    return c * max(contrib, 0.0f);
}

[numthreads(8, 8, 1)]
void csmain(uint3 tid : SV_DispatchThreadID) {
    if (tid.x >= g_dst_w || tid.y >= g_dst_h) {
        return;
    }

    float2 uv = (float2(tid.xy) + 0.5f) / float2((float)max(g_dst_w, 1u), (float)max(g_dst_h, 1u));
    float2 t  = float2(1.0f / (float)max(g_src_w, 1u), 1.0f / (float)max(g_src_h, 1u)) * clamp(g_radius, 0.25f, 4.0f);

    float4 a = au2_sanitize_hdr_color(g_src.SampleLevel(g_samp_clamp, uv + float2(-2.0f * t.x,  2.0f * t.y), 0.0f));
    float4 b = au2_sanitize_hdr_color(g_src.SampleLevel(g_samp_clamp, uv + float2( 0.0f,         2.0f * t.y), 0.0f));
    float4 c = au2_sanitize_hdr_color(g_src.SampleLevel(g_samp_clamp, uv + float2( 2.0f * t.x,  2.0f * t.y), 0.0f));
    float4 d = au2_sanitize_hdr_color(g_src.SampleLevel(g_samp_clamp, uv + float2(-2.0f * t.x,  0.0f       ), 0.0f));
    float4 e = au2_sanitize_hdr_color(g_src.SampleLevel(g_samp_clamp, uv,                                     0.0f));
    float4 f = au2_sanitize_hdr_color(g_src.SampleLevel(g_samp_clamp, uv + float2( 2.0f * t.x,  0.0f       ), 0.0f));
    float4 g = au2_sanitize_hdr_color(g_src.SampleLevel(g_samp_clamp, uv + float2(-2.0f * t.x, -2.0f * t.y), 0.0f));
    float4 h = au2_sanitize_hdr_color(g_src.SampleLevel(g_samp_clamp, uv + float2( 0.0f,        -2.0f * t.y), 0.0f));
    float4 i = au2_sanitize_hdr_color(g_src.SampleLevel(g_samp_clamp, uv + float2( 2.0f * t.x, -2.0f * t.y), 0.0f));
    float4 j = au2_sanitize_hdr_color(g_src.SampleLevel(g_samp_clamp, uv + float2(-t.x,          t.y       ), 0.0f));
    float4 k = au2_sanitize_hdr_color(g_src.SampleLevel(g_samp_clamp, uv + float2( t.x,          t.y       ), 0.0f));
    float4 l = au2_sanitize_hdr_color(g_src.SampleLevel(g_samp_clamp, uv + float2(-t.x,         -t.y       ), 0.0f));
    float4 m = au2_sanitize_hdr_color(g_src.SampleLevel(g_samp_clamp, uv + float2( t.x,         -t.y       ), 0.0f));

    float out_a = e.a * 0.125f + (a.a + c.a + g.a + i.a) * 0.03125f
                + (b.a + d.a + f.a + h.a) * 0.0625f + (j.a + k.a + l.a + m.a) * 0.125f;

    if (g_pass_index == 0u) {
        float3 pa = karis_prefilter(a.rgb); float3 pb = karis_prefilter(b.rgb); float3 pc = karis_prefilter(c.rgb);
        float3 pd = karis_prefilter(d.rgb); float3 pe = karis_prefilter(e.rgb); float3 pf = karis_prefilter(f.rgb);
        float3 pg = karis_prefilter(g.rgb); float3 ph = karis_prefilter(h.rgb); float3 pi = karis_prefilter(i.rgb);
        float3 pj = karis_prefilter(j.rgb); float3 pk = karis_prefilter(k.rgb);
        float3 pl = karis_prefilter(l.rgb); float3 pm = karis_prefilter(m.rgb);

        float3 g0 = (pj + pk + pl + pm) * 0.25f;
        float3 g1 = (pa + pb + pd + pe) * 0.25f;
        float3 g2 = (pb + pc + pe + pf) * 0.25f;
        float3 g3 = (pd + pe + pg + ph) * 0.25f;
        float3 g4 = (pe + pf + ph + pi) * 0.25f;

        float w0 = 0.500f / (1.0f + au2_luma(g0));
        float w1 = 0.125f / (1.0f + au2_luma(g1));
        float w2 = 0.125f / (1.0f + au2_luma(g2));
        float w3 = 0.125f / (1.0f + au2_luma(g3));
        float w4 = 0.125f / (1.0f + au2_luma(g4));
        float inv_w = 1.0f / max(w0 + w1 + w2 + w3 + w4, 1e-5f);

        float3 rgb = (g0 * w0 + g1 * w1 + g2 * w2 + g3 * w3 + g4 * w4) * inv_w;
        g_dst[tid.xy] = au2_sanitize_hdr_color(float4(rgb, out_a));
    } else {
        float3 rgb = e.rgb * 0.125f + (a.rgb + c.rgb + g.rgb + i.rgb) * 0.03125f
                   + (b.rgb + d.rgb + f.rgb + h.rgb) * 0.0625f + (j.rgb + k.rgb + l.rgb + m.rgb) * 0.125f;
        g_dst[tid.xy] = au2_sanitize_hdr_color(float4(rgb, out_a));
    }
}
