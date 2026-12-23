#include "smartfx_common.hlsli"

cbuffer CBAnime4K : register(b0) {
    uint  g_width;
    uint  g_height;
    float g_strength;
    float g_line_thin;
    float g_deblur;
    float g_anti_ring;
    uint  g_pass_idx;
    float g_pad0;
};

Texture2D<float4>   g_src   : register(t0);
Texture2D<float4>   g_feat0 : register(t1);
Texture2D<float4>   g_feat1 : register(t2);
RWTexture2D<float4> g_dst   : register(u0);

static const float4 W2_POS_CENTER = float4( 0.220,  0.220,  1.250, -0.240);
static const float4 W2_NEG_CENTER = float4(-0.220, -0.220, -1.250,  0.220);

static const float4 W2_POS_AXIAL  = float4( 0.065,  0.065, -0.090, -0.060);
static const float4 W2_NEG_AXIAL  = float4(-0.065, -0.065,  0.090,  0.055);

static const float4 W2_POS_DIAG   = float4( 0.025,  0.025, -0.035,  0.045);
static const float4 W2_NEG_DIAG   = float4(-0.025, -0.025,  0.035, -0.040);

static const float4 W2_SHOCK_GAIN = float4( 1.450,  1.450,  0.650,  0.400);

groupshared float4 s_src[18][18];
groupshared float4 s_fp[18][18];
groupshared float4 s_fn[18][18];

[numthreads(16, 16, 1)]
void cs_anime4k_reconstruct(uint3 gid : SV_DispatchThreadID, uint3 gtid : SV_GroupThreadID, uint3 grp : SV_GroupID) {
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
        s_src[ly][lx] = au2_sanitize_hdr_color(g_src.Load(int3(sx, sy, 0)));
        s_fp[ly][lx]  = au2_sanitize_hdr(g_feat0.Load(int3(sx, sy, 0)));
        s_fn[ly][lx]  = au2_sanitize_hdr(g_feat1.Load(int3(sx, sy, 0)));
    }

    GroupMemoryBarrierWithGroupSync();

    if (gid.x >= g_width || gid.y >= g_height) return;

    uint cx = gtid.x + 1u;
    uint cy = gtid.y + 1u;

    float4 c_c  = s_src[cy][cx];
    float4 c_t  = s_src[cy - 1u][cx];
    float4 c_b  = s_src[cy + 1u][cx];
    float4 c_l  = s_src[cy][cx - 1u];
    float4 c_r  = s_src[cy][cx + 1u];
    float4 c_tl = s_src[cy - 1u][cx - 1u];
    float4 c_tr = s_src[cy - 1u][cx + 1u];
    float4 c_bl = s_src[cy + 1u][cx - 1u];
    float4 c_br = s_src[cy + 1u][cx + 1u];

    float4 fp_c     = s_fp[cy][cx];
    float4 fp_axial = s_fp[cy - 1u][cx] + s_fp[cy + 1u][cx] + s_fp[cy][cx - 1u] + s_fp[cy][cx + 1u];
    float4 fp_diag  = s_fp[cy - 1u][cx - 1u] + s_fp[cy - 1u][cx + 1u] + s_fp[cy + 1u][cx - 1u] + s_fp[cy + 1u][cx + 1u];

    float4 fn_c     = s_fn[cy][cx];
    float4 fn_axial = s_fn[cy - 1u][cx] + s_fn[cy + 1u][cx] + s_fn[cy][cx - 1u] + s_fn[cy][cx + 1u];
    float4 fn_diag  = s_fn[cy - 1u][cx - 1u] + s_fn[cy - 1u][cx + 1u] + s_fn[cy + 1u][cx - 1u] + s_fn[cy + 1u][cx + 1u];

    float conv_res =
        dot(fp_c, W2_POS_CENTER) + dot(fn_c, W2_NEG_CENTER) +
        dot(fp_axial, W2_POS_AXIAL) + dot(fn_axial, W2_NEG_AXIAL) +
        dot(fp_diag,  W2_POS_DIAG)  + dot(fn_diag,  W2_NEG_DIAG);

    float gy_signed = fp_c.x - fn_c.x;
    float gx_signed = fp_c.y - fn_c.y;
    float grad_mag  = sqrt(gx_signed * gx_signed + gy_signed * gy_signed + SAI_EPS);
    float lap_signed = fp_c.z - fn_c.z;

    float lap_dir   = lap_signed / (abs(lap_signed) + 0.06);
    float shock_res = lap_dir * grad_mag * W2_SHOCK_GAIN.x * max(g_deblur, 0.0);

    float edge_gate = smoothstep(0.008, 0.08, grad_mag + abs(lap_signed));
    float total_dy  = (conv_res * (0.55 + 0.45 * max(g_deblur, 0.0)) + shock_res) * max(g_strength, 0.0) * edge_gate;

    float3 rgb_in = c_c.rgb;
    float  y_in   = au2_luma(rgb_in);
    float  y_comp = 1.0 + y_in * 0.125;
    float  dy_hdr = total_dy * y_comp;

    float3 rgb_add = max(rgb_in + float3(dy_hdr, dy_hdr, dy_hdr), 0.0);
    float  scale_y = (y_in > 0.02) ? clamp((y_in + dy_hdr) / max(y_in, 0.02), 0.25, 2.5) : 1.0;
    float3 rgb_mul = max(rgb_in * scale_y, 0.0);
    float3 rgb_cnn = lerp(rgb_add, rgb_mul, 0.45);

    float3 n_min4 = min(c_c.rgb, min(min(c_t.rgb, c_b.rgb), min(c_l.rgb, c_r.rgb)));
    float3 n_max4 = max(c_c.rgb, max(max(c_t.rgb, c_b.rgb), max(c_l.rgb, c_r.rgb)));
    float3 n_min8 = min(n_min4, min(min(c_tl.rgb, c_tr.rgb), min(c_bl.rgb, c_br.rgb)));
    float3 n_max8 = max(n_max4, max(max(c_tl.rgb, c_tr.rgb), max(c_bl.rgb, c_br.rgb)));

    float dark_stroke = saturate(fn_c.z * 2.5 + fp_c.w * 1.5) * smoothstep(0.015, 0.12, grad_mag);
    float3 rgb_thin = lerp(rgb_cnn, min(rgb_cnn, n_min4), saturate(g_line_thin * 0.55 * dark_stroke));

    float3 hull_margin = (n_max8 - n_min8) * 0.12;
    float3 rgb_clamped = clamp(rgb_thin, max(n_min8 - hull_margin, 0.0), n_max8 + hull_margin);
    float3 rgb_out     = lerp(rgb_thin, rgb_clamped, saturate(g_anti_ring));

    g_dst[gid.xy] = au2_sanitize_hdr_color(float4(rgb_out, c_c.a));
}
