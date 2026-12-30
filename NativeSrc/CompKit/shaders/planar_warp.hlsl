// CompKit.aux2 - High-Quality Catmull-Rom Bicubic 3x3 Homography & 6-DOF Affine Warp (cs_5_0)
// Serves BOTH the 6-DOF Zero-Stall Async Stabilizer AND the 4-Point Perspective Planar Tracker!

#include "compkit_common.hlsli"

cbuffer CBPlanarWarp : register(b0) {
    uint   g_width;
    uint   g_height;
    uint   g_border_mode;
    uint   g_overlay_mode; // 0=Warp only, 1=Tracked quad overlay, 2=Local mesh stabilization
    float4 g_h_row0;       // Inverse 3x3 homography/affine row 0: src_x = dot(row0.xyz, (dst_x, dst_y, 1)) / w
    float4 g_h_row1;       // Inverse 3x3 homography/affine row 1
    float4 g_h_row2;       // Inverse 3x3 homography/affine row 2 (0, 0, 1 for pure 6-DOF affine)
    float4 g_quad_c01;     // Overlay corners TL(xy), TR(zw) in pixels
    float4 g_quad_c23;     // Overlay corners BR(xy), BL(zw) in pixels
    float4 g_grid[32];     // Pairs of row-major 8x8 residual displacements
};

Texture2D<float4>   g_src_color : register(t0);
RWTexture2D<float4> g_dst_color : register(u0);

float4 fetch_border(int x, int y, int w, int h) {
    float4 out_col = float4(0.0, 0.0, 0.0, 0.0);
    if (g_border_mode == 2u) {
        if (x >= 0 && x < w && y >= 0 && y < h) {
            out_col = au2_sanitize_hdr_color(g_src_color.Load(int3(x, y, 0)));
        }
    } else if (g_border_mode == 1u) {
        int mx = x;
        int my = y;
        if (mx < 0)  mx = -mx;
        if (my < 0)  my = -my;
        if (mx >= w) mx = max(2 * (w - 1) - mx, 0);
        if (my >= h) my = max(2 * (h - 1) - my, 0);
        mx = clamp(mx, 0, max(w - 1, 0));
        my = clamp(my, 0, max(h - 1, 0));
        out_col = au2_sanitize_hdr_color(g_src_color.Load(int3(mx, my, 0)));
    } else {
        int cx = clamp(x, 0, max(w - 1, 0));
        int cy = clamp(y, 0, max(h - 1, 0));
        out_col = au2_sanitize_hdr_color(g_src_color.Load(int3(cx, cy, 0)));
    }
    return out_col;
}

float4 catmull_weights(float t) {
    float t2 = t * t;
    float t3 = t2 * t;
    return float4(
        -0.5 * t + t2 - 0.5 * t3,
         1.0 - 2.5 * t2 + 1.5 * t3,
         0.5 * t + 2.0 * t2 - 1.5 * t3,
        -0.5 * t2 + 0.5 * t3
    );
}

float2 grid_offset(uint index) {
    float4 pair = g_grid[index >> 1u];
    return (index & 1u) == 0u ? pair.xy : pair.zw;
}

float seg_dist(float2 p, float2 a, float2 b) {
    float2 pa = p - a;
    float2 ba = b - a;
    float  h  = saturate(dot(pa, ba) / max(dot(ba, ba), 1e-6));
    return length(pa - ba * h);
}

[numthreads(16, 16, 1)]
void cs_planar_warp(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_width || gid.y >= g_height) return;

    float2 p_dst = float2(gid.xy) + 0.5;

    if (g_overlay_mode == 1u) {
        float4 src = au2_sanitize_hdr_color(g_src_color.Load(int3((int)gid.x, (int)gid.y, 0)));
        float2 tl = g_quad_c01.xy;
        float2 tr = g_quad_c01.zw;
        float2 br = g_quad_c23.xy;
        float2 bl = g_quad_c23.zw;
        float d_edge = min(min(seg_dist(p_dst, tl, tr), seg_dist(p_dst, tr, br)),
                           min(seg_dist(p_dst, br, bl), seg_dist(p_dst, bl, tl)));
        float d_pt   = min(min(length(p_dst - tl), length(p_dst - tr)),
                           min(length(p_dst - br), length(p_dst - bl)));
        float line_a = saturate(1.75 - d_edge);
        float pt_a   = saturate(4.5 - d_pt);
        float3 col   = lerp(src.rgb, float3(0.15, 0.95, 1.0), line_a);
        col          = lerp(col,     float3(1.0, 0.72, 0.15), pt_a);
        g_dst_color[gid.xy] = au2_sanitize_hdr_color(float4(col, max(src.a, max(line_a, pt_a))));
        return;
    }

    float3 hp = float3(
        dot(g_h_row0.xyz, float3(p_dst.x, p_dst.y, 1.0)),
        dot(g_h_row1.xyz, float3(p_dst.x, p_dst.y, 1.0)),
        dot(g_h_row2.xyz, float3(p_dst.x, p_dst.y, 1.0))
    );
    if (abs(hp.z) < 1e-5) {
        g_dst_color[gid.xy] = float4(0.0, 0.0, 0.0, 0.0);
        return;
    }

    float2 src_p = (hp.xy / hp.z) - 0.5;
    if (g_overlay_mode == 2u) {
        // Sample in current-frame coordinates, after the global correction.
        float2 pos = clamp((src_p + 0.5) * 8.0 / float2(g_width, g_height) - 0.5, 0.0, 7.0);
        uint2 cell = min(uint2(pos), uint2(6u, 6u));
        float2 t = pos - float2(cell);
        uint i = cell.y * 8u + cell.x;
        src_p += lerp(lerp(grid_offset(i), grid_offset(i+1u), t.x),
                      lerp(grid_offset(i+8u), grid_offset(i+9u), t.x), t.y);
    }
    int    ix    = (int)floor(src_p.x);
    int    iy    = (int)floor(src_p.y);
    float  fx    = src_p.x - (float)ix;
    float  fy    = src_p.y - (float)iy;

    float4 wx = catmull_weights(fx);
    float4 wy = catmull_weights(fy);

    int iw = (int)g_width;
    int ih = (int)g_height;

    float4 sum = float4(0.0, 0.0, 0.0, 0.0);
    [unroll]
    for (int j = -1; j <= 2; ++j) {
        float4 row =
            wx.x * fetch_border(ix - 1, iy + j, iw, ih) +
            wx.y * fetch_border(ix + 0, iy + j, iw, ih) +
            wx.z * fetch_border(ix + 1, iy + j, iw, ih) +
            wx.w * fetch_border(ix + 2, iy + j, iw, ih);
        float wj = (j == -1) ? wy.x : ((j == 0) ? wy.y : ((j == 1) ? wy.z : wy.w));
        sum += row * wj;
    }

    g_dst_color[gid.xy] = au2_sanitize_hdr_color(sum);
}
