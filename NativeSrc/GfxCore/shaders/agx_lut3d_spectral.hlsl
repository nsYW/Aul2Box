// GfxCore.aux2 - Complete Film Stock Emulation (Gate Weave + Dual-Layer Film Halation + Normalized Spectral Dispersion
// + AgX / Khronos PBR Neutral + Cinema Print S-Curve + 3D Tetrahedral LUT + Physical Silver-Halide STBN Grain)
#include "gfxcore_common.hlsli"
#include "../../PublicSDK/aul2_frontier_common.hlsli"

cbuffer CBAgxSpectral : register(b0) {
    uint   g_width;
    uint   g_height;
    uint   g_enable_agx;       // 0=Linear HDR, 1=AgX Default, 2=AgX Punchy, 3=Khronos PBR Neutral (2024)
    uint   g_lut_size;

    float  g_exposure_ev;
    float  g_dispersion;
    float  g_contrast;
    float  g_saturation;

    float  g_vignette;
    float  g_grain;
    float  g_lut_strength;
    float  g_frame_seed;

    float  g_halation;
    float  g_halation_tail;
    uint   g_frame_idx;
    uint   g_has_stbn;

    float4 g_halation_tint;    // rgb = customizable red-orange scatter tint, a = halation radius scale

    uint   g_film_stock;       // 0=Off, 1=Kodak 2383 Print, 2=Fuji 3513 Print, 3=Classic 35mm Neutral S-Curve
    float  g_gate_weave;       // 0..1 subtle mechanical projector gate weave
    float  g_halation_thresh;  // threshold metadata
    float  g_pad0;
};

Texture2D<float4>   g_src        : register(t0);
Texture3D<float4>   g_lut3d      : register(t1);
Texture2D<float4>   g_hal_inner  : register(t2);
Texture2D<float4>   g_hal_outer  : register(t3);
Texture3D<float>    g_stbn_tex   : register(t4);
SamplerState        g_samp_clamp : register(s0);
RWTexture2D<float4> g_dst        : register(u0);

float3 sample_lut3d_tetrahedral(float3 rgb, uint lut_size) {
    float max_idx = (float)(lut_size - 1u);
    float3 scaled = saturate(rgb) * max_idx;
    int3 i0 = min(int3(floor(scaled)), int3((int)lut_size - 2, (int)lut_size - 2, (int)lut_size - 2));
    i0 = max(i0, int3(0, 0, 0));
    int3 i1 = i0 + int3(1, 1, 1);
    float3 f = saturate(scaled - float3(i0));

    float3 c000 = g_lut3d.Load(int4(i0.x, i0.y, i0.z, 0)).rgb;
    float3 c111 = g_lut3d.Load(int4(i1.x, i1.y, i1.z, 0)).rgb;

    float3 out_c = c000;
    if (f.r >= f.g) {
        if (f.g >= f.b) {
            float3 c100 = g_lut3d.Load(int4(i1.x, i0.y, i0.z, 0)).rgb;
            float3 c110 = g_lut3d.Load(int4(i1.x, i1.y, i0.z, 0)).rgb;
            out_c = (1.0f - f.r) * c000 + (f.r - f.g) * c100 + (f.g - f.b) * c110 + f.b * c111;
        } else if (f.r >= f.b) {
            float3 c100 = g_lut3d.Load(int4(i1.x, i0.y, i0.z, 0)).rgb;
            float3 c101 = g_lut3d.Load(int4(i1.x, i0.y, i1.z, 0)).rgb;
            out_c = (1.0f - f.r) * c000 + (f.r - f.b) * c100 + (f.b - f.g) * c101 + f.g * c111;
        } else {
            float3 c001 = g_lut3d.Load(int4(i0.x, i0.y, i1.z, 0)).rgb;
            float3 c101 = g_lut3d.Load(int4(i1.x, i0.y, i1.z, 0)).rgb;
            out_c = (1.0f - f.b) * c000 + (f.b - f.r) * c001 + (f.r - f.g) * c101 + f.g * c111;
        }
    } else {
        if (f.b >= f.g) {
            float3 c001 = g_lut3d.Load(int4(i0.x, i0.y, i1.z, 0)).rgb;
            float3 c011 = g_lut3d.Load(int4(i0.x, i1.y, i1.z, 0)).rgb;
            out_c = (1.0f - f.b) * c000 + (f.b - f.g) * c001 + (f.g - f.r) * c011 + f.r * c111;
        } else if (f.b >= f.r) {
            float3 c010 = g_lut3d.Load(int4(i0.x, i1.y, i0.z, 0)).rgb;
            float3 c011 = g_lut3d.Load(int4(i0.x, i1.y, i1.z, 0)).rgb;
            out_c = (1.0f - f.g) * c000 + (f.g - f.b) * c010 + (f.b - f.r) * c011 + f.r * c111;
        } else {
            float3 c010 = g_lut3d.Load(int4(i0.x, i1.y, i0.z, 0)).rgb;
            float3 c110 = g_lut3d.Load(int4(i1.x, i1.y, i0.z, 0)).rgb;
            out_c = (1.0f - f.g) * c000 + (f.g - f.r) * c010 + (f.r - f.b) * c110 + f.b * c111;
        }
    }
    return max(out_c, 0.0f);
}

// Smooth Hurter-Driffield Cinema Print S-Curve in perceptual print density domain
float3 cinema_print_scurve(float3 p, float slope, float toe, float shoulder) {
    float3 x = saturate(p);
    // Logistic-like smooth S-curve anchored at mid-gray pivot 0.45
    float3 d = x - 0.45f;
    float3 s = 0.45f + (d * slope) / (1.0f + abs(d) * (slope - 1.0f) * 1.45f);
    // Soft shadow toe lift + organic highlight shoulder compression
    float3 out_p = s + toe * (1.0f - s) * (1.0f - s) * (1.0f - s);
    out_p = out_p - shoulder * out_p * out_p * out_p * 0.08f;
    return saturate(out_p);
}

float3 apply_film_stock_emulation(float3 lin_rgb, uint stock_id) {
    // Preserve headroom gently when running Linear HDR mode without tonemapper
    float peak = max(lin_rgb.r, max(lin_rgb.g, lin_rgb.b));
    float hdr_scale = (peak > 1.0f) ? (1.0f + 0.35f * log2(peak)) / peak : 1.0f;
    float3 base_lin = max(lin_rgb * hdr_scale, 0.0f);
    float3 p = pow(max(base_lin, 1e-6f), 1.0f / 2.2f);

    float lum = au2_luma(base_lin);
    float sh_w = saturate(1.0f - lum * 3.5f);
    sh_w = sh_w * sh_w;
    float hi_w = smoothstep(0.32f, 0.92f, lum);
    float mid_w = saturate(4.0f * saturate(lum) * (1.0f - saturate(lum)));

    if (stock_id == 1u) {
        // Kodak 2383 Cinema Print: warm amber highlights, cool cyan-teal shadow toe, rich subtractive midtones
        p = cinema_print_scurve(p, 1.18f, 0.008f, 0.28f);
        static const float3x3 k2383Mat = float3x3(
            1.055f, -0.035f, -0.020f,
           -0.015f,  1.025f, -0.010f,
           -0.025f,  0.020f,  1.005f
        );
        p = lerp(p, saturate(mul(k2383Mat, p)), 0.65f * mid_w + 0.20f);
        p += float3(-0.014f, 0.004f, 0.018f) * sh_w;
        p += float3( 0.022f, 0.009f,-0.018f) * hi_w;
    } else if (stock_id == 2u) {
        // Fuji 3513 Print: crisp emerald/teal shadow toe, clean cool-neutral highlights
        p = cinema_print_scurve(p, 1.12f, 0.010f, 0.22f);
        static const float3x3 k3513Mat = float3x3(
            1.020f, -0.015f, -0.005f,
           -0.020f,  1.045f, -0.025f,
           -0.010f, -0.010f,  1.020f
        );
        p = lerp(p, saturate(mul(k3513Mat, p)), 0.60f * mid_w + 0.20f);
        p += float3(-0.016f, 0.013f, 0.012f) * sh_w;
        p += float3( 0.008f, 0.006f, 0.012f) * hi_w;
    } else {
        // Classic 35mm Neutral Print S-Curve
        p = cinema_print_scurve(p, 1.14f, 0.007f, 0.24f);
    }

    float3 out_lin = pow(saturate(p), 2.2f);
    // Smoothly restore HDR excess above 1.0 when tonemapping is off
    if (peak > 1.0f) {
        out_lin *= (1.0f / max(hdr_scale, 1e-4f)) * 0.85f + 0.15f;
    }
    return max(out_lin, 0.0f);
}

[numthreads(8, 8, 1)]
void csmain(uint3 tid : SV_DispatchThreadID) {
    if (tid.x >= g_width || tid.y >= g_height) {
        return;
    }

    float2 inv_dim = float2(1.0f / (float)max(g_width, 1u), 1.0f / (float)max(g_height, 1u));
    float2 uv = (float2(tid.xy) + 0.5f) * inv_dim;

    // Subtle deterministic projector Gate Weave micro-jitter (subpixel transport drift)
    float2 sample_uv = uv;
    float4 base_px;
    if (g_gate_weave > 1e-5f) {
        float ft = (float)g_frame_idx;
        float jx = sin(ft * 0.47f + 0.31f) * 0.55f
                 + sin(ft * 1.93f + 1.73f) * 0.30f
                 + sin(ft * 4.11f + 0.87f) * 0.15f;
        float jy = cos(ft * 0.39f + 1.13f) * 0.55f
                 + cos(ft * 2.17f + 0.53f) * 0.30f
                 + cos(ft * 3.73f + 2.19f) * 0.15f;
        float2 shift_px = float2(jx * 1.25f, jy * 0.90f) * clamp(g_gate_weave, 0.0f, 1.0f);
        sample_uv = clamp(uv + shift_px * inv_dim, 0.5f * inv_dim, 1.0f - 0.5f * inv_dim);
        base_px = au2_sanitize_hdr_color(g_src.SampleLevel(g_samp_clamp, sample_uv, 0.0f));
    } else {
        base_px = au2_sanitize_hdr_color(g_src.Load(int3(tid.xy, 0)));
    }

    float alpha = base_px.a;
    float3 rgb = base_px.rgb;

    if (abs(g_dispersion) > 1e-5f) {
        static const float3 kSpecW[7] = {
            float3(0.46f, 0.00f, 0.00f),
            float3(0.36f, 0.14f, 0.00f),
            float3(0.18f, 0.34f, 0.00f),
            float3(0.00f, 0.38f, 0.10f),
            float3(0.00f, 0.14f, 0.30f),
            float3(0.00f, 0.00f, 0.38f),
            float3(0.00f, 0.00f, 0.22f)
        };
        static const float kCauchyOff[7] = {
            -0.88f, -0.52f, -0.24f, 0.00f, 0.32f, 0.68f, 1.00f
        };

        float2 from_center = sample_uv - 0.5f;
        float r2 = dot(from_center, from_center);
        float3 spec_acc = float3(0.0f, 0.0f, 0.0f);
        float alpha_acc = 0.0f;

        [unroll]
        for (uint i = 0u; i < 7u; ++i) {
            float2 suv = sample_uv - from_center * (g_dispersion * kCauchyOff[i] * (0.4f + r2));
            float4 tap = au2_sanitize_hdr_color(g_src.SampleLevel(g_samp_clamp, suv, 0.0f));
            spec_acc += tap.rgb * kSpecW[i];
            alpha_acc += tap.a * (1.0f / 7.0f);
        }
        rgb = spec_acc;
        alpha = max(alpha, alpha_acc);
    }

    float3 straight = (alpha > 1e-5f) ? (rgb / alpha) : float3(0.0f, 0.0f, 0.0f);

    // Dual-layer physical film halation in linear scene-referred HDR (pre-tonemap)
    if (g_halation > 1e-5f) {
        float3 l1 = au2_sanitize_hdr_color(g_hal_inner.SampleLevel(g_samp_clamp, sample_uv, 0.0f)).rgb;
        float3 l2 = au2_sanitize_hdr_color(g_hal_outer.SampleLevel(g_samp_clamp, sample_uv, 0.0f)).rgb;
        // Chromatic radius split: red scatters wider through emulsion base than green/blue
        float3 l1_split = float3(lerp(l1.r, l2.r, 0.35f), l1.g, l1.b);
        float3 tint = max(g_halation_tint.rgb, float3(0.0f, 0.0f, 0.0f));
        float3 w_inner = tint;
        float3 w_outer = tint * float3(1.0f, 0.36f, 0.06f);
        float3 hal_add = g_halation * (l1_split * w_inner + g_halation_tail * (l2 * w_outer));
        float  hal_peak = max(hal_add.r, max(hal_add.g, hal_add.b));
        float3 premul_lin = straight * alpha + hal_add;
        alpha = saturate(alpha + saturate(hal_peak) * (1.0f - alpha));
        straight = (alpha > 1e-5f) ? (premul_lin / alpha) : float3(0.0f, 0.0f, 0.0f);
    }

    straight *= exp2(clamp(g_exposure_ev, -12.0f, 12.0f));
    if (g_vignette > 1e-5f) {
        float2 vc = (sample_uv - 0.5f) * 2.0f;
        float cos_theta = rsqrt(1.0f + dot(vc, vc) * g_vignette);
        float vig = cos_theta * cos_theta * cos_theta * cos_theta;
        straight *= vig;
    }

    if (g_enable_agx == 1u) {
        straight = au2_tonemap_agx_linear(straight, false);
    } else if (g_enable_agx == 2u) {
        straight = au2_tonemap_agx_linear(straight, true);
    } else if (g_enable_agx == 3u) {
        straight = au2_tonemap_pbr_neutral_linear(straight);
    }

    if (g_film_stock > 0u) {
        straight = apply_film_stock_emulation(straight, g_film_stock);
    }

    if (abs(g_contrast - 1.0f) > 1e-4f) {
        straight = max((straight - 0.18f) * g_contrast + 0.18f, 0.0f);
    }
    if (abs(g_saturation - 1.0f) > 1e-4f) {
        float lum = au2_luma(straight);
        straight = max(lerp(float3(lum, lum, lum), straight, g_saturation), 0.0f);
    }

    if (g_lut_size >= 2u && g_lut_strength > 1e-5f) {
        float3 lut_col = sample_lut3d_tetrahedral(straight, g_lut_size);
        straight = lerp(straight, lut_col, saturate(g_lut_strength));
    }

    // Physical silver-halide fine film grain (luminance/density-modulated STBN with dye-layer decorrelation)
    if (g_grain > 1e-5f) {
        float u0 = au2_stbn_or_ign(g_stbn_tex, g_has_stbn, tid.xy, g_frame_idx);
        float u1 = au2_stbn_or_ign(g_stbn_tex, g_has_stbn, tid.xy + uint2(19u, 43u), g_frame_idx + 3u);
        float u2 = au2_stbn_or_ign(g_stbn_tex, g_has_stbn, tid.xy + uint2(51u, 11u), g_frame_idx + 7u);
        float  n_mono = au2_tri_pdf(u0) * 0.5f;
        float3 n_dye  = float3(au2_tri_pdf(u0), au2_tri_pdf(u1), au2_tri_pdf(u2)) * 0.5f;
        float3 n      = lerp(float3(n_mono, n_mono, n_mono), n_dye, 0.25f);

        float lum         = au2_luma(straight);
        float t_den       = saturate(lum / (lum + 0.35f));
        float density_env = 0.22f + 0.78f * (4.0f * t_den * (1.0f - t_den));
        float black_gate  = smoothstep(0.0f, 0.015f, lum + 0.003f);
        straight = max(straight + n * (g_grain * density_env * black_gate), 0.0f);
    }

    float4 final_out = float4(straight * alpha, alpha);
    g_dst[tid.xy] = au2_sanitize_hdr_color(final_out);
}
