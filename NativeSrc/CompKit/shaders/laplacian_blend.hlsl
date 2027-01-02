// CompKit.aux2 - Burt-Adelson (1983) Laplacian Multi-Band Pyramid Blending (cs_5_0)
// Features:
//  - Exact 3-Tap Hardware-Bilinear [1,4,6,4,1]/16 Separable Reduce & Expand (0.375 @ 0, 0.3125 @ +-1.2)
//  - Single-Pass Fused Signed FP16 Laplacian Extraction & Frequency-Matched Mask Blending
//  - Edge Color Dilation on Zero-Alpha Borders (prevents dark halo bleeding in coarse mips)
//  - Supports Source Alpha, Radial Mask, Split-Wipe Mask, and live SmartFX Cross-Bus Matte!

#include "compkit_common.hlsli"

cbuffer CBLaplacian : register(b0) {
    uint  g_dst_w;
    uint  g_dst_h;
    uint  g_src_w;
    uint  g_src_h;

    uint  g_mask_mode;    // 0=SrcAlpha, 1=Radial, 2=SplitWipe, 3=SmartFXMatte
    uint  g_is_coarsest;  // 1 on top level k == N-1 (no expand subtraction), 0 otherwise
    uint  g_is_final;     // 1 on final reconstruction level k == 0 (clamp >= 0 + premul)
    uint  g_has_b_plate;  // 1 if explicit B plate bound, 0 for bg_tint/harmonized complement

    float g_param0;       // mask center_x / wipe_pos
    float g_param1;       // mask center_y / wipe_angle_rad
    float g_param2;       // mask radius / softness
    float g_param3;       // mask feather / blend_strength

    float4 g_bg_tint;     // fallback B-plate tint (rgb) + invert_mask (w)
};

Texture2D<float4>   g_tex0      : register(t0);
Texture2D<float4>   g_tex1      : register(t1);
Texture2D<float4>   g_tex2      : register(t2);
Texture2D<float4>   g_tex3      : register(t3);
Texture2D<float4>   g_tex4      : register(t4);
SamplerState        g_samp_lin  : register(s0);

RWTexture2D<float4> g_out0      : register(u0);
RWTexture2D<float4> g_out1      : register(u1);
RWTexture2D<float4> g_out2      : register(u2);

float4 burt_adelson_1d(Texture2D<float4> tex, SamplerState smp, float2 uv, float2 step_dir) {
    return tex.SampleLevel(smp, uv,                   0.0f) * 0.375f
         + tex.SampleLevel(smp, uv - step_dir * 1.2f, 0.0f) * 0.3125f
         + tex.SampleLevel(smp, uv + step_dir * 1.2f, 0.0f) * 0.3125f;
}

// Dilate unpremultiplied color from 3x3 valid-alpha neighbors to stop zero-alpha black bleed
float3 unpremul_dilate(Texture2D<float4> tex, int2 p, int2 dims_i) {
    float4 c0 = au2_sanitize_hdr_color(tex.Load(int3(p, 0)));
    if (c0.a > 0.05f) {
        return c0.rgb / c0.a;
    }
    float3 acc = float3(0.0f, 0.0f, 0.0f);
    float  wsum = 0.0f;
    [unroll]
    for (int dy = -1; dy <= 1; ++dy) {
        int sy = clamp(p.y + dy, 0, dims_i.y - 1);
        [unroll]
        for (int dx = -1; dx <= 1; ++dx) {
            int sx = clamp(p.x + dx, 0, dims_i.x - 1);
            float4 cn = au2_sanitize_hdr_color(tex.Load(int3(sx, sy, 0)));
            if (cn.a > 0.05f) {
                acc  += cn.rgb;
                wsum += cn.a;
            }
        }
    }
    return (wsum > 1e-4f) ? (acc / wsum) : float3(0.0f, 0.0f, 0.0f);
}

// Kernel 1: Prepare Level-0 Unpremultiplied A, B and Soft Mask M
// t0=SrcA, t1=PlateB, t2=ExtMatte -> u0=G0_A, u1=G0_B, u2=G0_M
[numthreads(16, 16, 1)]
void cs_lap_prep_inputs(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_dst_w || gid.y >= g_dst_h) return;

    int2   dims_i = int2((int)g_dst_w, (int)g_dst_h);
    float2 dims   = max(float2((float)g_dst_w, (float)g_dst_h), float2(1.0f, 1.0f));
    float2 uv     = (float2(gid.xy) + 0.5f) / dims;
    float  aspect = dims.x / dims.y;

    float4 src_a = au2_sanitize_hdr_color(g_tex0.Load(int3(gid.xy, 0)));
    float3 rgb_a = unpremul_dilate(g_tex0, int2(gid.xy), dims_i);

    float4 src_b = float4(g_bg_tint.rgb, 1.0f);
    float3 rgb_b = max(g_bg_tint.rgb, 0.0f);
    if (g_has_b_plate != 0u) {
        src_b = au2_sanitize_hdr_color(g_tex1.SampleLevel(g_samp_lin, uv, 0.0f));
        rgb_b = (src_b.a > 0.05f) ? (src_b.rgb / src_b.a) : max(g_bg_tint.rgb, 0.0f);
    }

    float m = src_a.a;
    if (g_mask_mode == 1u) {
        // Radial circular mask centered at (param0, param1) with radius param2, feather param3
        float2 d = (uv - float2(g_param0, g_param1)) * float2(aspect, 1.0f);
        float  r = length(d);
        float  rad = max(g_param2, 0.01f);
        float  fea = max(g_param3, 0.005f);
        m = 1.0f - smoothstep(rad - fea, rad + fea, r);
    } else if (g_mask_mode == 2u) {
        // Directional split-wipe mask along angle param1 at offset param0
        float2 dir = float2(cos(g_param1), sin(g_param1));
        float  proj = dot(uv - float2(0.5f, 0.5f), dir) + 0.5f;
        float  fea  = max(g_param2, 0.002f);
        m = smoothstep(g_param0 - fea, g_param0 + fea, proj);
    } else if (g_mask_mode == 3u) {
        // SmartFX Cross-Bus Matte SRV (writes (m, m, m, 1) on RGBA or (m, 0, 0, 1) on R16/R32)
        float4 sm = au2_sanitize_hdr_color(g_tex2.SampleLevel(g_samp_lin, uv, 0.0f));
        m = saturate(sm.r);
    }

    if (g_bg_tint.w > 0.5f) {
        m = 1.0f - m;
    }
    m = saturate(m);

    g_out0[gid.xy] = float4(rgb_a, src_a.a);
    g_out1[gid.xy] = float4(rgb_b, src_b.a);
    g_out2[gid.xy] = float4(m, m, m, 1.0f);
}

// Kernel 2: Horizontal 3-Tap Hardware-Bilinear Burt-Adelson [1,4,6,4,1]/16
[numthreads(16, 16, 1)]
void cs_lap_reduce_h(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_dst_w || gid.y >= g_dst_h) return;
    float2 uv = (float2(gid.xy) + 0.5f) / max(float2((float)g_dst_w, (float)g_dst_h), float2(1.0f, 1.0f));
    float2 step_x = float2(1.0f / max((float)g_src_w, 1.0f), 0.0f);
    g_out0[gid.xy] = au2_sanitize_hdr(burt_adelson_1d(g_tex0, g_samp_lin, uv, step_x));
}

// Kernel 3: Vertical 3-Tap Hardware-Bilinear Burt-Adelson [1,4,6,4,1]/16 (Downsample to dst_w x dst_h)
[numthreads(16, 16, 1)]
void cs_lap_reduce_v(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_dst_w || gid.y >= g_dst_h) return;
    float2 uv = (float2(gid.xy) + 0.5f) / max(float2((float)g_dst_w, (float)g_dst_h), float2(1.0f, 1.0f));
    float2 step_y = float2(0.0f, 1.0f / max((float)g_src_h, 1.0f));
    g_out0[gid.xy] = au2_sanitize_hdr(burt_adelson_1d(g_tex0, g_samp_lin, uv, step_y));
}

// Kernel 4: Single-Pass Fused Signed Laplacian Extraction + Frequency-Matched Spline Blend
// t0=G_k(A), t1=G_k(B), t2=G_k(M), t3=G_{k+1}(A), t4=G_{k+1}(B) -> u0=L_out_k (SIGNED FP16!)
[numthreads(16, 16, 1)]
void cs_lap_blend_band(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_dst_w || gid.y >= g_dst_h) return;
    float2 uv = (float2(gid.xy) + 0.5f) / max(float2((float)g_dst_w, (float)g_dst_h), float2(1.0f, 1.0f));

    float4 ga = au2_sanitize_hdr(g_tex0.Load(int3(gid.xy, 0)));
    float4 gb = au2_sanitize_hdr(g_tex1.Load(int3(gid.xy, 0)));
    float  gm = saturate(au2_sanitize_scalar(g_tex2.Load(int3(gid.xy, 0)).r));

    float4 la = ga;
    float4 lb = gb;
    if (g_is_coarsest == 0u) {
        // Hardware bilinear expansion of G_{k+1} matches Burt-Adelson smooth reconstruction
        float4 ea = au2_sanitize_hdr(g_tex3.SampleLevel(g_samp_lin, uv, 0.0f));
        float4 eb = au2_sanitize_hdr(g_tex4.SampleLevel(g_samp_lin, uv, 0.0f));
        la = ga - ea;
        lb = gb - eb;
    }

    // CRITICAL: Preserve signed FP16 Laplacian values untouched (never clamp >= 0 here!)
    g_out0[gid.xy] = au2_sanitize_hdr(lerp(lb, la, gm));
}

// Kernel 5: Bottom-Up Multi-Band Reconstruction R_k = L_out_k + Expand(R_{k+1})
// t0=L_out_k, t1=R_{k+1}, t2=G0_M (used only when g_is_final==1) -> u0=R_k
[numthreads(16, 16, 1)]
void cs_lap_reconstruct(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_dst_w || gid.y >= g_dst_h) return;
    float2 uv = (float2(gid.xy) + 0.5f) / max(float2((float)g_dst_w, (float)g_dst_h), float2(1.0f, 1.0f));

    float4 lap = au2_sanitize_hdr(g_tex0.Load(int3(gid.xy, 0)));
    float4 up  = (g_is_coarsest != 0u) ? float4(0.0f, 0.0f, 0.0f, 0.0f)
                                       : au2_sanitize_hdr(g_tex1.SampleLevel(g_samp_lin, uv, 0.0f));
    float4 rec = lap + up;

    if (g_is_final != 0u) {
        float a = saturate(rec.a);
        float3 straight = max(rec.rgb, 0.0f);
        g_out0[gid.xy] = au2_sanitize_hdr_color(float4(straight * a, a));
    } else {
        g_out0[gid.xy] = au2_sanitize_hdr(rec);
    }
}
