#include "compkit_common.hlsli"

cbuffer CBBezierRoto : register(b0) {
    uint   g_width;
    uint   g_height;
    uint   g_seg_count;
    uint   g_invert;
    float  g_feather_inner;
    float  g_feather_outer;
    float  g_expansion;
    uint   g_view_mode;
    float4 g_seg_p01[8];
    float4 g_seg_p23[8];
};

Texture2D<float4>   g_src_color : register(t0);
RWTexture2D<float4> g_dst_color : register(u0);

float2 eval_cubic(float2 p0, float2 p1, float2 p2, float2 p3, float t) {
    float u  = 1.0 - t;
    float u2 = u * u;
    float t2 = t * t;
    return (u2 * u) * p0 + (3.0 * u2 * t) * p1 + (3.0 * u * t2) * p2 + (t2 * t) * p3;
}

[numthreads(16, 16, 1)]
void cs_bezier_roto(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_width || gid.y >= g_height) return;

    float2 p = float2(gid.xy) + 0.5;
    uint   n_segs = clamp(g_seg_count, 3u, 8u);

    float min_d2  = 1e20;
    int   winding = 0;

    static const uint  kSubDiv = 16u;
    static const float kInvSub = 1.0 / 16.0;

    for (uint s = 0u; s < n_segs; ++s) {
        float2 p0 = g_seg_p01[s].xy;
        float2 p1 = g_seg_p01[s].zw;
        float2 p2 = g_seg_p23[s].xy;
        float2 p3 = g_seg_p23[s].zw;

        float2 a = p0;
        for (uint k = 1u; k <= kSubDiv; ++k) {
            float  t = (float)k * kInvSub;
            float2 b = (k == kSubDiv) ? p3 : eval_cubic(p0, p1, p2, p3, t);

            float2 pa = p - a;
            float2 ba = b - a;
            float  denom = max(dot(ba, ba), 1e-8);
            float  h     = saturate(dot(pa, ba) / denom);
            float2 diff  = pa - ba * h;
            min_d2 = min(min_d2, dot(diff, diff));

            bool up = (a.y <= p.y) && (b.y > p.y);
            bool dn = (b.y <= p.y) && (a.y > p.y);
            if (up || dn) {
                float cross_v = (b.x - a.x) * (p.y - a.y) - (p.x - a.x) * (b.y - a.y);
                if (up && cross_v > 0.0) winding += 1;
                if (dn && cross_v < 0.0) winding -= 1;
            }

            a = b;
        }
    }

    bool  inside = (winding != 0);
    float dist   = sqrt(max(min_d2, 0.0));
    float sdf    = (inside ? -dist : dist) - g_expansion;

    float fi = max(g_feather_inner, 0.0);
    float fo = max(g_feather_outer, 0.0);
    float mask = 0.0;

    if (fi <= 0.5 && fo <= 0.5) {
        mask = saturate(0.5 - sdf);
    } else if (fi <= 0.01) {
        float t = saturate(1.0 - sdf / max(fo, 0.5));
        mask = t * t * (3.0 - 2.0 * t);
    } else if (fo <= 0.01) {
        float t = saturate(-sdf / max(fi, 0.5));
        mask = t * t * (3.0 - 2.0 * t);
    } else {
        float t = (sdf < 0.0)
            ? (0.5 + 0.5 * saturate(-sdf / fi))
            : (0.5 - 0.5 * saturate( sdf / fo));
        mask = t * t * (3.0 - 2.0 * t);
    }

    if (g_invert != 0u) {
        mask = 1.0 - mask;
    }
    mask = saturate(au2_sanitize_scalar(mask));

    float4 src = au2_sanitize_hdr_color(g_src_color.Load(int3((int)gid.x, (int)gid.y, 0)));

    if (g_view_mode == 1u) {
        g_dst_color[gid.xy] = float4(mask, mask, mask, 1.0);
        return;
    }
    if (g_view_mode == 2u) {
        float3 base_rgb = src.rgb * lerp(0.32, 1.0, mask);
        float  line_cov = saturate(1.5 - abs(sdf));
        float3 out_rgb  = lerp(base_rgb, float3(0.15, 0.95, 1.0), line_cov);
        g_dst_color[gid.xy] = au2_sanitize_hdr_color(float4(out_rgb, max(src.a, line_cov)));
        return;
    }

    g_dst_color[gid.xy] = au2_sanitize_hdr_color(float4(src.rgb * mask, src.a * mask));
}
