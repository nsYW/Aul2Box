// GfxCore.aux2 - Jump Flooding Algorithm (JFA) Dual Seed Initialization
// Generates both exterior-to-solid (u0) and interior-to-empty (u1) exact seeds
#include "gfxcore_common.hlsli"

cbuffer CBJfaSeed : register(b0) {
    uint  g_width;
    uint  g_height;
    float g_alpha_threshold;
    float g_luma_threshold;
};

Texture2D<float4> g_src      : register(t0);
RWTexture2D<uint> g_seed_ext : register(u0);
RWTexture2D<uint> g_seed_int : register(u1);

[numthreads(8, 8, 1)]
void csmain(uint3 tid : SV_DispatchThreadID) {
    if (tid.x >= g_width || tid.y >= g_height) {
        return;
    }

    float4 px = au2_sanitize_hdr_color(g_src.Load(int3(tid.xy, 0)));
    bool is_solid = (px.a >= g_alpha_threshold);
    if (g_luma_threshold > 0.0) {
        is_solid = is_solid && (au2_luma(px.rgb) >= g_luma_threshold);
    }

    uint packed = au2_pack_seed(tid.xy);
    g_seed_ext[tid.xy] = is_solid ? packed : AU2_INVALID_SEED;
    g_seed_int[tid.xy] = is_solid ? AU2_INVALID_SEED : packed;
}
