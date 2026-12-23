// GfxCore.aux2 - 2D Navier-Stokes MacCormack (BFECC) Advection, Splat & HDR Composite
// All fields use R16G16B16A16_FLOAT for 100% D3D11/WARP UAV compatibility
#include "gfxcore_common.hlsli"

cbuffer CBFluidAdvect : register(b0) {
    uint  g_width;
    uint  g_height;
    uint  g_pass_mode;     // 0=Semi-Lagrangian, 1=MacCormack+Clamp, 2=Splat Force/Dye, 3=Composite onto Output
    uint  g_use_obstacle;

    float g_dt;
    float g_dissipation;
    float g_splat_x;
    float g_splat_y;

    float g_splat_fx;
    float g_splat_fy;
    float g_splat_radius;
    float g_blend;

    float4 g_splat_dye;
};

Texture2D<float4>   g_tex0       : register(t0);
Texture2D<float4>   g_tex1       : register(t1);
Texture2D<float4>   g_tex2       : register(t2);
Texture2D<float>    g_sdf_obs    : register(t3); // Optional JFA SDF obstacle (< 0 = solid)
SamplerState        g_samp_clamp : register(s0);
RWTexture2D<float4> g_out        : register(u0);

[numthreads(8, 8, 1)]
void csmain(uint3 tid : SV_DispatchThreadID) {
    if (tid.x >= g_width || tid.y >= g_height) {
        return;
    }

    float2 inv_dim = float2(1.0 / float(max(g_width, 1u)), 1.0 / float(max(g_height, 1u)));
    float2 uv = (float2(tid.xy) + 0.5) * inv_dim;

    if (g_pass_mode == 3u) {
        float4 orig = au2_sanitize_hdr_color(g_tex0.Load(int3(tid.xy, 0)));
        float4 dye  = au2_sanitize_hdr_color(g_tex1.SampleLevel(g_samp_clamp, uv, 0.0));
        float3 fluid_rgb = max(dye.rgb, 0.0) * g_blend;
        float fluid_a = saturate(au2_luma(fluid_rgb) * 0.85);
        float out_a = saturate(orig.a + fluid_a * (1.0 - orig.a));
        float3 out_rgb = orig.rgb + fluid_rgb;
        g_out[tid.xy] = au2_sanitize_hdr_color(float4(out_rgb, out_a));
        return;
    }

    if (g_pass_mode == 2u) {
        float4 cur = au2_sanitize_hdr(g_tex0.Load(int3(tid.xy, 0)));
        float aspect = float(g_width) / float(max(g_height, 1u));
        float2 d = uv - float2(g_splat_x, g_splat_y);
        d.x *= aspect;
        float r = max(g_splat_radius, 0.005);
        float w = exp(-dot(d, d) / (r * r));

        if (g_splat_dye.a > 0.5) {
            cur.xy += float2(g_splat_fx, g_splat_fy) * w * g_dt;
            cur.xy = clamp(cur.xy, -2000.0, 2000.0);
            g_out[tid.xy] = au2_sanitize_hdr(float4(cur.xy, 0.0, 0.0));
        } else {
            cur.rgb = max(cur.rgb, 0.0) + max(g_splat_dye.rgb, 0.0) * w;
            cur.a = saturate(max(cur.a, w));
            g_out[tid.xy] = au2_sanitize_hdr_color(cur);
        }
        return;
    }

    // Check solid SDF obstacle boundary (no-slip)
    if (g_use_obstacle != 0u) {
        float obs_d = g_sdf_obs.SampleLevel(g_samp_clamp, uv, 0.0);
        if (obs_d < -0.5) {
            g_out[tid.xy] = float4(0.0, 0.0, 0.0, 0.0);
            return;
        }
    }

    float2 vel = au2_sanitize_vec2(g_tex0.Load(int3(tid.xy, 0)).xy);

    if (g_pass_mode == 0u) {
        float2 back_uv = uv - vel * g_dt * inv_dim;
        float4 adv = au2_sanitize_hdr(g_tex1.SampleLevel(g_samp_clamp, back_uv, 0.0));
        g_out[tid.xy] = au2_sanitize_hdr(adv * g_dissipation);
        return;
    }

    // Mode 1: Unconditionally Stable Clamped MacCormack (BFECC) Advection
    // g_tex0 = velocity, g_tex1 = phi_n (original), g_tex2 = phi_hat_rev (backward-advected phi_hat)
    // Wait: phi_hat is reconstructed at back_uv from g_tex1, and error is 0.5 * (phi_n - phi_hat_rev)
    float2 back_pos = float2(tid.xy) - vel * g_dt;
    float2 back_uv  = (back_pos + 0.5) * inv_dim;

    float4 phi_n       = au2_sanitize_hdr(g_tex1.Load(int3(tid.xy, 0)));
    float4 phi_hat     = au2_sanitize_hdr(g_tex1.SampleLevel(g_samp_clamp, back_uv, 0.0));
    float4 phi_hat_rev = au2_sanitize_hdr(g_tex2.Load(int3(tid.xy, 0)));

    float4 phi_mc = phi_hat + 0.5 * (phi_n - phi_hat_rev);

    int2 max_xy = int2((int)g_width - 1, (int)g_height - 1);
    int2 b0 = clamp(int2(floor(back_pos)), int2(0, 0), max_xy);
    int2 b1 = clamp(b0 + int2(1, 0),       int2(0, 0), max_xy);
    int2 b2 = clamp(b0 + int2(0, 1),       int2(0, 0), max_xy);
    int2 b3 = clamp(b0 + int2(1, 1),       int2(0, 0), max_xy);

    float4 s0 = au2_sanitize_hdr(g_tex1.Load(int3(b0, 0)));
    float4 s1 = au2_sanitize_hdr(g_tex1.Load(int3(b1, 0)));
    float4 s2 = au2_sanitize_hdr(g_tex1.Load(int3(b2, 0)));
    float4 s3 = au2_sanitize_hdr(g_tex1.Load(int3(b3, 0)));

    float4 lo = min(min(s0, s1), min(s2, s3));
    float4 hi = max(max(s0, s1), max(s2, s3));
    float4 clamped = clamp(phi_mc, lo, hi) * g_dissipation;

    g_out[tid.xy] = au2_sanitize_hdr(clamped);
}
