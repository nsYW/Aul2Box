#include "sopt_common.hlsli"

cbuffer CBBlur : register(b0) {
    uint  g_dst_w;
    uint  g_dst_h;
    uint  g_src_w;
    uint  g_src_h;
    float g_radius;
    float g_sigma;
    float g_aniso_x;
    float g_aniso_y;
    uint  g_keep_alpha;
    uint  g_pad0;
    uint  g_pad1;
    uint  g_pad2;
};

Texture2D<float4>   g_src  : register(t0);
Texture2D<float4>   g_orig : register(t1);
RWTexture2D<float4> g_dst  : register(u0);
SamplerState        g_samp : register(s0);

static const uint GAUSS_MAX_R = 24u;
groupshared float4 s_col_tile[80][8];

[numthreads(8, 32, 1)]
void cs_gauss_v(uint3 gid : SV_DispatchThreadID, uint3 gtid : SV_GroupThreadID, uint3 grp : SV_GroupID) {
    // A 32-pixel span has one halo on each side. Most radii fit in
    // two cooperative loads per lane; only the outer ring needs a third.
    const uint halo = g_radius <= 8.0 ? 8u : (g_radius <= 16.0 ? 16u : GAUSS_MAX_R);
    int base_y = (int)(grp.y * 32u) - (int)halo;
    int sx     = clamp((int)gid.x, 0, max((int)g_src_w - 1, 0));
    int max_y  = max((int)g_src_h - 1, 0);

    [unroll]
    for (uint k = 0u; k < 3u; ++k) {
        uint ly = gtid.y + k * 32u;
        if (ly >= 32u + 2u*halo) continue;
        int  sy = clamp(base_y + (int)ly, 0, max_y);
        s_col_tile[ly][gtid.x] = au2_sanitize_hdr_color(g_src.Load(int3(sx, sy, 0)));
    }

    GroupMemoryBarrierWithGroupSync();

    if (gid.x >= g_dst_w || gid.y >= g_dst_h) return;

    int r = clamp((int)ceil(g_radius), 0, (int)GAUSS_MAX_R);
    uint center_ly = gtid.y + halo;

    float4 out_c;
    if (r == 0 || g_sigma < 1e-4) {
        out_c = s_col_tile[center_ly][gtid.x];
    } else {
        float inv_2sig2 = 0.5 / max(g_sigma * g_sigma, 1e-4);
        float4 acc  = s_col_tile[center_ly][gtid.x];
        float  wsum = 1.0;

        [loop]
        for (int d = 1; d <= r; ++d) {
            float fd = (float)d;
            float w  = exp(-(fd * fd) * inv_2sig2);
            float4 c_neg = s_col_tile[(uint)((int)center_ly - d)][gtid.x];
            float4 c_pos = s_col_tile[(uint)((int)center_ly + d)][gtid.x];
            acc  += (c_neg + c_pos) * w;
            wsum += 2.0 * w;
        }
        // The central 49 taps use LDS. Pair the tail taps with linear
        // filtering, using their weighted centroid so the discrete sum is exact.
        if (g_radius > 24.0) {
            float2 inv_size = 1.0 / float2(g_src_w, g_src_h);
            float2 uv = (float2(gid.xy) + 0.5) * inv_size;
            [loop]
            for (int i = 25; i <= (int)ceil(g_radius); i += 2) {
                float2 x = float2(i, i+1);
                float2 wt = exp(-x*x*inv_2sig2) * saturate(g_radius-x+1.0);
                float wpair = wt.x + wt.y;
                float dist = x.x + wt.y / max(wpair, SOPT_EPS);
                float2 offset = float2(0,dist) * inv_size;
                float4 neg = au2_sanitize_hdr_color(g_src.SampleLevel(g_samp, uv-offset, 0));
                float4 pos = au2_sanitize_hdr_color(g_src.SampleLevel(g_samp, uv+offset, 0));
                acc += (neg+pos)*wpair;
                wsum += 2*wpair;
            }
        }
        out_c = acc / max(wsum, SOPT_EPS);
    }

    if (g_keep_alpha != 0u) {
        float4 orig_c = au2_sanitize_hdr_color(g_orig.Load(int3(gid.xy, 0)));
        float3 unpre  = au2_unpremul(out_c);
        out_c = float4(unpre * orig_c.a, orig_c.a);
    }

    g_dst[gid.xy] = au2_sanitize_hdr_color(out_c);
}

[numthreads(16, 16, 1)]
void cs_kawase_up(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_dst_w || gid.y >= g_dst_h) return;

    float2 inv_dst = float2(1.0 / max((float)g_dst_w, 1.0), 1.0 / max((float)g_dst_h, 1.0));
    float2 uv      = (float2(gid.xy) + 0.5) * inv_dst;
    float2 hp      = inv_dst * max(g_radius, 0.5) * float2(g_aniso_x, g_aniso_y);

    float4 c0 = au2_sanitize_hdr_color(g_src.SampleLevel(g_samp, uv + float2(-hp.x * 2.0, 0.0), 0.0));
    float4 c1 = au2_sanitize_hdr_color(g_src.SampleLevel(g_samp, uv + float2(-hp.x,  hp.y), 0.0)) * 2.0;
    float4 c2 = au2_sanitize_hdr_color(g_src.SampleLevel(g_samp, uv + float2( 0.0,  hp.y * 2.0), 0.0));
    float4 c3 = au2_sanitize_hdr_color(g_src.SampleLevel(g_samp, uv + float2( hp.x,  hp.y), 0.0)) * 2.0;
    float4 c4 = au2_sanitize_hdr_color(g_src.SampleLevel(g_samp, uv + float2( hp.x * 2.0, 0.0), 0.0));
    float4 c5 = au2_sanitize_hdr_color(g_src.SampleLevel(g_samp, uv + float2( hp.x, -hp.y), 0.0)) * 2.0;
    float4 c6 = au2_sanitize_hdr_color(g_src.SampleLevel(g_samp, uv + float2( 0.0, -hp.y * 2.0), 0.0));
    float4 c7 = au2_sanitize_hdr_color(g_src.SampleLevel(g_samp, uv + float2(-hp.x, -hp.y), 0.0)) * 2.0;

    float4 out_c = (c0 + c1 + c2 + c3 + c4 + c5 + c6 + c7) * (1.0 / 12.0);

    if (g_keep_alpha != 0u) {
        float4 orig_c = au2_sanitize_hdr_color(g_orig.Load(int3(gid.xy, 0)));
        float3 unpre  = au2_unpremul(out_c);
        out_c = float4(unpre * orig_c.a, orig_c.a);
    }

    g_dst[gid.xy] = au2_sanitize_hdr_color(out_c);
}
