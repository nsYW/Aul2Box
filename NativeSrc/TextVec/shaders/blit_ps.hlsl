#include "vec_common.hlsli"

cbuffer CBBlitMask : register(b0) {
    uint4 g_blit_mode; // x: 0=direct blit, 1=alpha matte, 2=inv alpha, 3=luma matte, 4=inv luma
};

Texture2D<float4> g_src  : register(t0);
Texture2D<float4> g_mask : register(t1);
SamplerState      g_samp : register(s0);

struct FullscreenVSOut {
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};

float sv_linear_to_srgb_ch(float c) {
    c = saturate(c);
    return (c <= 0.0031308) ? (c * 12.92) : (1.055 * pow(max(c, 1e-7), 1.0 / 2.4) - 0.055);
}

float4 psmain(FullscreenVSOut pin) : SV_Target {
    float4 src = au2_sanitize_hdr_color(g_src.SampleLevel(g_samp, pin.uv, 0.0));
    uint mode = g_blit_mode.x;
    if (mode == 0u) {
        return src;
    }

    float4 m = au2_sanitize_hdr_color(g_mask.SampleLevel(g_samp, pin.uv, 0.0));
    float factor = 1.0;

    if (mode == 1u) {
        factor = saturate(m.a);
    } else if (mode == 2u) {
        factor = 1.0 - saturate(m.a);
    } else {
        // Unpremultiply linear RGB -> sRGB Rec.709 luminance * alpha (SVG & Lottie Luma Matte spec)
        float ma = saturate(m.a);
        float3 unpre = (ma > 1e-5) ? (m.rgb / ma) : float3(0.0, 0.0, 0.0);
        float3 srgb = float3(
            sv_linear_to_srgb_ch(unpre.r),
            sv_linear_to_srgb_ch(unpre.g),
            sv_linear_to_srgb_ch(unpre.b)
        );
        float luma = saturate(dot(srgb, float3(0.2126, 0.7152, 0.0722))) * ma;
        factor = (mode == 3u) ? luma : (1.0 - luma);
    }

    return au2_sanitize_hdr_color(src * factor);
}
