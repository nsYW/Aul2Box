// ParticleFX.aux2 - Half-Res Bilateral-Upsampled 3D Volumetric Nubis Clouds (cs_5_0)
//  - cs_vol_clouds_half     : Half-resolution Nubis Perlin-Worley raymarch + dual-lobe HG + Beer-Powder + optical depth
//  - cs_vol_clouds_upsample : Full-resolution analytical sky + depth/opacity-aware joint bilateral upsample + AgX HDR

#include "vol_common.hlsli"

Texture2D<float4>   g_src_tex        : register(t0);
Texture3D<float>    g_stbn_tex       : register(t1);
Texture2D<float4>   g_half_cloud_tex : register(t2);
Texture2D<float>    g_half_depth_tex : register(t3);
SamplerState        g_samp_linear    : register(s0);

RWTexture2D<float4> g_dst_tex        : register(u0);
RWTexture2D<float>  g_half_depth_uav : register(u1);

Texture2D<float> g_scene_depth : register(t4);
cbuffer CBVolClouds : register(b0) {
    uint  width;
    uint  height;
    uint  march_steps;
    uint  tonemap_mode;

    float coverage;
    float density_scale;
    float cloud_bottom;
    float cloud_top;

    float silver_lining;
    float wind_speed;
    float sim_time;
    float exposure_ev;

    float4 sun_dir_intensity;
    float4 sun_color_comp;
    float4 sky_color_frame;
    uint4  stbn_params; // x = has_stbn, y = frame_idx, z = half_w, w = half_h
    uint  source_mode;
    uint  depth_kind;
    float depth_near;
    float depth_far;
};
#include "volume_input.hlsli"


float sample_cloud_density(float3 p, float height_frac) {
    float3 wind = float3(sim_time * wind_speed * 0.14f, 0.0f, sim_time * wind_speed * 0.06f);
    float3 q = p * 0.0012f + wind;

    float p0 = sv_opensimplex2s_grad(q).x * 0.5f + 0.5f;
    float p1 = sv_opensimplex2s_grad(q * 2.03f + float3(7.1f, 3.7f, 5.3f)).x * 0.5f + 0.5f;
    float perlin_fbm = saturate(p0 * 0.68f + p1 * 0.32f);

    float w0 = sv_worley3d(q * 1.85f);
    float w1 = sv_worley3d(q * 3.90f + float3(2.3f, 1.7f, 4.1f));
    float worley_fbm = w0 * 0.65f + w1 * 0.35f;

    float base_shape = sv_remap(perlin_fbm, 1.0f - worley_fbm * 0.65f, 1.0f, 0.0f, 1.0f);

    float h_grad = smoothstep(0.0f, 0.16f, height_frac) * (1.0f - smoothstep(0.68f, 1.0f, height_frac));
    base_shape *= h_grad;

    float cov_thresh = clamp(1.0f - coverage, 0.05f, 0.95f);
    float d = sv_remap(base_shape, cov_thresh, 1.0f, 0.0f, 1.0f);
    d = max(d, 0.0f);
    if (d <= 0.001f) return 0.0f;

    float detail = sv_worley3d(q * 7.2f - wind * 0.4f);
    float erode = (1.0f - detail) * 0.32f * (1.0f - d * 0.65f);
    d = max(d - erode, 0.0f);

    return d * density_scale;
}

float sample_cloud_light(float3 p, float height_frac) {
    float3 wind = float3(sim_time * wind_speed * 0.14f, 0.0f, sim_time * wind_speed * 0.06f);
    float3 q = p * 0.0012f + wind;
    float p0 = sv_opensimplex2s_grad(q).x * 0.5f + 0.5f;
    float w0 = sv_worley3d(q * 1.85f);
    float base_shape = sv_remap(p0, 1.0f - w0 * 0.60f, 1.0f, 0.0f, 1.0f);
    float h_grad = smoothstep(0.0f, 0.16f, height_frac) * (1.0f - smoothstep(0.68f, 1.0f, height_frac));
    float cov_thresh = clamp(1.0f - coverage, 0.05f, 0.95f);
    float d = max(sv_remap(base_shape * h_grad, cov_thresh, 1.0f, 0.0f, 1.0f), 0.0f);
    return d * density_scale;
}

float3 eval_sky(float3 rd, float3 sun_dir, float3 sun_col, float3 sky_zenith, float sun_int) {
    float up = saturate(rd.y);
    float3 horizon = lerp(sky_zenith * 1.45f + float3(0.22f, 0.25f, 0.30f), sun_col * 0.55f + float3(0.35f, 0.38f, 0.44f), 0.45f);
    float3 sky = lerp(horizon, sky_zenith, pow(max(up, 1e-4f), 0.55f));
    if (rd.y < 0.0f) {
        sky = lerp(horizon, sky_zenith * 0.18f + float3(0.05f, 0.06f, 0.08f), saturate(-rd.y * 3.0f));
    }
    float cos_s = max(dot(rd, sun_dir), 0.0f);
    float mie_halo = pow(cos_s, 8.0f) * 0.42f + pow(cos_s, 64.0f) * 1.4f;
    float sun_disc = smoothstep(0.9985f, 0.9996f, cos_s) * 12.0f;
    sky += sun_col * (mie_halo + sun_disc) * max(sun_int, 0.0f) * 0.35f;
    return max(sky, 0.0f);
}

float3 compute_cloud_ray_dir(float2 uv, float aspect) {
    float2 ndc = float2(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f);
    float3 cam_fwd = normalize(float3(0.0f, 0.22f, 1.0f));
    float3 cam_right = normalize(cross(float3(0.0f, 1.0f, 0.0f), cam_fwd));
    float3 cam_up = cross(cam_fwd, cam_right);
    float  tan_half_fov = 0.58f;
    return normalize(cam_fwd + cam_right * (ndc.x * aspect * tan_half_fov) + cam_up * (ndc.y * tan_half_fov));
}

float3 compute_effective_cloud_ray(float3 rd, uint src_mode) {
    if (src_mode != 0u) {
        return normalize(float3(rd.x, rd.y * 0.35f + 0.6f, rd.z));
    }
    return rd;
}

float compute_cloud_bottom_t(float3 rd_cloud, float y_bot) {
    if (rd_cloud.y <= 0.015f) return 1.0e9f;
    return clamp(y_bot / rd_cloud.y, 0.0f, 18000.0f);
}

[numthreads(8, 8, 1)]
void cs_vol_clouds_half(uint3 dtid : SV_DispatchThreadID) {
    uint hw = max(stbn_params.z, 1u);
    uint hh = max(stbn_params.w, 1u);
    if (dtid.x >= hw || dtid.y >= hh) return;

    float2 uv = (float2(dtid.xy) + 0.5f) / float2((float)hw, (float)hh);
    float aspect = (float)width / max((float)height, 1.0f);
    float3 cam_pos = float3(0.0f, 0.0f, 0.0f);
    float3 rd = compute_cloud_ray_dir(uv, aspect);

    float3 sun_dir = normalize(sun_dir_intensity.xyz);
    float  sun_int = max(sun_dir_intensity.w, 0.0f);
    float3 sun_col = max(sun_color_comp.rgb, 0.0f);
    float3 sky_col = max(sky_color_frame.rgb, 0.0f);
    float  cos_theta = dot(rd, sun_dir);

    float g_fwd  = lerp(0.55f, 0.86f, saturate(silver_lining));
    float g_back = -0.25f;
    float phase_primary = lerp(sv_hg_phase(cos_theta, g_back), sv_hg_phase(cos_theta, g_fwd), 0.78f);
    float phase_ms      = lerp(SV_INV_PI * 0.25f, sv_hg_phase(cos_theta, g_fwd * 0.45f), 0.55f);

    float y_bot = max(cloud_bottom, 80.0f);
    float y_top = max(cloud_top, y_bot + 120.0f);
    float slab_h = y_top - y_bot;

    float3 scattered_light = float3(0.0f, 0.0f, 0.0f);
    float  transmittance   = 1.0f;
    float  depth_acc       = 0.0f;
    float  depth_w         = 0.0f;

    float scene_z = volume_depth(g_scene_depth, depth_kind, uv, depth_near, depth_far);
    float4 driver = float4(1, 1, 1, 1);
    if (source_mode != 0u) {
        driver = volume_input(g_src_tex.SampleLevel(g_samp_linear, uv, 0), source_mode);
    }
    rd = compute_effective_cloud_ray(rd, source_mode);
    if (rd.y > 0.015f && driver.a > 0) {
        float t0 = compute_cloud_bottom_t(rd, y_bot - cam_pos.y);
        float t1 = (y_top - cam_pos.y) / rd.y;
        t1 = clamp(t1, t0, 22000.0f);

        uint steps = clamp(march_steps, 16u, 96u);
        // Cloud altitude is in metres, the scene uses one model unit per kilometre.
        t1 = min(t1, scene_z * 1000.0f / max(rd.z, 0.001f));
        float march_len = t1 - t0;
        if (march_len > 1.0f) {
            float dt = march_len / (float)steps;
            float jitter = au2_stbn_or_ign(g_stbn_tex, stbn_params.x, dtid.xy, stbn_params.y);
            float t = t0 + dt * jitter;

            [loop]
            for (uint s = 0u; s < steps; ++s) {
                if (transmittance < 0.015f) break;

                float3 p = cam_pos + rd * t;
                float h_frac = saturate((p.y - y_bot) / slab_h);
                float dens = sample_cloud_density(p, h_frac);
                if (source_mode!=0u)
                    dens=(dens+0.18*density_scale*coverage*h_frac*(1-h_frac))*driver.a;

                if (dens > 0.001f) {
                    float sun_od = 0.0f;
                    float lstep = slab_h * 0.095f;
                    [loop]
                    for (uint ls = 0u; ls < 5u; ++ls) {
                        float d_l = lstep * ((float)ls + 0.5f) * (1.0f + 0.35f * (float)ls);
                        float3 lp = p + sun_dir * d_l;
                        float lh = saturate((lp.y - y_bot) / slab_h);
                        sun_od += sample_cloud_light(lp, lh) * lstep * 0.0105f;
                    }

                    float beer   = exp(-sun_od);
                    float powder = 1.0f - exp(-2.0f * sun_od);
                    float energy_1 = beer * lerp(1.0f, 1.85f * powder, 0.55f) * phase_primary;
                    float energy_2 = exp(-sun_od * 0.32f) * 0.42f * phase_ms;
                    float sun_scatter = (energy_1 + energy_2) * (1.0f + silver_lining * 1.4f * pow(max(cos_theta, 0.0f), 6.0f));

                    float3 amb = lerp(sky_col * 0.28f + float3(0.06f, 0.08f, 0.12f), sky_col * 0.95f + float3(0.28f, 0.32f, 0.38f), h_frac);
                    float3 radiance = sun_col * sun_int * sun_scatter * 2.2f + amb * (0.45f + 0.55f * beer);

                    float sigma_t = dens * 0.0042f;
                    float step_tr = exp(-sigma_t * dt);
                    float contrib = transmittance * (1.0f - step_tr);
                    float3 step_int = radiance * (1.0f - step_tr);

                    scattered_light += transmittance * step_int;
                    depth_acc       += contrib * saturate(t / 22000.0f);
                    depth_w         += contrib;
                    transmittance   *= step_tr;
                }
                t += dt;
            }
        }
    }

    float cloud_alpha  = saturate(1.0f - transmittance);
    float horizon_fade = smoothstep(0.015f, 0.14f, rd.y);
    scattered_light   *= horizon_fade;
    cloud_alpha       *= horizon_fade;
    float mean_depth   = (depth_w > 1e-4f) ? saturate(depth_acc / depth_w) : 1.0f;

    g_dst_tex[dtid.xy]        = au2_sanitize_hdr_color(float4(scattered_light*driver.rgb, cloud_alpha));
    g_half_depth_uav[dtid.xy] = au2_sanitize_scalar(mean_depth);
}

[numthreads(8, 8, 1)]
void cs_vol_clouds_upsample(uint3 dtid : SV_DispatchThreadID) {
    if (dtid.x >= width || dtid.y >= height) return;

    uint hw = max(stbn_params.z, 1u);
    uint hh = max(stbn_params.w, 1u);
    int  max_hx = (int)hw - 1;
    int  max_hy = (int)hh - 1;

    float2 uv = (float2(dtid.xy) + 0.5f) / float2((float)width, (float)height);
    float  aspect = (float)width / max((float)height, 1.0f);
    float3 rd = compute_cloud_ray_dir(uv, aspect);

    float3 sun_dir = normalize(sun_dir_intensity.xyz);
    float  sun_int = max(sun_dir_intensity.w, 0.0f);
    float3 sun_col = max(sun_color_comp.rgb, 0.0f);
    float3 sky_col = max(sky_color_frame.rgb, 0.0f);
    float3 bg_sky  = eval_sky(rd, sun_dir, sun_col, sky_col, sun_int);

    // Depth- & opacity-aware 3x3 Joint Bilateral Upsample of half-res cloud layer
    float2 hf_pos = uv * float2((float)hw, (float)hh) - 0.5f;
    int2   base_i = int2(round(hf_pos));
    int2   c_idx  = clamp(base_i, int2(0, 0), int2(max_hx, max_hy));

    float4 c_ref  = au2_sanitize_hdr_color(g_half_cloud_tex.Load(int3(c_idx, 0)));
    float  d_ref  = saturate(au2_sanitize_scalar(g_half_depth_tex.Load(int3(c_idx, 0))));

    float4 cloud_acc = float4(0.0f, 0.0f, 0.0f, 0.0f);
    float  w_acc     = 0.0f;

    [unroll]
    for (int dy = -1; dy <= 1; ++dy) {
        [unroll]
        for (int dx = -1; dx <= 1; ++dx) {
            int2 sp = clamp(base_i + int2(dx, dy), int2(0, 0), int2(max_hx, max_hy));
            float2 dp = float2(sp) - hf_pos;
            float  r2 = dot(dp, dp);

            float4 cs = au2_sanitize_hdr_color(g_half_cloud_tex.Load(int3(sp, 0)));
            float  ds = saturate(au2_sanitize_scalar(g_half_depth_tex.Load(int3(sp, 0))));

            float dd = ds - d_ref;
            float da = cs.a - c_ref.a;
            float w  = exp(-r2 * 1.15f - dd * dd * 20.0f - da * da * 5.0f);
            cloud_acc += cs * w;
            w_acc     += w;
        }
    }

    float4 cloud = (w_acc > 1e-5f) ? (cloud_acc / w_acc) : c_ref;
    float3 scattered_light = max(cloud.rgb, 0.0f);
    float  cloud_alpha     = saturate(cloud.a);
    // Recheck silhouettes at full resolution using the exact same ray and cloud-bottom intersection as half-res.
    float3 rd_cloud = compute_effective_cloud_ray(rd, source_mode);
    float  y_bot    = max(cloud_bottom, 80.0f);
    float  scene_z  = volume_depth(g_scene_depth, depth_kind, uv, depth_near, depth_far);
    float  coverage_limit = 1.0f;
    if (source_mode != 0u) coverage_limit = volume_input(g_src_tex.Load(int3(dtid.xy, 0)), source_mode).a;
    if (depth_kind != 0u) {
        float t_bot   = compute_cloud_bottom_t(rd_cloud, y_bot);
        float t_scene = scene_z * 1000.0f / max(rd_cloud.z, 0.001f);
        if (rd_cloud.y <= 0.015f || t_scene <= t_bot) {
            coverage_limit = 0.0f;
        }
    }
    scattered_light *= coverage_limit;
    cloud_alpha     *= coverage_limit;
    float  transmittance   = 1.0f - cloud_alpha;

    float3 out_rgb;
    float  out_a;
    if (sun_color_comp.w > 0.5f) {
        float4 src = au2_sanitize_hdr(g_src_tex.Load(int3(dtid.xy, 0)));
        out_rgb = scattered_light + src.rgb * transmittance;
        out_a   = saturate(cloud_alpha + src.a * transmittance);
    } else {
        bool sky = source_mode == 0u && (depth_kind == 0u || scene_z > 200.0f);
        out_rgb = scattered_light + (sky ? bg_sky * transmittance : 0);
        out_a   = sky ? 1.0f : cloud_alpha;
    }

    out_rgb *= exp2(clamp(exposure_ev, -8.0f, 8.0f));
    out_rgb = sv_agx_tonemap_premul(out_rgb, out_a, tonemap_mode);
    g_dst_tex[dtid.xy] = au2_sanitize_hdr_color(float4(out_rgb, out_a));
}
