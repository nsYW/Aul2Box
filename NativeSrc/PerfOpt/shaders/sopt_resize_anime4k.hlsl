// PerfOpt.aux2 - Fast Crisp Lanczos-3 / Catmull-Rom Resize & Anime4K-v4 Restore-S Compute Shader
// Entry points: cs_resize, cs_anime4k (16x16+halo groupshared LDS tile-cached)

#include "sopt_common.hlsli"

cbuffer CBResizeAnime4K : register(b0) {
    uint  g_width;
    uint  g_height;
    uint  g_filter_mode;   // 0=Lanczos-3, 1=Catmull-Rom, 2=Bilinear
    float g_scale;
    float g_a4k_strength;
    float g_line_thin;
    float g_anti_ring;
    float g_pad0;
};

Texture2D<float4>   g_src  : register(t0);
RWTexture2D<float4> g_dst  : register(u0);
SamplerState        g_samp : register(s0);

float sinc_pi(float x) {
    float ax = abs(x);
    if (ax < 1e-5) return 1.0;
    float px = SOPT_PI * ax;
    return sin(px) / px;
}

float lanczos3(float x) {
    float ax = abs(x);
    if (ax >= 3.0) return 0.0;
    return sinc_pi(ax) * sinc_pi(ax * (1.0 / 3.0));
}

float catmull_rom(float x) {
    float ax = abs(x);
    if (ax < 1.0) {
        return (1.5 * ax - 2.5) * ax * ax + 1.0;
    }
    if (ax < 2.0) {
        return ((-0.5 * ax + 2.5) * ax - 4.0) * ax + 2.0;
    }
    return 0.0;
}

[numthreads(16, 16, 1)]
void cs_resize(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_width || gid.y >= g_height) return;

    float2 dims   = float2((float)g_width, (float)g_height);
    float2 center = dims * 0.5;
    float  inv_sc = 1.0 / max(g_scale, 0.05);
    float2 src_p  = (float2(gid.xy) + 0.5 - center) * inv_sc + center - 0.5;

    if (src_p.x < -0.5 || src_p.y < -0.5 || src_p.x > dims.x - 0.5 || src_p.y > dims.y - 0.5) {
        g_dst[gid.xy] = float4(0.0, 0.0, 0.0, 0.0);
        return;
    }

    if (g_filter_mode == 2u) {
        float2 uv = (src_p + 0.5) / dims;
        g_dst[gid.xy] = au2_sanitize_hdr_color(g_src.SampleLevel(g_samp, uv, 0.0));
        return;
    }

    int2  base  = (int2)floor(src_p);
    float2 f    = src_p - float2(base);
    int   maxx  = max((int)g_width - 1, 0);
    int   maxy  = max((int)g_height - 1, 0);

    int tap_min = (g_filter_mode == 0u) ? -2 : -1;
    int tap_max = (g_filter_mode == 0u) ?  3 :  2;

    float4 acc   = float4(0.0, 0.0, 0.0, 0.0);
    float  wsum  = 0.0;
    float4 cmin  = float4( 1e9,  1e9,  1e9,  1e9);
    float4 cmax  = float4(-1e9, -1e9, -1e9, -1e9);

    [loop]
    for (int dy = tap_min; dy <= tap_max; ++dy) {
        float wy = (g_filter_mode == 0u) ? lanczos3((float)dy - f.y) : catmull_rom((float)dy - f.y);
        int sy = clamp(base.y + dy, 0, maxy);
        [loop]
        for (int dx = tap_min; dx <= tap_max; ++dx) {
            float wx = (g_filter_mode == 0u) ? lanczos3((float)dx - f.x) : catmull_rom((float)dx - f.x);
            int sx = clamp(base.x + dx, 0, maxx);
            float4 s = au2_sanitize_hdr_color(g_src.Load(int3(sx, sy, 0)));
            float w = wx * wy;
            acc  += s * w;
            wsum += w;
            if (dx >= 0 && dx <= 1 && dy >= 0 && dy <= 1) {
                cmin = min(cmin, s);
                cmax = max(cmax, s);
            }
        }
    }

    float4 res = (abs(wsum) > SOPT_EPS) ? (acc / wsum) : au2_sanitize_hdr_color(g_src.Load(int3(clamp(base.x, 0, maxx), clamp(base.y, 0, maxy), 0)));
    float4 clamped = clamp(res, cmin, cmax);
    res = lerp(res, clamped, saturate(g_anti_ring));
    g_dst[gid.xy] = au2_sanitize_hdr_color(res);
}

groupshared float4 s_a4k_tile[20][20];
groupshared float  s_a4k_luma[20][20];

[numthreads(16, 16, 1)]
void cs_anime4k(uint3 gid : SV_DispatchThreadID, uint3 gtid : SV_GroupThreadID, uint3 grp : SV_GroupID) {
    uint tid    = gtid.y * 16u + gtid.x;
    int  base_x = (int)(grp.x * 16u) - 2;
    int  base_y = (int)(grp.y * 16u) - 2;
    int  maxx   = max((int)g_width - 1, 0);
    int  maxy   = max((int)g_height - 1, 0);

    for (uint idx = tid; idx < 400u; idx += 256u) {
        uint ly = idx / 20u;
        uint lx = idx - ly * 20u;
        int  sx = clamp(base_x + (int)lx, 0, maxx);
        int  sy = clamp(base_y + (int)ly, 0, maxy);
        float4 c = au2_sanitize_hdr_color(g_src.Load(int3(sx, sy, 0)));
        s_a4k_tile[ly][lx] = c;
        s_a4k_luma[ly][lx] = au2_luma(c.rgb);
    }

    GroupMemoryBarrierWithGroupSync();

    if (gid.x >= g_width || gid.y >= g_height) return;

    uint cx = gtid.x + 2u;
    uint cy = gtid.y + 2u;

    float4 cc = s_a4k_tile[cy][cx];
    float  lc = s_a4k_luma[cy][cx];

    float4 c_tl = s_a4k_tile[cy - 1u][cx - 1u]; float l_tl = s_a4k_luma[cy - 1u][cx - 1u];
    float4 c_tc = s_a4k_tile[cy - 1u][cx];      float l_tc = s_a4k_luma[cy - 1u][cx];
    float4 c_tr = s_a4k_tile[cy - 1u][cx + 1u]; float l_tr = s_a4k_luma[cy - 1u][cx + 1u];
    float4 c_ml = s_a4k_tile[cy][cx - 1u];      float l_ml = s_a4k_luma[cy][cx - 1u];
    float4 c_mr = s_a4k_tile[cy][cx + 1u];      float l_mr = s_a4k_luma[cy][cx + 1u];
    float4 c_bl = s_a4k_tile[cy + 1u][cx - 1u]; float l_bl = s_a4k_luma[cy + 1u][cx - 1u];
    float4 c_bc = s_a4k_tile[cy + 1u][cx];      float l_bc = s_a4k_luma[cy + 1u][cx];
    float4 c_br = s_a4k_tile[cy + 1u][cx + 1u]; float l_br = s_a4k_luma[cy + 1u][cx + 1u];

    float gx = (l_tr + 2.0 * l_mr + l_br) - (l_tl + 2.0 * l_ml + l_bl);
    float gy = (l_bl + 2.0 * l_bc + l_br) - (l_tl + 2.0 * l_tc + l_tr);
    float gmag = sqrt(gx * gx + gy * gy + SOPT_EPS);

    float4 n_min = min(cc, min(min(c_tc, c_bc), min(c_ml, c_mr)));
    float4 n_max = max(cc, max(max(c_tc, c_bc), max(c_ml, c_mr)));
    float4 n_min8 = min(n_min, min(min(c_tl, c_tr), min(c_bl, c_br)));
    float4 n_max8 = max(n_max, max(max(c_tl, c_tr), max(c_bl, c_br)));

    float4 avg_cross = (c_tc + c_bc + c_ml + c_mr) * 0.25;
    float4 avg_diag  = (c_tl + c_tr + c_bl + c_br) * 0.25;
    float4 blur3x3   = cc * 0.25 + avg_cross * 0.5 + avg_diag * 0.25;

    float l_min = min(lc, min(min(l_tc, l_bc), min(l_ml, l_mr)));
    float l_max = max(lc, max(max(l_tc, l_bc), max(l_ml, l_mr)));
    float contrast = saturate((l_max - l_min) / max(l_max, 0.125));
    float amp = sqrt(saturate(min(l_min, max(1.0 - l_max, 0.0)) / max(l_max, 1e-4)));

    float4 detail = cc - blur3x3;
    float  edge_gate = smoothstep(0.02, 0.18, gmag);
    float  sharp_gain = g_a4k_strength * (0.45 + 0.55 * amp) * (0.35 + 0.65 * contrast + 0.35 * edge_gate);
    float4 sharpened = cc + detail * sharp_gain;

    float l_avg = (l_tc + l_bc + l_ml + l_mr) * 0.25;
    float is_dark_line = saturate((l_avg - lc) * 4.0) * edge_gate;
    float4 thinned = lerp(sharpened, min(sharpened, n_min), saturate(g_line_thin * 0.5 * is_dark_line));

    float4 bounded = clamp(thinned, n_min8, n_max8);
    float4 out_c   = lerp(thinned, bounded, saturate(g_anti_ring));
    out_c.a        = cc.a;

    g_dst[gid.xy] = au2_sanitize_hdr_color(out_c);
}

// AMD FidelityFX CAS (Contrast Adaptive Sharpening, HDR-safe reversible-Reinhard 18x18 LDS tile)
groupshared float3 s_cas[18][18];

float3 sopt_hdr_compress(float3 c) {
    c = max(c, 0.0f);
    return c / (1.0f + c);
}

float3 sopt_hdr_decompress(float3 c) {
    c = clamp(c, 0.0f, 0.9998f);
    return c / max(1.0f - c, 2e-4f);
}

[numthreads(16, 16, 1)]
void cs_fidelityfx_cas(uint3 gid : SV_DispatchThreadID, uint3 gtid : SV_GroupThreadID, uint3 grp : SV_GroupID) {
    uint tid    = gtid.y * 16u + gtid.x;
    int  base_x = (int)(grp.x * 16u) - 1;
    int  base_y = (int)(grp.y * 16u) - 1;
    int  maxx   = max((int)g_width - 1, 0);
    int  maxy   = max((int)g_height - 1, 0);
    bool hdr_on = (g_pad0 >= 0.5f);

    for (uint idx = tid; idx < 324u; idx += 256u) {
        uint ly = idx / 18u;
        uint lx = idx - ly * 18u;
        int  sx = clamp(base_x + (int)lx, 0, maxx);
        int  sy = clamp(base_y + (int)ly, 0, maxy);
        float4 px = au2_sanitize_hdr_color(g_src.Load(int3(sx, sy, 0)));
        float3 straight = (px.a > 1e-5f) ? (px.rgb / px.a) : float3(0.0f, 0.0f, 0.0f);
        s_cas[ly][lx] = hdr_on ? sopt_hdr_compress(straight) : saturate(straight);
    }
    GroupMemoryBarrierWithGroupSync();

    if (gid.x >= g_width || gid.y >= g_height) return;

    uint cx = gtid.x + 1u;
    uint cy = gtid.y + 1u;
    float3 a = s_cas[cy - 1u][cx - 1u], b = s_cas[cy - 1u][cx], c = s_cas[cy - 1u][cx + 1u];
    float3 d = s_cas[cy     ][cx - 1u], e = s_cas[cy     ][cx], f = s_cas[cy     ][cx + 1u];
    float3 g = s_cas[cy + 1u][cx - 1u], h = s_cas[cy + 1u][cx], i = s_cas[cy + 1u][cx + 1u];

    float3 mn  = min(min(min(d, e), min(f, b)), h);
    float3 mn2 = min(mn, min(min(a, c), min(g, i)));
    mn += mn2;

    float3 mx  = max(max(max(d, e), max(f, b)), h);
    float3 mx2 = max(mx, max(max(a, c), max(g, i)));
    mx += mx2;

    float3 rcpM = rcp(max(mx, 1e-5f));
    float3 amp  = sqrt(saturate(min(mn, 2.0f - mx) * rcpM));

    float  sharp = saturate(g_a4k_strength);
    float  peak  = -rcp(lerp(8.0f, 5.0f, sharp));
    float3 w     = amp * peak;
    float3 out_c = saturate(((b + d + f + h) * w + e) * rcp(1.0f + 4.0f * w));

    if (hdr_on) {
        out_c = sopt_hdr_decompress(out_c);
    }
    float alpha = au2_sanitize_hdr_color(g_src.Load(int3(gid.xy, 0))).a;
    g_dst[gid.xy] = au2_sanitize_hdr_color(float4(out_c * alpha, alpha));
}
