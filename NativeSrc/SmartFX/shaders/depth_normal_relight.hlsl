#include "smartfx_common.hlsli"
#include "../../PublicSDK/aul2_frontier_common.hlsli"

cbuffer CBDepthRelight : register(b0) {
    uint  g_width;
    uint  g_height;
    uint  g_output_mode;
    float g_depth_scale;
    float g_normal_strength;
    float g_light_x;
    float g_light_y;
    float g_light_z;
    float g_light_r;
    float g_light_g;
    float g_light_b;
    float g_light_intensity;
    float g_rim_light;
    float g_ambient_floor;
    float g_fog_density;
    uint  g_frame_idx;
    float g_fog_r;
    float g_fog_g;
    float g_fog_b;
    float g_pad1;
};

Texture2D<float4>   g_src       : register(t0);
Texture2D<float4>   g_depth_in  : register(t1);
Texture2D<float4>   g_normal_in : register(t2);

RWTexture2D<float4> g_out_uav0  : register(u0);
RWTexture2D<float4> g_out_uav1  : register(u1);

groupshared float s_d[18][18];

[numthreads(16, 16, 1)]
void cs_depth_guided_refine(uint3 gid : SV_DispatchThreadID, uint3 gtid : SV_GroupThreadID, uint3 grp : SV_GroupID) {
    uint tid    = gtid.y * 16u + gtid.x;
    int  base_x = (int)(grp.x * 16u) - 1;
    int  base_y = (int)(grp.y * 16u) - 1;
    int  maxx   = max((int)g_width - 1, 0);
    int  maxy   = max((int)g_height - 1, 0);

    for (uint idx = tid; idx < 324u; idx += 256u) {
        uint ly = idx / 18u;
        uint lx = idx - ly * 18u;
        int  sx = clamp(base_x + (int)lx, 0, maxx);
        int  sy = clamp(base_y + (int)ly, 0, maxy);
        float d = au2_sanitize_scalar(g_depth_in.Load(int3(sx, sy, 0)).r);
        float ds = saturate((d - 0.5) * max(g_depth_scale, 0.05) + 0.5);
        s_d[ly][lx] = ds;
    }

    GroupMemoryBarrierWithGroupSync();

    if (gid.x >= g_width || gid.y >= g_height) return;

    uint cx = gtid.x + 1u;
    uint cy = gtid.y + 1u;

    float dc   = s_d[cy][cx];
    float d_tl = s_d[cy - 1u][cx - 1u];
    float d_tc = s_d[cy - 1u][cx];
    float d_tr = s_d[cy - 1u][cx + 1u];
    float d_ml = s_d[cy][cx - 1u];
    float d_mr = s_d[cy][cx + 1u];
    float d_bl = s_d[cy + 1u][cx - 1u];
    float d_bc = s_d[cy + 1u][cx];
    float d_br = s_d[cy + 1u][cx + 1u];

    // 3x3 Scharr rotational-invariant depth gradient (produces smoother, artifact-free surface normals than Sobel)
    float dzdx = ((3.0 * d_tr + 10.0 * d_mr + 3.0 * d_br) - (3.0 * d_tl + 10.0 * d_ml + 3.0 * d_bl)) * (1.0 / 32.0);
    float dzdy = ((3.0 * d_bl + 10.0 * d_bc + 3.0 * d_br) - (3.0 * d_tl + 10.0 * d_tc + 3.0 * d_tr)) * (1.0 / 32.0);

    float n_str = clamp(g_normal_strength, 0.0, 24.0);
    float3 N = normalize(float3(-dzdx * n_str * 4.0, -dzdy * n_str * 4.0, 1.0));
    if (!sai_isfinite1(N.x) || !sai_isfinite1(N.y) || !sai_isfinite1(N.z)) {
        N = float3(0.0, 0.0, 1.0);
    }

    g_out_uav0[gid.xy] = float4(dc, dc, dc, 1.0);
    g_out_uav1[gid.xy] = float4(N * 0.5 + 0.5, 1.0);
}

// Procedural studio & bounce accent light bank for WRS multi-light relighting
void eval_accent_candidate(
    uint idx, float3 key_pos, float3 key_col, float key_int, float rim_amt,
    out float3 pos_out, out float3 col_out)
{
    float angle = (float)idx * (AU2F_TWO_PI / 8.0f) + 0.392699f;
    float cs = cos(angle);
    float sn = sin(angle);
    if (idx < 4u) {
        // Fill / opposite studio softboxes around key hemisphere
        pos_out = float3(-key_pos.x * 0.55f + cs * 1.45f,
                         -key_pos.y * 0.40f + sn * 1.15f,
                         max(0.45f + 0.35f * key_pos.z, 0.35f));
        float3 tint = (idx == 0u || idx == 2u)
            ? float3(0.76f, 0.88f, 1.12f)
            : float3(1.08f, 0.92f, 0.78f);
        col_out = (key_col * 0.45f + tint * 0.55f) * (0.28f * key_int + 0.20f * rim_amt);
    } else {
        // Rim & depth bounce accent emitters
        pos_out = float3(cs * 1.85f, sn * 1.45f, 0.18f + 0.12f * (float)(idx - 4u));
        float3 bounce_tint = (idx == 4u || idx == 6u)
            ? float3(0.68f, 0.84f, 1.15f)
            : float3(1.12f, 0.86f, 0.68f);
        col_out = lerp(key_col, bounce_tint, 0.65f) * (0.18f * key_int + 0.45f * rim_amt);
    }
}

[numthreads(16, 16, 1)]
void cs_depth_relight(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_width || gid.y >= g_height) return;

    float4 src_c  = au2_sanitize_hdr_color(g_src.Load(int3(gid.xy, 0)));
    float  depth  = saturate(au2_sanitize_scalar(g_depth_in.Load(int3(gid.xy, 0)).r));
    float3 n_enc  = au2_sanitize_hdr(g_normal_in.Load(int3(gid.xy, 0))).rgb;
    float3 N      = normalize(n_enc * 2.0 - 1.0);
    if (!sai_isfinite1(N.x) || !sai_isfinite1(N.y) || !sai_isfinite1(N.z)) {
        N = float3(0.0, 0.0, 1.0);
    }

    if (g_output_mode == 1u) {
        g_out_uav0[gid.xy] = float4(depth, depth, depth, 1.0);
        return;
    }
    if (g_output_mode == 2u) {
        g_out_uav0[gid.xy] = float4(saturate(N * 0.5 + 0.5), 1.0);
        return;
    }

    float  alpha  = src_c.a;
    float3 albedo = src_c.rgb;

    float2 dims = max(float2((float)g_width, (float)g_height), float2(1.0, 1.0));
    float2 uv   = (float2(gid.xy) + 0.5) / dims;
    float  aspect = dims.x / dims.y;

    float3 surf_pos  = float3((uv.x * 2.0 - 1.0) * aspect, (uv.y * 2.0 - 1.0), depth * 0.75);
    float3 light_pos = float3(g_light_x, g_light_y, max(g_light_z, 0.05));
    float3 to_light  = light_pos - surf_pos;
    float  dist2     = max(dot(to_light, to_light), 0.08);
    float3 L         = to_light * rsqrt(dist2);
    float3 V         = float3(0.0, 0.0, 1.0);

    float3 lit_rgb = albedo;
    if (g_output_mode == 0u) {
        float  safe_a          = max(alpha, 1e-4f);
        float3 straight_albedo = (alpha > 1e-4f) ? (albedo / safe_a) : float3(0.0f, 0.0f, 0.0f);
        float  luma_a          = au2f_luma(straight_albedo);
        float  roughness       = clamp(0.42f - 0.16f * saturate(luma_a - 0.25f), 0.18f, 0.68f);
        float3 F0              = float3(0.04f, 0.04f, 0.04f);

        float NdotV = max(dot(N, V), 1e-4f);
        float3 R    = reflect(-V, N);

        float3 lcol = max(float3(g_light_r, g_light_g, g_light_b), 0.0f);
        float  lint = max(g_light_intensity, 0.0f);
        float  amb  = max(g_ambient_floor, 0.0f);
        float  rim_p = max(g_rim_light, 0.0f);

        // Turquin (2019) + Fdez-Aguera (2019) Multi-Scattering GGX IBL & Direct Multiplier
        float  hemi_n    = saturate(N.y * 0.5f + 0.5f);
        float  hemi_r    = saturate(R.y * 0.5f + 0.5f);
        float3 env_irrad = lerp(float3(0.88f, 0.91f, 0.98f), float3(1.06f, 1.02f, 0.96f), hemi_n) * (amb + 0.14f * depth);
        float3 env_spec  = lerp(float3(0.75f, 0.85f, 1.05f), float3(1.18f, 1.12f, 1.04f), hemi_r) * (amb + 0.18f * depth);

        float3 ibl_spec, ibl_diff, direct_ms;
        au2_multiscatter_ibl(F0, straight_albedo, roughness, NdotV, env_spec, env_irrad,
                             ibl_spec, ibl_diff, direct_ms);

        // Primary Key Light with Multi-Scattering GGX BRDF
        float  atten      = 1.0f / (0.65f + 0.35f * dist2);
        float3 brdf_key   = au2_eval_ms_ggx_direct(N, V, L, straight_albedo, F0, roughness, direct_ms);
        float3 direct_key = brdf_key * (lcol * lint * atten * AU2F_PI);

        // WRS (Weighted Reservoir Sampling) Multi-Light Accent Sampling with Temporal IGN + Roberts R2
        float  ign0 = au2_ign_temporal(float2(gid.xy), g_frame_idx);
        float  ign1 = au2_ign_temporal(float2(gid.xy) + float2(19.0f, 37.0f), g_frame_idx + 11u);
        float2 blue_seed = float2(ign0, ign1);

        uint   res_idx   = 0u;
        float  res_wsum  = 0.0f;
        float  res_phat  = 0.0f;
        float3 res_brdf  = float3(0.0f, 0.0f, 0.0f);
        uint   res_M     = 0u;

        [unroll]
        for (uint ci = 0u; ci < 8u; ++ci) {
            float3 c_pos, c_col;
            eval_accent_candidate(ci, light_pos, lcol, lint, rim_p, c_pos, c_col);
            float3 to_c = c_pos - surf_pos;
            float  d2_c = max(dot(to_c, to_c), 0.12f);
            float3 Lc   = to_c * rsqrt(d2_c);
            float  att_c = 1.0f / (0.85f + 0.45f * d2_c);

            float3 f_c  = au2_eval_ms_ggx_direct(N, V, Lc, straight_albedo, F0, roughness, direct_ms) * (c_col * att_c * AU2F_PI);
            float  phat = au2f_luma(f_c);
            float  w_i  = phat * 8.0f; // uniform proposal q(i) = 1/8 => w_i = p_hat / q

            res_wsum += w_i;
            res_M    += 1u;
            float u = au2_r2_sample(ci, blue_seed).x;
            if (res_wsum > 1e-7f && u * res_wsum < w_i) {
                res_idx  = ci;
                res_phat = phat;
                res_brdf = f_c;
            }
        }

        float3 direct_accent = float3(0.0f, 0.0f, 0.0f);
        if (res_phat > 1e-6f && res_M > 0u) {
            float W_est = clamp(res_wsum / max((float)res_M * res_phat, 1e-6f), 0.0f, 8.0f);
            direct_accent = res_brdf * (W_est * 0.22f);
        }

        // Physical Fresnel grazing rim term
        float  rim_fres = au2_fresnel_schlick(NdotV, F0).x;
        float3 rim_term = lcol * (rim_fres * (0.35f + 0.65f * depth) * rim_p * (0.30f + 0.70f * luma_a));

        lit_rgb = (ibl_diff + ibl_spec + direct_key + direct_accent + rim_term) * alpha;
    }

    float dist_far = 1.0 - depth;
    float fog_t    = 1.0 - exp(-max(g_fog_density, 0.0) * dist_far * dist_far * 2.4);
    float3 fog_col = max(float3(g_fog_r, g_fog_g, g_fog_b), 0.0) * alpha;
    float3 out_rgb = lerp(lit_rgb, fog_col, saturate(fog_t));

    g_out_uav0[gid.xy] = au2_sanitize_hdr_color(float4(out_rgb, alpha));
}
