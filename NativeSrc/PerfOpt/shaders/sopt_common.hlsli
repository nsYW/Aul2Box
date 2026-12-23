#ifndef SOPT_COMMON_HLSLI
#define SOPT_COMMON_HLSLI

static const float SOPT_PI      = 3.14159265358979323846;
static const float SOPT_TWO_PI  = 6.28318530717958647692;
static const float SOPT_EPS     = 1e-6;
static const uint  SOPT_INVALID_SEED = 0xFFFFFFFFu;

// Exact IEEE-754 binary32 finiteness checks (catches NaN and +/-Inf; immune to fxc X3577)
bool4 au2_isfinite4(float4 c) {
    return (asuint(c) & 0x7F800000u) != 0x7F800000u;
}

bool3 au2_isfinite3(float3 c) {
    return (asuint(c) & 0x7F800000u) != 0x7F800000u;
}

bool2 au2_isfinite2(float2 v) {
    return (asuint(v) & 0x7F800000u) != 0x7F800000u;
}

bool au2_isfinite1(float v) {
    return (asuint(v) & 0x7F800000u) != 0x7F800000u;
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
    c.a = saturate(c.a);
    return c;
}

float au2_sanitize_scalar(float v) {
    return au2_isfinite1(v) ? clamp(v, -65000.0, 65000.0) : 0.0;
}

float au2_luma(float3 rgb) {
    return dot(max(rgb, 0.0), float3(0.2126, 0.7152, 0.0722));
}

float3 au2_unpremul(float4 c) {
    float a = max(c.a, 1e-5);
    return (c.a > 1e-5) ? (c.rgb / a) : float3(0.0, 0.0, 0.0);
}

uint au2_pack_seed(uint2 p) {
    return (p.x & 0xFFFFu) | ((p.y & 0xFFFFu) << 16u);
}

uint2 au2_unpack_seed(uint s) {
    return uint2(s & 0xFFFFu, (s >> 16u) & 0xFFFFu);
}

// Signed cube-root safe against negative base (zero fxc X3571 warning)
float au2_cbrt_safe(float x) {
    float ax = max(abs(x), 1e-8);
    float r = pow(ax, 1.0 / 3.0);
    return (x < 0.0) ? -r : ((abs(x) < 1e-8) ? 0.0 : r);
}

float au2_ign(float2 p) {
    float3 magic = float3(0.06711056, 0.00583715, 52.9829189);
    return frac(magic.z * frac(dot(p, magic.xy)));
}

uint au2_pcg_hash(uint v) {
    uint state = v * 747796405u + 2891336453u;
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

float au2_pcg_float(uint v) {
    return (float)(au2_pcg_hash(v) & 0x00FFFFFFu) * (1.0 / 16777216.0);
}

#endif
