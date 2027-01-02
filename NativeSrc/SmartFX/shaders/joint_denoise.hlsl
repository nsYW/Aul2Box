#include "smartfx_common.hlsli"

cbuffer CBDenoise : register(b0) {
    uint  g_width;
    uint  g_height;
    float g_strength;
    float g_sigma_luma;
    float g_sigma_chroma;
    uint  g_search_radius;
    float g_detail_preserve;
    float g_pad0;
};

Texture2D<float4>   g_src   : register(t0);
Texture2D<float4>   g_guide : register(t1);
RWTexture2D<float4> g_dst   : register(u0);

groupshared float4 s_g_tile[18][18];

[numthreads(16, 16, 1)]
void cs_denoise_guide(uint3 gid : SV_DispatchThreadID, uint3 gtid : SV_GroupThreadID, uint3 grp : SV_GroupID) {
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
        float4 c = au2_sanitize_hdr_color(g_src.Load(int3(sx, sy, 0)));
        float3 ycc = sai_rgb_to_ycbcr(c.rgb);
        s_g_tile[ly][lx] = float4(ycc, c.a);
    }

    GroupMemoryBarrierWithGroupSync();

    if (gid.x >= g_width || gid.y >= g_height) return;

    uint cx = gtid.x + 1u;
    uint cy = gtid.y + 1u;

    float3 g_blur =
        s_g_tile[cy][cx].xyz * 0.25 +
        (s_g_tile[cy - 1u][cx].xyz + s_g_tile[cy + 1u][cx].xyz + s_g_tile[cy][cx - 1u].xyz + s_g_tile[cy][cx + 1u].xyz) * 0.125 +
        (s_g_tile[cy - 1u][cx - 1u].xyz + s_g_tile[cy - 1u][cx + 1u].xyz + s_g_tile[cy + 1u][cx - 1u].xyz + s_g_tile[cy + 1u][cx + 1u].xyz) * 0.0625;

    float gx = s_g_tile[cy][cx + 1u].x - s_g_tile[cy][cx - 1u].x;
    float gy = s_g_tile[cy + 1u][cx].x - s_g_tile[cy - 1u][cx].x;
    float emag = sqrt(gx * gx + gy * gy + SAI_EPS);

    g_dst[gid.xy] = au2_sanitize_hdr(float4(g_blur, emag));
}

groupshared float4 s_src_tile[24][24];
groupshared float4 s_ycc_tile[24][24];

[numthreads(16, 16, 1)]
void cs_joint_nlm(uint3 gid : SV_DispatchThreadID, uint3 gtid : SV_GroupThreadID, uint3 grp : SV_GroupID) {
    uint tid    = gtid.y * 16u + gtid.x;
    int  base_x = (int)(grp.x * 16u) - 4;
    int  base_y = (int)(grp.y * 16u) - 4;
    int  maxx   = max((int)g_width - 1, 0);
    int  maxy   = max((int)g_height - 1, 0);

    for (uint idx = tid; idx < 576u; idx += 256u) {
        uint ly = idx / 24u;
        uint lx = idx - ly * 24u;
        int  sx = clamp(base_x + (int)lx, 0, maxx);
        int  sy = clamp(base_y + (int)ly, 0, maxy);
        s_src_tile[ly][lx] = au2_sanitize_hdr_color(g_src.Load(int3(sx, sy, 0)));
        s_ycc_tile[ly][lx] = au2_sanitize_hdr(g_guide.Load(int3(sx, sy, 0)));
    }

    GroupMemoryBarrierWithGroupSync();

    if (gid.x >= g_width || gid.y >= g_height) return;

    uint cx = gtid.x + 4u;
    uint cy = gtid.y + 4u;

    float4 orig_c   = s_src_tile[cy][cx];
    float  str      = max(g_strength, 0.0);
    if (str < 1e-4) {
        g_dst[gid.xy] = orig_c;
        return;
    }
    // V10: Fully transparent pixels must never acquire non-zero premultiplied RGB from opaque neighbors!
    if (orig_c.a <= 1e-5) {
        g_dst[gid.xy] = float4(0.0, 0.0, 0.0, 0.0);
        return;
    }

    float3 orig_ycc     = sai_rgb_to_ycbcr(orig_c.rgb);
    float3 orig_str_ycc = orig_ycc / orig_c.a;

    int   srad  = clamp((int)g_search_radius, 1, 3);
    float sig_y = max(g_sigma_luma * (0.4 + 0.85 * str), 0.008);
    float sig_c = max(g_sigma_chroma * (0.4 + 0.85 * str), 0.012);
    float inv_hy = 1.0 / (2.0 * sig_y * sig_y);
    float inv_hc = 1.0 / (2.0 * sig_c * sig_c);
    float inv_sp = 1.0 / (2.0 * (float)(srad * srad) + 1.0);

    float3 cp00 = s_ycc_tile[cy - 1u][cx - 1u].xyz;
    float3 cp01 = s_ycc_tile[cy - 1u][cx].xyz;
    float3 cp02 = s_ycc_tile[cy - 1u][cx + 1u].xyz;
    float3 cp10 = s_ycc_tile[cy][cx - 1u].xyz;
    float3 cp11 = s_ycc_tile[cy][cx].xyz;
    float3 cp12 = s_ycc_tile[cy][cx + 1u].xyz;
    float3 cp20 = s_ycc_tile[cy + 1u][cx - 1u].xyz;
    float3 cp21 = s_ycc_tile[cy + 1u][cx].xyz;
    float3 cp22 = s_ycc_tile[cy + 1u][cx + 1u].xyz;

    // V10: Accumulate premultiplied YCbCr alongside neighbor alpha so straight color is reconstructed
    // cleanly without darkening semi-transparent regions or clamping HDR > 1 values!
    float  acc_y  = 0.0;
    float  acc_ay = 0.0;
    float2 acc_cc = float2(0.0, 0.0);
    float  acc_ac = 0.0;

    [loop]
    for (int dy = -srad; dy <= srad; ++dy) {
        uint qy = (uint)((int)cy + dy);
        [loop]
        for (int dx = -srad; dx <= srad; ++dx) {
            uint qx = (uint)((int)cx + dx);

            float4 q_src = s_src_tile[qy][qx];
            if (q_src.a <= 1e-5) continue;

            float3 d00 = s_ycc_tile[qy - 1u][qx - 1u].xyz - cp00;
            float3 d01 = s_ycc_tile[qy - 1u][qx].xyz      - cp01;
            float3 d02 = s_ycc_tile[qy - 1u][qx + 1u].xyz - cp02;
            float3 d10 = s_ycc_tile[qy][qx - 1u].xyz      - cp10;
            float3 d11 = s_ycc_tile[qy][qx].xyz           - cp11;
            float3 d12 = s_ycc_tile[qy][qx + 1u].xyz      - cp12;
            float3 d20 = s_ycc_tile[qy + 1u][qx - 1u].xyz - cp20;
            float3 d21 = s_ycc_tile[qy + 1u][qx].xyz      - cp21;
            float3 d22 = s_ycc_tile[qy + 1u][qx + 1u].xyz - cp22;

            float patch_dy2 = (
                d00.x * d00.x + d01.x * d01.x + d02.x * d02.x +
                d10.x * d10.x + 2.0 * d11.x * d11.x + d12.x * d12.x +
                d20.x * d20.x + d21.x * d21.x + d22.x * d22.x
            ) * 0.1;

            float patch_dc2 = (
                dot(d01.yz, d01.yz) + dot(d10.yz, d10.yz) + 2.0 * dot(d11.yz, d11.yz) +
                dot(d12.yz, d12.yz) + dot(d21.yz, d21.yz)
            ) * (1.0 / 6.0);

            float3 q_ycc = sai_rgb_to_ycbcr(q_src.rgb);
            float  center_dy = q_ycc.x - orig_ycc.x;
            float2 center_dc = q_ycc.yz - orig_ycc.yz;
            float  sp2 = (float)(dx * dx + dy * dy);

            float wy = exp(-patch_dy2 * inv_hy * 2.2 - (center_dy * center_dy) * inv_hy * 0.35 - sp2 * inv_sp);
            float wc = exp(-(patch_dy2 * inv_hy * 1.4 + patch_dc2 * inv_hc * 2.0) - dot(center_dc, center_dc) * inv_hc * 0.35 - sp2 * inv_sp);

            // q_ycc is already premultiplied by q_src.a; accumulate matching q_src.a weights
            acc_y  += q_ycc.x * wy;
            acc_ay += q_src.a * wy;
            acc_cc += q_ycc.yz * wc;
            acc_ac += q_src.a * wc;
        }
    }

    float  den_y_str  = (acc_ay > SAI_EPS) ? (acc_y / acc_ay) : orig_str_ycc.x;
    float2 den_cc_str = (acc_ac > SAI_EPS) ? (acc_cc / acc_ac) : orig_str_ycc.yz;

    float  edge_conf     = smoothstep(0.06, 0.25, s_ycc_tile[cy][cx].w);
    float  keep_det      = saturate(g_detail_preserve) * edge_conf * 0.45;
    float3 final_str_ycc = float3(lerp(den_y_str, orig_str_ycc.x, keep_det), den_cc_str);
    float3 final_rgb     = max(sai_ycbcr_to_rgb(final_str_ycc), 0.0) * orig_c.a;

    float mix_t = saturate(str);
    final_rgb = lerp(orig_c.rgb, final_rgb, mix_t);

    g_dst[gid.xy] = au2_sanitize_hdr_color(float4(final_rgb, orig_c.a));
}
