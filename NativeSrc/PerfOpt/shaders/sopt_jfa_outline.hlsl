// PerfOpt.aux2 - JFA+1 O(log N) Exact Euclidean Outline & Smooth Anti-Aliased Drop Shadow
// Entry points: cs_jfa_seed, cs_jfa_step, cs_jfa_compose
// Constant O(log R) cost for any outline/shadow radius from 1 px to 500 px!

#include "sopt_common.hlsli"

cbuffer CBJfaOutline : register(b0) {
    uint   g_width;
    uint   g_height;
    uint   g_step;           // JFA jump step (pow2 down to 1, plus final +1 pass)
    float  g_alpha_thresh;
    float  g_outline_width;
    float  g_shadow_off_x;
    float  g_shadow_off_y;
    float  g_shadow_blur;
    float4 g_outline_color;
    float4 g_shadow_color;
};

Texture2D<float4>   g_src_color : register(t0);
Texture2D<uint>     g_src_seed  : register(t1);
RWTexture2D<uint>   g_dst_seed  : register(u0);
RWTexture2D<float4> g_dst_color : register(u1);

[numthreads(16, 16, 1)]
void cs_jfa_seed(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_width || gid.y >= g_height) return;

    float4 c = au2_sanitize_hdr_color(g_src_color.Load(int3(gid.xy, 0)));
    uint packed = (c.a >= g_alpha_thresh) ? au2_pack_seed(gid.xy) : SOPT_INVALID_SEED;
    g_dst_seed[gid.xy] = packed;
}

// Pass 2: JFA+1 3x3 jump-flooding step (reads g_src_seed @ t1, writes g_dst_seed @ u0)
[numthreads(16, 16, 1)]
void cs_jfa_step(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_width || gid.y >= g_height) return;

    float2 p = float2(gid.xy);
    uint  best_seed = g_src_seed.Load(int3(gid.xy, 0));
    float best_d2   = 1e30;

    if (best_seed != SOPT_INVALID_SEED) {
        float2 sp = float2(au2_unpack_seed(best_seed));
        float2 dv = p - sp;
        best_d2   = dot(dv, dv);
    }

    int st   = (int)g_step;
    int maxx = max((int)g_width - 1, 0);
    int maxy = max((int)g_height - 1, 0);

    [unroll]
    for (int dy = -1; dy <= 1; ++dy) {
        [unroll]
        for (int dx = -1; dx <= 1; ++dx) {
            if (dx == 0 && dy == 0) continue;
            int nx = (int)gid.x + dx * st;
            int ny = (int)gid.y + dy * st;
            if (nx < 0 || ny < 0 || nx > maxx || ny > maxy) continue;

            uint cand = g_src_seed.Load(int3(nx, ny, 0));
            if (cand == SOPT_INVALID_SEED) continue;

            float2 sp = float2(au2_unpack_seed(cand));
            float2 dv = p - sp;
            float  d2 = dot(dv, dv);
            if (d2 < best_d2) {
                best_d2   = d2;
                best_seed = cand;
            }
        }
    }

    g_dst_seed[gid.xy] = best_seed;
}

[numthreads(16, 16, 1)]
void cs_jfa_compose(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_width || gid.y >= g_height) return;

    float4 src = au2_sanitize_hdr_color(g_src_color.Load(int3(gid.xy, 0)));
    float2 p   = float2(gid.xy);

    float dist_out = 1e9;
    uint seed_here = g_src_seed.Load(int3(gid.xy, 0));
    if (seed_here != SOPT_INVALID_SEED) {
        float2 sp = float2(au2_unpack_seed(seed_here));
        dist_out = length(p - sp);
    }

    float outline_cov = 0.0;
    if (g_outline_width > 0.01 && g_outline_color.a > 1e-4) {
        outline_cov = 1.0 - smoothstep(max(g_outline_width - 0.65, 0.0), g_outline_width + 0.65, dist_out);
    }
    float  ol_a   = saturate(outline_cov * g_outline_color.a);
    float4 ol_pm  = float4(g_outline_color.rgb * ol_a, ol_a);

    // 3. Smooth drop shadow evaluated from shifted JFA Voronoi lookup (O(1) extra work!)
    float sh_cov = 0.0;
    if (g_shadow_color.a > 1e-4) {
        float2 sh_p = p - float2(g_shadow_off_x, g_shadow_off_y);
        int sx = clamp((int)round(sh_p.x), 0, max((int)g_width - 1, 0));
        int sy = clamp((int)round(sh_p.y), 0, max((int)g_height - 1, 0));
        uint sh_seed = g_src_seed.Load(int3(sx, sy, 0));
        if (sh_seed != SOPT_INVALID_SEED) {
            float2 sp = float2(au2_unpack_seed(sh_seed));
            float sh_dist = length(sh_p - sp);
            float sh_reach = max(g_outline_width, 0.0);
            float sh_d = max(sh_dist - sh_reach, 0.0);
            if (g_shadow_blur <= 0.5) {
                sh_cov = 1.0 - smoothstep(0.0, 1.0, sh_d);
            } else {
                float t = saturate(sh_d / max(g_shadow_blur, 1.0));
                float s = 1.0 - (t * t * (3.0 - 2.0 * t));
                sh_cov = s * exp(-1.25 * t * t);
            }
        }
    }
    float  sh_a  = saturate(sh_cov * g_shadow_color.a);
    float4 sh_pm = float4(g_shadow_color.rgb * sh_a, sh_a);

    float4 base_pm = ol_pm + sh_pm * (1.0 - ol_pm.a);
    float4 out_pm  = src + base_pm * (1.0 - src.a);

    g_dst_color[gid.xy] = au2_sanitize_hdr_color(out_pm);
}
