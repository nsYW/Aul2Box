#include "smartfx_common.hlsli"

cbuffer CBDepthPyramid : register(b0) {
    uint  g_width;
    uint  g_height;
    float g_depth_scale;
    float g_perspective_w;
    float g_focus_w;
    float g_blur_radius;
    float g_edge_sigma;
    uint  g_step_stride;
};

Texture2D<float4>   g_src   : register(t0);
Texture2D<float4>   g_guide : register(t1);
RWTexture2D<float4> g_dst   : register(u0);

groupshared float4 s_col[18][18];

[numthreads(16, 16, 1)]
void cs_depth_cues(uint3 gid : SV_DispatchThreadID, uint3 gtid : SV_GroupThreadID, uint3 grp : SV_GroupID) {
    uint tid    = gtid.y * 16u + gtid.x;
    int  base_x = (int)(grp.x * 16u) - 1;
    int  base_y = (int)(grp.y * 16u) - 1;
    int  maxx   = max((int)g_width - 1, 0);
    int  maxy   = max((int)g_height - 1, 0);

    for (uint idx = tid; idx < 324u; idx += 256u) {
        uint ly = idx / 18u;
        uint lx = idx - ly * 18u;
        int  sx = clamp(base_x + (int)lx, 0, maxx);
        int  sy = clamp(base_y + (int)ly, 0, maxy);
        s_col[ly][lx] = au2_sanitize_hdr_color(g_src.Load(int3(sx, sy, 0)));
    }

    GroupMemoryBarrierWithGroupSync();

    if (gid.x >= g_width || gid.y >= g_height) return;

    uint cx = gtid.x + 1u;
    uint cy = gtid.y + 1u;

    float4 cc = s_col[cy][cx];
    float  yc = au2_luma(cc.rgb);

    float l_tl = au2_luma(s_col[cy - 1u][cx - 1u].rgb);
    float l_tc = au2_luma(s_col[cy - 1u][cx].rgb);
    float l_tr = au2_luma(s_col[cy - 1u][cx + 1u].rgb);
    float l_ml = au2_luma(s_col[cy][cx - 1u].rgb);
    float l_mr = au2_luma(s_col[cy][cx + 1u].rgb);
    float l_bl = au2_luma(s_col[cy + 1u][cx - 1u].rgb);
    float l_bc = au2_luma(s_col[cy + 1u][cx].rgb);
    float l_br = au2_luma(s_col[cy + 1u][cx + 1u].rgb);

    float gx = (l_tr + 2.0 * l_mr + l_br) - (l_tl + 2.0 * l_ml + l_bl);
    float gy = (l_bl + 2.0 * l_bc + l_br) - (l_tl + 2.0 * l_tc + l_tr);
    float focus_cue = saturate(sqrt(gx * gx + gy * gy) * 1.35);

    float2 uv = (float2(gid.xy) + 0.5) / max(float2((float)g_width, (float)g_height), float2(1.0, 1.0));
    float  ground_cue = saturate(uv.y * 0.75 + 0.125);
    float  radial_cue = saturate(1.0 - length((uv - 0.5) * float2(1.15, 1.15)));
    float  persp_cue  = lerp(ground_cue, radial_cue, 0.35);

    float cmax = max(cc.r, max(cc.g, cc.b));
    float cmin = min(cc.r, min(cc.g, cc.b));
    float sat  = (cmax > 1e-4) ? saturate((cmax - cmin) / (cmax + 0.05)) : 0.0;
    float warmth = saturate(0.5 + (cc.r - cc.b) * 0.45);
    float tone_l = saturate(yc / (1.0 + yc * 0.5));
    float chroma_cue = saturate(0.45 * tone_l + 0.35 * sat + 0.20 * warmth);

    float w_persp = saturate(g_perspective_w);
    float w_focus = saturate(g_focus_w);
    float raw_depth =
        chroma_cue * 0.48 +
        persp_cue  * (0.32 * w_persp + 0.10) +
        focus_cue  * (0.28 * w_focus + 0.08);

    raw_depth = saturate(raw_depth * (0.20 + 0.80 * cc.a)) * smoothstep(0.0, 0.05, cc.a + 0.001);

    g_dst[gid.xy] = au2_sanitize_hdr(float4(raw_depth, focus_cue, tone_l, cc.a));
}

[numthreads(16, 16, 1)]
void cs_depth_blur_h(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_width || gid.y >= g_height) return;

    int  cx   = (int)gid.x;
    int  cy   = (int)gid.y;
    int  maxx = max((int)g_width - 1, 0);
    int  stride = max((int)g_step_stride, 1);
    int  rad  = clamp((int)round(g_blur_radius), 1, 8);
    float inv_2ss = 0.5 / max(g_blur_radius * g_blur_radius * 0.35, 0.5);
    float inv_2sr = 0.5 / max(g_edge_sigma * g_edge_sigma, 0.0025);

    float4 c_center = au2_sanitize_hdr_color(g_guide.Load(int3(cx, cy, 0)));
    float3 g_center = c_center.rgb / (1.0 + c_center.rgb * 0.25);

    float4 acc  = float4(0.0, 0.0, 0.0, 0.0);
    float  wsum = 0.0;

    [loop]
    for (int dx = -rad; dx <= rad; ++dx) {
        int sx = clamp(cx + dx * stride, 0, maxx);
        float4 d_s = au2_sanitize_hdr(g_src.Load(int3(sx, cy, 0)));
        float4 c_s = au2_sanitize_hdr_color(g_guide.Load(int3(sx, cy, 0)));
        float3 g_s = c_s.rgb / (1.0 + c_s.rgb * 0.25);

        float3 diff_c = g_s - g_center;
        float  diff_a = c_s.a - c_center.a;
        float  r2 = dot(diff_c, diff_c) + diff_a * diff_a * 2.0;
        float  f_dx = (float)dx;
        float  w = exp(-(f_dx * f_dx) * inv_2ss - r2 * inv_2sr);

        acc  += d_s * w;
        wsum += w;
    }

    float4 res = (wsum > SAI_EPS) ? (acc / wsum) : au2_sanitize_hdr(g_src.Load(int3(cx, cy, 0)));
    res.r = saturate(res.r);
    g_dst[gid.xy] = au2_sanitize_hdr(res);
}

[numthreads(16, 16, 1)]
void cs_depth_blur_v(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_width || gid.y >= g_height) return;

    int  cx   = (int)gid.x;
    int  cy   = (int)gid.y;
    int  maxy = max((int)g_height - 1, 0);
    int  stride = max((int)g_step_stride, 1);
    int  rad  = clamp((int)round(g_blur_radius), 1, 8);
    float inv_2ss = 0.5 / max(g_blur_radius * g_blur_radius * 0.35, 0.5);
    float inv_2sr = 0.5 / max(g_edge_sigma * g_edge_sigma, 0.0025);

    float4 c_center = au2_sanitize_hdr_color(g_guide.Load(int3(cx, cy, 0)));
    float3 g_center = c_center.rgb / (1.0 + c_center.rgb * 0.25);

    float4 acc  = float4(0.0, 0.0, 0.0, 0.0);
    float  wsum = 0.0;

    [loop]
    for (int dy = -rad; dy <= rad; ++dy) {
        int sy = clamp(cy + dy * stride, 0, maxy);
        float4 d_s = au2_sanitize_hdr(g_src.Load(int3(cx, sy, 0)));
        float4 c_s = au2_sanitize_hdr_color(g_guide.Load(int3(cx, sy, 0)));
        float3 g_s = c_s.rgb / (1.0 + c_s.rgb * 0.25);

        float3 diff_c = g_s - g_center;
        float  diff_a = c_s.a - c_center.a;
        float  r2 = dot(diff_c, diff_c) + diff_a * diff_a * 2.0;
        float  f_dy = (float)dy;
        float  w = exp(-(f_dy * f_dy) * inv_2ss - r2 * inv_2sr);

        acc  += d_s * w;
        wsum += w;
    }

    float4 res = (wsum > SAI_EPS) ? (acc / wsum) : au2_sanitize_hdr(g_src.Load(int3(cx, cy, 0)));
    res.r = saturate(res.r);
    g_dst[gid.xy] = au2_sanitize_hdr(res);
}
