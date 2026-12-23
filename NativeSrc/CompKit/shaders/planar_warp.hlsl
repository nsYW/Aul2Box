// CompKit.aux2 - High-Quality Catmull-Rom Bicubic Planar Stabilizer Warp (cs_5_0)
// Applies One-Euro-filtered 2D similarity stabilization (translation + rotation + auto-zoom scale)

#include "compkit_common.hlsli"

cbuffer CBPlanarWarp : register(b0) {
    uint  g_width;
    uint  g_height;
    float g_dx;
    float g_dy;
    float g_cos_r;
    float g_sin_r;
    float g_inv_scale;
    uint  g_border_mode;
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

[numthreads(16, 16, 1)]
void cs_planar_warp(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_width || gid.y >= g_height) return;

    float2 dims = max(float2((float)g_width, (float)g_height), float2(1.0, 1.0));
    float2 ctr  = dims * 0.5;
    float2 p    = (float2(gid.xy) + 0.5) - ctr;

    float2 ps = p * g_inv_scale;
    float2 pr = float2(
        g_cos_r * ps.x - g_sin_r * ps.y,
        g_sin_r * ps.x + g_cos_r * ps.y
    );
    float2 src_p = pr + ctr + float2(g_dx, g_dy) - 0.5;

    int ix = (int)floor(src_p.x);
    int iy = (int)floor(src_p.y);
    float fx = src_p.x - (float)ix;
    float fy = src_p.y - (float)iy;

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
