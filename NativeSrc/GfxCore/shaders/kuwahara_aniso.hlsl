// GfxCore.aux2 - Structure-Tensor Anisotropic Generalized Kuwahara Filter (Kyprianidis et al.)
// 8 polynomial-weighted oriented elliptical sectors preserving HDR FP16 dynamic range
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

Texture2D<float4>   g_src : register(t0);
RWTexture2D<float4> g_dst : register(u0);

float3 load_rgb_clamped(int2 p, int2 max_xy) {
    int2 c = clamp(p, int2(0, 0), max_xy);
    return au2_sanitize_hdr_color(g_src.Load(int3(c, 0))).rgb;
}

[numthreads(8, 8, 1)]
void csmain(uint3 tid : SV_DispatchThreadID) {
    if (tid.x >= g_width || tid.y >= g_height) {
        return;
    }

    int2 center = int2(tid.xy);
    int2 max_xy = int2((int)g_width - 1, (int)g_height - 1);
    float4 center_px = au2_sanitize_hdr_color(g_src.Load(int3(center, 0)));

    float E = 0.0;
    float F = 0.0;
    float G = 0.0;

    [unroll]
    for (int ty = -1; ty <= 1; ++ty) {
        [unroll]
        for (int tx = -1; tx <= 1; ++tx) {
            int2 p = center + int2(tx, ty);
            float3 tl = load_rgb_clamped(p + int2(-1, -1), max_xy);
            float3 tc = load_rgb_clamped(p + int2( 0, -1), max_xy);
            float3 tr = load_rgb_clamped(p + int2( 1, -1), max_xy);
            float3 ml = load_rgb_clamped(p + int2(-1,  0), max_xy);
            float3 mr = load_rgb_clamped(p + int2( 1,  0), max_xy);
            float3 bl = load_rgb_clamped(p + int2(-1,  1), max_xy);
            float3 bc = load_rgb_clamped(p + int2( 0,  1), max_xy);
            float3 br = load_rgb_clamped(p + int2( 1,  1), max_xy);

            float3 gx = (3.0 * (tr - tl) + 10.0 * (mr - ml) + 3.0 * (br - bl)) * (1.0 / 32.0);
            float3 gy = (3.0 * (bl - tl) + 10.0 * (bc - tc) + 3.0 * (br - tr)) * (1.0 / 32.0);

            float w_gauss = (tx == 0 && ty == 0) ? 0.25 : ((tx == 0 || ty == 0) ? 0.125 : 0.0625);
            E += w_gauss * dot(gx, gx);
            F += w_gauss * dot(gx, gy);
            G += w_gauss * dot(gy, gy);
        }
    }

    float disc = sqrt(max((E - G) * (E - G) + 4.0 * F * F, 0.0));
    float lambda1 = 0.5 * (E + G + disc);
    float lambda2 = 0.5 * (E + G - disc);
    float aniso = ((lambda1 + lambda2) > 1e-6) ? ((lambda1 - lambda2) / (lambda1 + lambda2)) : 0.0;
    aniso *= saturate(g_eccentricity);

    float at_y = 2.0 * F;
    float at_x = E - G;
    float phi_t = 0.5 * ((abs(at_x) + abs(at_y) > 1e-7f) ? atan2(at_y, at_x) : 0.0f) + 0.5 * AUL2_PI;
    float cos_t = cos(phi_t);
    float sin_t = sin(phi_t);

    float alpha = max(g_alpha_aniso, 0.2);
    float radius = float(clamp(g_radius, 1, 10));
    float a = radius * clamp((alpha + aniso) / alpha, 0.35, 2.5);
    float b = radius * clamp(alpha / (alpha + aniso), 0.35, 2.5);

    int max_x = clamp((int)ceil(sqrt(a * a * cos_t * cos_t + b * b * sin_t * sin_t)), 1, 12);
    int max_y = clamp((int)ceil(sqrt(a * a * sin_t * sin_t + b * b * cos_t * cos_t)), 1, 12);

    float2x2 SR = float2x2(
         cos_t / a,  sin_t / a,
        -sin_t / b,  cos_t / b
    );

    float4 m[8];
    float3 s[8];
    [unroll]
    for (uint i = 0u; i < 8u; ++i) {
        m[i] = float4(0.0, 0.0, 0.0, 0.0);
        s[i] = float3(0.0, 0.0, 0.0);
    }

    const float zeta = 2.0 / max(radius, 1.0);
    const float zero_cross = 0.58;
    const float sin_zc = sin(zero_cross);
    const float eta = (zeta + cos(zero_cross)) / (sin_zc * sin_zc);

    [loop]
    for (int dy = -max_y; dy <= max_y; ++dy) {
        [loop]
        for (int dx = -max_x; dx <= max_x; ++dx) {
            float2 v = mul(SR, float2((float)dx, (float)dy));
            float r2 = dot(v, v);
            if (r2 > 1.0) {
                continue;
            }

            float3 c = load_rgb_clamped(center + int2(dx, dy), max_xy);

            float w[8];
            float vxx = zeta - eta * v.x * v.x;
            float vyy = zeta - eta * v.y * v.y;
            float z;
            z = max(0.0,  v.y + vxx); w[0] = z * z;
            z = max(0.0, -v.x + vyy); w[2] = z * z;
            z = max(0.0, -v.y + vxx); w[4] = z * z;
            z = max(0.0,  v.x + vyy); w[6] = z * z;

            float2 vr = 0.70710678 * float2(v.x - v.y, v.x + v.y);
            float vrxx = zeta - eta * vr.x * vr.x;
            float vryy = zeta - eta * vr.y * vr.y;
            z = max(0.0,  vr.y + vrxx); w[1] = z * z;
            z = max(0.0, -vr.x + vryy); w[3] = z * z;
            z = max(0.0, -vr.y + vrxx); w[5] = z * z;
            z = max(0.0,  vr.x + vryy); w[7] = z * z;

            float g = exp(-3.125 * r2);
            [unroll]
            for (uint k = 0u; k < 8u; ++k) {
                float wk = w[k] * g;
                m[k] += float4(c * wk, wk);
                s[k] += c * c * wk;
            }
        }
    }

    float q = clamp(g_sharpness, 1.0, 20.0);
    float4 accum = float4(0.0, 0.0, 0.0, 0.0);
    [unroll]
    for (uint k = 0u; k < 8u; ++k) {
        if (m[k].w > 1e-6) {
            float3 mean = m[k].rgb / m[k].w;
            float3 var3 = max(s[k] / m[k].w - mean * mean, 0.0);
            float sigma2 = var3.r + var3.g + var3.b;
            float wk = 1.0 / (1.0 + pow(max(sigma2 * 100.0, 0.0), 0.5 * q));
            accum += float4(mean * wk, wk);
        }
    }

    float3 out_rgb = (accum.w > 1e-6) ? (accum.rgb / accum.w) : center_px.rgb;
    g_dst[tid.xy] = au2_sanitize_hdr_color(float4(out_rgb, center_px.a));
}
