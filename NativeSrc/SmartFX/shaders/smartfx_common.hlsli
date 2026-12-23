#ifndef SMARTFX_COMMON_HLSLI
#define SMARTFX_COMMON_HLSLI

static const float SAI_PI     = 3.14159265358979323846;
static const float SAI_TWO_PI = 6.28318530717958647692;
static const float SAI_EPS    = 1e-6;

// Exact IEEE-754 binary32 finiteness checks (catches NaN and +/-Inf; immune to fxc X3577)
bool4 sai_isfinite4(float4 c) {
    return (asuint(c) & 0x7F800000u) != 0x7F800000u;
}

bool3 sai_isfinite3(float3 c) {
    return (asuint(c) & 0x7F800000u) != 0x7F800000u;
}

bool2 sai_isfinite2(float2 v) {
    return (asuint(v) & 0x7F800000u) != 0x7F800000u;
}

bool sai_isfinite1(float v) {
    return (asuint(v) & 0x7F800000u) != 0x7F800000u;
}

// Sanitize arbitrary signed HDR FP16/FP32 vector [-65000, 65000]
float4 au2_sanitize_hdr(float4 c) {
    bool4 ok = sai_isfinite4(c);
    c = ok ? c : float4(0.0, 0.0, 0.0, 0.0);
    return clamp(c, -65000.0, 65000.0);
}

float4 au2_sanitize_hdr_color(float4 c) {
    c = au2_sanitize_hdr(c);
    c.rgb = max(c.rgb, 0.0);
    c.a = saturate(c.a);
    return c;
}

float au2_sanitize_scalar(float v) {
    return sai_isfinite1(v) ? clamp(v, -65000.0, 65000.0) : 0.0;
}

float au2_luma(float3 rgb) {
    return dot(max(rgb, 0.0), float3(0.2126, 0.7152, 0.0722));
}

// Fast perceptual opponent / Oklab-inspired color transform for matting & depth cues
// Operates cleanly on arbitrary HDR >= 0 without unstable negative cube roots.
float3 sai_rgb_to_oklab_approx(float3 rgb) {
    float3 c = max(rgb, 0.0);
    c = c / (1.0 + c * 0.25);
    float l = 0.4122214708 * c.r + 0.5363325363 * c.g + 0.0514459929 * c.b;
    float m = 0.2119034982 * c.r + 0.6806995451 * c.g + 0.1073969566 * c.b;
    float s = 0.0883024619 * c.r + 0.2817188376 * c.g + 0.6299787005 * c.b;

    float l_ = pow(max(l, 0.0), 1.0 / 3.0);
    float m_ = pow(max(m, 0.0), 1.0 / 3.0);
    float s_ = pow(max(s, 0.0), 1.0 / 3.0);

    float L = 0.2104542553 * l_ + 0.7936177850 * m_ - 0.0040720468 * s_;
    float a = 1.9779984951 * l_ - 2.4285922050 * m_ + 0.4505937099 * s_;
    float b = 0.0259040371 * l_ + 0.7827717662 * m_ - 0.8086757660 * s_;
    return float3(L, a, b);
}

float3 sai_rgb_to_ycbcr(float3 rgb) {
    float y  = dot(rgb, float3(0.2126, 0.7152, 0.0722));
    float cb = (rgb.b - y) * 0.5389;
    float cr = (rgb.r - y) * 0.6350;
    return float3(y, cb, cr);
}

float3 sai_ycbcr_to_rgb(float3 ycc) {
    float r = ycc.x + 1.5748 * ycc.z;
    float g = ycc.x - 0.1873 * ycc.y - 0.4681 * ycc.z;
    float b = ycc.x + 1.8556 * ycc.y;
    return float3(r, g, b);
}

#endif
