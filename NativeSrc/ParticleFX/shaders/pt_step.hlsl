// ParticleFX.aux2 - GPU 1M-Particle Velocity Verlet Physics Stepper (cs_5_0)
// Includes:
//  - 3D Analytical OpenSimplex2S Curl Noise (divergence-free)
//  - 4 Chaotic Strange Attractors (Lorenz, Aizawa, Thomas, Halvorsen)
//  - Gravity, Radial Vortex, Drag, Floor Bounce w/ Restitution
//  - O(1) GPU Alpha/SDF Screen-Space Obstacle Bounce
//  - Deterministic Philox4x32 Respawn & Simultaneous Depth Key Emission

#include "vol_common.hlsli"

Texture2D<float4>               g_obstacle_tex : register(t0);
SamplerState                    g_samp_linear  : register(s0);
RWStructuredBuffer<GpuParticle> g_particles    : register(u0);
RWStructuredBuffer<SortEntry>   g_sort_buf     : register(u1);

cbuffer CBParticleStep : register(b0) {
    uint  particle_count;
    uint  pow2_count;
    uint  emitter_shape;
    uint  seed;

    uint  step_index;
    uint  attractor_type;
    uint  floor_enabled;
    uint  use_obstacle;

    float dt;
    float sim_time;
    float emit_radius;
    float init_speed;

    float life_sec;
    float curl_strength;
    float curl_freq;
    float attractor_force;

    float gravity;
    float vortex_strength;
    float drag;
    float floor_y;

    float restitution;
    float aspect;
    float src_w;
    float src_h;

    float4   cam_pos_pad;
    float4   cam_fwd_pad;
    float4x4 view_proj;
};

float3 eval_attractor(float3 p, uint kind) {
    if (kind == 1u) {
        float3 s = p * 7.5 + float3(0.0, 0.0, 25.0);
        float dx = 10.0 * (s.y - s.x);
        float dy = s.x * (28.0 - s.z) - s.y;
        float dz = s.x * s.y - (8.0 / 3.0) * s.z;
        return float3(dx, dy, dz) * 0.08;
    } else if (kind == 2u) {
        float3 s = p * 0.85;
        float x = s.x, y = s.y, z = s.z;
        float dx = (z - 0.7) * x - 3.5 * y;
        float dy = 3.5 * x + (z - 0.7) * y;
        float dz = 0.6 + 0.95 * z - (z * z * z) / 3.0 - (x * x + y * y) * (1.0 + 0.25 * z) + 0.1 * z * x * x * x;
        return float3(dx, dy, dz) * 1.4;
    } else if (kind == 3u) {
        float3 s = p * 1.45;
        float b = 0.208186;
        float3 d = float3(sin(s.y) - b * s.x, sin(s.z) - b * s.y, sin(s.x) - b * s.z);
        return d * 2.2;
    } else if (kind == 4u) {
        float3 s = p * 2.2;
        float a = 1.89;
        float dx = -a * s.x - 4.0 * s.y - 4.0 * s.z - s.y * s.y;
        float dy = -a * s.y - 4.0 * s.z - 4.0 * s.x - s.z * s.z;
        float dz = -a * s.z - 4.0 * s.x - 4.0 * s.y - s.x * s.x;
        return float3(dx, dy, dz) * 0.12;
    }
    return float3(0.0, 0.0, 0.0);
}

float3 compute_accel(float3 pos, float mass) {
    float3 acc = float3(0.0, -gravity, 0.0);

    if (abs(curl_strength) > 1e-4) {
        float3 cf = sv_curl_noise3d(pos * max(curl_freq, 0.001) + float3(0.0, sim_time * 0.22, sim_time * 0.13));
        acc += cf * curl_strength;
    }

    if (attractor_type >= 1u && attractor_type <= 4u && abs(attractor_force) > 1e-4) {
        float3 clamped_p = clamp(pos, -8.0, 8.0);
        float3 af = eval_attractor(clamped_p, attractor_type);
        float len_af = length(af);
        if (len_af > 24.0) af *= (24.0 / len_af);
        acc += af * attractor_force;
        float r2 = dot(pos, pos);
        if (r2 > 25.0) {
            acc -= pos * min((r2 - 25.0) * 0.08, 12.0);
        }
    }

    if (abs(vortex_strength) > 1e-4) {
        float2 xz = pos.xz;
        float r = max(length(xz), 0.15);
        float2 tang = float2(-xz.y, xz.x) / r;
        float2 pull = -xz / (r + 0.5);
        float atten = 1.0 / (1.0 + 0.25 * r * r);
        acc.xz += (tang * vortex_strength + pull * abs(vortex_strength) * 0.28) * atten;
    }

    return au2_sanitize_vec3(acc / max(mass, 0.25));
}

void respawn_particle(uint idx, inout GpuParticle pt) {
    uint2 key = uint2(seed ^ 0xB7E15163u, (step_index * 0x9E3779B9u) ^ seed);
    float4 r0 = sv_philox_u01(uint4(idx, step_index, seed, 0x55555555u), key);
    float4 r1 = sv_philox_u01(uint4(idx, step_index + 1u, seed, 0x66666666u), key);

    float phi_r = r0.x * SV_TWO_PI;
    float z_r   = r0.y * 2.0 - 1.0;
    float xy_r  = sqrt(max(1.0 - z_r * z_r, 0.0));
    float3 rnd_dir = float3(xy_r * cos(phi_r), z_r, xy_r * sin(phi_r));
    float R = max(emit_radius, 0.05);

    float3 pos = float3(0.0, 0.0, 0.0);
    float3 vel = rnd_dir * init_speed * (0.4 + 0.8 * r0.w);

    if (emitter_shape == 0u) {
        pos = rnd_dir * (R * 0.06 * pow(max(r0.z, 1e-6), 1.0 / 3.0));
    } else if (emitter_shape == 1u) {
        pos = (float3(r0.x, r0.y, r0.z) * 2.0 - 1.0) * R;
    } else if (emitter_shape == 2u) {
        pos = rnd_dir * R * (0.88 + 0.20 * r0.z);
    } else if (emitter_shape == 3u) {
        float ca = cos(phi_r);
        float sa = sin(phi_r);
        float ma = r0.z * SV_TWO_PI;
        float tr = R * 0.24 * sqrt(max(r0.w, 1e-6));
        pos = float3((R + tr * cos(ma)) * ca, tr * sin(ma), (R + tr * cos(ma)) * sa);
        vel = (float3(-sa, 0.0, ca) * 0.85 + rnd_dir * 0.3) * init_speed;
    } else {
        pos = float3((r0.x * 2.0 - 1.0) * R * max(aspect, 0.5), (r0.y * 2.0 - 1.0) * R, (r0.z - 0.5) * R * 0.2);
    }

    pt.pos      = au2_sanitize_vec3(pos);
    pt.vel      = au2_sanitize_vec3(vel);
    pt.age      = 0.0;
    pt.life     = max(life_sec, 0.2) * (0.65 + 0.70 * r1.y);
    pt.col_seed = saturate(r1.x);
    pt.flags    = 1.0;
}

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

    GpuParticle pt = g_particles[idx];
    float h = clamp(dt, 0.0, 0.05);

    if (h > 1e-6) {
        pt.age += h;
        if (pt.age >= pt.life || !sv_isfinite1(pt.pos.x) || !sv_isfinite1(pt.pos.y) || !sv_isfinite1(pt.pos.z)) {
            respawn_particle(idx, pt);
        } else {
            // Symplectic Velocity Verlet step
            float3 a0 = compute_accel(pt.pos, pt.mass);
            float3 p_next = pt.pos + pt.vel * h + (0.5 * h * h) * a0;
            float3 a1 = compute_accel(p_next, pt.mass);
            float3 v_next = pt.vel + (0.5 * h) * (a0 + a1);

            float damp = exp(-max(drag, 0.0) * h);
            v_next *= damp;

            float v_len = length(v_next);
            if (v_len > 60.0) {
                v_next *= (60.0 / v_len);
            }

            if (floor_enabled != 0u && p_next.y < floor_y) {
                p_next.y = floor_y;
                if (v_next.y < 0.0) {
                    v_next.y = -v_next.y * saturate(restitution);
                    v_next.xz *= (0.72 + 0.25 * saturate(restitution));
                }
            }

            // Optional O(1) GPU Alpha/SDF Screen-Space Obstacle Collision
            if (use_obstacle != 0u && src_w > 1.0 && src_h > 1.0) {
                float4 clip = mul(float4(p_next, 1.0), view_proj);
                if (clip.w > 0.05) {
                    float2 ndc = clip.xy / clip.w;
                    float2 uv  = float2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
                    if (uv.x > 0.01 && uv.x < 0.99 && uv.y > 0.01 && uv.y < 0.99) {
                        float a_c = au2_sanitize_hdr(g_obstacle_tex.SampleLevel(g_samp_linear, uv, 0.0)).a;
                        if (a_c > 0.35) {
                            float2 duv = float2(2.0 / src_w, 2.0 / src_h);
                            float a_r = au2_sanitize_hdr(g_obstacle_tex.SampleLevel(g_samp_linear, uv + float2(duv.x, 0.0), 0.0)).a;
                            float a_l = au2_sanitize_hdr(g_obstacle_tex.SampleLevel(g_samp_linear, uv - float2(duv.x, 0.0), 0.0)).a;
                            float a_d = au2_sanitize_hdr(g_obstacle_tex.SampleLevel(g_samp_linear, uv + float2(0.0, duv.y), 0.0)).a;
                            float a_u = au2_sanitize_hdr(g_obstacle_tex.SampleLevel(g_samp_linear, uv - float2(0.0, duv.y), 0.0)).a;
                            float2 grad = float2(a_r - a_l, -(a_d - a_u));
                            float gl = length(grad);
                            float3 nrm = (gl > 1e-3) ? float3(-grad.x / gl, -grad.y / gl, 0.0) : float3(0.0, 1.0, 0.0);
                            float vn = dot(v_next, nrm);
                            if (vn < 0.0) {
                                v_next -= (1.0 + saturate(restitution)) * vn * nrm;
                            }
                            p_next += nrm * (0.04 + 0.06 * a_c);
                        }
                    }
                }
            }

            pt.pos = au2_sanitize_vec3(p_next);
            pt.vel = au2_sanitize_vec3(v_next);
        }
    }

    g_particles[idx] = pt;

    SortEntry se;
    se.depth = au2_sanitize_scalar(dot(pt.pos - cam_pos_pad.xyz, cam_fwd_pad.xyz));
    se.idx   = idx;
    g_sort_buf[idx] = se;
}
