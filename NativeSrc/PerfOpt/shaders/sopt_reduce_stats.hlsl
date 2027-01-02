// PerfOpt.aux2 - Wave-Free SM5.0 Bank-Conflict-Free 4-Way Privatized LDS Parallel Stats Reduction
#include "sopt_common.hlsli"
#include "../../PublicSDK/aul2_frontier_common.hlsli"

cbuffer CBReduceStats : register(b0) {
    uint  g_width;
    uint  g_height;
    float g_alpha_thresh;
    uint  g_pad0;
};

Texture2D<float4>   g_src   : register(t0);
RWByteAddressBuffer g_stats : register(u0);

groupshared uint  s_hist[4][264];
groupshared uint  s_r0[264];
groupshared uint  s_r1[264];
groupshared uint  s_r2[264];
groupshared uint  s_r3[264];
groupshared float s_luma[264];

[numthreads(16, 16, 1)]
void cs_reduce_stats(uint3 gid : SV_DispatchThreadID, uint3 gtid : SV_GroupThreadID) {
    uint tid   = gtid.y * 16u + gtid.x;
    uint p_tid = AU2_BANK_PAD(tid);

    [unroll]
    for (uint lane_i = 0u; lane_i < 4u; ++lane_i) {
        s_hist[lane_i][p_tid] = 0u;
    }
    GroupMemoryBarrierWithGroupSync();

    uint  loc_packed    = 0u;
    float loc_luma      = 0.0f;
    uint  loc_min_x     = 0xFFFFFFFFu;
    uint  loc_min_y     = 0xFFFFFFFFu;
    uint  loc_max_x     = 0u;
    uint  loc_max_y     = 0u;
    uint  loc_max_luma  = 0u;

    if (gid.x < g_width && gid.y < g_height) {
        float4 raw = g_src.Load(int3(gid.xy, 0));
        uint is_nf = all(au2_isfinite4(raw)) ? 0u : 1u;

        float4 c    = au2_sanitize_hdr_color(raw);
        float  luma = max(au2_luma(c.rgb), 0.0f);

        uint bin  = min(255u, (uint)(saturate(luma) * 255.0f + 0.5f));
        uint lane = tid & 3u;
        InterlockedAdd(s_hist[lane][AU2_BANK_PAD(bin)], 1u);

        loc_luma     = luma;
        loc_max_luma = asuint(luma);

        uint has_a = (c.a > g_alpha_thresh) ? 1u : 0u;
        if (has_a != 0u) {
            loc_min_x = gid.x;
            loc_min_y = gid.y;
            loc_max_x = gid.x;
            loc_max_y = gid.y;
        }
        loc_packed = has_a | (1u << 10u) | (is_nf << 20u);
    }

    s_r0[p_tid]   = loc_packed;
    s_luma[p_tid] = loc_luma;
    s_r2[p_tid]   = loc_max_luma;
    GroupMemoryBarrierWithGroupSync();

    // Flush 4-way privatized histogram
    uint h = s_hist[0][p_tid] + s_hist[1][p_tid] + s_hist[2][p_tid] + s_hist[3][p_tid];
    if (h > 0u) {
        g_stats.InterlockedAdd(tid * 4u, h);
    }

    // Bank-conflict-free tree reduction: packed counts + full-range float luma_sum + max_luma
    [unroll]
    for (uint s = 128u; s > 0u; s >>= 1u) {
        if (tid < s) {
            uint p_other = AU2_BANK_PAD(tid + s);
            s_r0[p_tid]   += s_r0[p_other];
            s_luma[p_tid] += s_luma[p_other];
            s_r2[p_tid]    = max(s_r2[p_tid], s_r2[p_other]);
        }
        GroupMemoryBarrierWithGroupSync();
    }

    uint  grp_packed   = s_r0[AU2_BANK_PAD(0u)];
    float grp_luma_sum = s_luma[AU2_BANK_PAD(0u)];
    uint  grp_max_luma = s_r2[AU2_BANK_PAD(0u)];

    // Bank-conflict-free tree min/max for alpha bounding box
    s_r0[p_tid] = loc_min_x;
    s_r1[p_tid] = loc_min_y;
    s_r2[p_tid] = loc_max_x;
    s_r3[p_tid] = loc_max_y;
    GroupMemoryBarrierWithGroupSync();

    [unroll]
    for (uint s2 = 128u; s2 > 0u; s2 >>= 1u) {
        if (tid < s2) {
            uint p_other = AU2_BANK_PAD(tid + s2);
            s_r0[p_tid] = min(s_r0[p_tid], s_r0[p_other]);
            s_r1[p_tid] = min(s_r1[p_tid], s_r1[p_other]);
            s_r2[p_tid] = max(s_r2[p_tid], s_r2[p_other]);
            s_r3[p_tid] = max(s_r3[p_tid], s_r3[p_other]);
        }
        GroupMemoryBarrierWithGroupSync();
    }

    if (tid == 0u) {
        uint alpha_cnt     = grp_packed & 0x3FFu;
        uint total_cnt     = (grp_packed >> 10u) & 0x3FFu;
        uint nonfinite_cnt = (grp_packed >> 20u) & 0x3FFu;

        if (alpha_cnt > 0u) {
            g_stats.InterlockedMin(1024u, s_r0[AU2_BANK_PAD(0u)]);
            g_stats.InterlockedMin(1028u, s_r1[AU2_BANK_PAD(0u)]);
            g_stats.InterlockedMax(1032u, s_r2[AU2_BANK_PAD(0u)]);
            g_stats.InterlockedMax(1036u, s_r3[AU2_BANK_PAD(0u)]);
            g_stats.InterlockedAdd(1040u, alpha_cnt);
        }
        if (total_cnt > 0u) {
            g_stats.InterlockedAdd(1044u, total_cnt);
        }
        if (grp_luma_sum > 0.0f) {
            float fl      = floor(grp_luma_sum);
            float fr      = saturate(grp_luma_sum - fl);
            uint int_part = (uint)fl;
            uint frac_fp  = (uint)(fr * 256.0f + 0.5f);
            uint add_hi   = int_part >> 24u;
            uint lo_int   = (int_part & 0x00FFFFFFu) << 8u;
            uint add_lo   = lo_int + frac_fp;
            if (add_lo < lo_int) {
                add_hi += 1u;
            }
            if (add_lo > 0u) {
                uint prev_lo = 0u;
                g_stats.InterlockedAdd(1048u, add_lo, prev_lo);
                if (prev_lo > (0xFFFFFFFFu - add_lo)) {
                    add_hi += 1u;
                }
            }
            if (add_hi > 0u) {
                g_stats.InterlockedAdd(1052u, add_hi);
            }
        }
        if (grp_max_luma > 0u) {
            g_stats.InterlockedMax(1056u, grp_max_luma);
        }
        if (nonfinite_cnt > 0u) {
            g_stats.InterlockedAdd(1060u, nonfinite_cnt);
        }
    }
}
