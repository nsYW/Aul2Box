// TextVec.aux2 - Chlumsky MTSDF Median Error-Correction Compute Pass (cs_5_0)
// Detects bilinear channel-clash artifacts against the exact true Euclidean SDF (A channel)
// while preserving sharp corners, and writes directly into the target glyph slot of the MTSDF Atlas.
#include "vec_common.hlsli"

cbuffer CBMtsdfCorrect : register(b0) {
    uint4  g_atlas_dst;
    float4 g_corr_cfg;
};

Texture2D<float4>   g_raw_tile : register(t0);
RWTexture2D<float4> g_atlas    : register(u0);

bool sv_has_artifact(float4 c, float4 n, float step_norm) {
    float3 d = abs(c.rgb - n.rgb);
    float thresh = step_norm * max(g_corr_cfg.y, 1.0);

    uint jumps = ((d.r > thresh) ? 1u : 0u) +
                 ((d.g > thresh) ? 1u : 0u) +
                 ((d.b > thresh) ? 1u : 0u);
    if (jumps < 2u) return false;

    // Check bilinear midpoint sign disagreement between MSDF median and true Euclidean SDF A
    float4 mid = 0.5 * (c + n);
    float med_mid = sv_median3(mid.r, mid.g, mid.b);
    bool med_in = (med_mid >= 0.5);
    bool sdf_in = (mid.a   >= 0.5);
    if (med_in != sdf_in && abs(mid.a - 0.5) > step_norm * 0.45) {
        return true;
    }
    return false;
}

[numthreads(8, 8, 1)]
void csmain(uint3 tid : SV_DispatchThreadID) {
    uint tile_sz = g_atlas_dst.z;
    if (tid.x >= tile_sz || tid.y >= tile_sz) return;

    int2 xy = int2(tid.xy);
    int  mx = int(tile_sz) - 1;

    float4 c  = g_raw_tile.Load(int3(xy, 0));
    float4 nL = g_raw_tile.Load(int3(max(xy.x - 1, 0),  xy.y, 0));
    float4 nR = g_raw_tile.Load(int3(min(xy.x + 1, mx), xy.y, 0));
    float4 nU = g_raw_tile.Load(int3(xy.x, max(xy.y - 1, 0),  0));
    float4 nD = g_raw_tile.Load(int3(xy.x, min(xy.y + 1, mx), 0));

    float px_range = max(g_corr_cfg.x, 2.0);
    float step_norm = 0.5 / px_range;

    bool clash = sv_has_artifact(c, nL, step_norm) ||
                 sv_has_artifact(c, nR, step_norm) ||
                 sv_has_artifact(c, nU, step_norm) ||
                 sv_has_artifact(c, nD, step_norm);

    // Also guard against extreme outlier deviation far from corners
    float med = sv_median3(c.r, c.g, c.b);
    if ((med >= 0.5) != (c.a >= 0.5) && abs(c.a - 0.5) > step_norm * 1.6) {
        clash = true;
    }

    float4 out_val = clash ? float4(c.a, c.a, c.a, c.a) : c;
    g_atlas[g_atlas_dst.xy + tid.xy] = saturate(au2_sanitize_hdr(out_val));
}
