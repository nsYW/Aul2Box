// ParticleFX.aux2 - Fast 4-Pass 4-Bit (16-Bit Key) GPU Histogram Radix Sort (cs_5_0)
// Replaces 210-pass O(N log^2 N) Bitonic Sort with 16-dispatch O(N) stable Radix Sort up to 1,048,576 particles!
// Entry points:
//  - cs_radix_hist        : 256-elem tile 16-bucket LDS histogram -> bucket-major g_hist[b * num_groups + g]
//  - cs_radix_scan_blocks : 256-elem block exclusive prefix scan + block total emission
//  - cs_radix_scan_spine  : Single-group exclusive prefix scan over up to 256 block totals (covers full 1M particles!)
//  - cs_radix_scatter     : Exact stable 16-bit packed-lane LDS local rank + coalesced global scatter

#include "vol_common.hlsli"

StructuredBuffer<SortEntry>   g_sort_in    : register(t0);
StructuredBuffer<uint>        g_hist_in    : register(t1);
StructuredBuffer<uint>        g_blocks_in  : register(t2);

RWStructuredBuffer<SortEntry> g_sort_out   : register(u0);
RWStructuredBuffer<uint>      g_hist_rw    : register(u1);
RWStructuredBuffer<uint>      g_blocks_rw  : register(u2);

cbuffer CBRadixSort : register(b0) {
    uint count;
    uint num_groups;
    uint total_hist;
    uint bit_shift;
    uint num_scan_blocks;
    uint pad0;
    uint pad1;
    uint pad2;
};

groupshared uint  gs_hist[16];
groupshared uint  gs_scan[256];
groupshared uint4 gs_lo[256]; // 8 buckets (0..7)  packed as 2x16-bit lanes per uint
groupshared uint4 gs_hi[256]; // 8 buckets (8..15) packed as 2x16-bit lanes per uint

[numthreads(256, 1, 1)]
void cs_radix_hist(uint3 dtid : SV_DispatchThreadID, uint3 gtid : SV_GroupThreadID, uint3 gid : SV_GroupID) {
    uint t = gtid.x;
    if (t < 16u) {
        gs_hist[t] = 0u;
    }
    GroupMemoryBarrierWithGroupSync();

    uint idx = gid.x * 256u + t;
    if (idx < count) {
        uint digit = (g_sort_in[idx].key >> bit_shift) & 15u;
        uint dummy;
        InterlockedAdd(gs_hist[digit], 1u, dummy);
    }
    GroupMemoryBarrierWithGroupSync();

    if (t < 16u && gid.x < num_groups) {
        g_hist_rw[t * num_groups + gid.x] = gs_hist[t];
    }
}

[numthreads(256, 1, 1)]
void cs_radix_scan_blocks(uint3 dtid : SV_DispatchThreadID, uint3 gtid : SV_GroupThreadID, uint3 gid : SV_GroupID) {
    uint t = gtid.x;
    uint i = gid.x * 256u + t;
    uint orig = (i < total_hist) ? g_hist_rw[i] : 0u;

    gs_scan[t] = orig;
    GroupMemoryBarrierWithGroupSync();

    [unroll]
    for (uint off = 1u; off < 256u; off <<= 1u) {
        uint add_v = (t >= off) ? gs_scan[t - off] : 0u;
        GroupMemoryBarrierWithGroupSync();
        gs_scan[t] += add_v;
        GroupMemoryBarrierWithGroupSync();
    }

    uint incl = gs_scan[t];
    uint excl = incl - orig;
    if (i < total_hist) {
        g_hist_rw[i] = excl;
    }
    if (t == 255u && gid.x < num_scan_blocks) {
        g_blocks_rw[gid.x] = incl;
    }
}

[numthreads(256, 1, 1)]
void cs_radix_scan_spine(uint3 gtid : SV_GroupThreadID) {
    uint t = gtid.x;
    uint orig = (t < num_scan_blocks) ? g_blocks_rw[t] : 0u;

    gs_scan[t] = orig;
    GroupMemoryBarrierWithGroupSync();

    [unroll]
    for (uint off = 1u; off < 256u; off <<= 1u) {
        uint add_v = (t >= off) ? gs_scan[t - off] : 0u;
        GroupMemoryBarrierWithGroupSync();
        gs_scan[t] += add_v;
        GroupMemoryBarrierWithGroupSync();
    }

    if (t < num_scan_blocks) {
        g_blocks_rw[t] = gs_scan[t] - orig;
    }
}

uint extract_packed_lane(uint4 lo, uint4 hi, uint digit) {
    uint4 vec = (digit < 8u) ? lo : hi;
    uint  sub = digit & 7u;
    uint  word = (sub < 4u)
        ? ((sub < 2u) ? vec.x : vec.y)
        : ((sub < 6u) ? vec.z : vec.w);
    return ((sub & 1u) == 0u) ? (word & 0xFFFFu) : (word >> 16u);
}

[numthreads(256, 1, 1)]
void cs_radix_scatter(uint3 dtid : SV_DispatchThreadID, uint3 gtid : SV_GroupThreadID, uint3 gid : SV_GroupID) {
    uint t = gtid.x;
    if (t < 16u && gid.x < num_groups) {
        uint h_idx = t * num_groups + gid.x;
        gs_hist[t] = g_hist_in[h_idx] + g_blocks_in[h_idx >> 8u];
    }

    uint idx = gid.x * 256u + t;
    bool valid = (idx < count);
    SortEntry entry;
    entry.key = 0xFFFFu;
    entry.idx = 0u;
    uint digit = 16u;

    uint4 orig_lo = uint4(0u, 0u, 0u, 0u);
    uint4 orig_hi = uint4(0u, 0u, 0u, 0u);

    if (valid) {
        entry = g_sort_in[idx];
        digit = (entry.key >> bit_shift) & 15u;
        uint lane_val = ((digit & 1u) == 0u) ? 1u : 65536u;
        uint word_idx = (digit >> 1u) & 3u;
        uint4 mask4 = uint4(
            (word_idx == 0u) ? lane_val : 0u,
            (word_idx == 1u) ? lane_val : 0u,
            (word_idx == 2u) ? lane_val : 0u,
            (word_idx == 3u) ? lane_val : 0u
        );
        if (digit < 8u) orig_lo = mask4;
        else            orig_hi = mask4;
    }

    gs_lo[t] = orig_lo;
    gs_hi[t] = orig_hi;
    GroupMemoryBarrierWithGroupSync();

    // 8-step parallel inclusive scan over all 16 packed 16-bit bucket lanes simultaneously (zero carry overflow!)
    [unroll]
    for (uint off = 1u; off < 256u; off <<= 1u) {
        uint4 add_lo = (t >= off) ? gs_lo[t - off] : uint4(0u, 0u, 0u, 0u);
        uint4 add_hi = (t >= off) ? gs_hi[t - off] : uint4(0u, 0u, 0u, 0u);
        GroupMemoryBarrierWithGroupSync();
        gs_lo[t] += add_lo;
        gs_hi[t] += add_hi;
        GroupMemoryBarrierWithGroupSync();
    }

    if (valid) {
        uint4 excl_lo = gs_lo[t] - orig_lo;
        uint4 excl_hi = gs_hi[t] - orig_hi;
        uint local_rank = extract_packed_lane(excl_lo, excl_hi, digit);
        uint dst_idx = gs_hist[digit] + local_rank;
        if (dst_idx < count) {
            g_sort_out[dst_idx] = entry;
        }
    }
}
