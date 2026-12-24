// SmartFX.aux2 - Zero-Copy GPU Compute Tensor Bridge, 4K Hanning Tile Blender & EMA Percentile Range Tracker
// Converts D3D11 RGBA16F Texture2D <-> packed NCHW FP16/FP32 Shared NT-Handle Texture2D<uint> directly on GPU!
// Zero scalar CPU FP32<->FP16 loops, zero per-frame min-max depth flicker, zero 4K/8K tile seams.
// Entry points: cs_pack_nchw, cs_unpack_nchw, cs_depth_ema_range, cs_tile_clear, cs_tile_finalize

#include "smartfx_common.hlsli"

cbuffer CBOrtBridge : register(b0) {
    uint  g_tex_w;          // Full source/destination canvas width
    uint  g_tex_h;          // Full source/destination canvas height
    uint  g_tensor_w;       // Tensor / tile input or output width
    uint  g_tensor_h;       // Tensor / tile input or output height
    uint  g_channels;       // Tensor channels (1, 3, 4, or 6 for dual-frame)
    uint  g_post_mode;      // 0=RGB direct, 1=Depth EMA norm, 2=Matte auto-sigmoid, 3=Hanning tile accum, 4=Mask pack (1-alpha or matte)
    uint  g_is_fp16;        // 1=packed IEEE-754 FP16 (2 halfs per uint via f32tof16/f16tof32), 0=FP32 (asuint/asfloat)
    uint  g_packed_tex_w;   // Width of shared R32_UINT packing texture (1024 -> 4096B row pitch = exact 256B D3D12 alignment)
    uint  g_tile_x;         // Canvas X offset of current tile (in pixels)
    uint  g_tile_y;         // Canvas Y offset of current tile (in pixels)
    uint  g_tile_w;         // Canvas width covered by current tile (in pixels)
    uint  g_tile_h;         // Canvas height covered by current tile (in pixels)
    uint  g_overlap;        // Overlap feather width in canvas pixels (e.g. 64)
    uint  g_edge_flags;     // Bit 0=has_left, 1=has_right, 2=has_top, 3=has_bottom
    uint  g_reset_ema;      // 1=snap EMA immediately (frame jump / scene cut), 0=smooth EMA update
    uint  g_mask_mode;      // For mask packing: 0=inv-alpha (1-a), 1=box prompt mask, 2=shared matte SRV
    float g_norm_mean_r;
    float g_norm_mean_g;
    float g_norm_mean_b;
    float g_norm_inv_std_r;
    float g_norm_inv_std_g;
    float g_norm_inv_std_b;
    float g_ema_alpha;      // Temporal EMA adaptation speed (default ~0.15)
    float g_fallback_min;   // Fallback range min when EMA buffer not bound
    float g_fallback_inv_r; // Fallback 1/(max-min)
    float g_box_x0;         // Normalized [0..1] prompt box for LaMa inpainting mask
    float g_box_y0;
    float g_box_x1;
    float g_box_y1;
    float g_pad0;
    float g_pad1;
    float g_pad2;
};

Texture2D<float4>       g_src_tex        : register(t0);
Texture2D<uint>         g_in_packed_tex  : register(t1);
StructuredBuffer<float4> g_ema_range_in  : register(t2);
Texture2D<float4>       g_aux_tex        : register(t3); // Optional secondary frame (RIFE) or matte (LaMa)
SamplerState            g_samp           : register(s0);

RWTexture2D<uint>         g_out_packed_tex : register(u0);
RWTexture2D<float4>       g_dst_tex        : register(u1);
RWStructuredBuffer<float4> g_ema_range_out : register(u2);

float read_packed_elem(uint linear_idx) {
    uint pw = max(g_packed_tex_w, 64u);
    if (g_is_fp16 != 0u) {
        uint word_idx = linear_idx >> 1u;
        uint wy       = word_idx / pw;
        uint wx       = word_idx - wy * pw;
        uint packed   = g_in_packed_tex.Load(int3((int)wx, (int)wy, 0));
        uint half_u16 = ((linear_idx & 1u) != 0u) ? (packed >> 16u) : (packed & 0xFFFFu);
        return au2_sanitize_scalar(f16tof32(half_u16));
    } else {
        uint wy = linear_idx / pw;
        uint wx = linear_idx - wy * pw;
        uint bits = g_in_packed_tex.Load(int3((int)wx, (int)wy, 0));
        return au2_sanitize_scalar(asfloat(bits));
    }
}

float eval_pack_scalar(uint linear_idx, uint total_elems) {
    if (linear_idx >= total_elems) return 0.0;

    uint plane = max(g_tensor_w * g_tensor_h, 1u);
    uint ch    = linear_idx / plane;
    uint rem   = linear_idx - ch * plane;
    uint ty    = rem / max(g_tensor_w, 1u);
    uint tx    = rem - ty * max(g_tensor_w, 1u);

    float2 tile_uv = (float2((float)tx, (float)ty) + 0.5) / max(float2((float)g_tensor_w, (float)g_tensor_h), float2(1.0, 1.0));
    float2 canvas_px = float2((float)g_tile_x, (float)g_tile_y) + tile_uv * float2((float)g_tile_w, (float)g_tile_h);
    float2 uv = canvas_px / max(float2((float)g_tex_w, (float)g_tex_h), float2(1.0, 1.0));
    uv = clamp(uv, float2(0.0, 0.0), float2(1.0, 1.0));

    if (g_post_mode == 4u) {
        // Mask channel packing for LaMa inpainting [1, 1, H, W] (1.0 = hole to inpaint, 0.0 = keep)
        float m = 0.0;
        if (g_mask_mode == 1u) {
            bool inside = (uv.x >= g_box_x0 && uv.x <= g_box_x1 && uv.y >= g_box_y0 && uv.y <= g_box_y1);
            m = inside ? 1.0 : 0.0;
        } else if (g_mask_mode == 2u) {
            m = saturate(au2_sanitize_scalar(g_aux_tex.SampleLevel(g_samp, uv, 0.0).r));
        } else {
            float4 c0 = au2_sanitize_hdr_color(g_src_tex.SampleLevel(g_samp, uv, 0.0));
            m = (c0.a < 0.5) ? 1.0 : 0.0;
        }
        return m;
    }

    float4 c = (ch >= 3u && g_channels >= 6u)
        ? au2_sanitize_hdr_color(g_aux_tex.SampleLevel(g_samp, uv, 0.0))
        : au2_sanitize_hdr_color(g_src_tex.SampleLevel(g_samp, uv, 0.0));

    float3 rgb = saturate(c.rgb);
    uint local_ch = (g_channels >= 6u && ch >= 3u) ? (ch - 3u) : ch;

    if (local_ch == 0u) return au2_sanitize_scalar((rgb.r - g_norm_mean_r) * g_norm_inv_std_r);
    if (local_ch == 1u) return au2_sanitize_scalar((rgb.g - g_norm_mean_g) * g_norm_inv_std_g);
    if (local_ch == 2u) return au2_sanitize_scalar((rgb.b - g_norm_mean_b) * g_norm_inv_std_b);
    return saturate(c.a);
}

// Pack D3D11 RGBA16F texture (or tile sub-rect) directly into flat NCHW FP16/FP32 R32_UINT shared texture on GPU!
// Each thread writes 1 uint word (= 2 FP16 halfs or 1 FP32 float) -> zero race conditions, coalesced writes!
[numthreads(256, 1, 1)]
void cs_pack_nchw(uint3 gid : SV_DispatchThreadID) {
    uint total_elems = g_channels * g_tensor_w * g_tensor_h;
    uint total_words = (g_is_fp16 != 0u) ? ((total_elems + 1u) >> 1u) : total_elems;
    uint word_idx    = gid.x;
    if (word_idx >= total_words) return;

    uint pw = max(g_packed_tex_w, 64u);
    uint wy = word_idx / pw;
    uint wx = word_idx - wy * pw;

    if (g_is_fp16 != 0u) {
        uint e0 = word_idx << 1u;
        uint e1 = e0 + 1u;
        float v0 = eval_pack_scalar(e0, total_elems);
        float v1 = eval_pack_scalar(e1, total_elems);
        uint h0 = f32tof16(v0) & 0xFFFFu;
        uint h1 = f32tof16(v1) & 0xFFFFu;
        g_out_packed_tex[uint2(wx, wy)] = h0 | (h1 << 16u);
    } else {
        float v0 = eval_pack_scalar(word_idx, total_elems);
        g_out_packed_tex[uint2(wx, wy)] = asuint(v0);
    }
}

// GPU 256-Bin Stratified Percentile (2nd / 98th) + Temporal EMA Range Tracker (ZERO CPU readbacks!)
groupshared float s_min[256];
groupshared float s_max[256];
groupshared uint  s_hist[256];

[numthreads(256, 1, 1)]
void cs_depth_ema_range(uint3 gtid : SV_GroupThreadID) {
    uint tid   = gtid.x;
    uint plane = max(g_tensor_w * g_tensor_h, 1u);

    // Pass 1: Stratified min/max across 256 * 16 = 4096 samples
    float local_min =  65000.0;
    float local_max = -65000.0;
    [unroll]
    for (uint s = 0u; s < 16u; ++s) {
        uint sample_id = tid + s * 256u;
        uint idx = (uint)(((float)sample_id + 0.5) / 4096.0 * (float)plane);
        idx = min(idx, plane - 1u);
        float v = read_packed_elem(idx);
        local_min = min(local_min, v);
        local_max = max(local_max, v);
    }
    s_min[tid]  = local_min;
    s_max[tid]  = local_max;
    s_hist[tid] = 0u;
    GroupMemoryBarrierWithGroupSync();

    [unroll]
    for (uint stride = 128u; stride >= 1u; stride >>= 1u) {
        if (tid < stride) {
            s_min[tid] = min(s_min[tid], s_min[tid + stride]);
            s_max[tid] = max(s_max[tid], s_max[tid + stride]);
        }
        GroupMemoryBarrierWithGroupSync();
    }

    float rmin = s_min[0];
    float rmax = s_max[0];
    float span = max(rmax - rmin, 1e-5);
    float inv_span = 1.0 / span;

    // Pass 2: Build 256-bin histogram in LDS
    [unroll]
    for (uint s2 = 0u; s2 < 16u; ++s2) {
        uint sample_id = tid + s2 * 256u;
        uint idx = (uint)(((float)sample_id + 0.5) / 4096.0 * (float)plane);
        idx = min(idx, plane - 1u);
        float v = read_packed_elem(idx);
        uint bin = (uint)clamp(floor(saturate((v - rmin) * inv_span) * 255.0 + 0.5), 0.0, 255.0);
        InterlockedAdd(s_hist[bin], 1u);
    }
    GroupMemoryBarrierWithGroupSync();

    // Thread 0 extracts robust 2nd and 98th percentiles and blends via Temporal EMA!
    if (tid == 0u) {
        uint target_lo = 82u;    // 2% of 4096
        uint target_hi = 4014u;  // 98% of 4096
        uint acc = 0u;
        uint bin_lo = 0u;
        uint bin_hi = 255u;
        bool found_lo = false;
        bool found_hi = false;

        [loop]
        for (uint b = 0u; b < 256u; ++b) {
            acc += s_hist[b];
            if (!found_lo && acc >= target_lo) {
                bin_lo = b;
                found_lo = true;
            }
            if (!found_hi && acc >= target_hi) {
                bin_hi = b;
                found_hi = true;
            }
        }

        float p_lo = rmin + ((float)bin_lo / 255.0) * span;
        float p_hi = rmin + ((float)bin_hi / 255.0) * span;
        if (p_hi - p_lo < 1e-4) {
            p_lo = rmin;
            p_hi = max(rmax, rmin + 1e-4);
        }

        float4 prev = g_ema_range_out[0];
        bool prev_valid = (prev.w > 0.5) && (g_reset_ema == 0u) && sai_isfinite1(prev.x) && sai_isfinite1(prev.y);
        float alpha = prev_valid ? clamp(g_ema_alpha, 0.02, 1.0) : 1.0;

        float ema_lo = prev_valid ? lerp(prev.x, p_lo, alpha) : p_lo;
        float ema_hi = prev_valid ? lerp(prev.y, p_hi, alpha) : p_hi;
        float inv_r  = 1.0 / max(ema_hi - ema_lo, 1e-5);

        g_ema_range_out[0] = float4(ema_lo, ema_hi, inv_r, 1.0);
    }
}

float sample_packed_nchw_bilinear(uint ch, float2 uv) {
    float fx = clamp(uv.x * (float)g_tensor_w - 0.5, 0.0, max((float)g_tensor_w - 1.0, 0.0));
    float fy = clamp(uv.y * (float)g_tensor_h - 0.5, 0.0, max((float)g_tensor_h - 1.0, 0.0));
    uint max_x = (g_tensor_w > 0u) ? (g_tensor_w - 1u) : 0u;
    uint max_y = (g_tensor_h > 0u) ? (g_tensor_h - 1u) : 0u;
    uint x0 = (uint)floor(fx);
    uint y0 = (uint)floor(fy);
    uint x1 = min(x0 + 1u, max_x);
    uint y1 = min(y0 + 1u, max_y);
    float tx = fx - (float)x0;
    float ty = fy - (float)y0;

    uint base = ch * g_tensor_w * g_tensor_h;
    float v00 = read_packed_elem(base + y0 * g_tensor_w + x0);
    float v10 = read_packed_elem(base + y0 * g_tensor_w + x1);
    float v01 = read_packed_elem(base + y1 * g_tensor_w + x0);
    float v11 = read_packed_elem(base + y1 * g_tensor_w + x1);

    return lerp(lerp(v00, v10, tx), lerp(v01, v11, tx), ty);
}

// Raised-cosine Hanning 1D edge ramp (exact partition of unity across overlapping tiles!)
float hanning_edge_weight(uint local_coord, uint tile_len, uint overlap, bool has_lo_neighbor, bool has_hi_neighbor) {
    if (overlap == 0u) return 1.0;
    float ov = (float)overlap;
    float w = 1.0;
    if (has_lo_neighbor && local_coord < overlap) {
        float t = ((float)local_coord + 0.5) / ov;
        w *= (0.5 - 0.5 * cos(SAI_PI * t));
    }
    uint dist_hi = (tile_len > 0u) ? (tile_len - 1u - local_coord) : 0u;
    if (has_hi_neighbor && dist_hi < overlap) {
        float t = ((float)dist_hi + 0.5) / ov;
        w *= (0.5 - 0.5 * cos(SAI_PI * t));
    }
    return w;
}

// Unpack flat NCHW FP16/FP32 Shared Texture -> D3D11 RGBA16F output OR 4K/8K Hanning Tile Accumulator!
[numthreads(16, 16, 1)]
void cs_unpack_nchw(uint3 gid : SV_DispatchThreadID) {
    if (g_post_mode == 3u) {
        // Overlap-Tiled 4K/8K Super-Resolution Hanning Accumulate Mode
        if (gid.x >= g_tile_w || gid.y >= g_tile_h) return;
        uint gx = g_tile_x + gid.x;
        uint gy = g_tile_y + gid.y;
        if (gx >= g_tex_w || gy >= g_tex_h) return;

        float2 tile_uv = (float2((float)gid.x, (float)gid.y) + 0.5) / max(float2((float)g_tile_w, (float)g_tile_h), float2(1.0, 1.0));
        float r = sample_packed_nchw_bilinear(0u, tile_uv);
        float g = (g_channels >= 3u) ? sample_packed_nchw_bilinear(1u, tile_uv) : r;
        float b = (g_channels >= 3u) ? sample_packed_nchw_bilinear(2u, tile_uv) : r;

        float3 rgb = max(au2_sanitize_hdr(float4(r, g, b, 0.0)).rgb, 0.0);

        bool has_left   = (g_edge_flags & 1u) != 0u;
        bool has_right  = (g_edge_flags & 2u) != 0u;
        bool has_top    = (g_edge_flags & 4u) != 0u;
        bool has_bottom = (g_edge_flags & 8u) != 0u;

        float wx = hanning_edge_weight(gid.x, g_tile_w, g_overlap, has_left, has_right);
        float wy = hanning_edge_weight(gid.y, g_tile_h, g_overlap, has_top, has_bottom);
        float w  = max(wx * wy, 1e-4);

        float4 prev = g_dst_tex[uint2(gx, gy)];
        g_dst_tex[uint2(gx, gy)] = prev + float4(rgb * w, w);
        return;
    }

    if (gid.x >= g_tex_w || gid.y >= g_tex_h) return;

    float2 uv    = (float2(gid.xy) + 0.5) / max(float2((float)g_tex_w, (float)g_tex_h), float2(1.0, 1.0));
    float4 src_c = au2_sanitize_hdr_color(g_src_tex.Load(int3(gid.xy, 0)));

    if (g_post_mode == 1u) {
        // Monocular Depth normalized via GPU Temporal EMA Percentile Range (zero flicker!)
        float4 ema = g_ema_range_in[0];
        float d_min = (ema.w > 0.5 && sai_isfinite1(ema.x)) ? ema.x : g_fallback_min;
        float d_inv = (ema.w > 0.5 && sai_isfinite1(ema.z) && ema.z > 0.0) ? ema.z : g_fallback_inv_r;
        float d_raw = sample_packed_nchw_bilinear(0u, uv);
        float d_norm = saturate((d_raw - d_min) * d_inv);
        g_dst_tex[gid.xy] = float4(d_norm, d_norm, d_norm, 1.0);
        return;
    }

    if (g_post_mode == 2u) {
        // Matte output (supports direct [0,1] probability from RVM/MODNet or logits from BiRefNet/SAM2)
        float m_raw = sample_packed_nchw_bilinear(0u, uv);
        float m_val = (m_raw < -0.05 || m_raw > 1.05)
            ? (1.0 / (1.0 + exp(-clamp(m_raw, -12.0, 12.0))))
            : saturate(m_raw);
        g_dst_tex[gid.xy] = float4(m_val, m_val, m_val, src_c.a);
        return;
    }

    float r = sample_packed_nchw_bilinear(0u, uv);
    float g = (g_channels >= 3u) ? sample_packed_nchw_bilinear(1u, uv) : r;
    float b = (g_channels >= 3u) ? sample_packed_nchw_bilinear(2u, uv) : r;
    g_dst_tex[gid.xy] = au2_sanitize_hdr_color(float4(r, g, b, src_c.a));
}

// Clear 4K/8K R32G32B32A32_FLOAT tile accumulator buffer
[numthreads(16, 16, 1)]
void cs_tile_clear(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_tex_w || gid.y >= g_tex_h) return;
    g_dst_tex[gid.xy] = float4(0.0, 0.0, 0.0, 0.0);
}

// Finalize overlap-tiled SR accumulator: divide by summed Hanning weights & preserve input alpha!
[numthreads(16, 16, 1)]
void cs_tile_finalize(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_tex_w || gid.y >= g_tex_h) return;
    float4 src_c = au2_sanitize_hdr_color(g_src_tex.Load(int3(gid.xy, 0)));
    float4 acc   = au2_sanitize_hdr(g_aux_tex.Load(int3(gid.xy, 0)));
    float3 rgb   = (acc.a > 1e-5) ? (acc.rgb / acc.a) : src_c.rgb;
    g_dst_tex[gid.xy] = au2_sanitize_hdr_color(float4(rgb, src_c.a));
}
