// Mesh3D.aux2 - XeGTAO (Ground-Truth Horizon-Based Ambient Occlusion) + Bilateral Filter & Multi-Bounce Apply (cs_5_0)
// Consumes razor-sharp Min-Depth MSAA-resolved linear depth (R32F) and world normals (FP16).

#include "../../PublicSDK/aul2_frontier_common.hlsli"

cbuffer CBXeGtao : register(b0) {
    float4x4 g_view;
    float4   g_gtao_dims;   // x=w, y=h, z=1/w, w=1/h
    float4   g_gtao_proj;   // x=inv_proj_x, y=inv_proj_y, z=proj_scale_y, w=frame_idx
    float4   g_gtao_params; // x=ao_strength, y=ao_radius, z=per-model strength, w=color sample count
};

Texture2D<float>  g_depth_tex  : register(t0);
Texture2D<float4> g_normal_tex : register(t1);
Texture2D<float>  g_ao_raw_tex : register(t2);
Texture2D<float4> g_color_tex : register(t3);
Texture2DMS<float4> g_color_ms : register(t4);

RWTexture2D<float>  g_ao_out   : register(u0);
RWTexture2D<float4> g_color_out : register(u0);

float3 reconstruct_view_pos(float2 uv, float linear_depth) {
    float ndc_x = uv.x * 2.0f - 1.0f;
    float ndc_y = 1.0f - uv.y * 2.0f;
    return float3(
        ndc_x * g_gtao_proj.x * linear_depth,
        ndc_y * g_gtao_proj.y * linear_depth,
        -linear_depth
    );
}

float fast_acos(float x) {
    float c = clamp(x, -1.0f, 1.0f);
    float a = abs(c);
    float r = (-0.156583f * a + 1.5707963f) * sqrt(max(1.0f - a, 0.0f));
    return (c >= 0.0f) ? r : (AU2F_PI - r);
}

[numthreads(8, 8, 1)]
void cs_xegtao_main(uint3 tid : SV_DispatchThreadID) {
    uint w = (uint)g_gtao_dims.x;
    uint h = (uint)g_gtao_dims.y;
    if (tid.x >= w || tid.y >= h) return;

    float depth = g_depth_tex.Load(int3(tid.xy, 0));
    if (!au2f_isfinite1(depth) || depth <= 1e-3f || depth >= 9.0e5f) {
        g_ao_out[tid.xy] = 1.0f;
        return;
    }

    float4 n_packed = g_normal_tex.Load(int3(tid.xy, 0));
    if (n_packed.w < 0.5f || !(dot(n_packed.xyz,n_packed.xyz)>1e-10f)) {
        g_ao_out[tid.xy] = 1.0f;
        return;
    }

    float2 uv    = (float2(tid.xy) + 0.5f) * g_gtao_dims.zw;
    float3 P_v   = reconstruct_view_pos(uv, depth);
    float3 V_v   = normalize(-P_v);
    float3 N_w   = normalize(n_packed.xyz);
    float3 nv_raw = mul((float3x3)g_view, N_w);
    float  nv_l2  = dot(nv_raw, nv_raw);
    float3 N_v    = (au2f_isfinite1(nv_l2) && nv_l2 > 1e-10f) ? (nv_raw * rsqrt(nv_l2)) : float3(0.0f, 0.0f, 1.0f);
    P_v += N_v * (depth * 0.003f);

    float world_rad = clamp(g_gtao_params.y, 0.05f, 4.0f);
    float px_rad    = clamp((world_rad * g_gtao_proj.z) / max(depth, 0.05f), 4.0f, 42.0f);
    float fall_mul  = -1.0f / max(world_rad * world_rad * 0.65f, 1e-4f);
    float fall_add  = 1.65f;

    uint  frame_idx = (uint)max(g_gtao_proj.w, 0.0f);
    float noise_phi = au2_ign_temporal(float2(tid.xy), frame_idx);
    float noise_stp = frac(noise_phi * 17.317f + 0.371f);

    static const uint kSlices = 3u;
    static const uint kSteps  = 4u;

    float vis_accum = 0.0f;
    [unroll]
    for (uint sl = 0u; sl < kSlices; ++sl) {
        float phi    = (float(sl) + noise_phi) * (AU2F_PI / float(kSlices));
        float2 omega = float2(cos(phi), sin(phi));

        float3 dir_v    = float3(omega.x, -omega.y, 0.0f);
        float3 ortho_d  = dir_v - V_v * dot(dir_v, V_v);
        float3 axis_v   = normalize(cross(ortho_d, V_v));
        float3 proj_n   = N_v - axis_v * dot(N_v, axis_v);
        float  proj_len = length(proj_n);
        if (proj_len < 1e-4f) {
            vis_accum += 1.0f;
            continue;
        }
        float cos_n = clamp(dot(proj_n, V_v) / proj_len, -1.0f, 1.0f);
        float sgn_n = (dot(ortho_d, proj_n) >= 0.0f) ? 1.0f : -1.0f;
        float n_ang = sgn_n * fast_acos(cos_n);

        float c1 = -1.0f;
        float c2 = -1.0f;

        [unroll]
        for (uint st = 0u; st < kSteps; ++st) {
            float s_frac = (float(st) + 0.35f + 0.55f * noise_stp) / float(kSteps);
            float step_px = max(s_frac * s_frac * px_rad, float(st) + 1.5f);

            // Side +1
            {
                int2 sp = int2(round(float2(tid.xy) + omega * step_px));
                if (sp.x >= 0 && sp.x < int(w) && sp.y >= 0 && sp.y < int(h)) {
                    float sd = g_depth_tex.Load(int3(sp, 0));
                    if (sd > 1e-3f && sd < 9.0e5f) {
                        float2 suv = (float2(sp) + 0.5f) * g_gtao_dims.zw;
                        float3 S_v = reconstruct_view_pos(suv, sd);
                        float3 H_v = S_v - P_v;
                        float  h2  = dot(H_v, H_v);
                        float  inv_h = rsqrt(max(h2, 1e-6f));
                        float  h_cos = dot(H_v, V_v) * inv_h;
                        float  w_fall = saturate(h2 * fall_mul + fall_add);
                        c1 = max(c1, lerp(-1.0f, h_cos, w_fall));
                    }
                }
            }
            // Side -1
            {
                int2 sp = int2(round(float2(tid.xy) - omega * step_px));
                if (sp.x >= 0 && sp.x < int(w) && sp.y >= 0 && sp.y < int(h)) {
                    float sd = g_depth_tex.Load(int3(sp, 0));
                    if (sd > 1e-3f && sd < 9.0e5f) {
                        float2 suv = (float2(sp) + 0.5f) * g_gtao_dims.zw;
                        float3 S_v = reconstruct_view_pos(suv, sd);
                        float3 H_v = S_v - P_v;
                        float  h2  = dot(H_v, H_v);
                        float  inv_h = rsqrt(max(h2, 1e-6f));
                        float  h_cos = dot(H_v, V_v) * inv_h;
                        float  w_fall = saturate(h2 * fall_mul + fall_add);
                        c2 = max(c2, lerp(-1.0f, h_cos, w_fall));
                    }
                }
            }
        }

        float h1 = n_ang + max(-fast_acos(c2) - n_ang, -0.5f * AU2F_PI);
        float h2 = n_ang + min( fast_acos(c1) - n_ang,  0.5f * AU2F_PI);

        float cos_n_ang = cos(n_ang);
        float sin_n_ang = sin(n_ang);
        float iarc1 = -cos(2.0f * h1 - n_ang) + cos_n_ang + 2.0f * h1 * sin_n_ang;
        float iarc2 = -cos(2.0f * h2 - n_ang) + cos_n_ang + 2.0f * h2 * sin_n_ang;
        vis_accum += proj_len * 0.25f * (iarc1 + iarc2);
    }

    float vis = saturate(vis_accum / float(kSlices));
    float str = clamp(g_gtao_params.z>0.5 ? n_packed.w-1.0 : g_gtao_params.x, 0.0f, 2.0f);
    float ao  = saturate(pow(vis, 0.75f + 0.9f * str));
    ao = lerp(1.0f, ao, saturate(str));
    g_ao_out[tid.xy] = ao;
}

// Jimenez Multi-Bounce Colored AO Approximation
float3 gtao_multi_bounce(float vis, float3 albedo) {
    float3 a =  2.0404f * albedo - 0.3324f;
    float3 b = -4.7951f * albedo + 0.6417f;
    float3 c =  2.7552f * albedo + 0.6903f;
    return max(vis, ((vis * a + b) * vis + c) * vis);
}

float4 apply_occlusion(uint3 tid,uint w,uint h,float4 col) {
    float d0 = g_depth_tex.Load(int3(tid.xy, 0));
    if (!au2f_isfinite1(d0) || d0 <= 1e-3f || d0 >= 9.0e5f || col.a <= 1e-4f) return col;

    float4 n0_p = g_normal_tex.Load(int3(tid.xy, 0));
    if (n0_p.w < 0.5f || !(dot(n0_p.xyz,n0_p.xyz)>1e-10f)) return col;
    float3 n0 = normalize(n0_p.xyz);

    // 3x3 Depth/Normal-Aware Edge-Stopping Bilateral Filter
    float ao_sum = 0.0f;
    float w_sum  = 0.0f;
    [unroll]
    for (int dy = -1; dy <= 1; ++dy) {
        [unroll]
        for (int dx = -1; dx <= 1; ++dx) {
            int2 sp = clamp(int2(tid.xy) + int2(dx, dy), int2(0, 0), int2(int(w) - 1, int(h) - 1));
            float ds = g_depth_tex.Load(int3(sp, 0));
            if (!au2f_isfinite1(ds) || ds <= 1e-3f || ds >= 9.0e5f) continue;
            float4 ns_p = g_normal_tex.Load(int3(sp, 0));
            if (ns_p.w < 0.5f || !(dot(ns_p.xyz,ns_p.xyz)>1e-10f)) continue;
            float rel_d = abs(ds - d0) / max(d0 * 0.04f, 0.02f);
            float w_d   = exp(-rel_d * rel_d);
            float w_n   = pow(saturate(dot(n0, normalize(ns_p.xyz))), 4.0f);
            float w_sp  = (dx == 0 && dy == 0) ? 1.5f : ((dx == 0 || dy == 0) ? 1.0f : 0.7f);
            float wt    = w_d * w_n * w_sp;
            ao_sum += g_ao_raw_tex.Load(int3(sp, 0)) * wt;
            w_sum  += wt;
        }
    }

    float ao = (w_sum > 1e-5f) ? saturate(ao_sum / w_sum) : 1.0f;
    float3 straight = col.rgb / max(col.a, 1e-4f);
    float3 mb_ao    = gtao_multi_bounce(ao, saturate(straight));
    float3 out_rgb  = straight * mb_ao * col.a;
    return au2f_sanitize_hdr_color(float4(out_rgb, col.a));
}

// Resolve while filtering, with separate input and output. FP16 typed UAV
// loads are optional on D3D11, even when FP16 render targets are supported.
[numthreads(8, 8, 1)]
void cs_xegtao_apply(uint3 tid : SV_DispatchThreadID) {
    uint w=(uint)g_gtao_dims.x,h=(uint)g_gtao_dims.y;
    if (tid.x>=w || tid.y>=h) return;
    uint samples=(uint)g_gtao_params.w;
    float4 col=0;
    [branch] if (samples>1) {
        [loop] for (uint s=0;s<samples;++s) col+=g_color_ms.Load(int2(tid.xy),int(s));
        col/=float(samples);
    } else col=g_color_tex.Load(int3(tid.xy,0));
    g_color_out[tid.xy]=apply_occlusion(tid,w,h,col);
}
