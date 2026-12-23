#include "compkit_common.hlsli"

cbuffer CBPyramid : register(b0) {
    uint  g_dst_w;
    uint  g_dst_h;
    uint  g_src_w;
    uint  g_src_h;
};

Texture2D<float4>  g_src_tex  : register(t0);
SamplerState       g_samp_lin : register(s0);
RWTexture2D<float> g_dst_luma : register(u0);

float sample_compressed_luma(int2 p, int maxx, int maxy) {
    int2 cp = int2(clamp(p.x, 0, maxx), clamp(p.y, 0, maxy));
    float4 c = au2_sanitize_hdr_color(g_src_tex.Load(int3(cp, 0)));
    float y = au2_luma(c.rgb) + 0.08 * c.a;
    // Perceptual HDR Reinhard-log compression so specular HDR peaks do not blow out LK Hessian
    return y / (1.0 + 0.25 * y);
}

[numthreads(16, 16, 1)]
void cs_luma_extract(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_dst_w || gid.y >= g_dst_h) return;

    int maxx = max((int)g_src_w - 1, 0);
    int maxy = max((int)g_src_h - 1, 0);
    int2 p   = int2((int)gid.x, (int)gid.y);

    float sum =
        1.0 * sample_compressed_luma(p + int2(-1, -1), maxx, maxy) +
        2.0 * sample_compressed_luma(p + int2( 0, -1), maxx, maxy) +
        1.0 * sample_compressed_luma(p + int2( 1, -1), maxx, maxy) +
        2.0 * sample_compressed_luma(p + int2(-1,  0), maxx, maxy) +
        4.0 * sample_compressed_luma(p + int2( 0,  0), maxx, maxy) +
        2.0 * sample_compressed_luma(p + int2( 1,  0), maxx, maxy) +
        1.0 * sample_compressed_luma(p + int2(-1,  1), maxx, maxy) +
        2.0 * sample_compressed_luma(p + int2( 0,  1), maxx, maxy) +
        1.0 * sample_compressed_luma(p + int2( 1,  1), maxx, maxy);

    g_dst_luma[gid.xy] = au2_sanitize_scalar(sum * (1.0 / 16.0));
}

[numthreads(16, 16, 1)]
void cs_pyramid_down(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_dst_w || gid.y >= g_dst_h) return;

    float2 inv_dst = 1.0 / max(float2((float)g_dst_w, (float)g_dst_h), float2(1.0, 1.0));
    float2 inv_src = 1.0 / max(float2((float)g_src_w, (float)g_src_h), float2(1.0, 1.0));
    float2 uv      = (float2(gid.xy) + 0.5) * inv_dst;

    float c  = g_src_tex.SampleLevel(g_samp_lin, uv, 0.0).r;
    float tl = g_src_tex.SampleLevel(g_samp_lin, uv + float2(-1.0, -1.0) * inv_src, 0.0).r;
    float tr = g_src_tex.SampleLevel(g_samp_lin, uv + float2( 1.0, -1.0) * inv_src, 0.0).r;
    float bl = g_src_tex.SampleLevel(g_samp_lin, uv + float2(-1.0,  1.0) * inv_src, 0.0).r;
    float br = g_src_tex.SampleLevel(g_samp_lin, uv + float2( 1.0,  1.0) * inv_src, 0.0).r;
    float t  = g_src_tex.SampleLevel(g_samp_lin, uv + float2( 0.0, -1.0) * inv_src, 0.0).r;
    float b  = g_src_tex.SampleLevel(g_samp_lin, uv + float2( 0.0,  1.0) * inv_src, 0.0).r;
    float l  = g_src_tex.SampleLevel(g_samp_lin, uv + float2(-1.0,  0.0) * inv_src, 0.0).r;
    float r  = g_src_tex.SampleLevel(g_samp_lin, uv + float2( 1.0,  0.0) * inv_src, 0.0).r;

    float out_y = (4.0 * c + 2.0 * (t + b + l + r) + (tl + tr + bl + br)) * (1.0 / 16.0);
    g_dst_luma[gid.xy] = au2_sanitize_scalar(out_y);
}
