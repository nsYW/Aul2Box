#include "vol_common.hlsli"

Texture2D<float4>               g_src_tex   : register(t0);
RWStructuredBuffer<GpuParticle> g_particles : register(u0);
RWStructuredBuffer<SortEntry>   g_sort_buf  : register(u1);

cbuffer CBParticleInit : register(b0) {
    uint  particle_count;
    uint  pow2_count;
    uint  emitter_shape;
    uint  seed;

    float emit_radius;
    float init_speed;
    float life_sec;
    float base_size;

    uint  src_w;
    uint  src_h;
    float stagger_age;
    float aspect;

    float4 cam_pos_pad;
    float4 cam_fwd_pad;
};

[numthreads(256, 1, 1)]
void csmain(uint3 dtid : SV_DispatchThreadID) {
    uint idx = dtid.x;
    if (idx >= pow2_count) return;

    if (idx >= particle_count) {
        SortEntry pad_se;
        pad_se.depth = -1.0e30;
        pad_se.idx   = idx;
        g_sort_buf[idx] = pad_se;
        return;
    }

    uint2 key = uint2(seed ^ 0xA511E9B3u, (seed * 0x27D4EB2Du) ^ 0x63D83595u);
    float4 r0 = sv_philox_u01(uint4(idx, 0u, seed, 0x11111111u), key);
    float4 r1 = sv_philox_u01(uint4(idx, 1u, seed, 0x22222222u), key);

    float3 pos = float3(0.0, 0.0, 0.0);
    float3 vel = float3(0.0, 0.0, 0.0);
    float col_seed = r1.x;

    float phi_r = r0.x * SV_TWO_PI;
    float z_r   = r0.y * 2.0 - 1.0;
    float xy_r  = sqrt(max(1.0 - z_r * z_r, 0.0));
    float3 rnd_dir = float3(xy_r * cos(phi_r), z_r, xy_r * sin(phi_r));

    float R = max(emit_radius, 0.05);

    if (emitter_shape == 0u) {
        float rad = R * 0.06 * pow(max(r0.z, 1e-6), 1.0 / 3.0);
        pos = rnd_dir * rad;
        vel = rnd_dir * init_speed * (0.4 + 0.9 * r0.w);
    } else if (emitter_shape == 1u) {
        pos = (float3(r0.x, r0.y, r0.z) * 2.0 - 1.0) * R;
        vel = rnd_dir * init_speed * (0.3 + 0.7 * r0.w);
    } else if (emitter_shape == 2u) {
        float n_f = max((float)particle_count, 1.0);
        float fi  = ((float)idx + 0.5) / n_f;
        float y   = 1.0 - 2.0 * fi;
        float rr  = sqrt(max(1.0 - y * y, 0.0));
        float golden = 2.39996322972865332;
        float theta = golden * (float)idx + (r0.x - 0.5) * 0.02;
        float3 nrm = float3(cos(theta) * rr, y, sin(theta) * rr);
        float shell_r = R * (0.85 + 0.25 * r0.z);
        pos = nrm * shell_r;
        vel = nrm * init_speed * (0.5 + 0.6 * r0.w);
    } else if (emitter_shape == 3u) {
        float major_ang = r0.x * SV_TWO_PI;
        float minor_ang = r0.y * SV_TWO_PI;
        float tube_r    = R * 0.24 * sqrt(max(r0.z, 1e-6));
        float ca = cos(major_ang);
        float sa = sin(major_ang);
        float cm = cos(minor_ang);
        float sm = sin(minor_ang);
        float ring_r = R + tube_r * cm;
        pos = float3(ring_r * ca, tube_r * sm, ring_r * sa);
        float3 tangent = float3(-sa, 0.0, ca);
        vel = (tangent * 0.85 + rnd_dir * 0.35) * init_speed * (0.5 + 0.7 * r0.w);
    } else {
        bool found = false;
        float2 chosen_uv = float2(r0.x, r0.y);
        float  chosen_lum = r1.x;

        if (src_w > 0u && src_h > 0u) {
            [loop]
            for (uint attempt = 0u; attempt < 16u; ++attempt) {
                float4 pr = sv_philox_u01(uint4(idx, 100u + attempt, seed, 0x44444444u), key);
                uint px = min((uint)(pr.x * (float)src_w), src_w - 1u);
                uint py = min((uint)(pr.y * (float)src_h), src_h - 1u);
                float4 sample_c = au2_sanitize_hdr(g_src_tex.Load(int3((int)px, (int)py, 0)));
                if (sample_c.a > 0.12) {
                    chosen_uv = float2(((float)px + 0.5) / (float)src_w, ((float)py + 0.5) / (float)src_h);
                    float lum = dot(max(sample_c.rgb, 0.0), float3(0.2126, 0.7152, 0.0722));
                    chosen_lum = saturate(lum);
                    found = true;
                    break;
                }
            }
        }
        float2 ndc = float2(chosen_uv.x * 2.0 - 1.0, 1.0 - chosen_uv.y * 2.0);
        pos = float3(ndc.x * R * max(aspect, 0.5), ndc.y * R, (r0.z - 0.5) * R * 0.25);
        vel = rnd_dir * init_speed * (found ? 0.65 : 0.35);
        col_seed = found ? chosen_lum : r1.x;
    }

    float life_i = max(life_sec, 0.2) * (0.65 + 0.70 * r1.y);
    float age_i  = saturate(stagger_age) * r1.z * life_i;

    GpuParticle pt;
    pt.pos      = au2_sanitize_vec3(pos);
    pt.age      = au2_sanitize_scalar(age_i);
    pt.vel      = au2_sanitize_vec3(vel);
    pt.life     = max(au2_sanitize_scalar(life_i), 0.1);
    pt.col_seed = saturate(col_seed);
    pt.size     = max(base_size * (0.55 + 0.90 * r1.w), 0.002);
    pt.mass     = 0.7 + 0.6 * r0.w;
    pt.flags    = 1.0;

    g_particles[idx] = pt;

    SortEntry se;
    se.depth = dot(pt.pos - cam_pos_pad.xyz, cam_fwd_pad.xyz);
    se.idx   = idx;
    g_sort_buf[idx] = se;
}
