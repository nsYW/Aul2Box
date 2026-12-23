// TextVec.aux2 - Shared HLSL 5.0 Vector & Analytical 4-Channel MTSDF Library
// Strictly compliant with fxc /WX /Ges /O3

#ifndef TEXTVEC_COMMON_HLSLI
#define TEXTVEC_COMMON_HLSLI

static const float SVEC_PI     = 3.14159265358979323846;
static const float SVEC_TWO_PI = 6.28318530717958647692;
static const float SVEC_EPS    = 1e-6;

bool sv_isfinite1(float v) {
    return (asuint(v) & 0x7F800000u) != 0x7F800000u;
}

bool2 sv_isfinite2(float2 v) {
    return (asuint(v) & 0x7F800000u) != 0x7F800000u;
}

bool3 sv_isfinite3(float3 v) {
    return (asuint(v) & 0x7F800000u) != 0x7F800000u;
}

bool4 sv_isfinite4(float4 v) {
    return (asuint(v) & 0x7F800000u) != 0x7F800000u;
}

float4 au2_sanitize_hdr(float4 c) {
    bool4 ok = sv_isfinite4(c);
    c = ok ? c : float4(0.0, 0.0, 0.0, 0.0);
    return clamp(c, -65000.0, 65000.0);
}

float4 au2_sanitize_hdr_color(float4 c) {
    c = au2_sanitize_hdr(c);
    c.rgb = max(c.rgb, 0.0);
    c.a = saturate(c.a);
    return c;
}

float sv_median3(float a, float b, float c) {
    return max(min(a, b), min(max(a, b), c));
}

float sv_cross2(float2 a, float2 b) {
    return a.x * b.y - a.y * b.x;
}

cbuffer CBVectorDraw : register(b0) {
    float4 g_canvas_params;
    float4 g_paint_params;
    float4 g_grad_geom;
    float4 g_grad_extra;
    float4 g_solid_color;
    float4 g_stop_colors[8];
    float4 g_stop_offsets[2];
};

// Analytical MTSDF Segment (48 bytes = 3x float4)
struct MtsdfSegment {
    float2 p0;
    float2 p1;
    float2 p2;
    float2 p3;
    uint   type;
    uint   color_mask;
    uint   contour_id;
    uint   pad0;
};

#endif
