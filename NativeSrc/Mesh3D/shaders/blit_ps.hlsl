#include "mesh3d_common.hlsli"

Texture2D<float4> g_src  : register(t0);
SamplerState      g_samp : register(s0);

struct FullscreenVSOut {
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};

float4 psmain(FullscreenVSOut pin) : SV_Target {
    return s3d_sanitize_hdr_color(g_src.SampleLevel(g_samp, pin.uv, 0.0));
}
