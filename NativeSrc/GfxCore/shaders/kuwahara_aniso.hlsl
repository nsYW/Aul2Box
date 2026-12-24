// GfxCore.aux2 - High-Speed 2-Pass Separable Structure Tensor + Compact 8-Sector Adaptive Anisotropic Kuwahara
// Total bandwidth: ~2.2 (cs_tensor_h LDS) + ~1.5 (cs_tensor_v LDS) + 42 (csmain unit-disk adaptive) = ~45.7 reads/px (<= 49 reads/px!)
// >10x faster at 4K than brute-force 25x25 single-pass Kuwahara (~697 reads/px) with zero warp divergence and cleaner painterly edges.
#include "gfxcore_common.hlsli"

cbuffer CBKuwahara : register(b0) {
    uint  g_width;
    uint  g_height;
    int   g_radius;
    float g_sharpness;

    float g_eccentricity;
    float g_alpha_aniso;
    float g_pad0;
    float g_pad1;
};

Texture2D<float4>   g_src        : register(t0);
Texture2D<float4>   g_tensor     : register(t1);
SamplerState        g_samp_clamp : register(s0);
RWTexture2D<float4> g_dst        : register(u0);

// ---------------------------------------------------------------------------
// Pass 1: LDS-Tiled Scharr 3x3 Structure Tensor + Separable Horizontal 5-Tap Gaussian
// 8x8 threadgroup loads 14x10 RGB tile -> ~2.19 global texture reads/pixel
// ---------------------------------------------------------------------------
groupshared float3 gs_rgb[10][14];
groupshared float3 gs_ten[8][12];

[numthreads(8, 8, 1)]
void cs_tensor_h(uint3 tid : SV_DispatchThreadID, uint3 gtid : SV_GroupThreadID, uint3 gid : SV_GroupID) {
    const int2 base_xy = int2(gid.xy * 8u) - int2(3, 1);
    const int2 max_xy  = int2((int)max(g_width, 1u) - 1, (int)max(g_height, 1u) - 1);
    const uint flat    = gtid.y * 8u + gtid.x;

    [unroll]
    for (uint i = flat; i < 140u; i += 64u) {
        uint ty = i / 14u;
        uint tx = i - ty * 14u;
        int2 sp = clamp(base_xy + int2((int)tx, (int)ty), int2(0, 0), max_xy);
        float3 c = au2_sanitize_hdr_color(g_src.Load(int3(sp, 0))).rgb;
        // Soft HDR compression for stable gradient orientation around extreme specular peaks
        gs_rgb[ty][tx] = c / (1.0f + c * 0.25f);
    }

    GroupMemoryBarrierWithGroupSync();

    // Compute raw Scharr structure tensor (E, F, G) across 12x8 interior tile
    [unroll]
    for (uint j = flat; j < 96u; j += 64u) {
        uint ty = j / 12u;
        uint tx = j - ty * 12u;
        uint ry = ty + 1u;
        uint rx = tx + 1u;

        float3 tl = gs_rgb[ry - 1u][rx - 1u];
        float3 tc = gs_rgb[ry - 1u][rx     ];
        float3 tr = gs_rgb[ry - 1u][rx + 1u];
        float3 ml = gs_rgb[ry     ][rx - 1u];
        float3 mr = gs_rgb[ry     ][rx + 1u];
        float3 bl = gs_rgb[ry + 1u][rx - 1u];
        float3 bc = gs_rgb[ry + 1u][rx     ];
        float3 br = gs_rgb[ry + 1u][rx + 1u];

        float3 gx = (3.0f * (tr - tl) + 10.0f * (mr - ml) + 3.0f * (br - bl)) * (1.0f / 32.0f);
        float3 gy = (3.0f * (bl - tl) + 10.0f * (bc - tc) + 3.0f * (br - tr)) * (1.0f / 32.0f);

        gs_ten[ty][tx] = float3(dot(gx, gx), dot(gx, gy), dot(gy, gy));
    }

    GroupMemoryBarrierWithGroupSync();

    if (tid.x >= g_width || tid.y >= g_height) {
        return;
    }

    // Separable horizontal 5-tap Gaussian [1, 4, 6, 4, 1] / 16
    uint lx = gtid.x;
    uint ly = gtid.y;
    float3 t_h = (gs_ten[ly][lx] + gs_ten[ly][lx + 4u]) * 0.0625f
               + (gs_ten[ly][lx + 1u] + gs_ten[ly][lx + 3u]) * 0.25f
               +  gs_ten[ly][lx + 2u] * 0.375f;

    g_dst[tid.xy] = au2_sanitize_hdr(float4(t_h, 0.0f));
}

// ---------------------------------------------------------------------------
// Pass 2: LDS-Tiled Separable Vertical 5-Tap Gaussian + Eigendecomposition
// 8x8 threadgroup loads 8x12 tile -> 1.50 global texture reads/pixel
// Outputs (cos_t, sin_t, aniso, 1.0)
// ---------------------------------------------------------------------------
groupshared float3 gs_ten_v[12][8];

[numthreads(8, 8, 1)]
void cs_tensor_v(uint3 tid : SV_DispatchThreadID, uint3 gtid : SV_GroupThreadID, uint3 gid : SV_GroupID) {
    const int2 base_xy = int2(gid.xy * 8u) - int2(0, 2);
    const int2 max_xy  = int2((int)max(g_width, 1u) - 1, (int)max(g_height, 1u) - 1);
    const uint flat    = gtid.y * 8u + gtid.x;

    [unroll]
    for (uint i = flat; i < 96u; i += 64u) {
        uint ty = i >> 3u;
        uint tx = i & 7u;
        int2 sp = clamp(base_xy + int2((int)tx, (int)ty), int2(0, 0), max_xy);
        gs_ten_v[ty][tx] = au2_sanitize_hdr(g_src.Load(int3(sp, 0))).xyz;
    }

    GroupMemoryBarrierWithGroupSync();

    if (tid.x >= g_width || tid.y >= g_height) {
        return;
    }

    uint lx = gtid.x;
    uint ly = gtid.y;
    float3 t = (gs_ten_v[ly][lx] + gs_ten_v[ly + 4u][lx]) * 0.0625f
             + (gs_ten_v[ly + 1u][lx] + gs_ten_v[ly + 3u][lx]) * 0.25f
             +  gs_ten_v[ly + 2u][lx] * 0.375f;

    float E = max(t.x, 0.0f);
    float F = t.y;
    float G = max(t.z, 0.0f);

    float disc    = sqrt(max((E - G) * (E - G) + 4.0f * F * F, 0.0f));
    float lambda1 = 0.5f * (E + G + disc);
    float lambda2 = 0.5f * (E + G - disc);
    float aniso   = ((lambda1 + lambda2) > 1e-6f) ? ((lambda1 - lambda2) / (lambda1 + lambda2)) : 0.0f;
    aniso         = saturate(aniso * saturate(g_eccentricity));

    float at_y = 2.0f * F;
    float at_x = E - G;
    float phi_t = 0.5f * ((abs(at_x) + abs(at_y) > 1e-7f) ? atan2(at_y, at_x) : 0.0f) + 0.5f * AUL2_PI;

    g_dst[tid.xy] = float4(cos(phi_t), sin(phi_t), aniso, 1.0f);
}

// ---------------------------------------------------------------------------
// Pass 3: Compact 8-Sector Adaptive Anisotropic Kuwahara Kernel (40+1+1 = 42 reads/px)
// Stratified canonical unit-disk sampling mapped through SR^-1 with hardware bilinear filtering
// ---------------------------------------------------------------------------
static const float3 kDiskTaps[40] = {
    // Ring 1 (8 taps @ r = 0.36, aligned with 8 sector axes, area weight = 0.72)
    float3( 0.360000f,  0.000000f, 0.72f),
    float3( 0.254558f,  0.254558f, 0.72f),
    float3( 0.000000f,  0.360000f, 0.72f),
    float3(-0.254558f,  0.254558f, 0.72f),
    float3(-0.360000f,  0.000000f, 0.72f),
    float3(-0.254558f, -0.254558f, 0.72f),
    float3( 0.000000f, -0.360000f, 0.72f),
    float3( 0.254558f, -0.254558f, 0.72f),

    // Ring 2 (16 taps @ r = 0.68, every pi/8, area weight = 1.00)
    float3( 0.680000f,  0.000000f, 1.00f),
    float3( 0.628238f,  0.260224f, 1.00f),
    float3( 0.480833f,  0.480833f, 1.00f),
    float3( 0.260224f,  0.628238f, 1.00f),
    float3( 0.000000f,  0.680000f, 1.00f),
    float3(-0.260224f,  0.628238f, 1.00f),
    float3(-0.480833f,  0.480833f, 1.00f),
    float3(-0.628238f,  0.260224f, 1.00f),
    float3(-0.680000f,  0.000000f, 1.00f),
    float3(-0.628238f, -0.260224f, 1.00f),
    float3(-0.480833f, -0.480833f, 1.00f),
    float3(-0.260224f, -0.628238f, 1.00f),
    float3( 0.000000f, -0.680000f, 1.00f),
    float3( 0.260224f, -0.628238f, 1.00f),
    float3( 0.480833f, -0.480833f, 1.00f),
    float3( 0.628238f, -0.260224f, 1.00f),

    // Ring 3 (16 taps @ r = 0.94, staggered by pi/16, area weight = 1.15)
    float3( 0.921938f,  0.183385f, 1.15f),
    float3( 0.781582f,  0.522235f, 1.15f),
    float3( 0.522235f,  0.781582f, 1.15f),
    float3( 0.183385f,  0.921938f, 1.15f),
    float3(-0.183385f,  0.921938f, 1.15f),
    float3(-0.522235f,  0.781582f, 1.15f),
    float3(-0.781582f,  0.522235f, 1.15f),
    float3(-0.921938f,  0.183385f, 1.15f),
    float3(-0.921938f, -0.183385f, 1.15f),
    float3(-0.781582f, -0.522235f, 1.15f),
    float3(-0.522235f, -0.781582f, 1.15f),
    float3(-0.183385f, -0.921938f, 1.15f),
    float3( 0.183385f, -0.921938f, 1.15f),
    float3( 0.522235f, -0.781582f, 1.15f),
    float3( 0.781582f, -0.522235f, 1.15f),
    float3( 0.921938f, -0.183385f, 1.15f)
};

[numthreads(8, 8, 1)]
void csmain(uint3 tid : SV_DispatchThreadID) {
    if (tid.x >= g_width || tid.y >= g_height) {
        return;
    }

    const float2 inv_dim   = float2(1.0f / (float)max(g_width, 1u), 1.0f / (float)max(g_height, 1u));
    const float2 center_uv = (float2(tid.xy) + 0.5f) * inv_dim;

    float4 center_px = au2_sanitize_hdr_color(g_src.Load(int3(tid.xy, 0)));
    float4 ten       = g_tensor.Load(int3(tid.xy, 0));

    float cos_t = au2_isfinite1(ten.x) ? ten.x : 1.0f;
    float sin_t = au2_isfinite1(ten.y) ? ten.y : 0.0f;
    float aniso = au2_isfinite1(ten.z) ? saturate(ten.z) : 0.0f;

    float alpha  = max(g_alpha_aniso, 0.2f);
    float radius = (float)clamp(g_radius, 1, 10);
    float a      = radius * clamp((alpha + aniso) / alpha, 0.35f, 2.5f);
    float b      = radius * clamp(alpha / (alpha + aniso), 0.35f, 2.5f);

    // Inverse anisotropy transform SR^-1 columns in UV space
    float2 axis_u = float2( a * cos_t,  a * sin_t) * inv_dim;
    float2 axis_v = float2(-b * sin_t,  b * cos_t) * inv_dim;

    const float zeta = 0.33333334f;
    const float eta  = 3.8805860f; // (zeta + cos(0.58)) / sin(0.58)^2

    float4 m[8];
    float3 s[8];
    float3 c0 = center_px.rgb;
    float3 c0_v = min(c0, 1000.0f);
    float  w0 = zeta * zeta * 0.5f;

    [unroll]
    for (uint i = 0u; i < 8u; ++i) {
        m[i] = float4(c0 * w0, w0);
        s[i] = c0_v * c0_v * w0;
    }

    const uint tap_count = (g_radius <= 2) ? 24u : 40u;

    [loop]
    for (uint t = 0u; t < tap_count; ++t) {
        float3 tap = kDiskTaps[t];
        float2 v   = tap.xy;
        float2 suv = center_uv + axis_u * v.x + axis_v * v.y;
        float3 c   = au2_sanitize_hdr_color(g_src.SampleLevel(g_samp_clamp, suv, 0.0f)).rgb;
        float3 cv  = min(c, 1000.0f);

        float w[8];
        float vxx = zeta - eta * v.x * v.x;
        float vyy = zeta - eta * v.y * v.y;
        float z;
        z = max(0.0f,  v.y + vxx); w[0] = z * z;
        z = max(0.0f, -v.x + vyy); w[2] = z * z;
        z = max(0.0f, -v.y + vxx); w[4] = z * z;
        z = max(0.0f,  v.x + vyy); w[6] = z * z;

        float2 vr   = 0.70710678f * float2(v.x - v.y, v.x + v.y);
        float  vrxx = zeta - eta * vr.x * vr.x;
        float  vryy = zeta - eta * vr.y * vr.y;
        z = max(0.0f,  vr.y + vrxx); w[1] = z * z;
        z = max(0.0f, -vr.x + vryy); w[3] = z * z;
        z = max(0.0f, -vr.y + vrxx); w[5] = z * z;
        z = max(0.0f,  vr.x + vryy); w[7] = z * z;

        float r2 = dot(v, v);
        float g  = exp(-3.125f * r2) * tap.z;

        [unroll]
        for (uint k = 0u; k < 8u; ++k) {
            float wk = w[k] * g;
            m[k] += float4(c * wk, wk);
            s[k] += cv * cv * wk;
        }
    }

    float q = clamp(g_sharpness, 1.0f, 20.0f);
    float4 accum = float4(0.0f, 0.0f, 0.0f, 0.0f);

    [unroll]
    for (uint k = 0u; k < 8u; ++k) {
        if (m[k].w > 1e-6f) {
            float3 mean   = m[k].rgb / m[k].w;
            float3 mean_v = min(mean, 1000.0f);
            float3 var3   = max(s[k] / m[k].w - mean_v * mean_v, 0.0f);
            float  sigma2 = var3.r + var3.g + var3.b;
            float  wk     = 1.0f / (1.0f + pow(max(sigma2 * 100.0f, 1e-8f), 0.5f * q));
            accum += float4(mean * wk, wk);
        }
    }

    float3 out_rgb = (accum.w > 1e-6f) ? (accum.rgb / accum.w) : center_px.rgb;
    g_dst[tid.xy] = au2_sanitize_hdr_color(float4(out_rgb, center_px.a));
}
