#include "gfxcore_common.hlsli"

cbuffer CBRcResolve : register(b0) {
    uint  g_img_w;
    uint  g_img_h;
    uint  g_atlas_w;
    uint  g_atlas_h;

    uint  g_base_spacing;
    float g_gi_intensity;
    float g_direct_mix;
    float g_alpha_glow;
};

Texture2D<float4>   g_src : register(t0);
Texture2D<float4>   g_c0  : register(t1);
RWTexture2D<float4> g_out : register(u0);

float4 sample_probe_c0(int2 pid, int2 max_p) {
    int2 pc = clamp(pid, int2(0, 0), max_p);
    int2 base = pc * 2;
    float4 r0 = g_c0.Load(int3(base + int2(0, 0), 0));
    float4 r1 = g_c0.Load(int3(base + int2(1, 0), 0));
    float4 r2 = g_c0.Load(int3(base + int2(0, 1), 0));
    float4 r3 = g_c0.Load(int3(base + int2(1, 1), 0));
    return (r0 + r1 + r2 + r3) * 0.25;
}

[numthreads(8, 8, 1)]
void csmain(uint3 tid : SV_DispatchThreadID) {
    if (tid.x >= g_img_w || tid.y >= g_img_h) {
        return;
    }

    float4 src = au2_sanitize_hdr_color(g_src.Load(int3(tid.xy, 0)));

    int2 max_p = int2((int)(g_atlas_w >> 1u) - 1, (int)(g_atlas_h >> 1u) - 1);
    float2 f_probe = ((float2(tid.xy) + 0.5) / float(max(g_base_spacing, 1u))) - 0.5;
    int2 p0 = int2(floor(f_probe));
    float2 w = saturate(f_probe - float2(p0));

    float4 c00 = sample_probe_c0(p0,                max_p);
    float4 c10 = sample_probe_c0(p0 + int2(1, 0),   max_p);
    float4 c01 = sample_probe_c0(p0 + int2(0, 1),   max_p);
    float4 c11 = sample_probe_c0(p0 + int2(1, 1),   max_p);

    float4 irr = lerp(lerp(c00, c10, w.x), lerp(c01, c11, w.x), w.y);
    float3 gi_rgb = max(irr.rgb, 0.0) * g_gi_intensity;

    float3 out_rgb = src.rgb * g_direct_mix + gi_rgb;
    float gi_lum = au2_luma(gi_rgb);
    float out_a = saturate(src.a + saturate(gi_lum * g_alpha_glow) * (1.0 - src.a));

    g_out[tid.xy] = au2_sanitize_hdr_color(float4(out_rgb, out_a));
}
