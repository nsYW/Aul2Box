// ParticleFX.aux2 - GPU 1M-Particle Velocity Verlet Stepper + Depth-Buffer Collision + Compressed FP16 Snapshot Pack/Unpack (cs_5_0)
//  - csmain            : Velocity Verlet + OpenSimplex2S Curl + 4 Strange Attractors + 3D Depth-Buffer Collision + Layer RGB Respawn
//  - cs_pt_snap_pack   : Zero-stall GPU-side compressed snapshot packing (FP32 kinematics + FP16 attributes, 48 B/pt)
//  - cs_pt_snap_unpack : Zero-stall GPU-side compressed snapshot restoration (bit-exact lossless for up to 1M particles!)

#include "vol_common.hlsli"

Texture2D<float4>                      g_obstacle_tex  : register(t0);
Texture2D<float>                       g_depth_tex     : register(t1);
StructuredBuffer<LayerEmitSample>      g_emit_samples  : register(t2);
ByteAddressBuffer                      g_emit_counter  : register(t3);
StructuredBuffer<PackedSnapParticle>   g_snap_in       : register(t4);
SamplerState                           g_samp_linear   : register(s0);

RWStructuredBuffer<GpuParticle>        g_particles     : register(u0);
RWStructuredBuffer<SortEntry>          g_sort_buf      : register(u1);
RWStructuredBuffer<PackedSnapParticle> g_snap_out      : register(u2);

cbuffer CBParticleStep : register(b0) {
    uint  particle_count;
    uint  depth_source_type; // 0 = none, 1 = Mesh3D linear meters, 2 = SmartFX normalized (near=1..far=0)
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

    float4   cam_pos_dist;   // xyz = cam_pos, w = cam_dist
    float4   cam_fwd_fov;    // xyz = cam_fwd, w = tan(fov * 0.5)
    float4   cam_right_near; // xyz = cam_right, w = depth_near
    float4   cam_up_far;     // xyz = cam_up, w = depth_far
    float4   depth_params;   // x = depth_thickness, y = collect_grid_w, z = collect_grid_h, w = depth_collision_on
    float4x4 view_proj;
};

static const uint kMaxEmitSamples = 262144u;

float3 eval_attractor(float3 p, uint kind) {
    if (kind == 1u) {
        float3 s = p * 7.5f + float3(0.0f, 0.0f, 25.0f);
        float dx = 10.0f * (s.y - s.x);
        float dy = s.x * (28.0f - s.z) - s.y;
        float dz = s.x * s.y - (8.0f / 3.0f) * s.z;
        return float3(dx, dy, dz) * 0.08f;
    } else if (kind == 2u) {
        float3 s = p * 0.85f;
        float x = s.x, y = s.y, z = s.z;
        float dx = (z - 0.7f) * x - 3.5f * y;
        float dy = 3.5f * x + (z - 0.7f) * y;
        float dz = 0.6f + 0.95f * z - (z * z * z) / 3.0f - (x * x + y * y) * (1.0f + 0.25f * z) + 0.1f * z * x * x * x;
        return float3(dx, dy, dz) * 1.4f;
    } else if (kind == 3u) {
        float3 s = p * 1.45f;
        float b = 0.208186f;
        float3 d = float3(sin(s.y) - b * s.x, sin(s.z) - b * s.y, sin(s.x) - b * s.z);
        return d * 2.2f;
    } else if (kind == 4u) {
        float3 s = p * 2.2f;
        float a = 1.89f;
        float dx = -a * s.x - 4.0f * s.y - 4.0f * s.z - s.y * s.y;
        float dy = -a * s.y - 4.0f * s.z - 4.0f * s.x - s.z * s.z;
        float dz = -a * s.z - 4.0f * s.x - 4.0f * s.y - s.x * s.x;
        return float3(dx, dy, dz) * 0.12f;
    }
    return float3(0.0f, 0.0f, 0.0f);
}

float3 compute_accel(float3 pos, float mass) {
    float3 acc = float3(0.0f, -gravity, 0.0f);

    if (abs(curl_strength) > 1e-4f) {
        float3 cf = sv_curl_noise3d(pos * max(curl_freq, 0.001f) + float3(0.0f, sim_time * 0.22f, sim_time * 0.13f));
        acc += cf * curl_strength;
    }

    if (attractor_type >= 1u && attractor_type <= 4u && abs(attractor_force) > 1e-4f) {
        float3 clamped_p = clamp(pos, -8.0f, 8.0f);
        float3 af = eval_attractor(clamped_p, attractor_type);
        float len_af = length(af);
        if (len_af > 24.0f) af *= (24.0f / len_af);
        acc += af * attractor_force;
        float r2 = dot(pos, pos);
        if (r2 > 25.0f) {
            acc -= pos * min((r2 - 25.0f) * 0.08f, 12.0f);
        }
    }

    if (abs(vortex_strength) > 1e-4f) {
        float2 xz = pos.xz;
        float r = max(length(xz), 0.15f);
        float2 tang = float2(-xz.y, xz.x) / r;
        float2 pull = -xz / (r + 0.5f);
        float atten = 1.0f / (1.0f + 0.25f * r * r);
        acc.xz += (tang * vortex_strength + pull * abs(vortex_strength) * 0.28f) * atten;
    }

    return au2_sanitize_vec3(acc / max(mass, 0.25f));
}

float sample_linear_scene_depth(float2 uv) {
    float d_raw = au2_sanitize_scalar(g_depth_tex.SampleLevel(g_samp_linear, uv, 0.0f));
    if (depth_source_type == 1u) {
        // Mesh3D linear view-space depth in meters
        return (d_raw > 1e-4f && d_raw < 1000.0f) ? d_raw : 1.0e6f;
    } else if (depth_source_type == 2u) {
        // SmartFX normalized inverse depth (near = 1.0 .. far = 0.0), <= 1e-4 = invalid/background
        if (d_raw <= 1e-4f) return 1.0e6f;
        float z_near = max(cam_right_near.w, 1e-3f);
        float z_far  = max(cam_up_far.w, z_near + 1e-3f);
        return lerp(z_far, z_near, saturate(d_raw));
    }
    return 1.0e6f;
}

void respawn_particle(uint idx, inout GpuParticle pt) {
    uint2 key = uint2(seed ^ 0xB7E15163u, (step_index * 0x9E3779B9u) ^ seed);
    uint4 bits0 = sv_philox4x32_10(uint4(idx, step_index, seed, 0x55555555u), key);
    float4 r0 = float4(bits0 >> 8u) * (1.0f / 16777216.0f);
    float4 r1 = sv_philox_u01(uint4(idx, step_index + 1u, seed, 0x66666666u), key);

    float phi_r = r0.x * SV_TWO_PI;
    float z_r   = r0.y * 2.0f - 1.0f;
    float xy_r  = sqrt(max(1.0f - z_r * z_r, 0.0f));
    float3 rnd_dir = float3(xy_r * cos(phi_r), z_r, xy_r * sin(phi_r));
    float R = max(emit_radius, 0.05f);

    float3 pos = float3(0.0f, 0.0f, 0.0f);
    float3 vel = rnd_dir * init_speed * (0.4f + 0.8f * r0.w);
    float3 rgb = float3(1.0f, 1.0f, 1.0f);
    float  fl  = 1.0f;
    float  awt = 1.0f;

    if (emitter_shape == 0u) {
        pos = rnd_dir * (R * 0.06f * pow(max(r0.z, 1e-6f), 1.0f / 3.0f));
    } else if (emitter_shape == 1u) {
        pos = (float3(r0.x, r0.y, r0.z) * 2.0f - 1.0f) * R;
    } else if (emitter_shape == 2u) {
        pos = rnd_dir * R * (0.88f + 0.20f * r0.z);
    } else if (emitter_shape == 3u) {
        float ca = cos(phi_r);
        float sa = sin(phi_r);
        float ma = r0.z * SV_TWO_PI;
        float tr = R * 0.24f * sqrt(max(r0.w, 1e-6f));
        pos = float3((R + tr * cos(ma)) * ca, tr * sin(ma), (R + tr * cos(ma)) * sa);
        vel = (float3(-sa, 0.0f, ca) * 0.85f + rnd_dir * 0.3f) * init_speed;
    } else {
        uint active_cnt = min(g_emit_counter.Load(0u), kMaxEmitSamples);
        bool has_layer = (depth_params.y > 0.5f && depth_params.z > 0.5f);
        float2 chosen_uv = float2(r0.x, r0.y);
        if (active_cnt > 0u) {
            uint pick = bits0.x % active_cnt;
            LayerEmitSample samp = g_emit_samples[pick];
            float gw = max(depth_params.y, 1.0f);
            float gh = max(depth_params.z, 1.0f);
            chosen_uv = saturate(samp.uv + (float2(r0.z, r0.w) - 0.5f) / float2(gw, gh));
            float2 rg = sv_unpack_half2(samp.rg_h);
            float2 ba = sv_unpack_half2(samp.ba_h);
            rgb = max(float3(rg.x, rg.y, ba.x), 0.0f);
            awt = saturate(ba.y);
            fl  = 2.0f;
        } else if (has_layer) {
            rgb = float3(0.0f, 0.0f, 0.0f);
            awt = 0.0f;
            fl  = 0.0f;
        }
        float2 ndc = float2(chosen_uv.x * 2.0f - 1.0f, 1.0f - chosen_uv.y * 2.0f);
        float  tan_hf  = max(cam_fwd_fov.w, 0.1f);
        float  plane_h = max(cam_pos_dist.w, 0.5f) * tan_hf;
        float  plane_w = plane_h * max(aspect, 0.25f);
        float3 plane_c = cam_pos_dist.xyz + cam_fwd_fov.xyz * max(cam_pos_dist.w, 0.5f);
        pos = plane_c
            + cam_right_near.xyz * (ndc.x * plane_w)
            + cam_up_far.xyz     * (ndc.y * plane_h)
            + cam_fwd_fov.xyz    * ((r1.z - 0.5f) * min(R * 0.12f, 0.35f));
    }

    pt.pos       = au2_sanitize_vec3(pos);
    pt.vel       = au2_sanitize_vec3(vel);
    pt.age       = 0.0f;
    pt.life      = max(life_sec, 0.2f) * (0.65f + 0.70f * r1.y);
    pt.color_rgb = sv_quantize_f16_3(clamp(rgb, 0.0f, 65000.0f));
    pt.col_seed  = sv_quantize_f16(saturate(r1.x));
    pt.flags     = sv_quantize_f16(fl);
    pt.alpha_wt  = sv_quantize_f16(awt);
}

[numthreads(256, 1, 1)]
void csmain(uint3 dtid : SV_DispatchThreadID) {
    uint idx = dtid.x;
    if (idx >= particle_count) return;

    GpuParticle pt = g_particles[idx];
    float h = clamp(dt, 0.0f, 0.05f);

    if (h > 1e-6f) {
        pt.age += h;
        if (pt.age >= pt.life || !sv_isfinite1(pt.pos.x) || !sv_isfinite1(pt.pos.y) || !sv_isfinite1(pt.pos.z)) {
            respawn_particle(idx, pt);
        } else if (pt.flags >= 0.5f) {
            // Symplectic Velocity Verlet step
            float3 a0 = compute_accel(pt.pos, pt.mass);
            float3 p_next = pt.pos + pt.vel * h + (0.5f * h * h) * a0;
            float3 a1 = compute_accel(p_next, pt.mass);
            float3 v_next = pt.vel + (0.5f * h) * (a0 + a1);

            float damp = exp(-max(drag, 0.0f) * h);
            v_next *= damp;

            float v_len = length(v_next);
            if (v_len > 60.0f) {
                v_next *= (60.0f / v_len);
            }

            if (floor_enabled != 0u && p_next.y < floor_y) {
                p_next.y = floor_y;
                if (v_next.y < 0.0f) {
                    v_next.y = -v_next.y * saturate(restitution);
                    v_next.xz *= (0.72f + 0.25f * saturate(restitution));
                }
            }

            // 3D GPU Depth-Buffer Collision (consumes Mesh3D_GetLastDepthSRV / SmartFX_GetLastDepthSRV)
            if (depth_source_type != 0u && depth_params.w > 0.5f) {
                float4 clip = mul(float4(p_next, 1.0f), view_proj);
                if (clip.w > 0.05f) {
                    float2 ndc = clip.xy / clip.w;
                    float2 uv  = float2(ndc.x * 0.5f + 0.5f, 0.5f - ndc.y * 0.5f);
                    if (uv.x > 0.005f && uv.x < 0.995f && uv.y > 0.005f && uv.y < 0.995f) {
                        float scene_z = sample_linear_scene_depth(uv);
                        float prev_z  = dot(pt.pos - cam_pos_dist.xyz, cam_fwd_fov.xyz);
                        float next_z  = dot(p_next - cam_pos_dist.xyz, cam_fwd_fov.xyz);
                        float thick   = clamp(depth_params.x, 0.15f, 4.0f);

                        bool crossed  = (prev_z < scene_z) && (next_z >= scene_z) && (next_z <= scene_z + thick * 2.5f);
                        bool inside   = (next_z >= scene_z - 0.04f) && (next_z <= scene_z + thick);
                        if (scene_z < 500.0f && (crossed || inside)) {
                            float2 duv = float2(2.0f / max(src_w, 64.0f), 2.0f / max(src_h, 64.0f));
                            float zL = sample_linear_scene_depth(saturate(uv - float2(duv.x, 0.0f)));
                            float zR = sample_linear_scene_depth(saturate(uv + float2(duv.x, 0.0f)));
                            float zU = sample_linear_scene_depth(saturate(uv - float2(0.0f, duv.y)));
                            float zD = sample_linear_scene_depth(saturate(uv + float2(0.0f, duv.y)));
                            if (zL > 500.0f) zL = scene_z;
                            if (zR > 500.0f) zR = scene_z;
                            if (zU > 500.0f) zU = scene_z;
                            if (zD > 500.0f) zD = scene_z;

                            float px_world = max(scene_z, 0.25f) * (2.0f * max(cam_fwd_fov.w, 0.1f) / max(src_h, 64.0f)) * 2.0f;
                            float3 tx = cam_right_near.xyz * (2.0f * px_world) + cam_fwd_fov.xyz * clamp(zR - zL, -1.5f, 1.5f);
                            float3 ty = cam_up_far.xyz     * (2.0f * px_world) + cam_fwd_fov.xyz * clamp(zU - zD, -1.5f, 1.5f);
                            float3 nrm = cross(tx, ty);
                            float  nlen = length(nrm);
                            nrm = (nlen > 1e-5f) ? (nrm / nlen) : (-cam_fwd_fov.xyz);
                            if (dot(nrm, -cam_fwd_fov.xyz) < 0.0f) nrm = -nrm;

                            float vn = dot(v_next, nrm);
                            if (vn < 0.0f) {
                                v_next -= (1.0f + saturate(restitution)) * vn * nrm;
                                v_next *= (0.82f + 0.16f * saturate(restitution));
                            }
                            float pen = max(next_z - (scene_z - 0.05f), 0.0f);
                            p_next -= cam_fwd_fov.xyz * min(pen, thick * 2.5f);
                        }
                    }
                }
            }

            // Optional O(1) GPU Alpha/SDF Screen-Space Obstacle Collision
            if (use_obstacle != 0u && src_w > 1.0f && src_h > 1.0f) {
                float4 clip = mul(float4(p_next, 1.0f), view_proj);
                if (clip.w > 0.05f) {
                    float2 ndc = clip.xy / clip.w;
                    float2 uv  = float2(ndc.x * 0.5f + 0.5f, 0.5f - ndc.y * 0.5f);
                    if (uv.x > 0.01f && uv.x < 0.99f && uv.y > 0.01f && uv.y < 0.99f) {
                        float a_c = au2_sanitize_hdr(g_obstacle_tex.SampleLevel(g_samp_linear, uv, 0.0f)).a;
                        if (a_c > 0.35f) {
                            float2 duv = float2(2.0f / src_w, 2.0f / src_h);
                            float a_r = au2_sanitize_hdr(g_obstacle_tex.SampleLevel(g_samp_linear, uv + float2(duv.x, 0.0f), 0.0f)).a;
                            float a_l = au2_sanitize_hdr(g_obstacle_tex.SampleLevel(g_samp_linear, uv - float2(duv.x, 0.0f), 0.0f)).a;
                            float a_d = au2_sanitize_hdr(g_obstacle_tex.SampleLevel(g_samp_linear, uv + float2(0.0f, duv.y), 0.0f)).a;
                            float a_u = au2_sanitize_hdr(g_obstacle_tex.SampleLevel(g_samp_linear, uv - float2(0.0f, duv.y), 0.0f)).a;
                            float2 grad = float2(a_r - a_l, -(a_d - a_u));
                            float gl = length(grad);
                            float3 nrm;
                            if (gl > 1e-3f) {
                                float2 n2 = -grad / gl;
                                nrm = cam_right_near.xyz * n2.x + cam_up_far.xyz * n2.y;
                                float nlen = length(nrm);
                                nrm = (nlen > 1e-5f) ? (nrm / nlen) : cam_up_far.xyz;
                            } else {
                                float3 v_plane = v_next - cam_fwd_fov.xyz * dot(v_next, cam_fwd_fov.xyz);
                                float vplen = length(v_plane);
                                nrm = (vplen > 1e-4f) ? (-v_plane / vplen) : cam_up_far.xyz;
                            }
                            float vn = dot(v_next, nrm);
                            if (vn < 0.0f) {
                                v_next -= (1.0f + saturate(restitution)) * vn * nrm;
                            }
                            p_next += nrm * (0.04f + 0.06f * a_c);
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
    float depth = au2_sanitize_scalar(dot(pt.pos - cam_pos_dist.xyz, cam_fwd_fov.xyz));
    se.key = sv_depth_to_sort_key16(depth);
    se.idx = idx;
    g_sort_buf[idx] = se;
}

[numthreads(256, 1, 1)]
void cs_pt_snap_pack(uint3 dtid : SV_DispatchThreadID) {
    uint idx = dtid.x;
    if (idx >= particle_count) return;

    GpuParticle pt = g_particles[idx];
    PackedSnapParticle sp;
    sp.pos  = pt.pos;
    sp.age  = pt.age;
    sp.vel  = pt.vel;
    sp.life = pt.life;
    sp.meta_h = uint4(
        sv_pack_half2(pt.color_rgb.r, pt.color_rgb.g),
        sv_pack_half2(pt.color_rgb.b, pt.col_seed),
        sv_pack_half2(pt.size,        pt.mass),
        sv_pack_half2(pt.flags,       pt.alpha_wt)
    );
    g_snap_out[idx] = sp;
}

[numthreads(256, 1, 1)]
void cs_pt_snap_unpack(uint3 dtid : SV_DispatchThreadID) {
    uint idx = dtid.x;
    if (idx >= particle_count) return;

    PackedSnapParticle sp = g_snap_in[idx];
    float2 m0 = sv_unpack_half2(sp.meta_h.x);
    float2 m1 = sv_unpack_half2(sp.meta_h.y);
    float2 m2 = sv_unpack_half2(sp.meta_h.z);
    float2 m3 = sv_unpack_half2(sp.meta_h.w);

    GpuParticle pt;
    pt.pos       = sp.pos;
    pt.age       = sp.age;
    pt.vel       = sp.vel;
    pt.life      = sp.life;
    pt.color_rgb = float3(m0.x, m0.y, m1.x);
    pt.col_seed  = m1.y;
    pt.size      = m2.x;
    pt.mass      = m2.y;
    pt.flags     = m3.x;
    pt.alpha_wt  = m3.y;
    g_particles[idx] = pt;

    SortEntry se;
    float depth = au2_sanitize_scalar(dot(pt.pos - cam_pos_dist.xyz, cam_fwd_fov.xyz));
    se.key = sv_depth_to_sort_key16(depth);
    se.idx = idx;
    g_sort_buf[idx] = se;
}
