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
RWTexture2D<float4> g_feat0 : register(u0);
RWTexture2D<float4> g_feat1 : register(u1);

static const float4 W0_R0 = float4(-0.185, -0.370, -0.185,  0.000);
static const float4 W0_R1 = float4( 0.000,  0.000,  0.000,  0.000);
static const float4 W0_R2 = float4( 0.185,  0.370,  0.185,  0.000);

static const float4 W1_R0 = float4(-0.185,  0.000,  0.185,  0.000);
static const float4 W1_R1 = float4(-0.370,  0.000,  0.370,  0.000);
static const float4 W1_R2 = float4(-0.185,  0.000,  0.185,  0.000);

static const float4 W2_R0 = float4(-0.145, -0.295, -0.145,  0.000);
static const float4 W2_R1 = float4(-0.295,  1.760, -0.295,  0.000);
static const float4 W2_R2 = float4(-0.145, -0.295, -0.145,  0.000);

static const float4 W3_R0 = float4( 0.260, -0.240,  0.260,  0.000);
static const float4 W3_R1 = float4(-0.240, -0.080, -0.240,  0.000);
static const float4 W3_R2 = float4( 0.260, -0.240,  0.260,  0.000);

static const float4 B_L1 = float4(0.0, 0.0, 0.0, 0.0);

groupshared float s_luma[18][18];

[numthreads(16, 16, 1)]
void cs_anime4k_feat(uint3 gid : SV_DispatchThreadID, uint3 gtid : SV_GroupThreadID, uint3 grp : SV_GroupID) {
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
        float y = au2_luma(c.rgb);
        s_luma[ly][lx] = y / (1.0 + y * 0.125);
    }

    GroupMemoryBarrierWithGroupSync();

    if (gid.x >= g_width || gid.y >= g_height) return;

    uint cx = gtid.x + 1u;
    uint cy = gtid.y + 1u;

    float3 r0 = float3(s_luma[cy - 1u][cx - 1u], s_luma[cy - 1u][cx], s_luma[cy - 1u][cx + 1u]);
    float3 r1 = float3(s_luma[cy][cx - 1u],      s_luma[cy][cx],      s_luma[cy][cx + 1u]);
    float3 r2 = float3(s_luma[cy + 1u][cx - 1u], s_luma[cy + 1u][cx], s_luma[cy + 1u][cx + 1u]);

    float z0 = dot(r0, W0_R0.xyz) + dot(r1, W0_R1.xyz) + dot(r2, W0_R2.xyz) + B_L1.x;
    float z1 = dot(r0, W1_R0.xyz) + dot(r1, W1_R1.xyz) + dot(r2, W1_R2.xyz) + B_L1.y;
    float z2 = dot(r0, W2_R0.xyz) + dot(r1, W2_R1.xyz) + dot(r2, W2_R2.xyz) + B_L1.z;
    float z3 = dot(r0, W3_R0.xyz) + dot(r1, W3_R1.xyz) + dot(r2, W3_R2.xyz) + B_L1.w;

    float4 z = float4(z0, z1, z2, z3);

    float4 f_pos = max(z, 0.0);
    float4 f_neg = max(-z, 0.0);

    g_feat0[gid.xy] = au2_sanitize_hdr(f_pos);
    g_feat1[gid.xy] = au2_sanitize_hdr(f_neg);
}
