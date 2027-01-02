// CompKit.aux2 - Coarse-to-Fine Pyramidal Lucas-Kanade Optical Flow, 6-DOF Affine Reduction & 4-Point Planar Tracker Sampler (cs_5_0)
//   cs_flow_lk_refine      : Inverse-compositional Gauss-Newton LK refinement + photometric/OOB confidence
//   cs_flow_smooth         : Joint edge-preserving bilateral flow smoothing + divergence occlusion refinement
//   cs_flow_reduce         : Parallel 16x16 LDS 6-DOF affine WLS normal-equation reduction (14 int32s = 56B, single-pass Cauchy IRLS)
//   cs_planar_track_sample : 8x8=64-point quad interior sub-pixel LK correspondence sampler for 8-DOF Homography Planar Tracker

#include "compkit_common.hlsli"

cbuffer CBFlow : register(b0) {
    uint   g_width;
    uint   g_height;
    uint   g_has_coarse;
    uint   g_iters;
    float  g_scale_x;
    float  g_scale_y;
    float  g_max_disp;
    uint   g_patch_rad;
    float  g_reg_lambda;
    float  g_smooth_sigma;
    float  g_pred_tx;
    float  g_pred_ty;
    float  g_pred_a0;      // 6-DOF predicted dvx/du
    float  g_pred_a1;      // 6-DOF predicted dvx/dv
    float  g_pred_b0;      // 6-DOF predicted dvy/du
    float  g_pred_b1;      // 6-DOF predicted dvy/dv
    uint   g_use_irls;
    float  g_irls_sigma;
    float  g_pad0;
    float  g_pad1;
    float4 g_quad_c01;     // Planar tracker quad corners TL(xy), TR(zw) in pixels
    float4 g_quad_c23;     // Planar tracker quad corners BR(xy), BL(zw) in pixels
};

Texture2D<float>    g_curr_luma   : register(t0);
Texture2D<float>    g_prev_luma   : register(t1);
Texture2D<float2>   g_coarse_flow : register(t2);
Texture2D<float>    g_in_conf     : register(t3);

SamplerState        g_samp_lin    : register(s0);

RWTexture2D<float2> g_out_flow    : register(u0);
RWTexture2D<float>  g_out_conf    : register(u1);
RWByteAddressBuffer g_reduce_buf  : register(u2);

[numthreads(16, 16, 1)]
void cs_flow_lk_refine(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_width || gid.y >= g_height) return;

    float2 dims    = max(float2((float)g_width, (float)g_height), float2(1.0, 1.0));
    float2 inv_dim = 1.0 / dims;
    float2 center  = float2(gid.xy) + 0.5;
    float2 uv_c    = center * inv_dim;

    float2 flow = float2(0.0, 0.0);
    if (g_has_coarse != 0u) {
        float2 cf = au2_sanitize_vec2(g_coarse_flow.SampleLevel(g_samp_lin, uv_c, 0.0));
        flow = float2(cf.x * g_scale_x, cf.y * g_scale_y);
    }

    int rad  = (g_patch_rad >= 2u) ? 2 : 1;
    int maxx = max((int)g_width  - 1, 0);
    int maxy = max((int)g_height - 1, 0);
    int cx   = (int)gid.x;
    int cy   = (int)gid.y;

    float sxx = 0.0;
    float sxy = 0.0;
    float syy = 0.0;
    float wsum = 0.0;

    float patch_i1[25];
    float patch_gx[25];
    float patch_gy[25];
    float patch_w[25];

    uint idx = 0u;
    [unroll]
    for (int dy = -2; dy <= 2; ++dy) {
        [unroll]
        for (int dx = -2; dx <= 2; ++dx) {
            if (abs(dx) <= rad && abs(dy) <= rad) {
                int px  = clamp(cx + dx, 0, maxx);
                int py  = clamp(cy + dy, 0, maxy);
                int pxl = clamp(px - 1, 0, maxx);
                int pxr = clamp(px + 1, 0, maxx);
                int pyu = clamp(py - 1, 0, maxy);
                int pyd = clamp(py + 1, 0, maxy);

                float ic = g_curr_luma.Load(int3(px, py, 0));
                float gx = 0.5 * (g_curr_luma.Load(int3(pxr, py, 0)) - g_curr_luma.Load(int3(pxl, py, 0)));
                float gy = 0.5 * (g_curr_luma.Load(int3(px, pyd, 0)) - g_curr_luma.Load(int3(px, pyu, 0)));

                float r2 = (float)(dx * dx + dy * dy);
                float w  = exp(-r2 * ((rad >= 2) ? 0.25 : 0.5));

                patch_i1[idx] = ic;
                patch_gx[idx] = gx;
                patch_gy[idx] = gy;
                patch_w[idx]  = w;

                sxx  += w * gx * gx;
                sxy  += w * gx * gy;
                syy  += w * gy * gy;
                wsum += w;
            } else {
                patch_i1[idx] = 0.0;
                patch_gx[idx] = 0.0;
                patch_gy[idx] = 0.0;
                patch_w[idx]  = 0.0;
            }
            idx += 1u;
        }
    }

    float trace_h = sxx + syy;
    float lam     = max(g_reg_lambda, 1e-4) * max(wsum, 1.0);
    float h00     = sxx + lam;
    float h01     = sxy;
    float h11     = syy + lam;
    float det     = h00 * h11 - h01 * h01;
    float inv_det = (abs(det) > 1e-10) ? (1.0 / det) : 0.0;

    uint max_iters = min(g_iters, 6u);
    if (trace_h > 1e-6 && inv_det > 0.0) {
        for (uint it = 0u; it < max_iters; ++it) {
            float bx = 0.0;
            float by = 0.0;
            uint k = 0u;

            [unroll]
            for (int idy = -2; idy <= 2; ++idy) {
                [unroll]
                for (int idx2 = -2; idx2 <= 2; ++idx2) {
                    if (abs(idx2) <= rad && abs(idy) <= rad) {
                        float2 q_prev = (center + float2((float)idx2, (float)idy) - flow) * inv_dim;
                        float  i0     = g_prev_luma.SampleLevel(g_samp_lin, q_prev, 0.0);
                        float  diff   = i0 - patch_i1[k];
                        float  w      = patch_w[k];
                        bx += w * patch_gx[k] * diff;
                        by += w * patch_gy[k] * diff;
                    }
                    k += 1u;
                }
            }

            float2 dv;
            dv.x = ( h11 * bx - h01 * by) * inv_det;
            dv.y = (-h01 * bx + h00 * by) * inv_det;
            dv   = clamp(au2_sanitize_vec2(dv), -2.5, 2.5);

            flow += dv;
            float flen = length(flow);
            if (flen > g_max_disp && flen > 1e-5) {
                flow *= (g_max_disp / flen);
            }
            if (dot(dv, dv) < 1e-4) {
                break;
            }
        }
    }

    flow = au2_sanitize_vec2(flow);

    float2 warped_px = center - flow;
    float2 warped_uv = warped_px * inv_dim;
    float  i1_c      = g_curr_luma.Load(int3(cx, cy, 0));
    float  i0_w      = g_prev_luma.SampleLevel(g_samp_lin, warped_uv, 0.0);
    float  photo_err = abs(i1_c - i0_w);

    float photo_conf = exp(-photo_err * 10.0);
    float in_bounds  =
        step(0.0, warped_px.x) * step(warped_px.x, dims.x) *
        step(0.0, warped_px.y) * step(warped_px.y, dims.y);
    float edge_conf  = lerp(0.15, 1.0, in_bounds);
    float tex_conf   = saturate(trace_h * 40.0 + 0.35);
    float conf       = saturate(photo_conf * edge_conf * tex_conf);

    g_out_flow[gid.xy] = flow;
    g_out_conf[gid.xy] = au2_sanitize_scalar(conf);
}

[numthreads(16, 16, 1)]
void cs_flow_smooth(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_width || gid.y >= g_height) return;

    int maxx = max((int)g_width  - 1, 0);
    int maxy = max((int)g_height - 1, 0);
    int cx   = (int)gid.x;
    int cy   = (int)gid.y;

    float  y_c    = g_curr_luma.Load(int3(cx, cy, 0));
    float2 f_c    = au2_sanitize_vec2(g_coarse_flow.Load(int3(cx, cy, 0)));
    float  conf_c = saturate(au2_sanitize_scalar(g_in_conf.Load(int3(cx, cy, 0))));

    float  inv_sig2 = 1.0 / max(g_smooth_sigma * g_smooth_sigma, 1e-4);
    float2 f_acc    = float2(0.0, 0.0);
    float  w_acc    = 0.0;
    float  c_acc    = 0.0;

    [unroll]
    for (int dy = -2; dy <= 2; ++dy) {
        [unroll]
        for (int dx = -2; dx <= 2; ++dx) {
            int sx = clamp(cx + dx, 0, maxx);
            int sy = clamp(cy + dy, 0, maxy);

            float  y_n    = g_curr_luma.Load(int3(sx, sy, 0));
            float2 f_n    = au2_sanitize_vec2(g_coarse_flow.Load(int3(sx, sy, 0)));
            float  conf_n = saturate(au2_sanitize_scalar(g_in_conf.Load(int3(sx, sy, 0))));

            float r2  = (float)(dx * dx + dy * dy);
            float dyv = y_n - y_c;
            float w = exp(-r2 * 0.22 - (dyv * dyv) * inv_sig2) * (conf_n + 0.05);
            f_acc += f_n * w;
            c_acc += conf_n * w;
            w_acc += w;
        }
    }

    float2 f_out = (w_acc > 1e-6) ? (f_acc / w_acc) : f_c;
    float  c_out = (w_acc > 1e-6) ? (c_acc / w_acc) : conf_c;

    float2 fl = au2_sanitize_vec2(g_coarse_flow.Load(int3(clamp(cx - 1, 0, maxx), cy, 0)));
    float2 fr = au2_sanitize_vec2(g_coarse_flow.Load(int3(clamp(cx + 1, 0, maxx), cy, 0)));
    float2 fu = au2_sanitize_vec2(g_coarse_flow.Load(int3(cx, clamp(cy - 1, 0, maxy), 0)));
    float2 fd = au2_sanitize_vec2(g_coarse_flow.Load(int3(cx, clamp(cy + 1, 0, maxy), 0)));
    float  div_mag = abs(fr.x - fl.x) + abs(fd.y - fu.y);
    c_out *= exp(-div_mag * 0.15);

    g_out_flow[gid.xy] = au2_sanitize_vec2(f_out);
    g_out_conf[gid.xy] = saturate(au2_sanitize_scalar(c_out));
}

// 14-int32 (56-byte) 6-DOF Affine Normal Equations Reduction:
//   [0..5]   : W, Su, Sv, Suu, Suv, Svv    (shared 3x3 symmetric Gram matrix, scaled by 1024 on group sum)
//   [6..8]   : Svx, Suvx, Svvx             (X affine RHS, scaled by g_pad0 on group sum)
//   [9..11]  : Svy, Suvy, Svvy             (Y affine RHS, scaled by g_pad0 on group sum)
//   [12]     : cnt                         (valid pixel count)
//   [13]     : Slum                        (mean luminance accumulator, scaled by 64 on group sum)
groupshared float4 s_g0[256];
groupshared float4 s_g1[256];
groupshared float4 s_g2[256];
groupshared float  s_lum[256];
groupshared int    s_cnt[256];

[numthreads(16, 16, 1)]
void cs_flow_reduce(uint3 gid : SV_DispatchThreadID, uint3 gtid : SV_GroupThreadID) {
    uint tid = gtid.y * 16u + gtid.x;

    float4 v0    = float4(0.0, 0.0, 0.0, 0.0);
    float4 v1    = float4(0.0, 0.0, 0.0, 0.0);
    float4 v2    = float4(0.0, 0.0, 0.0, 0.0);
    float  lum_v = 0.0;
    int    cnt_v = 0;

    uint step = max(g_patch_rad, 2u);
    uint px   = gid.x * step;
    uint py   = gid.y * step;
    if (px < g_width && py < g_height) {
        float2 fl   = au2_sanitize_vec2(g_coarse_flow.Load(int3((int)px, (int)py, 0)));
        float  conf = saturate(au2_sanitize_scalar(g_in_conf.Load(int3((int)px, (int)py, 0))));
        float  lum  = saturate(au2_sanitize_scalar(g_curr_luma.Load(int3((int)px, (int)py, 0))));

        lum_v = lum;

        float2 dims = max(float2((float)g_width, (float)g_height), float2(1.0, 1.0));
        float  rad  = max(0.5 * max(dims.x, dims.y), 1.0);
        float  u    = ((float)px + 0.5 - 0.5 * dims.x) / rad;
        float  v    = ((float)py + 0.5 - 0.5 * dims.y) / rad;

        float w = conf;
        if (g_use_irls != 0u) {
            float pred_vx = g_pred_tx + g_pred_a0 * u + g_pred_a1 * v;
            float pred_vy = g_pred_ty + g_pred_b0 * u + g_pred_b1 * v;
            float2 res    = fl - float2(pred_vx, pred_vy);
            float  sig    = max(g_irls_sigma, 0.5);
            w *= 1.0 / (1.0 + dot(res, res) / (sig * sig));
        }

        float fmag  = length(fl);
        float max_d = clamp(g_max_disp, 64.0, 512.0);
        if (w > 0.05 && fmag < max_d) {
            float2 fl_c = clamp(fl, -max_d, max_d);
            v0 = float4(w, w * u, w * v, w * u * u);
            v1 = float4(w * u * v, w * v * v, w * fl_c.x, w * u * fl_c.x);
            v2 = float4(w * v * fl_c.x, w * fl_c.y, w * u * fl_c.y, w * v * fl_c.y);
            cnt_v = 1;
        }
    }

    s_g0[tid]  = v0;
    s_g1[tid]  = v1;
    s_g2[tid]  = v2;
    s_lum[tid] = lum_v;
    s_cnt[tid] = cnt_v;
    GroupMemoryBarrierWithGroupSync();

    [unroll]
    for (uint stride = 128u; stride > 0u; stride >>= 1u) {
        if (tid < stride) {
            s_g0[tid]  += s_g0[tid + stride];
            s_g1[tid]  += s_g1[tid + stride];
            s_g2[tid]  += s_g2[tid + stride];
            s_lum[tid] += s_lum[tid + stride];
            s_cnt[tid] += s_cnt[tid + stride];
        }
        GroupMemoryBarrierWithGroupSync();
    }

    if (tid == 0u) {
        const float kGramScale = 1024.0;
        const float kRhsScale  = (g_pad0 > 0.5) ? clamp(g_pad0, 1.0, 256.0) : 16.0;
        const float kLumScale  = 64.0;

        float4 f0 = s_g0[0];
        float4 f1 = s_g1[0];
        float4 f2 = s_g2[0];
        int4 r0 = int4(
            (int)round(f0.x * kGramScale),
            (int)round(f0.y * kGramScale),
            (int)round(f0.z * kGramScale),
            (int)round(f0.w * kGramScale)
        );
        int4 r1 = int4(
            (int)round(f1.x * kGramScale),
            (int)round(f1.y * kGramScale),
            (int)round(f1.z * kRhsScale),
            (int)round(f1.w * kRhsScale)
        );
        int4 r2 = int4(
            (int)round(f2.x * kRhsScale),
            (int)round(f2.y * kRhsScale),
            (int)round(f2.z * kRhsScale),
            (int)round(f2.w * kRhsScale)
        );
        int r_cnt = s_cnt[0];
        int r_lum = (int)round(s_lum[0] * kLumScale);

        if (r0.x != 0) g_reduce_buf.InterlockedAdd( 0u, asuint(r0.x));
        if (r0.y != 0) g_reduce_buf.InterlockedAdd( 4u, asuint(r0.y));
        if (r0.z != 0) g_reduce_buf.InterlockedAdd( 8u, asuint(r0.z));
        if (r0.w != 0) g_reduce_buf.InterlockedAdd(12u, asuint(r0.w));
        if (r1.x != 0) g_reduce_buf.InterlockedAdd(16u, asuint(r1.x));
        if (r1.y != 0) g_reduce_buf.InterlockedAdd(20u, asuint(r1.y));
        if (r1.z != 0) g_reduce_buf.InterlockedAdd(24u, asuint(r1.z));
        if (r1.w != 0) g_reduce_buf.InterlockedAdd(28u, asuint(r1.w));
        if (r2.x != 0) g_reduce_buf.InterlockedAdd(32u, asuint(r2.x));
        if (r2.y != 0) g_reduce_buf.InterlockedAdd(36u, asuint(r2.y));
        if (r2.z != 0) g_reduce_buf.InterlockedAdd(40u, asuint(r2.z));
        if (r2.w != 0) g_reduce_buf.InterlockedAdd(44u, asuint(r2.w));
        if (r_cnt != 0) g_reduce_buf.InterlockedAdd(48u, asuint(r_cnt));
        if (r_lum != 0) g_reduce_buf.InterlockedAdd(52u, asuint(r_lum));
    }
}

// 4-Point Perspective Planar Tracker: 8x8=64 interior sample points with fine sub-pixel LK refinement
// Output buffer layout per point i in [0..63] (24 bytes = 6 floats):
//   [0]=p_prev.x, [1]=p_prev.y, [2]=p_curr.x, [3]=p_curr.y, [4]=confidence, [5]=valid_flag
// Trailing 16 bytes at offset 1536: [mean_prev_luma, mean_curr_luma, 0, 0] for hard-cut detection.
groupshared float s_pt_y0[64];
groupshared float s_pt_y1[64];

[numthreads(8, 8, 1)]
void cs_planar_track_sample(uint3 gtid : SV_GroupThreadID) {
    uint idx = gtid.y * 8u + gtid.x;
    if (idx >= 64u) return;

    float u = ((float)gtid.x + 0.5) * 0.125;
    float v = ((float)gtid.y + 0.5) * 0.125;

    float2 tl = g_quad_c01.xy;
    float2 tr = g_quad_c01.zw;
    float2 br = g_quad_c23.xy;
    float2 bl = g_quad_c23.zw;

    // Bilinear interior point inside previous-frame quad -> estimate current location via dense forward flow (prev -> curr)
    // Remember: flow_0to1(p_prev) satisfies curr(p_prev - flow_0to1) ~= prev(p_prev),
    // so p_curr_init = p_prev - flow_0to1(p_prev)!
    float2 p_prev = lerp(lerp(tl, tr, u), lerp(bl, br, u), v);
    float2 dims   = max(float2((float)g_width, (float)g_height), float2(1.0, 1.0));
    float2 inv_d  = 1.0 / dims;
    float2 uv_prev_clamped = saturate(p_prev * inv_d);

    s_pt_y0[idx] = clamp(au2_sanitize_scalar(g_prev_luma.SampleLevel(g_samp_lin, uv_prev_clamped, 0.0)), 0.0, 4.0);
    s_pt_y1[idx] = clamp(au2_sanitize_scalar(g_curr_luma.SampleLevel(g_samp_lin, uv_prev_clamped, 0.0)), 0.0, 4.0);
    GroupMemoryBarrierWithGroupSync();

    [unroll]
    for (uint stride = 32u; stride > 0u; stride >>= 1u) {
        if (idx < stride) {
            s_pt_y0[idx] += s_pt_y0[idx + stride];
            s_pt_y1[idx] += s_pt_y1[idx + stride];
        }
        GroupMemoryBarrierWithGroupSync();
    }
    if (idx == 0u) {
        g_reduce_buf.Store(1536u, asuint(s_pt_y0[0] * (1.0 / 64.0)));
        g_reduce_buf.Store(1540u, asuint(s_pt_y1[0] * (1.0 / 64.0)));
        g_reduce_buf.Store(1544u, 0u);
        g_reduce_buf.Store(1548u, 0u);
    }

    uint base_off = idx * 24u;
    if (p_prev.x < 3.0 || p_prev.x > dims.x - 4.0 || p_prev.y < 3.0 || p_prev.y > dims.y - 4.0) {
        g_reduce_buf.Store(base_off +  0u, asuint(p_prev.x));
        g_reduce_buf.Store(base_off +  4u, asuint(p_prev.y));
        g_reduce_buf.Store(base_off +  8u, asuint(p_prev.x));
        g_reduce_buf.Store(base_off + 12u, asuint(p_prev.y));
        g_reduce_buf.Store(base_off + 16u, asuint(0.0));
        g_reduce_buf.Store(base_off + 20u, asuint(0.0));
        return;
    }

    // Seed from dense pyramidal flow (g_coarse_flow holds flow_0to1: prev -> curr, so displacement = -flow_0to1)
    float2 uv_prev = p_prev * inv_d;
    float2 f01     = au2_sanitize_vec2(g_coarse_flow.SampleLevel(g_samp_lin, uv_prev, 0.0));
    float  conf_in = saturate(au2_sanitize_scalar(g_in_conf.SampleLevel(g_samp_lin, uv_prev, 0.0)));
    float2 disp    = -f01;

    // Fine 5x5 Inverse-Compositional LK refinement around p_prev (g_prev_luma) matching g_curr_luma(p_prev + disp)
    float sxx = 0.0, sxy = 0.0, syy = 0.0;
    float patch_i0[25];
    float patch_gx[25];
    float patch_gy[25];
    uint  k = 0u;
    [unroll]
    for (int dy = -2; dy <= 2; ++dy) {
        [unroll]
        for (int dx = -2; dx <= 2; ++dx) {
            float2 q  = p_prev + float2((float)dx, (float)dy);
            float  ic = g_prev_luma.SampleLevel(g_samp_lin, q * inv_d, 0.0);
            float  gx = 0.5 * (g_prev_luma.SampleLevel(g_samp_lin, (q + float2(1.0, 0.0)) * inv_d, 0.0) -
                               g_prev_luma.SampleLevel(g_samp_lin, (q - float2(1.0, 0.0)) * inv_d, 0.0));
            float  gy = 0.5 * (g_prev_luma.SampleLevel(g_samp_lin, (q + float2(0.0, 1.0)) * inv_d, 0.0) -
                               g_prev_luma.SampleLevel(g_samp_lin, (q - float2(0.0, 1.0)) * inv_d, 0.0));
            patch_i0[k] = ic;
            patch_gx[k] = gx;
            patch_gy[k] = gy;
            sxx += gx * gx;
            sxy += gx * gy;
            syy += gy * gy;
            k += 1u;
        }
    }

    float trace_h = sxx + syy;
    float lam     = 2.0e-3;
    float h00     = sxx + lam;
    float h01     = sxy;
    float h11     = syy + lam;
    float det     = h00 * h11 - h01 * h01;
    float inv_det = (abs(det) > 1e-10) ? (1.0 / det) : 0.0;

    if (trace_h > 1e-5 && inv_det > 0.0) {
        [unroll]
        for (uint it = 0u; it < 4u; ++it) {
            float bx = 0.0, by = 0.0;
            uint m = 0u;
            [unroll]
            for (int dy2 = -2; dy2 <= 2; ++dy2) {
                [unroll]
                for (int dx2 = -2; dx2 <= 2; ++dx2) {
                    float2 qc = (p_prev + disp + float2((float)dx2, (float)dy2)) * inv_d;
                    float  i1 = g_curr_luma.SampleLevel(g_samp_lin, qc, 0.0);
                    float  df = patch_i0[m] - i1;
                    bx += patch_gx[m] * df;
                    by += patch_gy[m] * df;
                    m += 1u;
                }
            }
            float2 dd;
            dd.x = ( h11 * bx - h01 * by) * inv_det;
            dd.y = (-h01 * bx + h00 * by) * inv_det;
            dd   = clamp(au2_sanitize_vec2(dd), -2.0, 2.0);
            disp += dd;
        }
    }

    float2 p_curr = au2_sanitize_vec2(p_prev + disp);
    float  i0_c   = g_prev_luma.SampleLevel(g_samp_lin, uv_prev, 0.0);
    float  i1_c   = g_curr_luma.SampleLevel(g_samp_lin, p_curr * inv_d, 0.0);
    float  err    = abs(i0_c - i1_c);
    float  in_b   = step(2.0, p_curr.x) * step(p_curr.x, dims.x - 2.0) *
                    step(2.0, p_curr.y) * step(p_curr.y, dims.y - 2.0);
    float  conf   = saturate(exp(-err * 10.0) * saturate(trace_h * 50.0 + 0.15) * lerp(0.5, 1.0, conf_in) * in_b);

    g_reduce_buf.Store(base_off +  0u, asuint(p_prev.x));
    g_reduce_buf.Store(base_off +  4u, asuint(p_prev.y));
    g_reduce_buf.Store(base_off +  8u, asuint(p_curr.x));
    g_reduce_buf.Store(base_off + 12u, asuint(p_curr.y));
    g_reduce_buf.Store(base_off + 16u, asuint(conf));
    g_reduce_buf.Store(base_off + 20u, asuint(in_b));
}
