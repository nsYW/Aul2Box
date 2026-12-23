// GfxCore.aux2 - Jump Flooding Algorithm (JFA) 9-Tap Step Kernel
// Supports 1+JFA pass schedule for exact 2D Euclidean Voronoi / SDF propagation
#include "gfxcore_common.hlsli"

cbuffer CBJfaStep : register(b0) {
    uint g_width;
    uint g_height;
    uint g_step;
    uint g_pad0;
};

Texture2D<uint>   g_seed_in  : register(t0);
RWTexture2D<uint> g_seed_out : register(u0);

[numthreads(8, 8, 1)]
void csmain(uint3 tid : SV_DispatchThreadID) {
    if (tid.x >= g_width || tid.y >= g_height) {
        return;
    }

    float2 cur_pos = float2(tid.xy);
    uint best_seed = AU2_INVALID_SEED;
    float best_d2 = 1e30;

    int ix = (int)tid.x;
    int iy = (int)tid.y;
    int step = (int)g_step;
    int max_x = (int)g_width - 1;
    int max_y = (int)g_height - 1;

    [unroll]
    for (int dy = -1; dy <= 1; ++dy) {
        int sy = iy + dy * step;
        if (sy < 0 || sy > max_y) {
            continue;
        }
        [unroll]
        for (int dx = -1; dx <= 1; ++dx) {
            int sx = ix + dx * step;
            if (sx < 0 || sx > max_x) {
                continue;
            }
            uint cand = g_seed_in.Load(int3(sx, sy, 0));
            if (cand != AU2_INVALID_SEED) {
                float2 sp = float2(au2_unpack_seed(cand));
                float2 diff = cur_pos - sp;
                float d2 = dot(diff, diff);
                if (d2 < best_d2) {
                    best_d2 = d2;
                    best_seed = cand;
                }
            }
        }
    }

    g_seed_out[tid.xy] = best_seed;
}
