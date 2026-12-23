#include "vec_common.hlsli"

struct VecVertexIn {
    float2 pos   : POSITION;
    float2 local : TEXCOORD0;
    float4 color : COLOR0;
};

struct VecVSOut {
    float4 clip_pos : SV_Position;
    float2 local    : TEXCOORD0;
    float4 color    : COLOR0;
};

VecVSOut vsmain(VecVertexIn vin) {
    VecVSOut vout;
    float ndc_x = vin.pos.x * g_canvas_params.x * 2.0 - 1.0;
    float ndc_y = 1.0 - vin.pos.y * g_canvas_params.y * 2.0;
    vout.clip_pos = float4(ndc_x, ndc_y, 0.0, 1.0);
    vout.local    = vin.local;
    vout.color    = vin.color;
    return vout;
}
