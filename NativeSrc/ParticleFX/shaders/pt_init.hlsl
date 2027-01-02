// ParticleFX.aux2 - GPU 1M-Particle Initializer & Live Input-Layer RGB Emission (cs_5_0)
//  - cs_layer_collect  : GPU active-pixel compaction (samples non-transparent input pixels w/ exact unpremul RGB)
//  - cs_emit_layer_rgb : Live 1M-particle RGB+Alpha layer emission (exact screen-to-world logo/character dissolve)
//  - csmain            : Procedural emitters (Point Burst, 3D Box, Fibonacci Sphere, Torus Ring) + Layer fallback

#include "vol_common.hlsli"

Texture2D<float4>                   g_src_tex       : register(t0);
StructuredBuffer<LayerEmitSample>   g_emit_samples  : register(t1);
ByteAddressBuffer                   g_emit_counter  : register(t2);
SamplerState                        g_samp_linear   : register(s0);

RWStructuredBuffer<GpuParticle>     g_particles     : register(u0);
RWStructuredBuffer<SortEntry>       g_sort_buf      : register(u1);
RWStructuredBuffer<LayerEmitSample> g_emit_out      : register(u2);
RWByteAddressBuffer                 g_emit_cnt_rw   : register(u3);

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

    float4 cam_pos_dist;   // xyz = cam_pos, w = cam_dist
    float4 cam_fwd_fov;    // xyz = cam_fwd, w = tan(fov * 0.5)
    float4 cam_right_grid; // xyz = cam_right, w = collect_grid_w
    float4 cam_up_grid;    // xyz = cam_up, w = collect_grid_h
};

static const uint kMaxEmitSamples = 262144u;

// One workgroup per row, one lane per column (both axes capped at 512).
// Pass 0 counts live samples by row. Pass 1 scans both dimensions in parallel.
// Row-major ranks make the Philox seed independent of hardware scheduling.
groupshared uint2 scan_rows[1024];
[numthreads(512, 1, 1)]
void cs_layer_collect(uint3 dtid : SV_DispatchThreadID) {
    uint gw = max((uint)(cam_right_grid.w + 0.5f), 1u);
    uint gh = max((uint)(cam_up_grid.w + 0.5f), 1u);
    uint x = dtid.x;
    uint y = dtid.y;
    float2 uv = (float2(dtid.xy) + 0.5f) / float2(gw, gh);
    float4 c = 0;
    if (x < gw) {
        uint2 px = min((uint2)(uv * float2(src_w, src_h)), uint2(src_w-1, src_h-1));
        c = au2_sanitize_hdr_color(g_src_tex.Load(int3(px, 0)));
        if (c.a <= 0.05f)
            c = au2_sanitize_hdr_color(g_src_tex.SampleLevel(g_samp_linear, uv, 0.0f));
    }

    // Word 0 is the public total. Words 1..512 hold the row counts.
    const bool emit = particle_count != 0;
    uint preceding = 0;
    if (emit && x < y) preceding = g_emit_cnt_rw.Load(4u * (1u + x));
    uint2 prefix = uint2(c.a > 0.05f ? 1u : 0u, preceding);
    uint base = 0;
    // Ping-pong storage avoids a read/write race between neighboring lanes.
    [unroll] for (uint d=1; d<512; d*=2) {
        scan_rows[base+x] = prefix;
        GroupMemoryBarrierWithGroupSync();
        if (x >= d) prefix += scan_rows[base+x-d];
        base ^= 512;
    }
    scan_rows[base+x] = prefix;
    GroupMemoryBarrierWithGroupSync();
    uint2 row = scan_rows[base+511];
    if (!emit) {
        if (x == 0) g_emit_cnt_rw.Store(4u*(1u+y),row.x);
        return;
    }
    if (x == 0 && y+1 == gh) g_emit_cnt_rw.Store(0, row.x+row.y);
    if (c.a <= 0.05f) return;
    uint slot = row.y + prefix.x - 1;
    float3 rgb = clamp(c.rgb / max(c.a, 1e-4f), 0.0f, 65000.0f);
    LayerEmitSample s;
    s.uv   = uv;
    s.rg_h = sv_pack_half2(rgb.r, rgb.g);
    s.ba_h = sv_pack_half2(rgb.b, c.a);
    g_emit_out[slot] = s;
}

[numthreads(256, 1, 1)]
void cs_emit_layer_rgb(uint3 dtid : SV_DispatchThreadID) {
    uint idx = dtid.x;
    if (idx >= particle_count) return;

    uint2 key = uint2(seed ^ 0xA511E9B3u, (seed * 0x27D4EB2Du) ^ 0x63D83595u);
    uint4 bits0 = sv_philox4x32_10(uint4(idx, 0u, seed, 0x11111111u), key);
    float4 r0 = float4(bits0 >> 8u) * (1.0f / 16777216.0f);
    float4 r1 = sv_philox_u01(uint4(idx, 1u, seed, 0x22222222u), key);

    float phi_r = r0.x * SV_TWO_PI;
    float z_r   = r0.y * 2.0f - 1.0f;
    float xy_r  = sqrt(max(1.0f - z_r * z_r, 0.0f));
    float3 rnd_dir = float3(xy_r * cos(phi_r), z_r, xy_r * sin(phi_r));

    uint active_cnt = min(g_emit_counter.Load(0u), kMaxEmitSamples);
    float R = max(emit_radius, 0.05f);
    float gw = max(cam_right_grid.w, 1.0f);
    float gh = max(cam_up_grid.w, 1.0f);

    float2 chosen_uv = float2(r0.x, r0.y);
    float3 chosen_rgb = float3(1.0f, 1.0f, 1.0f);
    float  chosen_a   = 1.0f;
    float  has_rgb    = 1.0f;

    bool has_layer = (src_w > 0u && src_h > 0u && cam_right_grid.w > 0.5f);
    if (active_cnt > 0u) {
        uint pick = bits0.x % active_cnt;
        LayerEmitSample samp = g_emit_samples[pick];
        float2 jitter = (float2(r0.z, r0.w) - 0.5f) / float2(gw, gh);
        chosen_uv = saturate(samp.uv + jitter);

        float2 rg = sv_unpack_half2(samp.rg_h);
        float2 ba = sv_unpack_half2(samp.ba_h);
        chosen_rgb = max(float3(rg.x, rg.y, ba.x), 0.0f);
        chosen_a   = saturate(ba.y);

        if (src_w > 0u && src_h > 0u) {
            float4 hi = au2_sanitize_hdr_color(g_src_tex.SampleLevel(g_samp_linear, chosen_uv, 0.0f));
            if (hi.a > 0.08f) {
                chosen_rgb = clamp(hi.rgb / max(hi.a, 1e-4f), 0.0f, 65000.0f);
                chosen_a   = saturate(hi.a);
            } else {
                chosen_uv = samp.uv;
            }
        }
        has_rgb = 2.0f;
    } else if (has_layer) {
        // Bound source layer is completely transparent: do not fabricate gradient particles.
        chosen_rgb = float3(0.0f, 0.0f, 0.0f);
        chosen_a   = 0.0f;
        has_rgb    = 0.0f;
    }

    // Project screen UV directly onto the camera focal plane (z_view = cam_dist) so logo/text aligns 1:1
    float2 ndc = float2(chosen_uv.x * 2.0f - 1.0f, 1.0f - chosen_uv.y * 2.0f);
    float  tan_hf = max(cam_fwd_fov.w, 0.1f);
    float  plane_h = max(cam_pos_dist.w, 0.5f) * tan_hf;
    float  plane_w = plane_h * max(aspect, 0.25f);
    float3 plane_center = cam_pos_dist.xyz + cam_fwd_fov.xyz * max(cam_pos_dist.w, 0.5f);
    float3 pos = plane_center
               + cam_right_grid.xyz * (ndc.x * plane_w)
               + cam_up_grid.xyz    * (ndc.y * plane_h)
               + cam_fwd_fov.xyz    * ((r1.z - 0.5f) * min(R * 0.12f, 0.35f));

    float3 vel = rnd_dir * init_speed * (0.35f + 0.65f * r0.w);
    float  life_i = max(life_sec, 0.2f) * (0.65f + 0.70f * r1.y);
    float  age_i  = saturate(stagger_age) * r1.z * life_i;

    GpuParticle pt;
    pt.pos       = au2_sanitize_vec3(pos);
    pt.age       = au2_sanitize_scalar(age_i);
    pt.vel       = au2_sanitize_vec3(vel);
    pt.life      = max(au2_sanitize_scalar(life_i), 0.1f);
    pt.color_rgb = sv_quantize_f16_3(clamp(chosen_rgb, 0.0f, 65000.0f));
    pt.col_seed  = sv_quantize_f16(saturate(r1.x));
    pt.size      = sv_quantize_f16(max(base_size * (0.55f + 0.90f * r1.w), 0.002f));
    pt.mass      = sv_quantize_f16(0.7f + 0.6f * r0.w);
    pt.flags     = sv_quantize_f16(has_rgb);
    pt.alpha_wt  = sv_quantize_f16(chosen_a);

    g_particles[idx] = pt;

    SortEntry se;
    float depth = dot(pt.pos - cam_pos_dist.xyz, cam_fwd_fov.xyz);
    se.key = sv_depth_to_sort_key16(depth);
    se.idx = idx;
    g_sort_buf[idx] = se;
}

[numthreads(256, 1, 1)]
void csmain(uint3 dtid : SV_DispatchThreadID) {
    uint idx = dtid.x;
    if (idx >= particle_count) return;

    uint2 key = uint2(seed ^ 0xA511E9B3u, (seed * 0x27D4EB2Du) ^ 0x63D83595u);
    float4 r0 = sv_philox_u01(uint4(idx, 0u, seed, 0x11111111u), key);
    float4 r1 = sv_philox_u01(uint4(idx, 1u, seed, 0x22222222u), key);

    float3 pos = float3(0.0f, 0.0f, 0.0f);
    float3 vel = float3(0.0f, 0.0f, 0.0f);
    float  col_seed = r1.x;

    float phi_r = r0.x * SV_TWO_PI;
    float z_r   = r0.y * 2.0f - 1.0f;
    float xy_r  = sqrt(max(1.0f - z_r * z_r, 0.0f));
    float3 rnd_dir = float3(xy_r * cos(phi_r), z_r, xy_r * sin(phi_r));

    float R = max(emit_radius, 0.05f);

    if (emitter_shape == 0u) {
        float rad = R * 0.06f * pow(max(r0.z, 1e-6f), 1.0f / 3.0f);
        pos = rnd_dir * rad;
        vel = rnd_dir * init_speed * (0.4f + 0.9f * r0.w);
    } else if (emitter_shape == 1u) {
        pos = (float3(r0.x, r0.y, r0.z) * 2.0f - 1.0f) * R;
        vel = rnd_dir * init_speed * (0.3f + 0.7f * r0.w);
    } else if (emitter_shape == 2u) {
        float n_f = max((float)particle_count, 1.0f);
        float fi  = ((float)idx + 0.5f) / n_f;
        float y   = 1.0f - 2.0f * fi;
        float rr  = sqrt(max(1.0f - y * y, 0.0f));
        float golden = 2.39996322972865332f;
        float theta = golden * (float)idx + (r0.x - 0.5f) * 0.02f;
        float3 nrm = float3(cos(theta) * rr, y, sin(theta) * rr);
        float shell_r = R * (0.85f + 0.25f * r0.z);
        pos = nrm * shell_r;
        vel = nrm * init_speed * (0.5f + 0.6f * r0.w);
    } else {
        float major_ang = r0.x * SV_TWO_PI;
        float minor_ang = r0.y * SV_TWO_PI;
        float tube_r    = R * 0.24f * sqrt(max(r0.z, 1e-6f));
        float ca = cos(major_ang);
        float sa = sin(major_ang);
        float cm = cos(minor_ang);
        float sm = sin(minor_ang);
        float ring_r = R + tube_r * cm;
        pos = float3(ring_r * ca, tube_r * sm, ring_r * sa);
        float3 tangent = float3(-sa, 0.0f, ca);
        vel = (tangent * 0.85f + rnd_dir * 0.35f) * init_speed * (0.5f + 0.7f * r0.w);
    }

    float life_i = max(life_sec, 0.2f) * (0.65f + 0.70f * r1.y);
    float age_i  = saturate(stagger_age) * r1.z * life_i;

    GpuParticle pt;
    pt.pos       = au2_sanitize_vec3(pos);
    pt.age       = au2_sanitize_scalar(age_i);
    pt.vel       = au2_sanitize_vec3(vel);
    pt.life      = max(au2_sanitize_scalar(life_i), 0.1f);
    pt.color_rgb = float3(1.0f, 1.0f, 1.0f);
    pt.col_seed  = sv_quantize_f16(saturate(col_seed));
    pt.size      = sv_quantize_f16(max(base_size * (0.55f + 0.90f * r1.w), 0.002f));
    pt.mass      = sv_quantize_f16(0.7f + 0.6f * r0.w);
    pt.flags     = 1.0f;
    pt.alpha_wt  = 1.0f;

    g_particles[idx] = pt;

    SortEntry se;
    float depth = dot(pt.pos - cam_pos_dist.xyz, cam_fwd_fov.xyz);
    se.key = sv_depth_to_sort_key16(depth);
    se.idx = idx;
    g_sort_buf[idx] = se;
}
