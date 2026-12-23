#ifndef COLORIO_COMMON_HLSLI
#define COLORIO_COMMON_HLSLI

static const float SC_PI     = 3.14159265358979323846f;
static const float SC_TWO_PI = 6.28318530717958647692f;
static const float SC_EPS    = 1e-6f;

// Exact IEEE-754 binary32 finiteness checks (immune to fxc X3577; catches NaN & +/-Inf)
bool4 au2_isfinite4(float4 c) {
    return (asuint(c) & 0x7F800000u) != 0x7F800000u;
}

bool3 au2_isfinite3(float3 c) {
    return (asuint(c) & 0x7F800000u) != 0x7F800000u;
}

bool au2_isfinite1(float v) {
    return (asuint(v) & 0x7F800000u) != 0x7F800000u;
}

// Sanitize arbitrary HDR FP16/FP32 vector (allows signed values prior to clamping)
float4 au2_sanitize_hdr(float4 c) {
    bool4 ok = au2_isfinite4(c);
    c = ok ? c : float4(0.0f, 0.0f, 0.0f, 0.0f);
    return clamp(c, -65000.0f, 65000.0f);
}

float4 au2_sanitize_hdr_color(float4 c) {
    c = au2_sanitize_hdr(c);
    c.rgb = max(c.rgb, 0.0f);
    c.a = saturate(c.a);
    return c;
}

float3 au2_sanitize_rgb(float3 c) {
    bool3 ok = au2_isfinite3(c);
    c = ok ? c : float3(0.0f, 0.0f, 0.0f);
    return clamp(c, 0.0f, 65000.0f);
}

float3 au2_unpremul(float4 c) {
    float a = max(c.a, 1e-5f);
    return (c.a > 1e-5f) ? (c.rgb / a) : float3(0.0f, 0.0f, 0.0f);
}

float au2_luma_709(float3 rgb) {
    return dot(max(rgb, 0.0f), float3(0.2126390f, 0.7151687f, 0.0721923f));
}

float sc_pow_safe(float base, float exp_val) {
    return pow(max(base, 0.0f), exp_val);
}

float3 sc_pow_safe3(float3 base, float3 exp_val) {
    return pow(max(base, 0.0f), exp_val);
}

static const float3x3 SC_REC709_TO_XYZ = float3x3(
    0.4123908f, 0.3575843f, 0.1804808f,
    0.2126390f, 0.7151687f, 0.0721923f,
    0.0193308f, 0.1191948f, 0.9505322f
);

static const float3x3 SC_XYZ_TO_REC709 = float3x3(
     3.2409699f, -1.5373832f, -0.4986108f,
    -0.9692436f,  1.8759675f,  0.0415551f,
     0.0556301f, -0.2039770f,  1.0569715f
);

#endif
