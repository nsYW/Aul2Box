#include "vol_common.hlsli"

RWStructuredBuffer<SortEntry> g_sort : register(u0);

cbuffer CBBitonicSort : register(b0) {
    uint count_pow2;
    uint stage_k;
    uint step_j;
    uint pass_mode;
};

groupshared SortEntry gs_block[512];

void lds_compare_swap(uint li, uint ixj, uint global_base, uint k_mask) {
    if (ixj > li) {
        uint gi = global_base + li;
        bool want_desc = ((gi & k_mask) == 0u);
        SortEntry a = gs_block[li];
        SortEntry b = gs_block[ixj];
        bool swap_it = want_desc ? (a.depth < b.depth) : (a.depth > b.depth);
        if (swap_it) {
            gs_block[li]  = b;
            gs_block[ixj] = a;
        }
    }
}

[numthreads(256, 1, 1)]
void csmain(uint3 dtid : SV_DispatchThreadID, uint3 gtid : SV_GroupThreadID, uint3 gid : SV_GroupID) {
    if (pass_mode == 0u) {
        uint base = gid.x * 512u;
        uint t    = gtid.x;
        if (base + t < count_pow2)        gs_block[t]        = g_sort[base + t];
        else { gs_block[t].depth = -1.0e30; gs_block[t].idx = base + t; }
        if (base + t + 256u < count_pow2) gs_block[t + 256u] = g_sort[base + t + 256u];
        else { gs_block[t + 256u].depth = -1.0e30; gs_block[t + 256u].idx = base + t + 256u; }

        GroupMemoryBarrierWithGroupSync();

        for (uint k = 2u; k <= 512u; k <<= 1u) {
            for (uint j = k >> 1u; j > 0u; j >>= 1u) {
                lds_compare_swap(t,        t ^ j,        base, k);
                lds_compare_swap(t + 256u, (t + 256u) ^ j, base, k);
                GroupMemoryBarrierWithGroupSync();
            }
        }

        if (base + t < count_pow2)        g_sort[base + t]        = gs_block[t];
        if (base + t + 256u < count_pow2) g_sort[base + t + 256u] = gs_block[t + 256u];
        return;
    }

    if (pass_mode == 2u) {
        uint base = gid.x * 512u;
        uint t    = gtid.x;
        if (base + t < count_pow2)        gs_block[t]        = g_sort[base + t];
        else { gs_block[t].depth = -1.0e30; gs_block[t].idx = base + t; }
        if (base + t + 256u < count_pow2) gs_block[t + 256u] = g_sort[base + t + 256u];
        else { gs_block[t + 256u].depth = -1.0e30; gs_block[t + 256u].idx = base + t + 256u; }

        GroupMemoryBarrierWithGroupSync();

        for (uint j = 256u; j > 0u; j >>= 1u) {
            lds_compare_swap(t,        t ^ j,        base, stage_k);
            lds_compare_swap(t + 256u, (t + 256u) ^ j, base, stage_k);
            GroupMemoryBarrierWithGroupSync();
        }

        if (base + t < count_pow2)        g_sort[base + t]        = gs_block[t];
        if (base + t + 256u < count_pow2) g_sort[base + t + 256u] = gs_block[t + 256u];
        return;
    }

    uint i = dtid.x;
    if (i >= count_pow2) return;
    uint ixj = i ^ step_j;
    if (ixj > i && ixj < count_pow2) {
        bool want_desc = ((i & stage_k) == 0u);
        SortEntry a = g_sort[i];
        SortEntry b = g_sort[ixj];
        bool swap_it = want_desc ? (a.depth < b.depth) : (a.depth > b.depth);
        if (swap_it) {
            g_sort[i]   = b;
            g_sort[ixj] = a;
        }
    }
}
