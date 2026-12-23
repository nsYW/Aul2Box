// ColorIO.aux2 - M7A: Cinema Camera IDT (10 curves) + Bradford Primary/3-Way/6-Sector Curves + ODT (7 curves)
// Profile: cs_5_0, Entry: cs_aces_log_grade (strict fxc /WX /Ges /O3)

#include "colorio_common.hlsli"
#include "../../PublicSDK/aul2_frontier_common.hlsli"

cbuffer CBAcesLogGrade : register(b0) {
    uint  g_width;
    uint  g_height;
    uint  g_idt_mode;
    uint  g_odt_mode;

    float g_exposure_ev;
    float g_temperature;    // -1..+1 (Bradford CAT)
    float g_tint;           // -1..+1 (Bradford Green/Magenta)
    float g_contrast;

    float g_shadow_bal;
    float g_midtone_bal;
    float g_highlight_bal;
    float g_saturation;

    float4 g_lift;
    float4 g_gamma;
    float4 g_gain;

    float4 g_hue_vs_hue_0;
    float4 g_hue_vs_hue_1;

    float4 g_hue_vs_sat_0;
    float4 g_hue_vs_sat_1;
};

Texture2D<float4>   g_src : register(t0);
RWTexture2D<float4> g_dst : register(u0);

static const float3x3 SC_SGAMUT3CINE_TO_709 = float3x3(
     1.6269474f, -0.5401385f, -0.0868089f,
    -0.1785155f,  1.4179409f, -0.2394254f,
    -0.0444361f, -0.1959200f,  1.2403561f
);

static const float3x3 SC_CANONCINEMA_TO_709 = float3x3(
     1.9238613f, -0.7987607f, -0.1251006f,
    -0.2043108f,  1.4958985f, -0.2915877f,
    -0.0236850f, -0.4201270f,  1.4438120f
);

static const float3x3 SC_VGAMUT_TO_709 = float3x3(
     1.8065759f, -0.6956973f, -0.1108786f,
    -0.1700903f,  1.3059552f, -0.1358649f,
    -0.0252058f, -0.1544683f,  1.1796741f
);

static const float3x3 SC_AWG4_TO_709 = float3x3(
     1.8931234f, -0.7808815f, -0.1122419f,
    -0.2057004f,  1.3402575f, -0.1345571f,
    -0.0127057f, -0.1521849f,  1.1648906f
);

static const float3x3 SC_REC2020_TO_709 = float3x3(
     1.6604910f, -0.5876411f, -0.0728499f,
    -0.1245505f,  1.1328999f, -0.0083494f,
    -0.0181508f, -0.1005789f,  1.1187297f
);

static const float3x3 SC_REDWIDE_TO_709 = float3x3(
     1.9819760f, -0.9004318f, -0.0815442f,
    -0.1781432f,  1.5004684f, -0.3223252f,
    -0.1017960f, -0.5352635f,  1.6370594f
);

static const float3x3 SC_REC709_TO_2020 = float3x3(
     0.6274039f,  0.3292830f,  0.0433131f,
     0.0690973f,  0.9195404f,  0.0113623f,
     0.0163914f,  0.0880133f,  0.8955953f
);

// Bradford Cone Response Matrices (CIE XYZ <-> Bradford LMS)
static const float3x3 SC_XYZ_TO_BRADFORD = float3x3(
     0.8951000f,  0.2664000f, -0.1614000f,
    -0.7502000f,  1.7135000f,  0.0367000f,
     0.0389000f, -0.0685000f,  1.0296000f
);

static const float3x3 SC_BRADFORD_TO_XYZ = float3x3(
     0.9869929f, -0.1470543f,  0.1599627f,
     0.4323053f,  0.5183603f,  0.0492912f,
    -0.0085287f,  0.0400428f,  0.9684867f
);

float idt_srgb_ch(float x) {
    x = max(x, 0.0f);
    return (x <= 0.04045f) ? (x / 12.92f) : pow((x + 0.055f) / 1.055f, 2.4f);
}

float idt_slog3_ch(float x) {
    float cv = x * 1023.0f;
    if (cv >= 171.2102946929f) {
        return pow(10.0f, clamp((cv - 420.0f) / 261.5f, -10.0f, 6.0f)) * (0.18f + 0.01f) - 0.01f;
    }
    return (cv - 95.0f) * 0.01125000f / (171.2102946929f - 95.0f);
}

float idt_clog3_ch(float x) {
    if (x < 0.09746547f) {
        return -(pow(10.0f, clamp((0.12783901f - x) / 0.36726845f, -10.0f, 6.0f)) - 1.0f) / 14.98325f;
    }
    if (x <= 0.15277891f) {
        return (x - 0.12512219f) / 1.9754798f;
    }
    return (pow(10.0f, clamp((x - 0.12240537f) / 0.36726845f, -10.0f, 6.0f)) - 1.0f) / 14.98325f;
}

float idt_vlog_ch(float x) {
    if (x < 0.181f) {
        return (x - 0.125f) / 5.6f;
    }
    return pow(10.0f, clamp((x - 0.598206f) / 0.241514f, -10.0f, 6.0f)) - 0.00873f;
}

float idt_logc4_ch(float x) {
    static const float a = 2231.826309067688f;
    static const float b = 0.9071358748778104f;
    static const float c = 0.09286412512218964f;
    static const float s = 0.1135972086105891f;
    static const float t = -0.01805699611991131f;
    if (x >= 0.0f) {
        float p = 14.0f * ((x - c) / b) + 6.0f;
        return (exp2(clamp(p, -20.0f, 24.0f)) - 64.0f) / a;
    }
    return x * s + t;
}

float idt_applelog_ch(float x) {
    static const float R0    = -0.05641088f;
    static const float c     = 47.28711236f;
    static const float beta  = 0.00964052f;
    static const float gamma = 0.08550479f;
    static const float delta = 0.69336945f;
    static const float Pt    = 0.20855606f;
    if (x >= Pt) {
        return exp2(clamp((x - delta) / gamma, -20.0f, 16.0f)) - beta;
    }
    if (x >= 0.0f) {
        return sqrt(x / c) + R0;
    }
    return R0;
}

float idt_redlog3g10_ch(float x) {
    static const float a = 0.224282f;
    static const float b = 155.975327f;
    static const float c = 0.01f;
    static const float g = 15.1927f;
    if (x < 0.0f) {
        return (x / g) - c;
    }
    return ((pow(10.0f, clamp(x / a, -10.0f, 8.0f)) - 1.0f) / b) - c;
}

float idt_pq_ch(float x) {
    static const float m1 = 0.1593017578125f;
    static const float m2 = 78.84375f;
    static const float c1 = 0.8359375f;
    static const float c2 = 18.8515625f;
    static const float c3 = 18.6875f;
    float xp  = pow(saturate(x), 1.0f / m2);
    float num = max(xp - c1, 0.0f);
    float den = max(c2 - c3 * xp, 1e-6f);
    return pow(num / den, 1.0f / m1) * 100.0f;
}

float idt_hlg_ch(float x) {
    // Exact ITU-R BT.2100 HLG Inverse OETF
    static const float a = 0.17883277f;
    static const float b = 0.28466892f;
    static const float c = 0.55991073f;
    x = max(x, 0.0f);
    if (x <= 0.5f) {
        return (x * x) / 3.0f;
    }
    return (exp(clamp((x - c) / a, -20.0f, 12.0f)) + b) / 12.0f;
}

float3 apply_idt(float3 rgb, uint mode) {
    if (mode == 0u) {
        return max(rgb, 0.0f);
    }
    if (mode == 1u) {
        return float3(idt_srgb_ch(rgb.r), idt_srgb_ch(rgb.g), idt_srgb_ch(rgb.b));
    }
    if (mode == 2u) {
        float3 lin = float3(idt_slog3_ch(rgb.r), idt_slog3_ch(rgb.g), idt_slog3_ch(rgb.b));
        return max(mul(SC_SGAMUT3CINE_TO_709, lin), 0.0f);
    }
    if (mode == 3u) {
        float3 lin = float3(idt_clog3_ch(rgb.r), idt_clog3_ch(rgb.g), idt_clog3_ch(rgb.b));
        return max(mul(SC_CANONCINEMA_TO_709, lin), 0.0f);
    }
    if (mode == 4u) {
        float3 lin = float3(idt_vlog_ch(rgb.r), idt_vlog_ch(rgb.g), idt_vlog_ch(rgb.b));
        return max(mul(SC_VGAMUT_TO_709, lin), 0.0f);
    }
    if (mode == 5u) {
        float3 lin = float3(idt_logc4_ch(rgb.r), idt_logc4_ch(rgb.g), idt_logc4_ch(rgb.b));
        return max(mul(SC_AWG4_TO_709, lin), 0.0f);
    }
    if (mode == 6u) {
        float3 lin = float3(idt_applelog_ch(rgb.r), idt_applelog_ch(rgb.g), idt_applelog_ch(rgb.b));
        return max(mul(SC_REC2020_TO_709, lin), 0.0f);
    }
    if (mode == 7u) {
        float3 lin = float3(idt_redlog3g10_ch(rgb.r), idt_redlog3g10_ch(rgb.g), idt_redlog3g10_ch(rgb.b));
        return max(mul(SC_REDWIDE_TO_709, lin), 0.0f);
    }
    if (mode == 8u) {
        float3 lin = float3(idt_pq_ch(rgb.r), idt_pq_ch(rgb.g), idt_pq_ch(rgb.b));
        return max(mul(SC_REC2020_TO_709, lin), 0.0f);
    }
    if (mode == 9u) {
        float3 lin = float3(idt_hlg_ch(rgb.r), idt_hlg_ch(rgb.g), idt_hlg_ch(rgb.b));
        return max(mul(SC_REC2020_TO_709, lin), 0.0f);
    }
    return max(rgb, 0.0f);
}

float3 apply_bradford_wb(float3 rgb, float temp, float tint) {
    if (abs(temp) < 1e-5f && abs(tint) < 1e-5f) {
        return rgb;
    }
    const float x_ref = 0.3127f;
    const float y_ref = 0.3290f;
    float x_src = clamp(x_ref - temp * 0.065f, 0.21f, 0.44f);
    float y_src = clamp(y_ref - temp * 0.042f - tint * 0.045f, 0.22f, 0.44f);

    float3 xyz_ref = float3(x_ref / y_ref, 1.0f, (1.0f - x_ref - y_ref) / y_ref);
    float3 xyz_src = float3(x_src / y_src, 1.0f, (1.0f - x_src - y_src) / y_src);

    float3 lms_ref = mul(SC_XYZ_TO_BRADFORD, xyz_ref);
    float3 lms_src = max(mul(SC_XYZ_TO_BRADFORD, xyz_src), 1e-4f);
    float3 gain_lms = lms_ref / lms_src;

    float3 xyz = mul(SC_REC709_TO_XYZ, rgb);
    float3 lms = mul(SC_XYZ_TO_BRADFORD, xyz) * gain_lms;
    float3 xyz_out = mul(SC_BRADFORD_TO_XYZ, lms);
    return max(mul(SC_XYZ_TO_REC709, xyz_out), 0.0f);
}

float hue_sector_weight(float h6, float center) {
    float d = abs(h6 - center);
    d = min(d, 6.0f - d);
    return (d < 1.0f) ? (0.5f * (1.0f + cos(SC_PI * d))) : 0.0f;
}

// Luminance-preserving Rodrigues hue rotation around achromatic (1,1,1) axis
float3 rotate_hue_rodrigues(float3 rgb, float angle_rad) {
    float s = sin(angle_rad);
    float c = cos(angle_rad);
    const float3 k = float3(0.57735027f, 0.57735027f, 0.57735027f);
    return rgb * c + cross(k, rgb) * s + k * dot(k, rgb) * (1.0f - c);
}

float3 apply_hue_sat_curves(float3 rgb) {
    float max_c = max(rgb.r, max(rgb.g, rgb.b));
    float min_c = min(rgb.r, min(rgb.g, rgb.b));
    float delta = max_c - min_c;

    float y = au2_luma_709(rgb);
    float w_sh = 1.0f - smoothstep(0.0f, 0.35f, y);
    float w_hi = smoothstep(0.35f, 1.50f, y);

    float sat_lum_mul = max(1.0f + g_hue_vs_hue_1.z * w_sh + g_hue_vs_hue_1.w * w_hi, 0.0f);
    float hue_shift_deg = 0.0f;
    float hue_sat_mul   = 1.0f;

    if (delta > 1e-5f) {
        float h6 = 0.0f;
        if (max_c == rgb.r) {
            h6 = (rgb.g - rgb.b) / delta;
            if (h6 < 0.0f) h6 += 6.0f;
        } else if (max_c == rgb.g) {
            h6 = (rgb.b - rgb.r) / delta + 2.0f;
        } else {
            h6 = (rgb.r - rgb.g) / delta + 4.0f;
        }

        float wR = hue_sector_weight(h6, 0.0f);
        float wY = hue_sector_weight(h6, 1.0f);
        float wG = hue_sector_weight(h6, 2.0f);
        float wC = hue_sector_weight(h6, 3.0f);
        float wB = hue_sector_weight(h6, 4.0f);
        float wM = hue_sector_weight(h6, 5.0f);

        float chroma_gate = smoothstep(0.0f, 0.03f, delta / max(max_c, 1e-4f));

        hue_shift_deg = (wR * g_hue_vs_hue_0.x + wY * g_hue_vs_hue_0.y +
                         wG * g_hue_vs_hue_0.z + wC * g_hue_vs_hue_0.w +
                         wB * g_hue_vs_hue_1.x + wM * g_hue_vs_hue_1.y) * chroma_gate;

        float hsat_off = (wR * g_hue_vs_sat_0.x + wY * g_hue_vs_sat_0.y +
                          wG * g_hue_vs_sat_0.z + wC * g_hue_vs_sat_0.w +
                          wB * g_hue_vs_sat_1.x + wM * g_hue_vs_sat_1.y) * chroma_gate;
        hue_sat_mul = max(1.0f + hsat_off, 0.0f);
    }

    if (abs(hue_shift_deg) > 1e-4f) {
        rgb = max(rotate_hue_rodrigues(rgb, hue_shift_deg * (SC_PI / 180.0f)), 0.0f);
    }

    float total_sat = max(g_saturation * hue_sat_mul * sat_lum_mul, 0.0f);
    if (abs(total_sat - 1.0f) > 1e-4f) {
        float lum = au2_luma_709(rgb);
        rgb = max(lerp(float3(lum, lum, lum), rgb, total_sat), 0.0f);
    }
    return rgb;
}

float3 odt_aces_perceptual(float3 rgb) {
    rgb = max(rgb, 0.0f);
    // ACES 2.0-inspired high-luminance gamut/chroma compression to avoid blue-to-purple skew
    float luma = au2_luma_709(rgb);
    float hi_desat = saturate((luma - 1.2f) / (luma + 3.5f)) * 0.22f;
    rgb = lerp(rgb, float3(luma, luma, luma), hi_desat);

    static const float3x3 ACES_IN = float3x3(
        0.59719f, 0.35458f, 0.04823f,
        0.07600f, 0.90834f, 0.01566f,
        0.02840f, 0.13383f, 0.83777f
    );
    static const float3x3 ACES_OUT = float3x3(
         1.60475f, -0.53108f, -0.07367f,
        -0.10208f,  1.10813f, -0.00605f,
        -0.00327f, -0.07276f,  1.07602f
    );

    float3 v = mul(ACES_IN, rgb);
    float3 a = v * (v + 0.0245786f) - 0.000090537f;
    float3 b = v * (0.983729f * v + 0.4329510f) + 0.238081f;
    v = a / max(b, 1e-6f);
    return saturate(mul(ACES_OUT, v));
}

float3 odt_agx(float3 rgb, bool punchy) {
    return au2_tonemap_agx_linear(rgb, punchy);
}

float3 odt_khronos_pbr_neutral(float3 rgb) {
    return au2_tonemap_pbr_neutral_linear(rgb);
}

float odt_pq_ch(float lin) {
    static const float m1 = 0.1593017578125f;
    static const float m2 = 78.84375f;
    static const float c1 = 0.8359375f;
    static const float c2 = 18.8515625f;
    static const float c3 = 18.6875f;
    float y = saturate(max(lin, 0.0f) * 0.01f);
    float ym1 = pow(y, m1);
    return saturate(pow((c1 + c2 * ym1) / (1.0f + c3 * ym1), m2));
}

float3 odt_pq(float3 rgb) {
    float3 r2020 = max(mul(SC_REC709_TO_2020, max(rgb, 0.0f)), 0.0f);
    return float3(odt_pq_ch(r2020.r), odt_pq_ch(r2020.g), odt_pq_ch(r2020.b));
}

float odt_srgb_ch(float x) {
    x = saturate(x);
    return (x <= 0.0031308f) ? (x * 12.92f) : (1.055f * pow(x, 1.0f / 2.4f) - 0.055f);
}

float3 apply_odt(float3 rgb, uint mode) {
    if (mode == 0u) return max(rgb, 0.0f);
    if (mode == 1u) return odt_aces_perceptual(rgb);
    if (mode == 2u) return odt_agx(rgb, false);
    if (mode == 3u) return odt_agx(rgb, true);
    if (mode == 4u) return odt_khronos_pbr_neutral(rgb);
    if (mode == 5u) return odt_pq(rgb);
    if (mode == 6u) return float3(odt_srgb_ch(rgb.r), odt_srgb_ch(rgb.g), odt_srgb_ch(rgb.b));
    return max(rgb, 0.0f);
}

[numthreads(8, 8, 1)]
void cs_aces_log_grade(uint3 tid : SV_DispatchThreadID) {
    if (tid.x >= g_width || tid.y >= g_height) {
        return;
    }

    float4 src_px = au2_sanitize_hdr_color(g_src.Load(int3(tid.xy, 0)));
    float alpha = src_px.a;
    float3 orig_straight = au2_unpremul(src_px);

    float3 c = apply_idt(orig_straight, g_idt_mode);

    if (abs(g_exposure_ev) > 1e-5f) {
        c *= exp2(clamp(g_exposure_ev, -12.0f, 12.0f));
    }

    // 3. Bradford Chromatic Adaptation (Temperature & Tint)
    c = apply_bradford_wb(c, g_temperature, g_tint);

    float3 lift_v  = g_lift.xyz + float3(g_lift.w, g_lift.w, g_lift.w);
    float3 gain_v  = max(g_gain.xyz * g_gain.w, 0.0f);
    float3 gamma_v = clamp(g_gamma.xyz * g_gamma.w, 0.05f, 8.0f);

    if (any(abs(gain_v - 1.0f) > 1e-5f) || any(abs(lift_v) > 1e-5f)) {
        c = max(c * gain_v + lift_v * (1.0f - saturate(c)), 0.0f);
    }
    if (any(abs(gamma_v - 1.0f) > 1e-5f)) {
        c = sc_pow_safe3(c, 1.0f / gamma_v);
    }

    if (abs(g_shadow_bal) > 1e-5f || abs(g_midtone_bal) > 1e-5f || abs(g_highlight_bal) > 1e-5f) {
        float y = au2_luma_709(c);
        float w_sh  = 1.0f - smoothstep(0.0f, 0.35f, y);
        float w_hi  = smoothstep(0.35f, 1.50f, y);
        float w_mid = max(1.0f - w_sh - w_hi, 0.0f);
        float zone_ev = clamp(g_shadow_bal * w_sh + g_midtone_bal * w_mid + g_highlight_bal * w_hi, -6.0f, 6.0f);
        c *= exp2(zone_ev);
    }
    if (abs(g_contrast - 1.0f) > 1e-5f) {
        float ctr = clamp(g_contrast, 0.05f, 4.0f);
        c = 0.18f * sc_pow_safe3(c / 0.18f, float3(ctr, ctr, ctr));
    }

    c = apply_hue_sat_curves(c);

    c = apply_odt(c, g_odt_mode);

    float mix_amt = saturate(g_hue_vs_sat_1.z);
    if (mix_amt < 0.9999f) {
        c = lerp(orig_straight, c, mix_amt);
    }

    float4 final_px = float4(au2_sanitize_rgb(c) * alpha, alpha);
    g_dst[tid.xy] = au2_sanitize_hdr_color(final_px);
}
