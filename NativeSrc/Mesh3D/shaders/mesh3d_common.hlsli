#ifndef MESH3D_COMMON_HLSLI
#define MESH3D_COMMON_HLSLI

static const float S3D_PI     = 3.14159265358979323846;
static const float S3D_INV_PI = 0.31830988618379067154;
static const float S3D_TWO_PI = 6.28318530717958647692;
static const float S3D_EPS    = 1e-6;

static const uint S3D_MAX_BONES  = 512u;
static const uint S3D_MAX_LIGHTS = 16u;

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

    float4   g_camera_pos;       // xyz=eye, w=exposure_mult
    float4   g_viewport_params;  // x=w, y=h, z=near, w=far
    float4   g_shadow_params;    // x=enabled, y=bias, z=inv_shadow_res, w=normal_offset
    float4   g_ibl_params;       // x=intensity, y=sin_rot, z=cos_rot, w=tonemap_mode
    float4   g_render_params;    // x=shading_mode, y=frame_index, z=anim_time, w=ibl_max_mip
    float4   g_pcss_ao_params;   // x=pcss_light_size_uv, y=shadow_catcher_opacity, z=ao_strength, w=ao_radius
    uint4    g_light_count;      // x=num_lights, y=has_skinning, z=has_hdri_ibl, w=scene shading

    S3DLight g_lights[S3D_MAX_LIGHTS];
};

cbuffer CBObject : register(b1) {
    float4x4 g_world;
    float4x4 g_world_inv_transpose;
    uint4    g_obj_flags;        // x=use_skinning, y=bone_count, z=recv_shadows, w=is_shadow_catcher
};

cbuffer CBMaterial : register(b2) {
    float4 g_base_color;
    float4 g_pbr_factors;
    float4 g_coat_irid;
    float4 g_emissive_alpha;
    float4 g_wire_color;
    uint4  g_mat_flags;          // x=albedo, y=normal, z=bit0:mr|bit1:occlusion, w=emissive
    float4 g_detail;             // x=cloth sheen, y=object-space bump
};

struct BoneDualQuat {
    float4 real_q;
    float4 dual_q;
};

StructuredBuffer<BoneDualQuat> g_bone_dqs : register(t0);

struct VertexIn {
    float3 pos     : POSITION;
    float3 normal  : NORMAL;
    float4 tangent : TANGENT;
    float2 uv      : TEXCOORD0;
    float4 color   : COLOR0;
    uint4  joints  : BLENDINDICES0;
    float4 weights : BLENDWEIGHT0;
};

struct ShadowVSOut {
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};

struct MainVSOut {
    float4 clip_pos      : SV_Position;
    float3 world_pos     : TEXCOORD0;
    float3 world_normal  : TEXCOORD1;
    float4 world_tangent : TEXCOORD2;
    float2 uv            : TEXCOORD3;
    float4 light_pos     : TEXCOORD4;
    float4 view_depth_p  : TEXCOORD5;
    float3 object_pos    : TEXCOORD6;
    float4 color         : COLOR0;
};

struct PixelOutMRT {
    float4 color        : SV_Target0; // Premultiplied Linear HDR FP16
    float  linear_depth : SV_Target1; // View-space linear depth (R32_FLOAT)
    float4 world_normal : SV_Target2; // World-space unit normal + valid mask (R16G16B16A16_FLOAT)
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

    BoneDualQuat b0 = g_bone_dqs[j0];
    BoneDualQuat b1 = g_bone_dqs[j1];
    BoneDualQuat b2 = g_bone_dqs[j2];
    BoneDualQuat b3 = g_bone_dqs[j3];

    float4 qr0 = b0.real_q; float4 qd0 = b0.dual_q;
    float4 qr1 = b1.real_q; float4 qd1 = b1.dual_q;
    float4 qr2 = b2.real_q; float4 qd2 = b2.dual_q;
    float4 qr3 = b3.real_q; float4 qd3 = b3.dual_q;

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
