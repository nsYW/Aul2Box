// CompKit.aux2 - Multi-Spline Keyframeable Bezier Roto Mask w/ Boolean Ops, Per-Edge Feather & Planar Track Homography (cs_5_0)

#include "compkit_common.hlsli"

struct RotoShapeGpu {
    uint4  meta;           // x=seg_count(3..8), y=bool_op(0=Add,1=Sub,2=Intersect), z=invert, w=enabled
    float4 params;         // x=feather_inner, y=feather_outer, z=expansion, w=opacity
    float4 aabb;           // x=min_x, y=min_y, z=max_x, w=max_y (padded by feather+expansion for fast early-out)
    float4 seg_p01[8];     // xy=p0, zw=p1
    float4 seg_p23[8];     // xy=p2, zw=p3
    float4 edge_f03;       // per-vertex edge feather multipliers for nodes 0..3
    float4 edge_f47;       // per-vertex edge feather multipliers for nodes 4..7
};

cbuffer CBBezierRoto : register(b0) {
    uint         g_width;
    uint         g_height;
    uint         g_shape_count;
    uint         g_global_invert;
    uint         g_view_mode;
    uint         g_use_homography;
    uint         g_pad0;
    uint         g_pad1;
    float4       g_inv_h0;       // 3x3 inverse planar-track homography row 0 (xyz)
    float4       g_inv_h1;       // row 1 (xyz)
    float4       g_inv_h2;       // row 2 (xyz)
    RotoShapeGpu g_shapes[8];
};

Texture2D<float4>   g_src_color : register(t0);
RWTexture2D<float4> g_dst_color : register(u0);

float2 eval_cubic(float2 p0, float2 p1, float2 p2, float2 p3, float t) {
    float u  = 1.0 - t;
    float u2 = u * u;
    float t2 = t * t;
    return (u2 * u) * p0 + (3.0 * u2 * t) * p1 + (3.0 * u * t2) * p2 + (t2 * t) * p3;
}

float get_node_feather(RotoShapeGpu sh, uint idx) {
    if (idx == 0u) return sh.edge_f03.x;
    if (idx == 1u) return sh.edge_f03.y;
    if (idx == 2u) return sh.edge_f03.z;
    if (idx == 3u) return sh.edge_f03.w;
    if (idx == 4u) return sh.edge_f47.x;
    if (idx == 5u) return sh.edge_f47.y;
    if (idx == 6u) return sh.edge_f47.z;
    return sh.edge_f47.w;
}

float eval_shape_mask(RotoShapeGpu sh, float2 p, out float out_abs_sdf) {
    out_abs_sdf = 1e6;

    // Fast AABB early-out when pixel lies completely outside padded shape bounding box
    if (p.x < sh.aabb.x || p.x > sh.aabb.z || p.y < sh.aabb.y || p.y > sh.aabb.w) {
        return (sh.meta.z != 0u) ? 1.0 : 0.0;
    }

    uint  n_segs  = clamp(sh.meta.x, 3u, 8u);
    float min_d2  = 1e20;
    float best_ef = 1.0;
    int   winding = 0;

    static const uint  kSubDiv = 16u;
    static const float kInvSub = 1.0 / 16.0;

    for (uint s = 0u; s < n_segs; ++s) {
        float2 p0 = sh.seg_p01[s].xy;
        float2 p1 = sh.seg_p01[s].zw;
        float2 p2 = sh.seg_p23[s].xy;
        float2 p3 = sh.seg_p23[s].zw;

        uint  next_s = (s + 1u < n_segs) ? (s + 1u) : 0u;
        float ef0    = max(get_node_feather(sh, s), 0.05);
        float ef1    = max(get_node_feather(sh, next_s), 0.05);

        float2 a = p0;
        float  t_prev = 0.0;
        for (uint k = 1u; k <= kSubDiv; ++k) {
            float  t = (float)k * kInvSub;
            float2 b = (k == kSubDiv) ? p3 : eval_cubic(p0, p1, p2, p3, t);

            float2 pa    = p - a;
            float2 ba    = b - a;
            float  denom = max(dot(ba, ba), 1e-8);
            float  h     = saturate(dot(pa, ba) / denom);
            float2 diff  = pa - ba * h;
            float  d2    = dot(diff, diff);
            if (d2 < min_d2) {
                min_d2  = d2;
                float tc = lerp(t_prev, t, h);
                best_ef  = lerp(ef0, ef1, tc);
            }

            bool up = (a.y <= p.y) && (b.y > p.y);
            bool dn = (b.y <= p.y) && (a.y > p.y);
            if (up || dn) {
                float cross_v = (b.x - a.x) * (p.y - a.y) - (p.x - a.x) * (b.y - a.y);
                if (up && cross_v > 0.0) winding += 1;
                if (dn && cross_v < 0.0) winding -= 1;
            }

            a = b;
            t_prev = t;
        }
    }

    bool  inside = (winding != 0);
    float dist   = sqrt(max(min_d2, 0.0));
    float sdf    = (inside ? -dist : dist) - sh.params.z;
    out_abs_sdf  = abs(sdf);

    float fi = max(sh.params.x * best_ef, 0.0);
    float fo = max(sh.params.y * best_ef, 0.0);
    float m  = 0.0;

    if (fi <= 0.5 && fo <= 0.5) {
        m = saturate(0.5 - sdf);
    } else if (fi <= 0.01) {
        float t = saturate(1.0 - sdf / max(fo, 0.5));
        m = t * t * (3.0 - 2.0 * t);
    } else if (fo <= 0.01) {
        float t = saturate(-sdf / max(fi, 0.5));
        m = t * t * (3.0 - 2.0 * t);
    } else {
        float t = (sdf < 0.0)
            ? (0.5 + 0.5 * saturate(-sdf / fi))
            : (0.5 - 0.5 * saturate( sdf / fo));
        m = t * t * (3.0 - 2.0 * t);
    }

    if (sh.meta.z != 0u) {
        m = 1.0 - m;
    }
    return saturate(au2_sanitize_scalar(m));
}

[numthreads(16, 16, 1)]
void cs_bezier_roto(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_width || gid.y >= g_height) return;

    float2 p = float2(gid.xy) + 0.5;
    if (g_use_homography != 0u) {
        float3 hp = float3(
            dot(g_inv_h0.xyz, float3(p.x, p.y, 1.0)),
            dot(g_inv_h1.xyz, float3(p.x, p.y, 1.0)),
            dot(g_inv_h2.xyz, float3(p.x, p.y, 1.0))
        );
        float inv_w = (abs(hp.z) > 1e-5) ? (1.0 / hp.z) : 1.0;
        p = hp.xy * inv_w;
    }

    uint  n_shapes    = clamp(g_shape_count, 1u, 8u);
    float mask        = 0.0;
    bool  has_applied = false;
    float min_edge_d  = 1e6;

    for (uint i = 0u; i < n_shapes; ++i) {
        if (g_shapes[i].meta.w == 0u) continue;
        float abs_sdf = 1e6;
        float sm      = eval_shape_mask(g_shapes[i], p, abs_sdf);
        float opac    = saturate(g_shapes[i].params.w);
        min_edge_d    = min(min_edge_d, abs_sdf);

        uint op = g_shapes[i].meta.y;
        if (!has_applied) {
            mask        = (op == 1u) ? saturate(1.0 - sm * opac) : (sm * opac);
            has_applied = true;
        } else if (op == 0u) {
            // Add (Union)
            mask = max(mask, sm * opac);
        } else if (op == 1u) {
            // Subtract (Punch hole)
            mask = saturate(mask * (1.0 - sm * opac));
        } else {
            // Intersect
            mask = min(mask, lerp(1.0, sm, opac));
        }
    }

    if (g_global_invert != 0u) {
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
        float  line_cov = saturate(1.5 - min_edge_d);
        float3 out_rgb  = lerp(base_rgb, float3(0.15, 0.95, 1.0), line_cov);
        g_dst_color[gid.xy] = au2_sanitize_hdr_color(float4(out_rgb, max(src.a, line_cov)));
        return;
    }

    g_dst_color[gid.xy] = au2_sanitize_hdr_color(float4(src.rgb * mask, src.a * mask));
}
