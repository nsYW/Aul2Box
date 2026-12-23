#ifndef MESH3D_COMMON_HLSLI
#define MESH3D_COMMON_HLSLI

static const float S3D_PI     = 3.14159265358979323846;
static const float S3D_INV_PI = 0.31830988618379067154;
static const float S3D_TWO_PI = 6.28318530717958647692;
static const float S3D_EPS    = 1e-6;

static const uint S3D_MAX_BONES  = 128u;
static const uint S3D_MAX_LIGHTS = 4u;

bool s3d_isfinite1(float v) {
    return (asuint(v) & 0x7F800000u) != 0x7F800000u;
}

bool3 s3d_isfinite3(float3 v) {
    return (asuint(v) & 0x7F800000u) != 0x7F800000u;
}

bool4 s3d_isfinite4(float4 v) {
    return (asuint(v) & 0x7F800000u) != 0x7F800000u;
}

float4 s3d_sanitize_hdr(float4 c) {
    bool4 ok = s3d_isfinite4(c);
    c = ok ? c : float4(0.0, 0.0, 0.0, 0.0);
    return clamp(c, -65000.0, 65000.0);
}

float4 s3d_sanitize_hdr_color(float4 c) {
    c = s3d_sanitize_hdr(c);
    c.rgb = max(c.rgb, 0.0);
    c.a = saturate(c.a);
    return c;
}

float s3d_sanitize_depth(float d) {
    return s3d_isfinite1(d) ? clamp(d, 0.0, 1e6) : 1e6;
}

float s3d_ign(float2 screen_pos) {
    float3 magic = float3(0.06711056, 0.00583715, 52.9829189);
    return frac(magic.z * frac(dot(screen_pos, magic.xy)));
}

float3 s3d_srgb_to_linear(float3 c) {
    c = max(c, 0.0);
    float3 lo = c / 12.92;
    float3 hi = pow(max((c + 0.055) / 1.055, 0.0), 2.4);
    return (c <= 0.04045) ? lo : hi;
}

struct S3DLight {
    float4 pos_or_dir_type;
    float4 color_range;
    float4 spot_dir_inner;
    float4 spot_outer_flags;
};

cbuffer CBFrame : register(b0) {
    float4x4 g_view;
    float4x4 g_proj;
    float4x4 g_view_proj;
    float4x4 g_light_view_proj;

    float4   g_camera_pos;
    float4   g_viewport_params;
    float4   g_shadow_params;
    float4   g_ibl_params;
    float4   g_render_params;
    uint4    g_light_count;

    float4   g_sh_coeff[9];

    S3DLight g_lights[S3D_MAX_LIGHTS];
};

cbuffer CBObject : register(b1) {
    float4x4 g_world;
    float4x4 g_world_inv_transpose;
    uint4    g_obj_flags;
};

cbuffer CBMaterial : register(b2) {
    float4 g_base_color;
    float4 g_pbr_factors;
    float4 g_coat_irid;
    float4 g_emissive_alpha;
    float4 g_wire_color;
    uint4  g_mat_flags;
};

cbuffer CBBones : register(b3) {
    float4 g_bone_dq_real[S3D_MAX_BONES];
    float4 g_bone_dq_dual[S3D_MAX_BONES];
};

struct VertexIn {
    float3 pos     : POSITION;
    float3 normal  : NORMAL;
    float4 tangent : TANGENT;
    float2 uv      : TEXCOORD0;
    float4 color   : COLOR0;
    uint4  joints  : BLENDINDICES0;
    float4 weights : BLENDWEIGHT0;
};

struct MainVSOut {
    float4 clip_pos      : SV_Position;
    float3 world_pos     : TEXCOORD0;
    float3 world_normal  : TEXCOORD1;
    float4 world_tangent : TEXCOORD2;
    float2 uv            : TEXCOORD3;
    float4 light_pos     : TEXCOORD4;
    float4 view_depth_p  : TEXCOORD5;
    float4 color         : COLOR0;
};

struct PixelOutMRT {
    float4 color        : SV_Target0; // Premultiplied HDR FP16
    float  linear_depth : SV_Target1;
};

float3 s3d_quat_rotate(float4 q, float3 v) {
    float3 t = 2.0 * cross(q.xyz, v);
    return v + q.w * t + cross(q.xyz, t);
}

void s3d_skin_dq(
    uint4  joints,
    float4 weights,
    inout float3 pos,
    inout float3 nrm,
    inout float3 tan_xyz)
{
    uint j0 = min(joints.x, S3D_MAX_BONES - 1u);
    uint j1 = min(joints.y, S3D_MAX_BONES - 1u);
    uint j2 = min(joints.z, S3D_MAX_BONES - 1u);
    uint j3 = min(joints.w, S3D_MAX_BONES - 1u);

    float wsum = weights.x + weights.y + weights.z + weights.w;
    if (wsum < 1e-5) {
        return;
    }
    float4 w = weights / wsum;

    float4 qr0 = g_bone_dq_real[j0];
    float4 qd0 = g_bone_dq_dual[j0];
    float4 qr1 = g_bone_dq_real[j1];
    float4 qd1 = g_bone_dq_dual[j1];
    float4 qr2 = g_bone_dq_real[j2];
    float4 qd2 = g_bone_dq_dual[j2];
    float4 qr3 = g_bone_dq_real[j3];
    float4 qd3 = g_bone_dq_dual[j3];

    // Antipodality neighborhood check so shortest-arc rotation never flips sign
    if (dot(qr0, qr1) < 0.0) { qr1 = -qr1; qd1 = -qd1; }
    if (dot(qr0, qr2) < 0.0) { qr2 = -qr2; qd2 = -qd2; }
    if (dot(qr0, qr3) < 0.0) { qr3 = -qr3; qd3 = -qd3; }

    float4 qr = qr0 * w.x + qr1 * w.y + qr2 * w.z + qr3 * w.w;
    float4 qd = qd0 * w.x + qd1 * w.y + qd2 * w.z + qd3 * w.w;

    float len = length(qr);
    if (len < 1e-6) {
        return;
    }
    float inv_len = 1.0 / len;
    qr *= inv_len;
    qd *= inv_len;
    qd -= qr * dot(qr, qd);

    float3 trans = 2.0 * (qr.w * qd.xyz - qd.w * qr.xyz + cross(qr.xyz, qd.xyz));

    pos     = s3d_quat_rotate(qr, pos) + trans;
    nrm     = s3d_quat_rotate(qr, nrm);
    tan_xyz = s3d_quat_rotate(qr, tan_xyz);
}

#endif
