#include "vol_common.hlsli"

StructuredBuffer<GpuParticle> g_particles : register(t0);
StructuredBuffer<SortEntry>   g_sort      : register(t1);

cbuffer CBParticleDraw : register(b0) {
    float4x4 view_proj;
    float4   cam_right_size;
    float4   cam_up_stretch;
    float4   cam_fwd_hdr;
    float4   col_start_time;
    float4   col_end_alpha;
    uint     particle_count;
    uint     use_sorted;
    uint     shape_mode;
    uint     blend_mode;
};

struct VSOut {
    float4 clip_pos  : SV_Position;
    float2 quad_uv   : TEXCOORD0;
    float4 hdr_color : TEXCOORD1;
    float2 meta      : TEXCOORD2;
};

VSOut vsmain(uint vid : SV_VertexID, uint iid : SV_InstanceID) {
    VSOut o;
    o.clip_pos  = float4(2.0, 2.0, 2.0, 1.0);
    o.quad_uv   = float2(0.0, 0.0);
    o.hdr_color = float4(0.0, 0.0, 0.0, 0.0);
    o.meta      = float2(0.0, (float)shape_mode);

    if (iid >= particle_count) return o;

    uint pid = (use_sorted != 0u) ? g_sort[iid].idx : iid;
    if (pid >= particle_count) return o;

    GpuParticle pt = g_particles[pid];
    if (pt.flags < 0.5 || pt.life <= 1e-5) return o;

    static const float2 kCorners[6] = {
        float2(-1.0, -1.0),
        float2( 1.0, -1.0),
        float2( 1.0,  1.0),
        float2(-1.0, -1.0),
        float2( 1.0,  1.0),
        float2(-1.0,  1.0)
    };
    float2 corner = kCorners[vid % 6u];

    float life_u = saturate(pt.age / max(pt.life, 1e-4));
    float env = smoothstep(0.0, 0.08, life_u) * (1.0 - smoothstep(0.72, 1.0, life_u));
    float radius = max(pt.size * cam_right_size.w * (0.45 + 0.55 * env), 0.002);

    float3 right_v = cam_right_size.xyz;
    float3 up_v    = cam_up_stretch.xyz;
    float3 fwd_v   = cam_fwd_hdr.xyz;

    float3 world_offset;
    if (shape_mode == 2u) {
        float3 v_plane = pt.vel - fwd_v * dot(pt.vel, fwd_v);
        float  v_len   = length(v_plane);
        float3 dir_u   = (v_len > 1e-3) ? (v_plane / v_len) : right_v;
        float3 dir_v   = normalize(cross(fwd_v, dir_u));
        float  stretch = 1.0 + min(v_len * max(cam_up_stretch.w, 0.2), 14.0);
        world_offset   = dir_u * (corner.x * radius * stretch) + dir_v * (corner.y * radius * 0.65);
    } else {
        world_offset   = right_v * (corner.x * radius) + up_v * (corner.y * radius);
    }

    float3 world_pos = pt.pos + world_offset;
    float4 clip = mul(float4(world_pos, 1.0), view_proj);
    if (clip.w <= 0.02) {
        return o;
    }

    // Layer RGB particle vs Perceptual Oklab lifetime color gradient
    float3 rgb;
    float  alpha_scale = 1.0f;
    if (pt.flags >= 1.5f) {
        rgb = max(pt.color_rgb, 0.0f);
        alpha_scale = saturate(pt.alpha_wt);
    } else {
        float grad_t = saturate(life_u * 0.72f + pt.col_seed * 0.28f);
        rgb = sv_lerp_oklab(col_start_time.rgb, col_end_alpha.rgb, grad_t);
    }
    float hdr_boost = max(cam_fwd_hdr.w, 0.0f);
    float energy = hdr_boost * (0.75f + 0.55f * (1.0f - life_u));

    o.clip_pos  = clip;
    o.quad_uv   = corner;
    o.hdr_color = float4(rgb * energy, saturate(env * col_end_alpha.w * alpha_scale));
    o.meta      = float2(pt.col_seed * SV_TWO_PI + col_start_time.w * 4.0f, (float)shape_mode);
    return o;
}
