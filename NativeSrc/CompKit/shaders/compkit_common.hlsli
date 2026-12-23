// CompKit.aux2 - Shared HLSL 5.0 Compute Shader Library
// Strict fxc /WX /Ges /O3 compliant:
//  - IEEE-754 bitmask finiteness checks (zero X3577)
//  - Pure uint integer div/mod (zero X3556)
//  - Safe positive pow bases (zero X3571)
//  - Explicit swizzles (zero X3206)

#ifndef COMPKIT_COMMON_HLSLI
#define COMPKIT_COMMON_HLSLI

static const float SCOMP_PI     = 3.14159265358979323846;
static const float SCOMP_TWO_PI = 6.28318530717958647692;
static const float SCOMP_INV_PI = 0.31830988618379067154;
static const float SCOMP_EPS    = 1e-6;

bool au2_isfinite1(float v) {
    return (asuint(v) & 0x7F800000u) != 0x7F800000u;
}

bool2 au2_isfinite2(float2 v) {
    return (asuint(v) & 0x7F800000u) != 0x7F800000u;
}

bool3 au2_isfinite3(float3 v) {
    return (asuint(v) & 0x7F800000u) != 0x7F800000u;
}

bool4 au2_isfinite4(float4 v) {
    return (asuint(v) & 0x7F800000u) != 0x7F800000u;
}

float au2_sanitize_scalar(float v) {
    return au2_isfinite1(v) ? clamp(v, -65000.0, 65000.0) : 0.0;
}

float2 au2_sanitize_vec2(float2 v) {
    bool2 ok = au2_isfinite2(v);
    v = ok ? v : float2(0.0, 0.0);
    return clamp(v, -65000.0, 65000.0);
}

float3 au2_sanitize_vec3(float3 v) {
    bool3 ok = au2_isfinite3(v);
    v = ok ? v : float3(0.0, 0.0, 0.0);
    return clamp(v, -65000.0, 65000.0);
}

// Sanitize arbitrary HDR FP16/FP32 vector: IEEE-754 finite + clamp [-65000, 65000]
float4 au2_sanitize_hdr(float4 c) {
    bool4 ok = au2_isfinite4(c);
    c = ok ? c : float4(0.0, 0.0, 0.0, 0.0);
    return clamp(c, -65000.0, 65000.0);
}

float4 au2_sanitize_hdr_color(float4 c) {
    c = au2_sanitize_hdr(c);
    c.rgb = max(c.rgb, 0.0);
    c.a   = saturate(c.a);
    return c;
}

float au2_luma(float3 rgb) {
    return dot(max(rgb, 0.0), float3(0.2126, 0.7152, 0.0722));
}

float3 au2_unpremul(float4 c) {
    float a = max(c.a, 1e-5);
    return (c.a > 1e-5) ? (c.rgb / a) : float3(0.0, 0.0, 0.0);
}

// Signed cube-root safe against negative base (zero fxc X3571 warning)
float au2_cbrt_safe(float x) {
    float ax = max(abs(x), 1e-8);
    float r  = pow(ax, 1.0 / 3.0);
    return (x < 0.0) ? -r : ((abs(x) < 1e-8) ? 0.0 : r);
}

// Perceptual Oklab conversion (Bjorn Ottosson 2020)
float3 au2_rgb_to_oklab(float3 c) {
    c = max(c, 0.0);
    float l = 0.4122214708 * c.r + 0.5363325363 * c.g + 0.0514459929 * c.b;
    float m = 0.2119034982 * c.r + 0.6806995451 * c.g + 0.1073969566 * c.b;
    float s = 0.0883024619 * c.r + 0.2817188376 * c.g + 0.6299787005 * c.b;

    float l_ = au2_cbrt_safe(l);
    float m_ = au2_cbrt_safe(m);
    float s_ = au2_cbrt_safe(s);

    return float3(
        0.2104542553 * l_ + 0.7936177850 * m_ - 0.0040720468 * s_,
        1.9779984951 * l_ - 2.4285922050 * m_ + 0.4505937099 * s_,
        0.0259040371 * l_ + 0.7827717662 * m_ - 0.8086757660 * s_
    );
}

float3 au2_oklab_to_rgb(float3 lab) {
    float l_ = lab.x + 0.3963377774 * lab.y + 0.2158037573 * lab.z;
    float m_ = lab.x - 0.1055613458 * lab.y - 0.0638541728 * lab.z;
    float s_ = lab.x - 0.0894841775 * lab.y - 1.2914855480 * lab.z;

    float l = l_ * l_ * l_;
    float m = m_ * m_ * m_;
    float s = s_ * s_ * s_;

    return float3(
         4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s,
        -1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s,
        -0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s
    );
}

float au2_ign(float2 p) {
    float3 magic = float3(0.06711056, 0.00583715, 52.9829189);
    return frac(magic.z * frac(dot(p, magic.xy)));
}

uint au2_pcg_hash(uint v) {
    uint state = v * 747796405u + 2891336453u;
    uint word  = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

float au2_pcg_float(uint v) {
    return (float)(au2_pcg_hash(v) & 0x00FFFFFFu) * (1.0 / 16777216.0);
}

float3 au2_hsv_to_rgb(float h, float s, float v) {
    float3 k = frac(float3(h, h, h) + float3(0.0, 2.0 / 3.0, 1.0 / 3.0));
    float3 p = abs(k * 6.0 - 3.0) - 1.0;
    return v * lerp(float3(1.0, 1.0, 1.0), saturate(p), s);
}

#endif
