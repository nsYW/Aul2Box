// CompKit.aux2 - Coarse-to-Fine Pyramidal Lucas-Kanade / DIS Inverse-Compositional GPU Optical Flow (cs_5_0)
// Entry points:
//   cs_flow_lk_refine : Inverse-compositional Gauss-Newton LK refinement + photometric/OOB confidence
//   cs_flow_smooth    : Joint edge-preserving bilateral flow smoothing + divergence occlusion refinement
//   cs_flow_reduce    : Parallel 16x16 LDS similarity-transform WLS normal-equation reduction (Planar Stabilizer)
//
// Motion vector sign convention:
//   flow(p) = v = (vx, vy) in current-level pixels such that I_prev(p - v) ~= I_curr(p).
//   Example: An object shifting right by +4 px and up by -2 px yields flow = (+4.0, -2.0).

#include "compkit_common.hlsli"

cbuffer CBFlow : register(b0) {
    uint  g_width;
    uint  g_height;
    uint  g_has_coarse;
    uint  g_iters;         // Gauss-Newton iterations (2..5)
    float g_scale_x;
    float g_scale_y;
    float g_max_disp;
    uint  g_patch_rad;
    float g_reg_lambda;
    float g_smooth_sigma;
    float g_pred_tx;       // Pass-2 IRLS predicted translation X (for cs_flow_reduce)
    float g_pred_ty;       // Pass-2 IRLS predicted translation Y
    float g_pred_a;        // Pass-2 IRLS predicted scale delta
    float g_pred_b;        // Pass-2 IRLS predicted rotation delta
    uint  g_use_irls;      // 0 = Pass 1 uniform confidence, 1 = Pass 2 Cauchy robust IRLS
    float g_irls_sigma;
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
                int px = clamp(cx + dx, 0, maxx);
                int py = clamp(cy + dy, 0, maxy);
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

    // 3. Inverse-Compositional Gauss-Newton iterations
    //    Equation: H * dv = sum_q w(q) * grad(I1(q)) * (I0(q - v) - I1(q))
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

groupshared int4 s_r0[256];
groupshared int4 s_r1[256];
groupshared int2 s_r2[256];

[numthreads(16, 16, 1)]
void cs_flow_reduce(uint3 gid : SV_DispatchThreadID, uint3 gtid : SV_GroupThreadID) {
    uint tid = gtid.y * 16u + gtid.x;

    int4 v0 = int4(0, 0, 0, 0);
    int4 v1 = int4(0, 0, 0, 0);
    int2 v2 = int2(0, 0);

    uint step = max(g_patch_rad, 2u);
    uint px = gid.x * step;
    uint py = gid.y * step;
    if (px < g_width && py < g_height) {
        float2 fl   = au2_sanitize_vec2(g_coarse_flow.Load(int3((int)px, (int)py, 0)));
        float  conf = saturate(au2_sanitize_scalar(g_in_conf.Load(int3((int)px, (int)py, 0))));
        float  lum  = saturate(au2_sanitize_scalar(g_curr_luma.Load(int3((int)px, (int)py, 0))));

        v2.y = (int)round(lum * 64.0);

        float2 dims = max(float2((float)g_width, (float)g_height), float2(1.0, 1.0));
        float  rad  = max(0.5 * max(dims.x, dims.y), 1.0);
        float  u    = ((float)px + 0.5 - 0.5 * dims.x) / rad;
        float  v    = ((float)py + 0.5 - 0.5 * dims.y) / rad;

        float w = conf;
        if (g_use_irls != 0u) {
            float pred_vx = g_pred_tx + g_pred_a * u - g_pred_b * v;
            float pred_vy = g_pred_ty + g_pred_b * u + g_pred_a * v;
            float2 res    = fl - float2(pred_vx, pred_vy);
            float  sig    = max(g_irls_sigma, 0.5);
            w *= 1.0 / (1.0 + dot(res, res) / (sig * sig));
        }

        float fmag = length(fl);
        if (w > 0.05 && fmag < max(g_max_disp, 1.0)) {
            const float kScale = 4.0;
            float2 fl_c = clamp(fl, -64.0, 64.0);
            v0 = int4(
                (int)round(w * kScale),
                (int)round(w * u * kScale),
                (int)round(w * v * kScale),
                (int)round(w * (u * u + v * v) * kScale)
            );
            v1 = int4(
                (int)round(w * fl_c.x * kScale),
                (int)round(w * fl_c.y * kScale),
                (int)round(w * (u * fl_c.x + v * fl_c.y) * kScale),
                (int)round(w * (u * fl_c.y - v * fl_c.x) * kScale)
            );
            v2.x = 1;
        }
    }

    s_r0[tid] = v0;
    s_r1[tid] = v1;
    s_r2[tid] = v2;
    GroupMemoryBarrierWithGroupSync();

    [unroll]
    for (uint stride = 128u; stride > 0u; stride >>= 1u) {
        if (tid < stride) {
            s_r0[tid] += s_r0[tid + stride];
            s_r1[tid] += s_r1[tid + stride];
            s_r2[tid] += s_r2[tid + stride];
        }
        GroupMemoryBarrierWithGroupSync();
    }

    if (tid == 0u) {
        int4 r0 = s_r0[0];
        int4 r1 = s_r1[0];
        int2 r2 = s_r2[0];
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
    }
}
