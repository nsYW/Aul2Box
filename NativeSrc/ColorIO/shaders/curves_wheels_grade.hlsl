// ColorIO.aux2 - Interactive Tone Curves (256-entry Monotone Spline LUT) + 3-Way Color Wheels GPU Shader
// Profile: cs_5_0, Entry: cs_curves_wheels_grade (strict fxc /WX /Ges /O3)

#include "colorio_common.hlsli"

cbuffer CBCurvesWheelsGrade : register(b0) {
    uint   g_width;
    uint   g_height;
    float  g_mix;
    float  g_pad0;

    float4 g_lift;      // .xyz = lift_rgb,  .w = lift_y
    float4 g_gamma;     // .xyz = gamma_rgb, .w = gamma_y
    float4 g_gain;      // .xyz = gain_rgb,  .w = gain_y
    float4 g_tone;      // .x = contrast, .y = saturation, .z = temp, .w = tint

    float4 g_lut[256];  // .xyz = Master-composed (lut_r, lut_g, lut_b)
};

Texture2D<float4>   g_src : register(t0);
RWTexture2D<float4> g_dst : register(u0);

float eval_lut256_ch(float x, uint ch) {
    float cx = saturate(x) * 255.0f;
    uint  i0 = min((uint)floor(cx), 254u);
    float f  = cx - (float)i0;

    float v0 = 0.0f;
    float v1 = 0.0f;
    if (ch == 0u) {
        v0 = g_lut[i0].x;
        v1 = g_lut[i0 + 1u].x;
    } else if (ch == 1u) {
        v0 = g_lut[i0].y;
        v1 = g_lut[i0 + 1u].y;
    } else {
        v0 = g_lut[i0].z;
        v1 = g_lut[i0 + 1u].z;
    }
    return saturate(lerp(v0, v1, f)) + max(x - 1.0f, 0.0f);
}

[numthreads(8, 8, 1)]
void cs_curves_wheels_grade(uint3 tid : SV_DispatchThreadID) {
    if (tid.x >= g_width || tid.y >= g_height) {
        return;
    }

    float4 src_px = au2_sanitize_hdr_color(g_src.Load(int3(tid.xy, 0)));
    float  alpha  = src_px.a;
    if (alpha <= 1e-5f) {
        g_dst[tid.xy] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        return;
    }
    float3 orig   = au2_unpremul(src_px);
    float3 c      = max(orig, 0.0f);

    // 1. White balance (Temp / Tint) with Rec.709 luma preservation
    if (abs(g_tone.z) > 1e-5f || abs(g_tone.w) > 1e-5f) {
        float3 wb = max(float3(
            1.0f + g_tone.z * 0.24f,
            1.0f + g_tone.w * 0.18f,
            1.0f - g_tone.z * 0.24f
        ), 0.10f);
        float wb_lum = max(dot(wb, float3(0.2126f, 0.7152f, 0.0722f)), 0.10f);
        float3 wb_scale = wb / wb_lum;
        float3 cs = saturate(saturate(c) * wb_scale);
        float3 ch = max(c - 1.0f, 0.0f) * wb_scale;
        c = cs + ch;
    }

    // 2. 3-Way Lift / Gamma / Gain (exact parity with evaluate_grade_rgb on [0,1], preserves HDR > 1)
    {
        float3 lift_off = g_lift.xyz * 0.35f + g_lift.w * 0.25f;
        float3 gain_mul = max(1.0f + g_gain.xyz * 0.65f + g_gain.w * 0.50f, 0.05f);
        float3 gam_pow  = clamp(exp2(-(g_gamma.xyz * 0.75f + g_gamma.w * 0.65f)), 0.25f, 4.0f);

        float3 cs = saturate(c);
        float3 ch = max(c - 1.0f, 0.0f);
        cs = saturate((cs + lift_off * (1.0f - cs)) * gain_mul);
        cs = (cs > 0.0f) ? saturate(pow(max(cs, 1e-7f), gam_pow)) : float3(0.0f, 0.0f, 0.0f);
        c  = cs + ch * gain_mul;
    }

    // 3. Contrast (pivot 0.5)
    if (abs(g_tone.x) > 1e-5f) {
        float con_scale = exp2(g_tone.x * 1.15f);
        float3 cs = saturate((saturate(c) - 0.5f) * con_scale + 0.5f);
        c = cs + max(c - 1.0f, 0.0f) * con_scale;
    }

    // 4. Saturation (Rec.709 luma)
    if (abs(g_tone.y) > 1e-5f) {
        float sat_mul = max(0.0f, 1.0f + g_tone.y);
        float3 cs = saturate(c);
        float3 ch = max(c - 1.0f, 0.0f);
        float lum_s = dot(cs, float3(0.2126f, 0.7152f, 0.0722f));
        cs = saturate(lerp(float3(lum_s, lum_s, lum_s), cs, sat_mul));
        float lum_h = dot(ch, float3(0.2126f, 0.7152f, 0.0722f));
        ch = max(lerp(float3(lum_h, lum_h, lum_h), ch, sat_mul), 0.0f);
        c = cs + ch;
    }

    // 5. Tone Curves (256-entry Master-composed R/G/B monotone cubic spline LUTs)
    float3 curved = float3(
        eval_lut256_ch(c.r, 0u),
        eval_lut256_ch(c.g, 1u),
        eval_lut256_ch(c.b, 2u)
    );

    // 6. Dry/Wet Mix & Premultiply
    float3 graded = lerp(orig, curved, saturate(g_mix));
    g_dst[tid.xy] = au2_sanitize_hdr_color(float4(au2_sanitize_rgb(graded) * alpha, alpha));
}
