// ColorIO.aux2 - Wave-Free SM5.0 Bank-Conflict-Free 4-Way Privatized LDS GPU Video Scopes
#include "colorio_common.hlsli"
#include "../../PublicSDK/aul2_frontier_common.hlsli"

static const uint SC_SCOPE_DWORDS      = 29712u;
static const uint SC_OFF_WAVEFORM      = 0u;
static const uint SC_OFF_PARADE_R      = 8192u;
static const uint SC_OFF_PARADE_G      = 12288u;
static const uint SC_OFF_PARADE_B      = 16384u;
static const uint SC_OFF_VECTORSCOPE   = 20480u;
static const uint SC_OFF_CIE1931       = 24576u;
static const uint SC_OFF_HIST_R        = 28672u;
static const uint SC_OFF_HIST_G        = 28928u;
static const uint SC_OFF_HIST_B        = 29184u;
static const uint SC_OFF_HIST_Y        = 29440u;
static const uint SC_OFF_META          = 29696u;

cbuffer CBScopes : register(b0) {
    uint  g_width;
    uint  g_height;
    uint  g_use_oklab_vec; // 0 = Rec.709 Cb/Cr Vectorscope, 1 = Perceptual Oklab a/b Vectorscope
    uint  g_is_linear_in;

    float g_hdr_ceiling;
    uint  g_stride;
    float g_pad0;
    float g_pad1;
};

Texture2D<float4>   g_src    : register(t0);
RWByteAddressBuffer g_scopes : register(u0);

[numthreads(256, 1, 1)]
void cs_scopes_clear(uint3 tid : SV_DispatchThreadID) {
    if (tid.x < SC_SCOPE_DWORDS) {
        g_scopes.Store(tid.x * 4u, 0u);
    }
}

uint f32_to_ordered_pos_uint(float v) {
    // Reject -0.0f (0x80000000u) which would clobber InterlockedMax against all positive floats!
    return (v > 0.0f) ? asuint(v) : 0u;
}

float sc_srgb_to_lin_1(float v) {
    v = max(v, 0.0f);
    if (v <= 0.04045f) return v / 12.92f;
    return pow((v + 0.055f) / 1.055f, 2.4f);
}

float2 rgb_to_oklab_ab(float3 lin_rgb) {
    float l = 0.4122214708f * lin_rgb.r + 0.5363325363f * lin_rgb.g + 0.0514459929f * lin_rgb.b;
    float m = 0.2119034982f * lin_rgb.r + 0.6806995451f * lin_rgb.g + 0.1073969566f * lin_rgb.b;
    float s = 0.0883024619f * lin_rgb.r + 0.2817188376f * lin_rgb.g + 0.6299787005f * lin_rgb.b;

    float l_ = pow(max(l, 0.0f), 1.0f / 3.0f);
    float m_ = pow(max(m, 0.0f), 1.0f / 3.0f);
    float s_ = pow(max(s, 0.0f), 1.0f / 3.0f);

    float a = 1.9779984951f * l_ - 2.4285922050f * m_ + 0.4505937099f * s_;
    float b = 0.0259040371f * l_ + 0.7827717662f * m_ - 0.8086757660f * s_;
    return float2(a, b);
}

// 4-way privatized bank-conflict-free LDS histograms (16-bit packed pairs; max 256/group -> zero overflow)
groupshared uint s_hist_rg[4][264];
groupshared uint s_hist_by[4][264];
// Tile-local Waveform & RGB Parade coalescing buffers (covers 2 columns x 64 rows per 16x16 tile)
groupshared uint s_wf[2][64];
groupshared uint s_pr_rg[2][64];
groupshared uint s_pr_b[2][64];
// Race-free open-addressed LDS coalescers for Vectorscope & CIE1931
groupshared uint s_vec_key[128];
groupshared uint s_vec_cnt[128];
groupshared uint s_cie_key[128];
groupshared uint s_cie_cnt[128];
// Bank-conflict-free parallel tree reduction arrays for metadata (zero scalar LDS atomic serialization)
groupshared uint s_red_a[264];
groupshared uint s_red_b[264];

[numthreads(16, 16, 1)]
void cs_gpu_scopes(uint3 gid : SV_DispatchThreadID, uint3 gtid : SV_GroupThreadID, uint3 grp : SV_GroupID) {
    uint tid = gtid.y * 16u + gtid.x;
    uint p_tid = AU2_BANK_PAD(tid);

    [unroll]
    for (uint lane_i = 0u; lane_i < 4u; ++lane_i) {
        s_hist_rg[lane_i][p_tid] = 0u;
        s_hist_by[lane_i][p_tid] = 0u;
    }
    if (tid < 128u) {
        uint dx = tid >> 6u;
        uint y  = tid & 63u;
        s_wf[dx][y]    = 0u;
        s_pr_rg[dx][y] = 0u;
        s_pr_b[dx][y]  = 0u;
        s_vec_key[tid] = 0xFFFFFFFFu;
        s_vec_cnt[tid] = 0u;
        s_cie_key[tid] = 0xFFFFFFFFu;
        s_cie_cnt[tid] = 0u;
    }
    GroupMemoryBarrierWithGroupSync();

    uint  step_px = max(g_stride, 1u);
    uint  px_x    = gid.x * step_px;
    uint  px_y    = gid.y * step_px;
    float inv_w   = 1.0f / (float)max(g_width, 1u);

    uint  px_x0 = grp.x * 16u * step_px;
    float nx0   = (float)px_x0 * inv_w;
    uint  wf_x0 = min(127u, (uint)(nx0 * 128.0f));
    uint  pr_x0 = min(63u,  (uint)(nx0 * 64.0f));

    uint loc_counts0   = 0u;
    uint loc_counts1   = 0u;
    uint loc_max_luma  = 0u;
    uint loc_max_r     = 0u;
    uint loc_max_g     = 0u;
    uint loc_max_b     = 0u;

    if (px_x < g_width && px_y < g_height) {
        float4 raw = g_src.Load(int3(px_x, px_y, 0));
        uint is_nf = all(au2_isfinite4(raw)) ? 0u : 1u;

        float4 clean    = au2_sanitize_hdr_color(raw);
        float3 rgb      = au2_unpremul(clean);
        float  y_rec709 = au2_luma_709(rgb);

        uint is_hdr  = (rgb.r > 1.001f || rgb.g > 1.001f || rgb.b > 1.001f || y_rec709 > 1.001f) ? 1u : 0u;
        uint is_clip = (clean.a > 0.01f && y_rec709 <= 0.002f) ? 1u : 0u;
        uint luma_fp = (uint)(clamp(y_rec709, 0.0f, 16.0f) * 256.0f + 0.5f);

        loc_counts0  = 1u | (is_hdr << 10u) | (is_clip << 20u);
        loc_counts1  = is_nf | (luma_fp << 9u);
        loc_max_luma = f32_to_ordered_pos_uint(y_rec709);
        loc_max_r    = f32_to_ordered_pos_uint(rgb.r);
        loc_max_g    = f32_to_ordered_pos_uint(rgb.g);
        loc_max_b    = f32_to_ordered_pos_uint(rgb.b);

        float inv_ceil = 1.0f / max(g_hdr_ceiling, 1.0f);
        float nx = (float)px_x * inv_w;

        // 1. Waveform (128x64) -> coalesced in LDS
        uint wf_x = min(127u, (uint)(nx * 128.0f));
        uint wf_y = min(63u,  (uint)(saturate(y_rec709 * inv_ceil) * 63.0f + 0.5f));
        if (wf_x >= wf_x0 && (wf_x - wf_x0) < 2u) {
            InterlockedAdd(s_wf[wf_x - wf_x0][wf_y], 1u);
        } else {
            g_scopes.InterlockedAdd((SC_OFF_WAVEFORM + wf_y * 128u + wf_x) * 4u, 1u);
        }

        // 2. RGB Parade (64x64 each) -> coalesced in LDS
        uint pr_x  = min(63u, (uint)(nx * 64.0f));
        uint pr_yr = min(63u, (uint)(saturate(rgb.r * inv_ceil) * 63.0f + 0.5f));
        uint pr_yg = min(63u, (uint)(saturate(rgb.g * inv_ceil) * 63.0f + 0.5f));
        uint pr_yb = min(63u, (uint)(saturate(rgb.b * inv_ceil) * 63.0f + 0.5f));
        if (pr_x >= pr_x0 && (pr_x - pr_x0) < 2u) {
            uint pdx = pr_x - pr_x0;
            InterlockedAdd(s_pr_rg[pdx][pr_yr], 1u);
            InterlockedAdd(s_pr_rg[pdx][pr_yg], 0x10000u);
            InterlockedAdd(s_pr_b[pdx][pr_yb],  1u);
        } else {
            g_scopes.InterlockedAdd((SC_OFF_PARADE_R + pr_yr * 64u + pr_x) * 4u, 1u);
            g_scopes.InterlockedAdd((SC_OFF_PARADE_G + pr_yg * 64u + pr_x) * 4u, 1u);
            g_scopes.InterlockedAdd((SC_OFF_PARADE_B + pr_yb * 64u + pr_x) * 4u, 1u);
        }

        float3 lin_rgb = (g_is_linear_in != 0u)
            ? rgb
            : float3(sc_srgb_to_lin_1(rgb.r), sc_srgb_to_lin_1(rgb.g), sc_srgb_to_lin_1(rgb.b));

        // 3. Vectorscope (64x64) -> LDS hash coalescer
        float vx_n = 0.5f;
        float vy_n = 0.5f;
        if (g_use_oklab_vec != 0u) {
            float3 norm_lin = lin_rgb / max(1.0f, max(lin_rgb.r, max(lin_rgb.g, lin_rgb.b)));
            float2 ab = rgb_to_oklab_ab(norm_lin);
            vx_n = saturate(ab.x / 0.70f + 0.5f);
            vy_n = saturate(ab.y / 0.70f + 0.5f);
        } else {
            float3 vs_rgb = rgb / max(1.0f, max(rgb.r, max(rgb.g, rgb.b)));
            float cb = -0.114572f * vs_rgb.r - 0.385428f * vs_rgb.g + 0.500000f * vs_rgb.b;
            float cr =  0.500000f * vs_rgb.r - 0.454153f * vs_rgb.g - 0.045847f * vs_rgb.b;
            vx_n = saturate(cb / 1.10f + 0.5f);
            vy_n = saturate(cr / 1.10f + 0.5f);
        }
        uint vx   = min(63u, (uint)(vx_n * 63.0f + 0.5f));
        uint vy   = min(63u, (uint)(vy_n * 63.0f + 0.5f));
        uint vbin = vy * 64u + vx;
        uint vslot = ((vy * 17u) ^ vx) & 127u;
        uint vprev = 0u;
        InterlockedCompareExchange(s_vec_key[vslot], 0xFFFFFFFFu, vbin, vprev);
        if (vprev == 0xFFFFFFFFu || vprev == vbin) {
            InterlockedAdd(s_vec_cnt[vslot], 1u);
        } else {
            g_scopes.InterlockedAdd((SC_OFF_VECTORSCOPE + vbin) * 4u, 1u);
        }

        // 4. CIE 1931 xy (64x64) -> LDS hash coalescer
        float3 xyz = mul(SC_REC709_TO_XYZ, max(lin_rgb, 0.0f));
        float xyz_sum = xyz.x + xyz.y + xyz.z;
        if (xyz_sum > 1e-5f) {
            float cx = xyz.x / xyz_sum;
            float cy = xyz.y / xyz_sum;
            uint gx   = min(63u, (uint)(saturate(cx / 0.80f) * 63.0f + 0.5f));
            uint gy   = min(63u, (uint)(saturate(cy / 0.90f) * 63.0f + 0.5f));
            uint cbin = gy * 64u + gx;
            uint cslot = ((gy * 17u) ^ gx) & 127u;
            uint cprev = 0u;
            InterlockedCompareExchange(s_cie_key[cslot], 0xFFFFFFFFu, cbin, cprev);
            if (cprev == 0xFFFFFFFFu || cprev == cbin) {
                InterlockedAdd(s_cie_cnt[cslot], 1u);
            } else {
                g_scopes.InterlockedAdd((SC_OFF_CIE1931 + cbin) * 4u, 1u);
            }
        }

        // 5. 4-Way Privatized Bank-Conflict-Free Histograms (R, G, B, Y)
        uint lane = tid & 3u;
        uint hr = min(255u, (uint)(saturate(rgb.r) * 255.0f + 0.5f));
        uint hg = min(255u, (uint)(saturate(rgb.g) * 255.0f + 0.5f));
        uint hb = min(255u, (uint)(saturate(rgb.b) * 255.0f + 0.5f));
        uint hy = min(255u, (uint)(saturate(y_rec709) * 255.0f + 0.5f));
        InterlockedAdd(s_hist_rg[lane][AU2_BANK_PAD(hr)], 1u);
        InterlockedAdd(s_hist_rg[lane][AU2_BANK_PAD(hg)], 0x10000u);
        InterlockedAdd(s_hist_by[lane][AU2_BANK_PAD(hb)], 1u);
        InterlockedAdd(s_hist_by[lane][AU2_BANK_PAD(hy)], 0x10000u);
    }

    s_red_a[p_tid] = loc_counts0;
    s_red_b[p_tid] = loc_counts1;
    GroupMemoryBarrierWithGroupSync();

    // Flush 4-way privatized histograms (at most 1 global atomic per non-zero bin per threadgroup)
    uint rg_tot = s_hist_rg[0][p_tid] + s_hist_rg[1][p_tid] + s_hist_rg[2][p_tid] + s_hist_rg[3][p_tid];
    uint by_tot = s_hist_by[0][p_tid] + s_hist_by[1][p_tid] + s_hist_by[2][p_tid] + s_hist_by[3][p_tid];
    uint cnt_r = rg_tot & 0xFFFFu;
    uint cnt_g = rg_tot >> 16u;
    uint cnt_b = by_tot & 0xFFFFu;
    uint cnt_y = by_tot >> 16u;
    if (cnt_r > 0u) g_scopes.InterlockedAdd((SC_OFF_HIST_R + tid) * 4u, cnt_r);
    if (cnt_g > 0u) g_scopes.InterlockedAdd((SC_OFF_HIST_G + tid) * 4u, cnt_g);
    if (cnt_b > 0u) g_scopes.InterlockedAdd((SC_OFF_HIST_B + tid) * 4u, cnt_b);
    if (cnt_y > 0u) g_scopes.InterlockedAdd((SC_OFF_HIST_Y + tid) * 4u, cnt_y);

    // Flush Waveform, Parade, Vectorscope, CIE1931 LDS caches
    if (tid < 128u) {
        uint dx = tid >> 6u;
        uint y  = tid & 63u;
        uint wc = s_wf[dx][y];
        if (wc > 0u && (wf_x0 + dx) < 128u) {
            g_scopes.InterlockedAdd((SC_OFF_WAVEFORM + y * 128u + (wf_x0 + dx)) * 4u, wc);
        }
        uint prg = s_pr_rg[dx][y];
        uint prb = s_pr_b[dx][y];
        if ((pr_x0 + dx) < 64u) {
            uint pr_r = prg & 0xFFFFu;
            uint pr_g = prg >> 16u;
            uint px_c = pr_x0 + dx;
            if (pr_r > 0u) g_scopes.InterlockedAdd((SC_OFF_PARADE_R + y * 64u + px_c) * 4u, pr_r);
            if (pr_g > 0u) g_scopes.InterlockedAdd((SC_OFF_PARADE_G + y * 64u + px_c) * 4u, pr_g);
            if (prb  > 0u) g_scopes.InterlockedAdd((SC_OFF_PARADE_B + y * 64u + px_c) * 4u, prb);
        }
        uint vc = s_vec_cnt[tid];
        if (vc > 0u) {
            g_scopes.InterlockedAdd((SC_OFF_VECTORSCOPE + s_vec_key[tid]) * 4u, vc);
        }
        uint cc = s_cie_cnt[tid];
        if (cc > 0u) {
            g_scopes.InterlockedAdd((SC_OFF_CIE1931 + s_cie_key[tid]) * 4u, cc);
        }
    }

    // Bank-conflict-free parallel tree reduction for packed counts + luma_sum
    [unroll]
    for (uint s = 128u; s > 0u; s >>= 1u) {
        if (tid < s) {
            s_red_a[p_tid] += s_red_a[AU2_BANK_PAD(tid + s)];
            s_red_b[p_tid] += s_red_b[AU2_BANK_PAD(tid + s)];
        }
        GroupMemoryBarrierWithGroupSync();
    }

    uint grp_counts0 = s_red_a[AU2_BANK_PAD(0u)];
    uint grp_counts1 = s_red_b[AU2_BANK_PAD(0u)];

    // Parallel tree max for (max_luma, max_r)
    s_red_a[p_tid] = loc_max_luma;
    s_red_b[p_tid] = loc_max_r;
    GroupMemoryBarrierWithGroupSync();
    [unroll]
    for (uint s2 = 128u; s2 > 0u; s2 >>= 1u) {
        if (tid < s2) {
            s_red_a[p_tid] = max(s_red_a[p_tid], s_red_a[AU2_BANK_PAD(tid + s2)]);
            s_red_b[p_tid] = max(s_red_b[p_tid], s_red_b[AU2_BANK_PAD(tid + s2)]);
        }
        GroupMemoryBarrierWithGroupSync();
    }
    uint grp_max_luma = s_red_a[AU2_BANK_PAD(0u)];
    uint grp_max_r    = s_red_b[AU2_BANK_PAD(0u)];

    // Parallel tree max for (max_g, max_b)
    s_red_a[p_tid] = loc_max_g;
    s_red_b[p_tid] = loc_max_b;
    GroupMemoryBarrierWithGroupSync();
    [unroll]
    for (uint s3 = 128u; s3 > 0u; s3 >>= 1u) {
        if (tid < s3) {
            s_red_a[p_tid] = max(s_red_a[p_tid], s_red_a[AU2_BANK_PAD(tid + s3)]);
            s_red_b[p_tid] = max(s_red_b[p_tid], s_red_b[AU2_BANK_PAD(tid + s3)]);
        }
        GroupMemoryBarrierWithGroupSync();
    }

    if (tid == 0u) {
        uint total_px   = grp_counts0 & 0x3FFu;
        uint hdr_over   = (grp_counts0 >> 10u) & 0x3FFu;
        uint clip_zero  = (grp_counts0 >> 20u) & 0x3FFu;
        uint non_finite = grp_counts1 & 0x1FFu;
        uint luma_sum   = grp_counts1 >> 9u;
        uint grp_max_g  = s_red_a[AU2_BANK_PAD(0u)];
        uint grp_max_b  = s_red_b[AU2_BANK_PAD(0u)];

        if (total_px > 0u)     g_scopes.InterlockedAdd((SC_OFF_META + 0u) * 4u, total_px);
        if (hdr_over > 0u)     g_scopes.InterlockedAdd((SC_OFF_META + 1u) * 4u, hdr_over);
        if (clip_zero > 0u)    g_scopes.InterlockedAdd((SC_OFF_META + 2u) * 4u, clip_zero);
        if (non_finite > 0u)   g_scopes.InterlockedAdd((SC_OFF_META + 3u) * 4u, non_finite);
        if (grp_max_luma > 0u) g_scopes.InterlockedMax((SC_OFF_META + 4u) * 4u, grp_max_luma);
        if (grp_max_r > 0u)    g_scopes.InterlockedMax((SC_OFF_META + 5u) * 4u, grp_max_r);
        if (grp_max_g > 0u)    g_scopes.InterlockedMax((SC_OFF_META + 6u) * 4u, grp_max_g);
        if (grp_max_b > 0u)    g_scopes.InterlockedMax((SC_OFF_META + 7u) * 4u, grp_max_b);
        if (luma_sum > 0u) {
            uint prev_lo = 0u;
            g_scopes.InterlockedAdd((SC_OFF_META + 8u) * 4u, luma_sum, prev_lo);
            if (prev_lo + luma_sum < prev_lo) {
                g_scopes.InterlockedAdd((SC_OFF_META + 9u) * 4u, 1u);
            }
        }
    }
}
