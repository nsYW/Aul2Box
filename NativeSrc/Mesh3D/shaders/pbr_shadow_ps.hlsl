#include "mesh3d_common.hlsli"

Texture2D<float4> g_tex_albedo : register(t0);
SamplerState      g_samp_pbr   : register(s0);

// Alpha-Cutout Masked Shadow Caster (depth-only pass)
void psmain(ShadowVSOut pin) {
    float tex_a = (g_mat_flags.x != 0u) ? g_tex_albedo.Sample(g_samp_pbr, pin.uv).a : 1.0;
    float alpha = g_base_color.a * tex_a;
    if (g_emissive_alpha.w > 0.001 && alpha < g_emissive_alpha.w) {
        discard;
    }
}
