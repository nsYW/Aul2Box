#include "vol_common.hlsli"

Texture2D<float4>   g_src_tex  : register(t0);
Texture3D<float>    g_stbn_tex : register(t1);
RWTexture2D<float4> g_dst_tex  : register(u0);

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
    uint4  stbn_params; // x = has_stbn, y = frame_idx
};

float sample_cloud_density(float3 p, float height_frac) {
    float3 wind = float3(sim_time * wind_speed * 0.14, 0.0, sim_time * wind_speed * 0.06);
    float3 q = p * 0.0012 + wind;

    float p0 = sv_opensimplex2s_grad(q).x * 0.5 + 0.5;
    float p1 = sv_opensimplex2s_grad(q * 2.03 + float3(7.1, 3.7, 5.3)).x * 0.5 + 0.5;
    float perlin_fbm = saturate(p0 * 0.68 + p1 * 0.32);

    float w0 = sv_worley3d(q * 1.85);
    float w1 = sv_worley3d(q * 3.90 + float3(2.3, 1.7, 4.1));
    float worley_fbm = w0 * 0.65 + w1 * 0.35;

    float base_shape = sv_remap(perlin_fbm, 1.0 - worley_fbm * 0.65, 1.0, 0.0, 1.0);

    float h_grad = smoothstep(0.0, 0.16, height_frac) * (1.0 - smoothstep(0.68, 1.0, height_frac));
    base_shape *= h_grad;

    float cov_thresh = clamp(1.0 - coverage, 0.05, 0.95);
    float d = sv_remap(base_shape, cov_thresh, 1.0, 0.0, 1.0);
    d = max(d, 0.0);
    if (d <= 0.001) return 0.0;

    float detail = sv_worley3d(q * 7.2 - wind * 0.4);
    float erode = (1.0 - detail) * 0.32 * (1.0 - d * 0.65);
    d = max(d - erode, 0.0);

    return d * density_scale;
}

float sample_cloud_light(float3 p, float height_frac) {
    float3 wind = float3(sim_time * wind_speed * 0.14, 0.0, sim_time * wind_speed * 0.06);
    float3 q = p * 0.0012 + wind;
    float p0 = sv_opensimplex2s_grad(q).x * 0.5 + 0.5;
    float w0 = sv_worley3d(q * 1.85);
    float base_shape = sv_remap(p0, 1.0 - w0 * 0.60, 1.0, 0.0, 1.0);
    float h_grad = smoothstep(0.0, 0.16, height_frac) * (1.0 - smoothstep(0.68, 1.0, height_frac));
    float cov_thresh = clamp(1.0 - coverage, 0.05, 0.95);
    float d = max(sv_remap(base_shape * h_grad, cov_thresh, 1.0, 0.0, 1.0), 0.0);
    return d * density_scale;
}

float3 eval_sky(float3 rd, float3 sun_dir, float3 sun_col, float3 sky_zenith, float sun_int) {
    float up = saturate(rd.y);
    float3 horizon = lerp(sky_zenith * 1.45 + float3(0.22, 0.25, 0.30), sun_col * 0.55 + float3(0.35, 0.38, 0.44), 0.45);
    float3 sky = lerp(horizon, sky_zenith, pow(max(up, 1e-4), 0.55));
    if (rd.y < 0.0) {
        sky = lerp(horizon, sky_zenith * 0.18 + float3(0.05, 0.06, 0.08), saturate(-rd.y * 3.0));
    }
    float cos_s = max(dot(rd, sun_dir), 0.0);
    float mie_halo = pow(cos_s, 8.0) * 0.42 + pow(cos_s, 64.0) * 1.4;
    float sun_disc = smoothstep(0.9985, 0.9996, cos_s) * 12.0;
    sky += sun_col * (mie_halo + sun_disc) * max(sun_int, 0.0) * 0.35;
    return max(sky, 0.0);
}

[numthreads(8, 8, 1)]
void csmain(uint3 dtid : SV_DispatchThreadID) {
    if (dtid.x >= width || dtid.y >= height) return;

    float2 uv = (float2(dtid.xy) + 0.5) / float2((float)width, (float)height);
    float aspect = (float)width / max((float)height, 1.0);

    float2 ndc = float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
    float3 cam_pos = float3(0.0, 0.0, 0.0);
    float3 cam_fwd = normalize(float3(0.0, 0.22, 1.0));
    float3 cam_right = normalize(cross(float3(0.0, 1.0, 0.0), cam_fwd));
    float3 cam_up = cross(cam_fwd, cam_right);
    float  tan_half_fov = 0.58;
    float3 rd = normalize(cam_fwd + cam_right * (ndc.x * aspect * tan_half_fov) + cam_up * (ndc.y * tan_half_fov));

    float3 sun_dir = normalize(sun_dir_intensity.xyz);
    float  sun_int = max(sun_dir_intensity.w, 0.0);
    float3 sun_col = max(sun_color_comp.rgb, 0.0);
    float3 sky_col = max(sky_color_frame.rgb, 0.0);

    float3 bg_sky = eval_sky(rd, sun_dir, sun_col, sky_col, sun_int);
    float  cos_theta = dot(rd, sun_dir);

    float g_fwd  = lerp(0.55, 0.86, saturate(silver_lining));
    float g_back = -0.25;
    float phase_primary = lerp(sv_hg_phase(cos_theta, g_back), sv_hg_phase(cos_theta, g_fwd), 0.78);
    float phase_ms      = lerp(SV_INV_PI * 0.25, sv_hg_phase(cos_theta, g_fwd * 0.45), 0.55);

    float y_bot = max(cloud_bottom, 80.0);
    float y_top = max(cloud_top, y_bot + 120.0);
    float slab_h = y_top - y_bot;

    float3 scattered_light = float3(0.0, 0.0, 0.0);
    float  transmittance   = 1.0;

    if (rd.y > 0.015) {
        float t0 = (y_bot - cam_pos.y) / rd.y;
        float t1 = (y_top - cam_pos.y) / rd.y;
        t0 = clamp(t0, 0.0, 18000.0);
        t1 = clamp(t1, t0, 22000.0);

        uint steps = clamp(march_steps, 16u, 96u);
        float march_len = t1 - t0;
        if (march_len > 1.0) {
            float dt = march_len / (float)steps;
            float jitter = au2_stbn_or_ign(g_stbn_tex, stbn_params.x, dtid.xy, stbn_params.y);
            float t = t0 + dt * jitter;

            [loop]
            for (uint s = 0u; s < steps; ++s) {
                if (transmittance < 0.015) break;

                float3 p = cam_pos + rd * t;
                float h_frac = saturate((p.y - y_bot) / slab_h);
                float dens = sample_cloud_density(p, h_frac);

                if (dens > 0.001) {
                    float sun_od = 0.0;
                    float lstep = slab_h * 0.095;
                    [loop]
                    for (uint ls = 0u; ls < 5u; ++ls) {
                        float d_l = lstep * ((float)ls + 0.5) * (1.0 + 0.35 * (float)ls);
                        float3 lp = p + sun_dir * d_l;
                        float lh = saturate((lp.y - y_bot) / slab_h);
                        sun_od += sample_cloud_light(lp, lh) * lstep * 0.0105;
                    }

                    float beer   = exp(-sun_od);
                    float powder = 1.0 - exp(-2.0 * sun_od);
                    float energy_1 = beer * lerp(1.0, 1.85 * powder, 0.55) * phase_primary;
                    float energy_2 = exp(-sun_od * 0.32) * 0.42 * phase_ms;
                    float sun_scatter = (energy_1 + energy_2) * (1.0 + silver_lining * 1.4 * pow(max(cos_theta, 0.0), 6.0));

                    float3 amb = lerp(sky_col * 0.28 + float3(0.06, 0.08, 0.12), sky_col * 0.95 + float3(0.28, 0.32, 0.38), h_frac);
                    float3 radiance = sun_col * sun_int * sun_scatter * 2.2 + amb * (0.45 + 0.55 * beer);

                    float sigma_t = dens * 0.0042;
                    float step_tr = exp(-sigma_t * dt);
                    float3 step_int = radiance * (1.0 - step_tr);

                    scattered_light += transmittance * step_int;
                    transmittance   *= step_tr;
                }
                t += dt;
            }
        }
    }

    float cloud_alpha = saturate(1.0 - transmittance);
    float horizon_fade = smoothstep(0.015, 0.14, rd.y);
    scattered_light *= horizon_fade;
    cloud_alpha     *= horizon_fade;
    transmittance    = 1.0 - cloud_alpha;

    float3 out_rgb;
    float  out_a;
    if (sun_color_comp.w > 0.5) {
        float4 src = au2_sanitize_hdr(g_src_tex.Load(int3(dtid.xy, 0)));
        out_rgb = scattered_light + src.rgb * transmittance;
        out_a   = saturate(cloud_alpha + src.a * transmittance);
    } else {
        out_rgb = scattered_light + bg_sky * transmittance;
        out_a   = 1.0;
    }

    out_rgb *= exp2(clamp(exposure_ev, -8.0, 8.0));
    out_rgb = sv_agx_tonemap_premul(out_rgb, out_a, tonemap_mode);
    g_dst_tex[dtid.xy] = au2_sanitize_hdr_color(float4(out_rgb, out_a));
}
