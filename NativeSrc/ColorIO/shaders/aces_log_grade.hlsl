// ColorIO.aux2 - Wide-Gamut ACEScg (AP1) Grading + 6-Simplex Tetrahedral 3D LUT + Real ACES 2.0 CAM16/JMh DRT
// Profile: cs_5_0, Entry: cs_aces_log_grade (strict fxc /WX /Ges /O3)

#include "colorio_common.hlsli"
#include "../../PublicSDK/aul2_frontier_common.hlsli"

cbuffer CBAcesLogGrade : register(b0) {
    uint  g_width;
    uint  g_height;
    uint  g_idt_mode;
    uint  g_odt_mode;

    float g_exposure_ev;
    float g_temperature;    // -1..+1 (Bradford CAT in XYZ D60)
    float g_tint;           // -1..+1 (Bradford Green/Magenta)
    float g_contrast;

    float g_shadow_bal;
    float g_midtone_bal;
    float g_highlight_bal;
    float g_saturation;

    float4 g_lift;
    float4 g_gamma;
    float4 g_gain;
    float4 g_offset;

    float4 g_hue_vs_hue_0;
    float4 g_hue_vs_hue_1;

    float4 g_hue_vs_sat_0;
    float4 g_hue_vs_sat_1;  // .z = mix, .w = peak_nits (100..10000)

    float4 g_lut_domain_min; // .xyz = domain_min, .w = lut_strength
    float4 g_lut_domain_max; // .xyz = domain_max, .w = (float)lut_size
    uint4  g_lut_flags;      // .x = lut_enabled, .y = lut_space (0=Post-ODT, 1=Pre-ODT ACEScct)
};

Texture2D<float4>   g_src   : register(t0);
Texture3D<float4>   g_lut3d : register(t1);
RWTexture2D<float4> g_dst   : register(u0);

// Exact Bradford D65->D60 Chromatically Adapted Camera Gamuts -> ACEScg (AP1, D60)
// All row sums are 1.0000000 so neutral grays map identically without hue shift.
static const float3x3 SC_REC709_TO_AP1 = float3x3(
      0.6130974f,   0.3395231f,   0.0473795f,
      0.0701937f,   0.9163539f,   0.0134524f,
      0.0206156f,   0.1095698f,   0.8698146f
);

static const float3x3 SC_REC2020_TO_AP1 = float3x3(
      0.9748950f,   0.0195991f,   0.0055059f,
      0.0021796f,   0.9955355f,   0.0022850f,
      0.0047972f,   0.0245320f,   0.9706707f
);

static const float3x3 SC_SGAMUT3CINE_TO_AP1 = float3x3(
      0.9347617f,   0.1409836f,  -0.0757454f,
     -0.0499797f,   1.2587857f,  -0.2088061f,
     -0.0246706f,  -0.0261859f,   1.0508565f
);

static const float3x3 SC_CANONCINEMA_TO_AP1 = float3x3(
      1.1090239f,  -0.0017313f,  -0.1072926f,
     -0.0524967f,   1.3090527f,  -0.2565560f,
     -0.0033263f,  -0.2179943f,   1.2213206f
);

static const float3x3 SC_VGAMUT_TO_AP1 = float3x3(
      1.0486631f,   0.0095532f,  -0.0582163f,
     -0.0293917f,   1.1458056f,  -0.1164138f,
     -0.0033175f,  -0.0056078f,   1.0089253f
);

static const float3x3 SC_AWG4_TO_AP1 = float3x3(
      1.0902270f,  -0.0309184f,  -0.0593086f,
     -0.0557799f,   1.1712899f,  -0.1155101f,
      0.0054377f,  -0.0016193f,   0.9961816f
);

static const float3x3 SC_REDWIDE_TO_AP1 = float3x3(
      1.1498376f,  -0.0679692f,  -0.0818684f,
     -0.0254893f,   1.3045548f,  -0.2790654f,
     -0.0672031f,  -0.3197369f,   1.3869401f
);

// ACEScg (AP1, D60) <-> CIE XYZ (D60) & Display Gamuts (D65 via Bradford D60->D65)
static const float3x3 SC_AP1_TO_XYZ_D60 = float3x3(
      0.6624542f,   0.1340042f,   0.1561877f,
      0.2722287f,   0.6740818f,   0.0536895f,
     -0.0055746f,   0.0040607f,   1.0103391f
);

static const float3x3 SC_XYZ_D60_TO_AP1 = float3x3(
      1.6410234f,  -0.3248033f,  -0.2364247f,
     -0.6636629f,   1.6153316f,   0.0167563f,
      0.0117219f,  -0.0082844f,   0.9883949f
);

static const float3x3 SC_AP1_TO_REC709 = float3x3(
      1.7050510f,  -0.6217921f,  -0.0832589f,
     -0.1302564f,   1.1408047f,  -0.0105483f,
     -0.0240034f,  -0.1289690f,   1.1529723f
);

static const float3x3 SC_XYZ_D60_TO_REC709 = float3x3(
      3.2097129f,  -1.5575169f,  -0.4958278f,
     -0.9709872f,   1.8851730f,   0.0394857f,
      0.0597169f,  -0.2100830f,   1.1431059f
);

static const float3x3 SC_REC709_TO_XYZ_D60 = float3x3(
      0.4187751f,   0.3648273f,   0.1690437f,
      0.2153259f,   0.7160081f,   0.0686660f,
      0.0176960f,   0.1125310f,   0.8785982f
);

static const float3x3 SC_XYZ_D60_TO_P3D65 = float3x3(
      2.4674797f,  -0.9463085f,  -0.4007893f,
     -0.8322122f,   1.7708957f,   0.0217164f,
      0.0389068f,  -0.0814096f,   1.0352093f
);

static const float3x3 SC_P3D65_TO_XYZ_D60 = float3x3(
      0.4943113f,   0.2726785f,   0.1856563f,
      0.2322998f,   0.6922862f,   0.0754140f,
     -0.0003097f,   0.0441937f,   0.9649412f
);

static const float3x3 SC_XYZ_D60_TO_REC2020 = float3x3(
      1.6966433f,  -0.3655360f,  -0.2485709f,
     -0.6704010f,   1.6234855f,   0.0150366f,
      0.0206342f,  -0.0477590f,   1.0191081f
);

static const float3x3 SC_REC2020_TO_XYZ_D60 = float3x3(
      0.6468646f,   0.1502211f,   0.1555604f,
      0.2671212f,   0.6777249f,   0.0551540f,
     -0.0005790f,   0.0287190f,   0.9806852f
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

// ACES 2.0 Hellwig2022 / CAM16 Cone Matrices (M16 & Exact Inverse)
static const float3x3 SC_CAM16_M16 = float3x3(
     0.4012880f,  0.6501730f, -0.0514610f,
    -0.2502680f,  1.2044140f,  0.0458540f,
    -0.0020790f,  0.0489520f,  0.9531270f
);

static const float3x3 SC_CAM16_M16_INV = float3x3(
     1.8620679f, -1.0112546f,  0.1491868f,
     0.3875265f,  0.6214474f, -0.0089740f,
    -0.0158415f, -0.0341229f,  1.0499644f
);

// ACES 2.0 Viewing Condition Constants (D60 reference, L_A=100, Y_b=20, dim surround c=0.59, N_c=0.9)
static const float3 SC_CAM16_D_RGB = float3(1.0198428f, 0.9878925f, 0.9915618f);
static const float  SC_CAM16_FL    = 0.7937005f;
static const float  SC_CAM16_CZ    = 1.1370560f;
static const float  SC_CAM16_INV_CZ = 0.8794642f;
static const float  SC_CAM16_AW    = 39.4889920f;
static const float  SC_CAM16_M_K   = 38.7000000f; // 43.0 * N_c (0.9)

float sc_luma_ap1(float3 ap1) {
    return dot(ap1, float3(0.2722287f, 0.6740818f, 0.0536895f));
}

float sc_luma_rec709(float3 rgb) {
    return dot(rgb, float3(0.2126f, 0.7152f, 0.0722f));
}

float sc_luma_ws(float3 c, uint working_space) {
    return (working_space == 0u) ? sc_luma_ap1(c) : sc_luma_rec709(c);
}

float3 sc_signed_pow3(float3 v, float3 e) {
    float3 s = (v < 0.0f) ? float3(-1.0f, -1.0f, -1.0f) : float3(1.0f, 1.0f, 1.0f);
    return s * pow(max(abs(v), 1e-7f), e) * ((abs(v) > 1e-7f) ? 1.0f : 0.0f);
}

// --- 10 Cinema Camera IDTs -> Linear ACEScg (AP1) WITHOUT premature Rec.709 clipping ---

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
    static const float a = 0.17883277f;
    static const float b = 0.28466892f;
    static const float c = 0.55991073f;
    x = max(x, 0.0f);
    if (x <= 0.5f) {
        return (x * x) / 3.0f;
    }
    return (exp(clamp((x - c) / a, -20.0f, 12.0f)) + b) / 12.0f;
}

float3 apply_idt_to_ap1(float3 rgb, uint mode) {
    if (mode == 0u) {
        return mul(SC_REC709_TO_AP1, max(rgb, 0.0f));
    }
    if (mode == 1u) {
        float3 lin = float3(idt_srgb_ch(rgb.r), idt_srgb_ch(rgb.g), idt_srgb_ch(rgb.b));
        return mul(SC_REC709_TO_AP1, lin);
    }
    if (mode == 2u) {
        float3 lin = float3(idt_slog3_ch(rgb.r), idt_slog3_ch(rgb.g), idt_slog3_ch(rgb.b));
        return mul(SC_SGAMUT3CINE_TO_AP1, lin);
    }
    if (mode == 3u) {
        float3 lin = float3(idt_clog3_ch(rgb.r), idt_clog3_ch(rgb.g), idt_clog3_ch(rgb.b));
        return mul(SC_CANONCINEMA_TO_AP1, lin);
    }
    if (mode == 4u) {
        float3 lin = float3(idt_vlog_ch(rgb.r), idt_vlog_ch(rgb.g), idt_vlog_ch(rgb.b));
        return mul(SC_VGAMUT_TO_AP1, lin);
    }
    if (mode == 5u) {
        float3 lin = float3(idt_logc4_ch(rgb.r), idt_logc4_ch(rgb.g), idt_logc4_ch(rgb.b));
        return mul(SC_AWG4_TO_AP1, lin);
    }
    if (mode == 6u) {
        float3 lin = float3(idt_applelog_ch(rgb.r), idt_applelog_ch(rgb.g), idt_applelog_ch(rgb.b));
        return mul(SC_REC2020_TO_AP1, lin);
    }
    if (mode == 7u) {
        float3 lin = float3(idt_redlog3g10_ch(rgb.r), idt_redlog3g10_ch(rgb.g), idt_redlog3g10_ch(rgb.b));
        return mul(SC_REDWIDE_TO_AP1, lin);
    }
    if (mode == 8u) {
        float3 lin = float3(idt_pq_ch(rgb.r), idt_pq_ch(rgb.g), idt_pq_ch(rgb.b));
        return mul(SC_REC2020_TO_AP1, lin);
    }
    if (mode == 9u) {
        float3 lin = float3(idt_hlg_ch(rgb.r), idt_hlg_ch(rgb.g), idt_hlg_ch(rgb.b));
        return mul(SC_REC2020_TO_AP1, lin);
    }
    return mul(SC_REC709_TO_AP1, max(rgb, 0.0f));
}

// Bradford Chromatic Adaptation in active working space (0=AP1, 1/2=Rec.709/Linear sRGB)
float3 apply_bradford_wb_ws(float3 col, float temp, float tint, uint working_space) {
    if (abs(temp) < 1e-5f && abs(tint) < 1e-5f) {
        return col;
    }
    const float x_ref = 0.32168f;
    const float y_ref = 0.33767f;
    float x_src = clamp(x_ref - temp * 0.065f, 0.21f, 0.45f);
    float y_src = clamp(y_ref - temp * 0.042f - tint * 0.045f, 0.22f, 0.45f);

    float3 xyz_ref = float3(x_ref / y_ref, 1.0f, (1.0f - x_ref - y_ref) / y_ref);
    float3 xyz_src = float3(x_src / y_src, 1.0f, (1.0f - x_src - y_src) / y_src);

    float3 lms_ref  = mul(SC_XYZ_TO_BRADFORD, xyz_ref);
    float3 lms_src  = max(mul(SC_XYZ_TO_BRADFORD, xyz_src), 1e-4f);
    float3 gain_lms = lms_ref / lms_src;

    float3 xyz     = (working_space == 0u) ? mul(SC_AP1_TO_XYZ_D60, col) : mul(SC_REC709_TO_XYZ_D60, col);
    float3 lms     = mul(SC_XYZ_TO_BRADFORD, xyz) * gain_lms;
    float3 xyz_out = mul(SC_BRADFORD_TO_XYZ, lms);
    return (working_space == 0u) ? mul(SC_XYZ_D60_TO_AP1, xyz_out) : mul(SC_XYZ_D60_TO_REC709, xyz_out);
}

float hue_sector_weight(float h6, float center) {
    float d = abs(h6 - center);
    d = min(d, 6.0f - d);
    return (d < 1.0f) ? (0.5f * (1.0f + cos(SC_PI * d))) : 0.0f;
}

float3 rotate_hue_rodrigues(float3 rgb, float angle_rad) {
    float s = sin(angle_rad);
    float c = cos(angle_rad);
    const float3 k = float3(0.57735027f, 0.57735027f, 0.57735027f);
    return rgb * c + cross(k, rgb) * s + k * dot(k, rgb) * (1.0f - c);
}

// Wide-gamut 6-Sector Hue-vs-Hue, Hue-vs-Sat & Sat-vs-Lum curves (AP1 or Linear sRGB/Rec.709)
float3 apply_hue_sat_curves_ws(float3 col, uint working_space) {
    float max_c = max(col.r, max(col.g, col.b));
    float min_c = min(col.r, min(col.g, col.b));
    float delta = max_c - min_c;

    float y = max(sc_luma_ws(col, working_space), 0.0f);
    float w_sh = 1.0f - smoothstep(0.0f, 0.35f, y);
    float w_hi = smoothstep(0.35f, 1.50f, y);

    float sat_lum_mul = max(1.0f + g_hue_vs_hue_1.z * w_sh + g_hue_vs_hue_1.w * w_hi, 0.0f);
    float hue_shift_deg = 0.0f;
    float hue_sat_mul   = 1.0f;

    if (delta > 1e-5f) {
        float h6 = 0.0f;
        if (max_c == col.r) {
            h6 = (col.g - col.b) / delta;
            if (h6 < 0.0f) h6 += 6.0f;
        } else if (max_c == col.g) {
            h6 = (col.b - col.r) / delta + 2.0f;
        } else {
            h6 = (col.r - col.g) / delta + 4.0f;
        }

        float wR = hue_sector_weight(h6, 0.0f);
        float wY = hue_sector_weight(h6, 1.0f);
        float wG = hue_sector_weight(h6, 2.0f);
        float wC = hue_sector_weight(h6, 3.0f);
        float wB = hue_sector_weight(h6, 4.0f);
        float wM = hue_sector_weight(h6, 5.0f);

        float chroma_gate = smoothstep(0.0f, 0.03f, delta / max(abs(max_c), 1e-4f));

        hue_shift_deg = (wR * g_hue_vs_hue_0.x + wY * g_hue_vs_hue_0.y +
                         wG * g_hue_vs_hue_0.z + wC * g_hue_vs_hue_0.w +
                         wB * g_hue_vs_hue_1.x + wM * g_hue_vs_hue_1.y) * chroma_gate;

        float hsat_off = (wR * g_hue_vs_sat_0.x + wY * g_hue_vs_sat_0.y +
                          wG * g_hue_vs_sat_0.z + wC * g_hue_vs_sat_0.w +
                          wB * g_hue_vs_sat_1.x + wM * g_hue_vs_sat_1.y) * chroma_gate;
        hue_sat_mul = max(1.0f + hsat_off, 0.0f);
    }

    if (abs(hue_shift_deg) > 1e-4f) {
        col = rotate_hue_rodrigues(col, hue_shift_deg * (SC_PI / 180.0f));
    }

    float total_sat = max(g_saturation * hue_sat_mul * sat_lum_mul, 0.0f);
    if (abs(total_sat - 1.0f) > 1e-4f) {
        float lum = sc_luma_ws(col, working_space);
        col = lerp(float3(lum, lum, lum), col, total_sat);
    }
    return col;
}

// --- ACEScct Log Shaper for Pre-ODT Working-Space 3D LUTs ---
float ap1_to_acescct_ch(float x) {
    if (x <= 0.0078125f) return 10.5402377416545f * x + 0.0729055341958355f;
    return (log2(max(x, 1e-10f)) + 9.72f) / 17.52f;
}

float acescct_to_ap1_ch(float y) {
    if (y <= 0.155251141552511f) return (y - 0.0729055341958355f) / 10.5402377416545f;
    return exp2(clamp(y * 17.52f - 9.72f, -16.0f, 16.0f));
}

// --- Exact 6-Simplex Tetrahedral 3D LUT Interpolation (Zero Trilinear Quantization) ---
float3 sample_lut3d_tetrahedral(float3 rgb) {
    float3 dmin = g_lut_domain_min.xyz;
    float3 dmax = g_lut_domain_max.xyz;
    float3 uvw  = saturate((rgb - dmin) / max(dmax - dmin, 1e-6f));

    uint  n_u = (uint)max(g_lut_domain_max.w + 0.5f, 2.0f);
    float n_m1 = (float)(n_u - 1u);
    float3 coord = uvw * n_m1;

    int3 i0 = min((int3)floor(coord), int3((int)(n_u - 2u), (int)(n_u - 2u), (int)(n_u - 2u)));
    i0 = max(i0, int3(0, 0, 0));
    int3 i1 = i0 + int3(1, 1, 1);
    float3 f = saturate(coord - (float3)i0);

    float3 c000 = g_lut3d.Load(int4(i0.x, i0.y, i0.z, 0)).rgb;
    float3 c111 = g_lut3d.Load(int4(i1.x, i1.y, i1.z, 0)).rgb;

    if (f.x >= f.y) {
        if (f.y >= f.z) {
            float3 c100 = g_lut3d.Load(int4(i1.x, i0.y, i0.z, 0)).rgb;
            float3 c110 = g_lut3d.Load(int4(i1.x, i1.y, i0.z, 0)).rgb;
            return (1.0f - f.x) * c000 + (f.x - f.y) * c100 + (f.y - f.z) * c110 + f.z * c111;
        } else if (f.x >= f.z) {
            float3 c100 = g_lut3d.Load(int4(i1.x, i0.y, i0.z, 0)).rgb;
            float3 c101 = g_lut3d.Load(int4(i1.x, i0.y, i1.z, 0)).rgb;
            return (1.0f - f.x) * c000 + (f.x - f.z) * c100 + (f.z - f.y) * c101 + f.y * c111;
        } else {
            float3 c001 = g_lut3d.Load(int4(i0.x, i0.y, i1.z, 0)).rgb;
            float3 c101 = g_lut3d.Load(int4(i1.x, i0.y, i1.z, 0)).rgb;
            return (1.0f - f.z) * c000 + (f.z - f.x) * c001 + (f.x - f.y) * c101 + f.y * c111;
        }
    } else {
        if (f.z > f.y) {
            float3 c001 = g_lut3d.Load(int4(i0.x, i0.y, i1.z, 0)).rgb;
            float3 c011 = g_lut3d.Load(int4(i0.x, i1.y, i1.z, 0)).rgb;
            return (1.0f - f.z) * c000 + (f.z - f.y) * c001 + (f.y - f.x) * c011 + f.x * c111;
        } else if (f.z > f.x) {
            float3 c010 = g_lut3d.Load(int4(i0.x, i1.y, i0.z, 0)).rgb;
            float3 c011 = g_lut3d.Load(int4(i0.x, i1.y, i1.z, 0)).rgb;
            return (1.0f - f.y) * c000 + (f.y - f.z) * c010 + (f.z - f.x) * c011 + f.x * c111;
        } else {
            float3 c010 = g_lut3d.Load(int4(i0.x, i1.y, i0.z, 0)).rgb;
            float3 c110 = g_lut3d.Load(int4(i1.x, i1.y, i0.z, 0)).rgb;
            return (1.0f - f.y) * c000 + (f.y - f.x) * c010 + (f.x - f.z) * c110 + f.z * c111;
        }
    }
}

// Real ACES 2.0 CAM16 / Hellwig JMh Output Transform (DRT)
//   1. AP1 -> XYZ_D60 -> CAM16/Hellwig JMh
//   2. Michaelis-Menten Tone Scale (parametrized by peak_nits)
//   3. Chroma Compression + Analytical 6-Edge Cusp-Directed Smooth Gamut Mapper
//   4. Inverse CAM16/JMh -> XYZ_D60 -> Target Display RGB (Rec.709 / P3 / Rec.2020)

float3 cam16_post_adapt3(float3 v) {
    float3 x = SC_CAM16_FL * abs(v) * 0.01f;
    float3 p = pow(max(x, 0.0f), float3(0.42f, 0.42f, 0.42f));
    float3 s = (v < 0.0f) ? float3(-1.0f, -1.0f, -1.0f) : float3(1.0f, 1.0f, 1.0f);
    return s * (400.0f * p / (p + 27.13f));
}

float cam16_post_adapt1(float v) {
    float x = SC_CAM16_FL * abs(v) * 0.01f;
    float p = pow(max(x, 0.0f), 0.42f);
    return ((v < 0.0f) ? -1.0f : 1.0f) * (400.0f * p / (p + 27.13f));
}

float3 cam16_inv_post_adapt3(float3 va) {
    float3 a = min(abs(va), 399.95f);
    float3 x = pow((27.13f * a) / max(400.0f - a, 0.05f), float3(1.0f / 0.42f, 1.0f / 0.42f, 1.0f / 0.42f));
    float3 s = (va < 0.0f) ? float3(-1.0f, -1.0f, -1.0f) : float3(1.0f, 1.0f, 1.0f);
    return s * (100.0f / SC_CAM16_FL) * x;
}

float cam16_inv_post_adapt1(float va) {
    float a = min(abs(va), 399.95f);
    float x = pow((27.13f * a) / max(400.0f - a, 0.05f), 1.0f / 0.42f);
    return ((va < 0.0f) ? -1.0f : 1.0f) * (100.0f / SC_CAM16_FL) * x;
}

float3 xyz_d60_to_jmh(float3 xyz_d60) {
    float3 rgb_c = SC_CAM16_D_RGB * mul(SC_CAM16_M16, xyz_d60 * 100.0f);
    float3 rgb_a = cam16_post_adapt3(rgb_c);

    float a = rgb_a.r - (12.0f / 11.0f) * rgb_a.g + (1.0f / 11.0f) * rgb_a.b;
    float b = (1.0f / 9.0f) * (rgb_a.r + rgb_a.g - 2.0f * rgb_a.b);
    float A = 2.0f * rgb_a.r + rgb_a.g + 0.05f * rgb_a.b;

    float J = 100.0f * pow(max(A / SC_CAM16_AW, 0.0f), SC_CAM16_CZ);
    float h = (abs(a) > 1e-7f || abs(b) > 1e-7f) ? atan2(b, a) : 0.0f;
    if (h < 0.0f) h += SC_TWO_PI;
    float et = 0.25f * (cos(h + 2.0f) + 3.8f);
    float M  = SC_CAM16_M_K * et * sqrt(a * a + b * b);
    return float3(J, M, h);
}

float3 jmh_to_xyz_d60(float3 jmh) {
    float J = max(jmh.x, 0.0f);
    float M = max(jmh.y, 0.0f);
    float h = jmh.z;

    float A   = SC_CAM16_AW * pow(max(J * 0.01f, 0.0f), SC_CAM16_INV_CZ);
    float et  = 0.25f * (cos(h + 2.0f) + 3.8f);
    float mag = M / max(SC_CAM16_M_K * et, 1e-5f);
    float a   = mag * cos(h);
    float b   = mag * sin(h);

    float3 rgb_a = float3(
        (460.0f * A + 451.0f * a +  288.0f * b) * (1.0f / 1403.0f),
        (460.0f * A - 891.0f * a -  261.0f * b) * (1.0f / 1403.0f),
        (460.0f * A - 220.0f * a - 6300.0f * b) * (1.0f / 1403.0f)
    );
    float3 rgb_c = cam16_inv_post_adapt3(rgb_a);
    return mul(SC_CAM16_M16_INV, rgb_c / SC_CAM16_D_RGB) * 0.01f;
}

float aces2_Y_to_J(float Y) {
    float A = 3.05f * cam16_post_adapt1(100.0f * max(Y, 0.0f));
    return 100.0f * pow(max(A / SC_CAM16_AW, 0.0f), SC_CAM16_CZ);
}

float aces2_J_to_Y(float J) {
    float A = SC_CAM16_AW * pow(max(J * 0.01f, 0.0f), SC_CAM16_INV_CZ);
    return max(cam16_inv_post_adapt1(A * (1.0f / 3.05f)) * 0.01f, 0.0f);
}

// ACES 2.0 Michaelis-Menten / Siragusano Tone Scale
float aces2_tonescale(float Y_in, float peak_nits) {
    float n     = clamp(peak_nits * 0.01f, 1.0f, 100.0f);
    float g     = 1.15f;
    float t_1   = 0.04f;
    float mid_y = 0.10f * pow(n, 0.15f);

    float f_inf = 0.5f * (n + sqrt(n * (n + 4.0f * t_1)));
    float f_mid = 0.5f * (mid_y + sqrt(mid_y * (mid_y + 4.0f * t_1)));
    float r     = pow(max(f_mid / max(f_inf, 1e-5f), 1e-6f), 1.0f / g);
    float s_2   = 0.18f * (1.0f - r) / max(r, 1e-5f);

    float y_pos = max(Y_in, 0.0f);
    float f     = f_inf * pow(y_pos / max(y_pos + s_2, 1e-7f), g);
    return (f * f) / max(f + t_1, 1e-7f);
}

// Signed shortest angular difference (h - h_ref) in (-PI, PI]
float wrap_hue_diff(float h, float h_ref) {
    float d = h - h_ref;
    if (d >  SC_PI) d -= SC_TWO_PI;
    if (d < -SC_PI) d += SC_TWO_PI;
    return d;
}

// Analytical 6-edge target RGB gamut cusp (J_cusp, M_cusp) at exact CAM16 hue h
float2 find_gamut_cusp_jm(float h, float3x3 rgb_to_xyz_d60, float peak_scale) {
    static const float3 kCorners[6] = {
        float3(1.0f, 0.0f, 0.0f), // R
        float3(1.0f, 1.0f, 0.0f), // Y
        float3(0.0f, 1.0f, 0.0f), // G
        float3(0.0f, 1.0f, 1.0f), // C
        float3(0.0f, 0.0f, 1.0f), // B
        float3(1.0f, 0.0f, 1.0f)  // M
    };

    float corner_h[6];
    [unroll]
    for (uint i = 0u; i < 6u; ++i) {
        corner_h[i] = xyz_d60_to_jmh(mul(rgb_to_xyz_d60, kCorners[i] * peak_scale)).z;
    }

    // Locate bracketing edge [c0, c1] where hue sweeps from h0 -> h1
    float3 c0 = kCorners[5];
    float3 c1 = kCorners[0];
    [unroll]
    for (uint e = 0u; e < 5u; ++e) {
        if (h >= corner_h[e] && h < corner_h[e + 1u]) {
            c0 = kCorners[e];
            c1 = kCorners[e + 1u];
        }
    }

    // 5-iteration bisection along the exact RGB cube cusp edge
    float lo = 0.0f;
    float hi = 1.0f;
    float3 mid_jmh = float3(50.0f, 50.0f, h);
    [unroll]
    for (uint it = 0u; it < 5u; ++it) {
        float mid = 0.5f * (lo + hi);
        float3 rgb_e = lerp(c0, c1, mid) * peak_scale;
        mid_jmh = xyz_d60_to_jmh(mul(rgb_to_xyz_d60, rgb_e));
        if (wrap_hue_diff(mid_jmh.z, h) < 0.0f) {
            lo = mid;
        } else {
            hi = mid;
        }
    }
    return mid_jmh.xy;
}

float smin_quad(float a, float b, float k) {
    float h = max(k - abs(a - b), 0.0f) / max(k, 1e-5f);
    return min(a, b) - h * h * k * 0.25f;
}

// Target gamut selector: 0 = Rec.709, 1 = Display P3, 2 = Rec.2020
float3 odt_aces2_jmh(float3 ap1, uint target_gamut, float peak_nits, bool auto_hdr_rolloff, bool legacy_peak) {
    float peak_scale = clamp(peak_nits * 0.01f, 1.0f, 100.0f);

    // Protect CAM16 cone responses from extreme non-spectral negatives while preserving wide gamut
    float3 xyz_d60 = mul(SC_AP1_TO_XYZ_D60, max(ap1, float3(-0.25f, -0.25f, -0.25f)));
    if (xyz_d60.y <= 1e-6f && max(xyz_d60.x, xyz_d60.z) <= 1e-6f) {
        return float3(0.0f, 0.0f, 0.0f);
    }

    float3 jmh = xyz_d60_to_jmh(xyz_d60);
    float J_in = max(jmh.x, 0.0f);
    float M_in = max(jmh.y, 0.0f);
    float h    = jmh.z;

    // 1. Michaelis-Menten Tone Scale on achromatic luminance (gated by auto_hdr_tonemap roll-off)
    float Y_in  = aces2_J_to_Y(J_in);
    float Y_ts  = auto_hdr_rolloff ? aces2_tonescale(Y_in, peak_nits) : min(Y_in, peak_scale);
    float J_ts  = aces2_Y_to_J(Y_ts);
    float J_lim = aces2_Y_to_J(peak_scale);

    // 2. ACES 2.0 Chroma Compression in JMh (smooth highlight desaturation + midtone chroma preservation)
    float J_norm = saturate(J_ts / max(J_lim, 1e-4f));
    float M_scale = pow(max(J_ts / max(J_in, 1e-4f), 0.0f), 0.22f);
    float hi_roll = auto_hdr_rolloff ? (1.0f - pow(J_norm, 2.4f) * 0.65f) : 1.0f;
    float M_cc = M_in * clamp(M_scale, 0.25f, 1.65f) * saturate(hi_roll);

    // 3. Target Display Gamut Cusp + Smooth Cusp-Directed Gamut Compression
    float3x3 G_to_XYZ = SC_REC709_TO_XYZ_D60;
    float3x3 XYZ_to_G = SC_XYZ_D60_TO_REC709;
    if (target_gamut == 1u) {
        G_to_XYZ = SC_P3D65_TO_XYZ_D60;
        XYZ_to_G = SC_XYZ_D60_TO_P3D65;
    } else if (target_gamut == 2u) {
        G_to_XYZ = SC_REC2020_TO_XYZ_D60;
        XYZ_to_G = SC_XYZ_D60_TO_REC2020;
    }

    float3 jmh_out = float3(J_ts, 0.0f, h);
    if (M_cc > 1e-4f && J_ts > 1e-4f) {
        float2 cusp = find_gamut_cusp_jm(h, G_to_XYZ, peak_scale);
        float J_cusp = clamp(cusp.x, 1.0f, J_lim - 1.0f);
        float M_cusp = max(cusp.y, 1.0f);

        // Smooth C1 cusp-shell boundary M_bound(J) without crease at J == J_cusp
        float m_lower = M_cusp * (J_ts / J_cusp);
        float m_upper = M_cusp * max((J_lim - J_ts) / max(J_lim - J_cusp, 1.0f), 0.0f);
        float M_bound = max(smin_quad(m_lower, m_upper, M_cusp * 0.22f), 0.25f);

        // Smooth cusp-directed compression (threshold = 0.72, C1 rational asymptotic knee)
        float r = M_cc / M_bound;
        const float thr = 0.72f;
        float r_out = r;
        if (r > thr) {
            float d = r - thr;
            float s = 1.0f - thr;
            r_out = thr + s * (d / (d + s * (legacy_peak ? 1.15f : 1.0f)));
        }
        float ratio = r_out / max(r, 1e-5f);
        float J_focus = lerp(J_cusp, J_ts, 0.30f);
        jmh_out.x = lerp(J_focus, J_ts, lerp(1.0f, ratio, 0.35f));
        jmh_out.y = M_cc * ratio;
    }

    // 4. Inverse CAM16 / JMh -> XYZ_D60 -> Target Display Linear RGB
    float3 xyz_out = jmh_to_xyz_d60(jmh_out);
    float3 rgb_out = mul(XYZ_to_G, xyz_out);
    return clamp(rgb_out, 0.0f, peak_scale);
}

float odt_pq_ch(float lin_100nit) {
    static const float m1 = 0.1593017578125f;
    static const float m2 = 78.84375f;
    static const float c1 = 0.8359375f;
    static const float c2 = 18.8515625f;
    static const float c3 = 18.6875f;
    // 1.0 linear = 100 nits -> divide by 100 for 10,000-nit PQ full scale
    float y   = saturate(max(lin_100nit, 0.0f) * 0.01f);
    float ym1 = pow(y, m1);
    return saturate(pow((c1 + c2 * ym1) / (1.0f + c3 * ym1), m2));
}

float odt_hlg_ch(float lin_norm) {
    // Exact ITU-R BT.2100 HLG OETF (scene/display normalized 0..1)
    static const float a = 0.17883277f;
    static const float b = 0.28466892f;
    static const float c = 0.55991073f;
    float e = saturate(lin_norm);
    if (e <= (1.0f / 12.0f)) {
        return sqrt(3.0f * e);
    }
    return saturate(a * log(max(12.0f * e - b, 1e-6f)) + c);
}

float odt_srgb_ch(float x) {
    x = saturate(x);
    return (x <= 0.0031308f) ? (x * 12.92f) : (1.055f * pow(x, 1.0f / 2.4f) - 0.055f);
}

float3 apply_odt_from_ap1(float3 ap1, uint mode, float peak_nits, bool auto_hdr_rolloff, bool legacy_peak) {
    if (mode == 0u) {
        // Linear HDR pass-through (AP1 -> Rec.709 Linear, unclamped highlights)
        return max(mul(SC_AP1_TO_REC709, ap1), 0.0f);
    }
    if (mode == 1u) {
        // Real ACES 2.0 CAM16/JMh Perceptual DRT -> Rec.709 Linear (100-nit SDR)
        return odt_aces2_jmh(ap1, 0u, 100.0f, auto_hdr_rolloff, legacy_peak);
    }
    if (mode == 2u) {
        float3 r709 = max(mul(SC_AP1_TO_REC709, ap1), 0.0f);
        return auto_hdr_rolloff ? au2_tonemap_agx_linear(r709, false) : saturate(r709);
    }
    if (mode == 3u) {
        float3 r709 = max(mul(SC_AP1_TO_REC709, ap1), 0.0f);
        return auto_hdr_rolloff ? au2_tonemap_agx_linear(r709, true) : saturate(r709);
    }
    if (mode == 4u) {
        float3 r709 = max(mul(SC_AP1_TO_REC709, ap1), 0.0f);
        return auto_hdr_rolloff ? au2_tonemap_pbr_neutral_linear(r709) : saturate(r709);
    }
    if (mode == 5u) {
        // Rec.2100 PQ (ST.2084): ACES 2.0 JMh HDR DRT targeting Rec.2020 -> PQ OETF
        float hdr_peak = peak_nits;
        float3 r2020 = odt_aces2_jmh(ap1, 2u, hdr_peak, auto_hdr_rolloff, legacy_peak);
        return float3(odt_pq_ch(r2020.r), odt_pq_ch(r2020.g), odt_pq_ch(r2020.b));
    }
    if (mode == 6u) {
        // ACES 2.0 JMh SDR -> Rec.709 -> IEC 61966-2-1 sRGB OETF
        float3 r709 = odt_aces2_jmh(ap1, 0u, 100.0f, auto_hdr_rolloff, legacy_peak);
        return float3(odt_srgb_ch(r709.r), odt_srgb_ch(r709.g), odt_srgb_ch(r709.b));
    }
    if (mode == 7u) {
        // Rec.2100 HLG: ACES 2.0 JMh HDR DRT targeting Rec.2020 -> HLG OETF
        float hdr_peak = max(peak_nits, 100.0f);
        float3 r2020 = odt_aces2_jmh(ap1, 2u, hdr_peak, auto_hdr_rolloff, legacy_peak) * (100.0f / hdr_peak);
        return float3(odt_hlg_ch(r2020.r), odt_hlg_ch(r2020.g), odt_hlg_ch(r2020.b));
    }
    if (mode == 8u) {
        // Real ACES 2.0 CAM16/JMh DRT -> Display P3 Linear (100-nit)
        return odt_aces2_jmh(ap1, 1u, 100.0f, auto_hdr_rolloff, legacy_peak);
    }
    if (mode == 9u) {
        // Real ACES 2.0 CAM16/JMh HDR DRT -> Rec.2020 Linear (1.0 = 100 nits)
        float hdr_peak = peak_nits;
        return odt_aces2_jmh(ap1, 2u, hdr_peak, auto_hdr_rolloff, legacy_peak);
    }
    return max(mul(SC_AP1_TO_REC709, ap1), 0.0f);
}

// Direct evaluation of the three Script2 looks, without a quantized LUT strip.
float3 direct_look(float3 rgb, uint mode) {
    float3 c = saturate(rgb);
    float3 value = rgb;
    [branch] if (mode == 1u) {
        [branch] if (g_lut_flags.x != 0u) value = sample_lut3d_tetrahedral(rgb);
    } else if (mode == 2u) {
        float y = dot(c, float3(.2126,.7152,.0722));
        value = saturate(c*(1 + float3(-.12,.04,.22)*((1-y)*(1-y)) + float3(.18,.03,-.14)*(y*y)));
    } else if (mode == 3u) {
        float3 t = lerp(c, c*c*(3-2*c), float3(.45,.40,.50));
        value = saturate(t*float3(1.05,.99,.92)+float3(.015,.008,.025));
    } else {
        float3 lms = mul(float3x3(
            .412221471,.536332536,.051445993,
            .211903498,.680699545,.107396957,
            .088302462,.281718838,.629978701), au2f_srgb_to_linear(c));
        float3 lab = mul(float3x3(
            .210454255,.793617785,-.004072047,
            1.977998495,-2.428592205,.45059371,
            .025904037,.782771766,-.808675766), pow(max(0,lms),1.0/3.0));
        lab.yz = lab.yz*float2(1.35,1.25)+float2(.025,-.03);
        float3 q = mul(float3x3(
            1,.396337777,.215803757,
            1,-.105561346,-.063854173,
            1,-.089484178,-1.291485548), lab);
        float3 result = mul(float3x3(
            4.076741662,-3.307711591,.230969929,
            -1.268438005,2.609757401,-.341319397,
            -.004196086,-.703418615,1.707614701), q*q*q);
        value = au2f_linear_to_srgb(saturate(result));
    }
    return value;
}

[numthreads(8, 8, 1)]
void cs_aces_log_grade(uint3 tid : SV_DispatchThreadID) {
    if (tid.x >= g_width || tid.y >= g_height) {
        return;
    }

    float4 src_px = au2_sanitize_hdr_color(g_src.Load(int3(tid.xy, 0)));
    float  alpha  = src_px.a;
    if (alpha <= 1e-5f) {
        g_dst[tid.xy] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        return;
    }
    float3 orig_straight = au2_unpremul(src_px);
    [branch] if (g_lut_flags.w != 0u) {
        float3 look = direct_look(orig_straight, g_lut_flags.w);
        float3 graded = lerp(orig_straight, look, saturate(g_lut_domain_min.w));
        g_dst[tid.xy] = au2_sanitize_hdr_color(float4(au2_sanitize_rgb(graded) * alpha, alpha));
        return;
    }

    bool legacy_peak      = ((g_lut_flags.z & 1u) != 0u);
    uint working_space    = (g_lut_flags.z >> 1u) & 3u; // 0=ACEScg (AP1), 1=Linear sRGB, 2=Rec.709
    bool auto_hdr_rolloff = ((g_lut_flags.z & 8u) != 0u);

    // 1. Wide-Gamut Cinema Camera IDT -> Linear ACEScg (AP1, D60) (NO Rec.709 pre-clip!)
    uint eff_idt = (working_space == 2u && g_idt_mode == 0u) ? 1u : g_idt_mode;
    float3 c = apply_idt_to_ap1(orig_straight, eff_idt);

    // Convert into selected working space (0=ACEScg AP1 stays wide-gamut; 1/2=Linear sRGB / Rec.709)
    if (working_space != 0u) {
        c = mul(SC_AP1_TO_REC709, c);
    }

    // 2. Exposure in active working space
    if (abs(g_exposure_ev) > 1e-5f) {
        c = clamp(c * exp2(clamp(g_exposure_ev, -12.0f, 12.0f)), -65000.0f, 65000.0f);
    }

    // 3. Bradford Chromatic Adaptation (Temperature & Tint)
    c = apply_bradford_wb_ws(c, g_temperature, g_tint, working_space);

    // 4. Primary 4-Way Lift / Gamma / Gain / Offset
    float3 lift_v   = g_lift.xyz + float3(g_lift.w, g_lift.w, g_lift.w);
    float3 gain_v   = max(g_gain.xyz * g_gain.w, 0.0f);
    float3 gamma_v  = clamp(g_gamma.xyz * g_gamma.w, 0.05f, 8.0f);
    float3 offset_v = g_offset.xyz + float3(g_offset.w, g_offset.w, g_offset.w);

    if (any(abs(gain_v - 1.0f) > 1e-5f) || any(abs(lift_v) > 1e-5f) || any(abs(offset_v) > 1e-5f)) {
        c = clamp(c * gain_v + lift_v * (1.0f - saturate(c)) + offset_v, -65000.0f, 65000.0f);
    }
    if (any(abs(gamma_v - 1.0f) > 1e-5f)) {
        float3 gp = sc_signed_pow3(c, 1.0f / gamma_v);
        c = au2_isfinite3(gp) ? clamp(gp, -65000.0f, 65000.0f) : ((c < 0.0f) ? float3(-65000.0f, -65000.0f, -65000.0f) : float3(65000.0f, 65000.0f, 65000.0f));
    }

    // 5. Shadows / Midtones / Highlights + 18% Gray Contrast
    if (abs(g_shadow_bal) > 1e-5f || abs(g_midtone_bal) > 1e-5f || abs(g_highlight_bal) > 1e-5f) {
        float y = max(sc_luma_ws(c, working_space), 0.0f);
        float w_sh  = 1.0f - smoothstep(0.0f, 0.35f, y);
        float w_hi  = smoothstep(0.35f, 1.50f, y);
        float w_mid = max(1.0f - w_sh - w_hi, 0.0f);
        float zone_ev = clamp(g_shadow_bal * w_sh + g_midtone_bal * w_mid + g_highlight_bal * w_hi, -6.0f, 6.0f);
        c = clamp(c * exp2(zone_ev), -65000.0f, 65000.0f);
    }
    if (abs(g_contrast - 1.0f) > 1e-5f) {
        float ctr = clamp(g_contrast, 0.05f, 4.0f);
        float3 cp = 0.18f * sc_signed_pow3(c / 0.18f, float3(ctr, ctr, ctr));
        c = au2_isfinite3(cp) ? clamp(cp, -65000.0f, 65000.0f) : ((c < 0.0f) ? float3(-65000.0f, -65000.0f, -65000.0f) : float3(65000.0f, 65000.0f, 65000.0f));
    }

    // 6. 6-Sector Hue & Sat-vs-Lum Grading
    c = apply_hue_sat_curves_ws(c, working_space);

    if (working_space != 0u) {
        c = mul(SC_REC709_TO_AP1, c);
    }

    // 7A. Optional Pre-ODT 3D LUT in ACEScct Working Space (6-Simplex Tetrahedral)
    float lut_str = saturate(g_lut_domain_min.w);
    if (g_lut_flags.x != 0u && g_lut_flags.y != 0u && lut_str > 1e-4f) {
        float3 cct = float3(ap1_to_acescct_ch(c.r), ap1_to_acescct_ch(c.g), ap1_to_acescct_ch(c.b));
        float3 lut_cct = sample_lut3d_tetrahedral(cct);
        float3 lut_ap1 = float3(acescct_to_ap1_ch(lut_cct.r), acescct_to_ap1_ch(lut_cct.g), acescct_to_ap1_ch(lut_cct.b));
        c = lerp(c, lut_ap1, lut_str);
    }

    // 8. Output Rendering Transform (Gamut Mapping happens ONLY here at ODT!)
    float peak_nits = clamp(g_hue_vs_sat_1.w, 100.0f, 10000.0f);
    c = apply_odt_from_ap1(c, g_odt_mode, peak_nits, auto_hdr_rolloff, legacy_peak);

    // 7B. Optional Post-ODT Display / Creative 3D LUT (6-Simplex Tetrahedral)
    if (g_lut_flags.x != 0u && g_lut_flags.y == 0u && lut_str > 1e-4f) {
        float3 lut_out = sample_lut3d_tetrahedral(c);
        c = lerp(c, lut_out, lut_str);
    }

    // 9. Dry/Wet Mix & Premultiply
    float mix_amt = saturate(g_hue_vs_sat_1.z);
    if (mix_amt < 0.9999f) {
        c = lerp(orig_straight, c, mix_amt);
    }

    float4 final_px = float4(au2_sanitize_rgb(c) * alpha, alpha);
    g_dst[tid.xy] = au2_sanitize_hdr_color(final_px);
}
