// TextVec.aux2 - Resolution-Independent MTSDF Glyph Quad Vertex Shader (vs_5_0)
#include "vec_common.hlsli"

cbuffer CBMtsdfDraw : register(b0) {
    float4 g_screen_info;
    float4 g_fill_color;
    float4 g_outline_color1;
    float4 g_outline_color2;
    float4 g_glow_color;
    float4 g_shadow_color;
    float4 g_style_params;
    float4 g_pass_params;
};

struct GlyphVertexIn {
    float2 pos        : POSITION;
    float2 uv         : TEXCOORD0;
    float2 glyph_uv   : TEXCOORD1;
    float4 tint       : COLOR0;
    float  use_tint   : TEXCOORD2;
};

struct GlyphVSOut {
    float4 clip_pos : SV_Position;
    float2 uv       : TEXCOORD0;
    float2 glyph_uv : TEXCOORD1;
    float4 tint     : COLOR0;
    float  use_tint : TEXCOORD2;
};

GlyphVSOut vsmain(GlyphVertexIn vin) {
    GlyphVSOut vout;
    float ndc_x = vin.pos.x * g_screen_info.x * 2.0 - 1.0;
    float ndc_y = 1.0 - vin.pos.y * g_screen_info.y * 2.0;
    vout.clip_pos = float4(ndc_x, ndc_y, 0.0, 1.0);
    vout.uv       = vin.uv;
    vout.glyph_uv = vin.glyph_uv;
    vout.tint     = vin.tint;
    vout.use_tint = vin.use_tint;
    return vout;
}
