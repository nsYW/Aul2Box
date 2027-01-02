// True 3D Hardware Volumetric Light & Depth-Sorted 3D Gizmo Pixel Shader (SM 5.0)
// Renders Point (kind=0), Directional (kind=1), and Spot (kind=2) lights in true
// 3D perspective using AviUtl2's camera basis, outputting straight sRGB RGBA8.

cbuffer CBLight3D : register(b0) {
    float4 light_pos_kind;    // xyz = light position, w = kind (0=Point, 1=Directional, 2=Spot)
    float4 light_dir_len;     // xyz = unit direction (L -> T), w = beam length
    float4 light_right_cone;  // xyz = unit basis B perp to dir, w = half_cone_rad
    float4 light_up_range;    // xyz = unit basis V perp to dir, w = range
    float4 color_intensity;   // xyz = linear RGB color, w = intensity
    float4 cam_pos_tan;       // xyz = camera position, w = tan(fov_rad * 0.5)
    float4 cam_fwd_aspect;    // xyz = unit camera forward, w = aspect (width / height)
    float4 cam_right_px;      // xyz = unit camera right, w = 2 * tan_half / height
    float4 cam_up_flags;      // xyz = unit camera up, w = flags (bit0=gizmo, bit1=volumetric)
    float4 target_pos_rad;    // xyz = target position, w = orb / disc / lamp radius
};

struct VSOut {
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};

static const float kPi = 3.14159265359;

float3 linear_to_srgb(float3 c) {
    c = saturate(c);
    float3 lo = c * 12.92;
    float3 hi = 1.055 * pow(max(c, 1e-6), 1.0 / 2.4) - 0.055;
    return lerp(lo, hi, step(0.0031308, c));
}

// Smooth 3D volumetric atmospheric dust turbulence (deterministic, zero banding)
float dust_density_3d(float3 q) {
    float3 p = q * 4.5;
    float n1 = sin(p.x * 1.13 + sin(p.y * 1.37 + p.z * 0.89))
             * cos(p.y * 1.07 + cos(p.z * 1.29 - p.x * 0.91));
    float n2 = sin(p.z * 2.31 - p.x * 1.73 + cos(p.y * 2.11)) * 0.5;
    return saturate(0.76 + 0.24 * (n1 * 0.7 + n2 * 0.5));
}

// Ray-sphere intersection: returns true if hit with t1 > 0, sets t0 >= 0, t1 > t0
bool intersect_sphere(float3 ro, float3 rd, float3 c, float r, out float t0, out float t1) {
    float3 oc = ro - c;
    float b = dot(oc, rd);
    float cc = dot(oc, oc) - r * r;
    float disc = b * b - cc;
    if (disc <= 0.0) {
        t0 = 0.0;
        t1 = 0.0;
        return false;
    }
    float s = sqrt(disc);
    t0 = max(0.0, -b - s);
    t1 = -b + s;
    return (t1 > t0);
}

// Closest 3D distance between ray (ro + t*rd, t>=0) and segment [a, b]
float ray_segment_dist(float3 ro, float3 rd, float3 a, float3 b, out float t_hit, out float u_seg) {
    float3 e = b - a;
    float3 r = ro - a;
    float eb = dot(rd, e);
    float ee = dot(e, e);
    float dr = dot(rd, r);
    float er = dot(e, r);
    float denom = max(ee - eb * eb, 0.0);
    float u = (denom > 1e-8) ? saturate((er - eb * dr) / denom) : 0.0;
    float t = max(0.0, eb * u - dr);
    u = (ee > 1e-8) ? saturate((eb * t + er) / ee) : 0.0;
    t = max(0.0, eb * u - dr);
    t_hit = t;
    u_seg = u;
    return length((ro + rd * t) - (a + e * u));
}

// Anti-aliased 3D glowing wire segment with depth return
float eval_segment_3d(float3 ro, float3 rd, float3 a, float3 b, float px_scale, float width_px, out float t_hit) {
    float u_seg = 0.0;
    float dist = ray_segment_dist(ro, rd, a, b, t_hit, u_seg);
    if (t_hit <= 1e-4) return 0.0;
    float hw = max(1e-4, t_hit * px_scale * width_px);
    return smoothstep(hw * 1.65, hw * 0.25, dist);
}

// Anti-aliased true 3D circle ring in plane (center, normal) — works cleanly even edge-on
float eval_ring_3d(float3 ro, float3 rd, float3 center, float3 nrm, float radius, float px_scale, float width_px, out float t_hit) {
    float best_d = 1e30;
    t_hit = 1e30;

    float denom = dot(rd, nrm);
    if (abs(denom) > 0.06) {
        float tp = dot(center - ro, nrm) / denom;
        if (tp > 0.0) {
            float3 pp = ro + rd * tp - center;
            pp -= nrm * dot(pp, nrm);
            float pl = length(pp);
            if (pl > 1e-6) {
                float3 q = center + (pp / pl) * radius;
                float tr = max(0.0, dot(q - ro, rd));
                // One refinement step for exact closest point on 3D circle
                float3 vr = (ro + rd * tr) - center;
                vr -= nrm * dot(vr, nrm);
                float vl = length(vr);
                if (vl > 1e-6) {
                    q = center + (vr / vl) * radius;
                    tr = max(0.0, dot(q - ro, rd));
                }
                if (tr > 1e-4) {
                    best_d = length((ro + rd * tr) - q);
                    t_hit = tr;
                }
            }
        }
    }

    // Grazing / edge-on fallback: evaluate front & back ring arcs near sphere closest approach
    if (abs(denom) <= 0.25) {
        float tc = max(0.0, dot(center - ro, rd));
        [unroll]
        for (int k = -1; k <= 1; k += 2) {
            float ts = max(0.0, tc + float(k) * radius * 0.72);
            float3 vr = (ro + rd * ts) - center;
            vr -= nrm * dot(vr, nrm);
            float vl = length(vr);
            if (vl > 1e-6) {
                float3 q = center + (vr / vl) * radius;
                float tr = max(0.0, dot(q - ro, rd));
                if (tr > 1e-4) {
                    float d = length((ro + rd * tr) - q);
                    if (d < best_d) {
                        best_d = d;
                        t_hit = tr;
                    }
                }
            }
        }
    }

    if (t_hit >= 1e29) return 0.0;
    float hw = max(1e-4, t_hit * px_scale * width_px);
    return smoothstep(hw * 1.65, hw * 0.25, best_d);
}

// 3D arrow (shaft + 4 conical head barbs)
float eval_arrow_3d(float3 ro, float3 rd, float3 origin, float3 dir, float3 b_ax, float3 v_ax,
                    float len_a, float head_len, float px_scale, float width_px, out float t_best) {
    float3 tip = origin + dir * len_a;
    float t0 = 1e30;
    float cov = eval_segment_3d(ro, rd, origin, tip, px_scale, width_px, t0);
    t_best = (cov > 0.001) ? t0 : 1e30;

    float3 hbase = tip - dir * head_len;
    float hw = head_len * 0.38;
    float3 barbs[4] = {
        hbase + b_ax * hw,
        hbase - b_ax * hw,
        hbase + v_ax * hw,
        hbase - v_ax * hw
    };
    [unroll]
    for (int i = 0; i < 4; ++i) {
        float ti = 1e30;
        float ci = eval_segment_3d(ro, rd, tip, barbs[i], px_scale, width_px * 0.85, ti);
        if (ci > cov) {
            cov = ci;
            t_best = min(t_best, ti);
        } else if (ci > 0.001) {
            cov = max(cov, ci);
            t_best = min(t_best, ti);
        }
    }
    return cov;
}

// Finite capped 3D cone intersection: apex L, axis dir, half-angle theta, height H
bool intersect_finite_cone(float3 ro, float3 rd, float3 apex, float3 dir, float cos_t, float tan_t, float H,
                           out float t_enter, out float t_exit) {
    float3 co = ro - apex;
    float dv = dot(rd, dir);
    float cov = dot(co, dir);
    float cos2 = cos_t * cos_t;

    float A = dv * dv - cos2;
    float B = dv * cov - cos2 * dot(rd, co);
    float C = cov * cov - cos2 * dot(co, co);

    float ts[5] = { 0.0, 0.0, 0.0, 0.0, 0.0 };
    int n = 0;

    // Check if ray origin is already inside the finite cone
    if (cov >= 0.0 && cov <= H) {
        float3 perp = co - dir * cov;
        float max_r = cov * tan_t;
        if (dot(perp, perp) <= max_r * max_r + 1e-6) {
            ts[n++] = 0.0;
        }
    }

    // Side surface intersections
    if (abs(A) > 1e-7) {
        float disc = B * B - A * C;
        if (disc >= 0.0) {
            float s = sqrt(disc);
            float r0 = (-B - s) / A;
            float r1 = (-B + s) / A;
            if (r0 > 0.0) {
                float z0 = cov + r0 * dv;
                if (z0 >= 0.0 && z0 <= H) ts[n++] = r0;
            }
            if (r1 > 0.0) {
                float z1 = cov + r1 * dv;
                if (z1 >= 0.0 && z1 <= H) ts[n++] = r1;
            }
        }
    } else if (abs(B) > 1e-7) {
        float r0 = -0.5 * C / B;
        if (r0 > 0.0) {
            float z0 = cov + r0 * dv;
            if (z0 >= 0.0 && z0 <= H) ts[n++] = r0;
        }
    }

    // Far end-cap disc at z = H
    if (abs(dv) > 1e-6) {
        float tc = (H - cov) / dv;
        if (tc > 0.0) {
            float3 pc = (co + rd * tc) - dir * H;
            float cap_r = H * tan_t;
            if (dot(pc, pc) <= cap_r * cap_r) {
                ts[n++] = tc;
            }
        }
    }

    if (n < 2) {
        t_enter = 0.0;
        t_exit = 0.0;
        return false;
    }

    // Sort small array (max 4 elements) to find valid interior segment
    t_enter = 1e30;
    t_exit = 0.0;
    [unroll]
    for (int i = 0; i < 4; ++i) {
        if (i < n) {
            t_enter = min(t_enter, ts[i]);
            t_exit = max(t_exit, ts[i]);
        }
    }

    if (t_exit <= t_enter + 1e-5) return false;

    // Verify midpoint is inside the finite cone (guards against two-sheet hyperbolic grazing)
    float tm = 0.5 * (t_enter + t_exit);
    float zm = cov + tm * dv;
    if (zm < -1e-4 || zm > H + 1e-4) {
        // Try adjacent sorted pairs if n > 2
        return false;
    }
    float3 pm = (co + rd * tm) - dir * zm;
    float rm = max(0.0, zm) * tan_t;
    if (dot(pm, pm) > rm * rm * 1.04 + 1e-4) {
        return false;
    }
    return true;
}

// Finite capped 3D cylinder intersection along [0, H]
bool intersect_finite_cylinder(float3 ro, float3 rd, float3 origin, float3 dir, float radius, float H,
                               out float t_enter, out float t_exit) {
    float3 co = ro - origin;
    float dv = dot(rd, dir);
    float cov = dot(co, dir);
    float3 d_perp = rd - dir * dv;
    float3 c_perp = co - dir * cov;

    float a = dot(d_perp, d_perp);
    float b = dot(d_perp, c_perp);
    float c = dot(c_perp, c_perp) - radius * radius;

    float t_cyl0 = 0.0;
    float t_cyl1 = 1e20;
    if (a > 1e-8) {
        float disc = b * b - a * c;
        if (disc < 0.0) { t_enter = t_exit = 0.0; return false; }
        float s = sqrt(disc);
        t_cyl0 = (-b - s) / a;
        t_cyl1 = (-b + s) / a;
    } else {
        if (c > 0.0) { t_enter = t_exit = 0.0; return false; }
    }

    float t_z0 = 0.0;
    float t_z1 = 1e20;
    if (abs(dv) > 1e-7) {
        float za = (0.0 - cov) / dv;
        float zb = (H - cov) / dv;
        t_z0 = min(za, zb);
        t_z1 = max(za, zb);
    } else {
        if (cov < 0.0 || cov > H) { t_enter = t_exit = 0.0; return false; }
    }

    t_enter = max(0.0, max(t_cyl0, t_z0));
    t_exit = min(t_cyl1, t_z1);
    return (t_exit > t_enter + 1e-5);
}

float4 psmain(VSOut pin) : SV_Target0 {
    float ndc_x = pin.uv.x * 2.0 - 1.0;
    float ndc_y = 1.0 - pin.uv.y * 2.0;

    float3 ro = cam_pos_tan.xyz;
    float tan_half = cam_pos_tan.w;
    float aspect = cam_fwd_aspect.w;
    float px_scale = cam_right_px.w;

    float3 rd = normalize(
        cam_fwd_aspect.xyz +
        cam_right_px.xyz * (ndc_x * aspect * tan_half) +
        cam_up_flags.xyz * (ndc_y * tan_half)
    );

    int kind = int(light_pos_kind.w + 0.5);
    float3 L = light_pos_kind.xyz;
    float3 dir = light_dir_len.xyz;
    float beam_len = light_dir_len.w;
    float3 b_ax = light_right_cone.xyz;
    float half_cone = light_right_cone.w;
    float3 v_ax = light_up_range.xyz;
    float3 col = color_intensity.xyz;
    float intensity = color_intensity.w;
    float rad = target_pos_rad.w;

    uint flags = uint(cam_up_flags.w + 0.5);
    bool show_gizmo = (flags & 1u) != 0u;
    bool show_vol   = (flags & 2u) != 0u;

    if (!show_gizmo && !show_vol) {
        return float4(0.0, 0.0, 0.0, 0.0);
    }

    float3 accum = float3(0.0, 0.0, 0.0);
    float gizmo_cov = 0.0;
    float3 hot_col = lerp(col, float3(1.0, 0.99, 0.96), 0.72);
    float3 warm_accent = lerp(col, float3(1.0, 0.88, 0.42), 0.55);
    float inten_vis = clamp(intensity, 0.05, 8.0);
    float inten_gain = 0.42 + 0.58 * pow(inten_vis, 0.72);

    if (kind == 0) {
        // =====================================================================
        // POINT LIGHT: True 3D Volumetric Energy Orb + Radial Scattering Halo
        //              + Depth-Sorted 3D Spherical Wireframe Cage
        // =====================================================================
        float r_orb = max(rad, 1e-3);
        float r_core = r_orb * 0.36;
        float r_halo = r_orb * 2.85;
        float t_center = dot(L - ro, rd);

        float orb_trans = 1.0;
        if (show_vol) {
            // 1. Exact closed-form 3D radial inverse-square volumetric halo integral
            float3 lo = L - ro;
            float d2 = max(0.0, dot(lo, lo) - t_center * t_center);
            float t_min = max(0.0, t_center - r_halo);
            float t_max = t_center + r_halo;
            if (t_max > t_min && d2 < r_halo * r_halo) {
                float s = r_orb * 0.58;
                float a = sqrt(d2 + s * s);
                float integral = (atan((t_max - t_center) / a) - atan((t_min - t_center) / a)) / max(a, 1e-5);
                float ef = smoothstep(r_halo, r_orb * 0.45, sqrt(d2));
                float edge_fade = ef * ef;
                float halo_e = integral * s * 0.58 * edge_fade * inten_gain;
                accum += col * halo_e;
            }

            // 2. True 3D glowing volumetric energy orb (Fresnel shell + optical depth)
            float t0, t1;
            if (intersect_sphere(ro, rd, L, r_orb, t0, t1)) {
                float3 p0 = ro + rd * t0;
                float3 dp0 = p0 - L;
                float dp0_l = length(dp0);
                float3 n0 = (dp0_l > 1e-6) ? (dp0 / dp0_l) : float3(0.0, 1.0, 0.0);
                float ndotv = abs(dot(n0, -rd));
                float fresnel = pow(saturate(1.0 - ndotv), 2.2);
                float chord = saturate((t1 - t0) / (2.0 * r_orb));
                float body = (1.0 - exp(-chord * 2.1)) * 0.72;
                float shell_glow = (body + fresnel * 1.35) * inten_gain;
                accum += lerp(col, hot_col, fresnel * 0.35 + chord * 0.25) * shell_glow;
                orb_trans = exp(-chord * 1.45);
            }

            // 3. Incandescent 3D inner core sphere
            float c0, c1;
            if (intersect_sphere(ro, rd, L, r_core, c0, c1)) {
                float chord_c = saturate((c1 - c0) / (2.0 * r_core));
                float core_e = pow(chord_c, 0.85) * 2.6 * inten_gain;
                accum += hot_col * core_e;
                orb_trans *= exp(-chord_c * 2.5);
            }
        }

        if (show_gizmo) {
            // Depth-sorted 3D wireframe cage: 3 orthogonal great circles + 2 latitude rings + 8 octant rays
            float r_cage = r_orb * 1.18;
            float3 normals[3] = { float3(0, 0, 1), float3(0, 1, 0), float3(1, 0, 0) };
            [unroll]
            for (int i = 0; i < 3; ++i) {
                float tr = 1e30;
                float c = eval_ring_3d(ro, rd, L, normals[i], r_cage, px_scale, 1.35, tr);
                if (c > 0.001) {
                    float depth_shade = (tr < t_center) ? 1.0 : (0.38 * orb_trans + 0.14);
                    float3 gcol = lerp(col, hot_col, (tr < t_center) ? 0.35 : 0.05);
                    accum += gcol * (c * depth_shade * 1.15);
                    gizmo_cov = max(gizmo_cov, c * depth_shade * 0.92);
                }
            }
            // 8 3D octant radiating light rays
            float r_in = r_cage * 1.16;
            float r_out = r_cage * 1.62;
            const float inv_s3 = 0.57735027;
            [unroll]
            for (int sx = -1; sx <= 1; sx += 2) {
                [unroll]
                for (int sy = -1; sy <= 1; sy += 2) {
                    [unroll]
                    for (int sz = -1; sz <= 1; sz += 2) {
                        float3 rdir = float3(float(sx), float(sy), float(sz)) * inv_s3;
                        float ts = 1e30;
                        float cs = eval_segment_3d(ro, rd, L + rdir * r_in, L + rdir * r_out, px_scale, 1.15, ts);
                        if (cs > 0.001) {
                            float depth_shade = (ts < t_center) ? 1.0 : 0.42;
                            accum += warm_accent * (cs * depth_shade * 1.05);
                            gizmo_cov = max(gizmo_cov, cs * depth_shade * 0.85);
                        }
                    }
                }
            }
        }
    } else if (kind == 1) {
        // =====================================================================
        // DIRECTIONAL LIGHT: True 3D Oriented Solar Disc
        //                    + Parallel 3D Volumetric Light Column & Shafts
        //                    + 3D Depth-Shaded Parallel Beam Arrows
        // =====================================================================
        float r_disc = max(rad, 1e-3);
        float t_disc = 1e30;
        float disc_alpha = 0.0;

        // 1. True 3D oriented solar disc in plane (L, dir)
        float denom = dot(rd, dir);
        if (abs(denom) > 1e-5) {
            float td = dot(L - ro, dir) / denom;
            if (td > 0.0) {
                float3 pd = (ro + rd * td) - L;
                float rho = length(pd);
                if (rho <= r_disc * 1.45) {
                    t_disc = td;
                    float rn = rho / r_disc;
                    float facing = 0.45 + 0.55 * abs(denom);
                    if (show_vol) {
                        float core_d = smoothstep(0.62, 0.0, rn);
                        float disc_body = smoothstep(1.02, 0.25, rn);
                        float rim_d = (rn - 0.88) / 0.14;
                        float rim = exp(-(rim_d * rim_d));
                        float corona = exp(-rn * rn * 2.4) * 0.55;
                        float3 dcol = lerp(col, hot_col, core_d * 0.82 + rim * 0.35);
                        accum += dcol * ((disc_body * 1.15 + rim * 0.95 + corona) * facing * inten_gain);
                        disc_alpha = saturate(disc_body * 0.85);
                    }
                }
            }
        }

        // 2. True 3D parallel volumetric light beam cylinder along dir
        if (show_vol) {
            float te, tx;
            float r_cyl = r_disc * 1.12;
            if (intersect_finite_cylinder(ro, rd, L, dir, r_cyl, beam_len, te, tx)) {
                const int kSteps = 12;
                float dt = (tx - te) / float(kSteps);
                float3 vol_sum = float3(0.0, 0.0, 0.0);
                // Mild view-angle Fresnel boost on cylinder silhouette
                float view_perp = sqrt(max(0.0, 1.0 - denom * denom));
                float phase = 0.58 + 0.42 * view_perp;
                [unroll]
                for (int s = 0; s < kSteps; ++s) {
                    float t = te + (float(s) + 0.5) * dt;
                    float3 q = ro + rd * t;
                    float3 rel = q - L;
                    float z = dot(rel, dir);
                    float u = saturate(z / max(beam_len, 1e-4));
                    float3 perp = rel - dir * z;
                    float rho = length(perp);
                    float rn = saturate(rho / r_cyl);
                    // Radial soft profile + 6 subtle parallel 3D light shaft striations
                    float bx = dot(perp, b_ax);
                    float vy = dot(perp, v_ax);
                    float ang = (rho > 1e-6) ? atan2(vy, bx) : 0.0;
                    float c_sh = 0.5 + 0.5 * cos(ang * 5.0);
                    float shafts = 0.72 + 0.28 * (c_sh * c_sh);
                    float rad_fall = pow(max(0.0, 1.0 - rn * rn), 1.35);
                    float axial = smoothstep(0.0, 0.08, u) * smoothstep(1.0, 0.15, u) / (1.0 + u * 1.35);
                    float dust = dust_density_3d(rel / max(beam_len, 1e-3));
                    float dens = rad_fall * axial * shafts * dust;
                    vol_sum += col * (dens * (dt / max(r_cyl * 1.75, 1e-4)));
                }
                accum += vol_sum * (phase * 1.05 * inten_gain);
            }
        }

        // 3. True 3D directional gizmo: oriented solar ring + 5 depth-shaded parallel 3D arrows
        if (show_gizmo) {
            float tr = 1e30;
            float cr = eval_ring_3d(ro, rd, L, dir, r_disc, px_scale, 1.45, tr);
            if (cr > 0.001) {
                accum += warm_accent * (cr * 1.25);
                gizmo_cov = max(gizmo_cov, cr * 0.92);
            }
            float t_ref = dot((L + dir * (beam_len * 0.5)) - ro, rd);
            float head = clamp(r_disc * 0.45, beam_len * 0.08, beam_len * 0.22);
            float ta = 1e30;
            float ca = eval_arrow_3d(ro, rd, L, dir, b_ax, v_ax, beam_len, head, px_scale, 1.45, ta);
            if (ca > 0.001) {
                float shade = (ta <= t_disc + r_disc * 0.2) ? 1.0 : (1.0 - disc_alpha * 0.45);
                accum += warm_accent * (ca * shade * 1.25);
                gizmo_cov = max(gizmo_cov, ca * shade * 0.92);
            }
            float off_r = r_disc * 0.78;
            float cs4[4] = { 0.70710678, -0.70710678, -0.70710678,  0.70710678 };
            float sn4[4] = { 0.70710678,  0.70710678, -0.70710678, -0.70710678 };
            [unroll]
            for (int k = 0; k < 4; ++k) {
                float3 o_k = L + (b_ax * cs4[k] + v_ax * sn4[k]) * off_r;
                float tk = 1e30;
                float ck = eval_arrow_3d(ro, rd, o_k, dir, b_ax, v_ax, beam_len * 0.82, head * 0.78, px_scale, 1.05, tk);
                if (ck > 0.001) {
                    float depth_fade = saturate(1.15 - 0.35 * saturate((tk - t_ref) / max(r_disc * 2.0, 1e-3)));
                    accum += col * (ck * depth_fade * 0.95);
                    gizmo_cov = max(gizmo_cov, ck * depth_fade * 0.78);
                }
            }
        }
    } else {
        // =====================================================================
        // SPOT LIGHT: True 3D Volumetric Translucent Light Cone Frustum
        //             + Fresnel Edge Glow + Inverse-Square Axial Attenuation
        //             + Subtle 3D Dust Glow + Glowing 3D Lamp Emitter Disc
        // =====================================================================
        float cos_t = cos(half_cone);
        float tan_t = tan(half_cone);
        float r_lamp = max(rad, 1e-3);
        float r_far = beam_len * tan_t;

        // 1. Volumetric 3D translucent light cone frustum
        if (show_vol) {
            float te, tx;
            if (intersect_finite_cone(ro, rd, L, dir, cos_t, tan_t, beam_len, te, tx)) {
                const int kSteps = 16;
                float dt = (tx - te) / float(kSteps);
                float3 vol_sum = float3(0.0, 0.0, 0.0);
                // Mild forward-scattering phase boost when viewing toward the light beam
                float cos_phase = dot(rd, -dir);
                float hg_phase = 0.72 + 0.35 * saturate(0.5 + 0.5 * cos_phase);

                [unroll]
                for (int s = 0; s < kSteps; ++s) {
                    float t = te + (float(s) + 0.5) * dt;
                    float3 q = ro + rd * t;
                    float3 rel = q - L;
                    float z = dot(rel, dir);
                    float u = saturate(z / max(beam_len, 1e-4));
                    float3 perp = rel - dir * z;
                    float rho = length(perp);
                    float rz = max(r_lamp * 0.28, z * tan_t);
                    float rn = saturate(rho / rz);

                    // Soft radial beam falloff + Fresnel grazing shell enhancement
                    float soft_rad = pow(max(0.0, 1.0 - rn * rn), 1.45);
                    float edge_fresnel = smoothstep(0.55, 0.94, rn) * smoothstep(1.0, 0.90, rn) * 0.42;
                    // Inverse-square axial attenuation with smooth apex & far-end fade
                    float axial = (1.0 / (1.0 + u * u * 5.2))
                                * smoothstep(0.0, 0.04, u)
                                * smoothstep(1.0, 0.68, u);
                    float dust = dust_density_3d(rel / max(beam_len, 1e-3));
                    float dens = (soft_rad + edge_fresnel) * axial * dust;

                    // Normalize step length by local cone diameter so narrow & wide cones balance naturally
                    float norm_len = max(rz * 1.45, r_lamp * 1.2);
                    vol_sum += col * (dens * (dt / norm_len));
                }

                // Entry-surface 3D Fresnel cone rim for crisp volumetric silhouette depth
                if (te > 1e-4) {
                    float3 pe = ro + rd * te - L;
                    float ze = dot(pe, dir);
                    if (ze > r_lamp * 0.15 && ze < beam_len * 0.98) {
                        float3 perp_e = pe - dir * ze;
                        float pl = length(perp_e);
                        if (pl > 1e-5) {
                            float3 n_cone = normalize((perp_e / pl) * cos_t - dir * sin(half_cone));
                            float fr = pow(saturate(1.0 - abs(dot(n_cone, -rd))), 2.2);
                            float ue = saturate(ze / max(beam_len, 1e-4));
                            float att = (1.0 / (1.0 + ue * ue * 4.0)) * smoothstep(1.0, 0.72, ue);
                            vol_sum += lerp(col, hot_col, 0.25) * (fr * att * 0.36);
                        }
                    }
                }

                accum += vol_sum * (hg_phase * 1.42 * inten_gain);
            }

            // 2. Glowing 3D lamp emitter disc at apex L (bright front, shaded metallic back)
            float denom = dot(rd, dir);
            if (abs(denom) > 1e-5) {
                float tl = dot(L - ro, dir) / denom;
                if (tl > 0.0) {
                    float3 pl = (ro + rd * tl) - L;
                    float rho = length(pl);
                    if (rho <= r_lamp * 1.25) {
                        float rn = rho / r_lamp;
                        bool front_face = (denom < 0.0); // ray coming toward emitter face
                        float body = smoothstep(1.04, 0.25, rn);
                        float core = smoothstep(0.60, 0.0, rn);
                        if (front_face) {
                            accum += lerp(col, hot_col, 0.55 + 0.45 * core) * ((body * 1.5 + core * 1.6) * inten_gain);
                        } else {
                            // Subtle rim-lit back housing so 3D orientation is immediately readable
                            float rim = smoothstep(0.45, 0.98, rn) * smoothstep(1.08, 0.90, rn);
                            accum += (col * (0.28 * body + 0.85 * rim)) * inten_gain;
                        }
                    }
                }
            }

            // Subtle compact apex glow halo
            float t_apex = dot(L - ro, rd);
            if (t_apex > 0.0) {
                float3 lo = L - ro;
                float d2 = max(0.0, dot(lo, lo) - t_apex * t_apex);
                float halo_r = r_lamp * 2.2;
                if (d2 < halo_r * halo_r) {
                    float h = exp(-d2 / max(r_lamp * r_lamp * 1.1, 1e-4));
                    accum += hot_col * (h * 0.65 * inten_gain);
                }
            }
        }

        // 3. Crisp 3D Spot Cone Frustum Wireframe Gizmo
        if (show_gizmo) {
            float t_ref = dot((L + dir * (beam_len * 0.5)) - ro, rd);
            // Lamp apex ring
            float t0 = 1e30;
            float c0 = eval_ring_3d(ro, rd, L, dir, r_lamp, px_scale, 1.35, t0);
            if (c0 > 0.001) {
                accum += hot_col * (c0 * 1.25);
                gizmo_cov = max(gizmo_cov, c0 * 0.92);
            }
            // Mid cone ring (z = 0.45 * beam_len)
            float tm = 1e30;
            float cm = eval_ring_3d(ro, rd, L + dir * (beam_len * 0.45), dir, r_far * 0.45, px_scale, 1.05, tm);
            if (cm > 0.001) {
                accum += col * (cm * 0.68);
                gizmo_cov = max(gizmo_cov, cm * 0.62);
            }
            // Far cone ring (z = 0.96 * beam_len)
            float tf = 1e30;
            float cf = eval_ring_3d(ro, rd, L + dir * (beam_len * 0.96), dir, r_far * 0.96, px_scale, 1.25, tf);
            if (cf > 0.001) {
                float df = saturate(1.10 - 0.35 * saturate((tf - t_ref) / max(beam_len, 1e-3)));
                accum += col * (cf * df * 0.92);
                gizmo_cov = max(gizmo_cov, cf * df * 0.80);
            }
            // 4 longitudinal cone ribs from lamp ring to far cone ring
            float cs4[4] = { 1.0, -1.0, 0.0,  0.0 };
            float sn4[4] = { 0.0,  0.0, 1.0, -1.0 };
            [unroll]
            for (int k = 0; k < 4; ++k) {
                float3 radial = b_ax * cs4[k] + v_ax * sn4[k];
                float3 p_start = L + radial * (r_lamp * 0.55);
                float3 p_end   = L + dir * (beam_len * 0.96) + radial * (r_far * 0.96);
                float tr = 1e30;
                float cr = eval_segment_3d(ro, rd, p_start, p_end, px_scale, 1.05, tr);
                if (cr > 0.001) {
                    accum += col * (cr * 0.78);
                    gizmo_cov = max(gizmo_cov, cr * 0.70);
                }
            }
            // Central aim axis arrow
            float ta = 1e30;
            float head = clamp(r_lamp * 1.1, beam_len * 0.06, beam_len * 0.16);
            float ca = eval_arrow_3d(ro, rd, L, dir, b_ax, v_ax, beam_len * 0.96, head, px_scale, 1.25, ta);
            if (ca > 0.001) {
                accum += warm_accent * (ca * 1.12);
                gizmo_cov = max(gizmo_cov, ca * 0.88);
            }
        }
    }

    // Soft HDR bloom curve -> premultiplied sRGB -> clean straight RGBA8
    float peak = max(accum.r, max(accum.g, accum.b));
    if (peak <= 1e-5 && gizmo_cov <= 1e-5) {
        return float4(0.0, 0.0, 0.0, 0.0);
    }

    float3 tm = accum / (1.0 + 0.62 * accum);
    float core_whiten = saturate((peak - 1.35) * 0.28);
    tm = lerp(tm, float3(1.0, 1.0, 1.0), core_whiten * 0.55);

    float3 srgb_premul = linear_to_srgb(saturate(tm));
    float alpha = saturate(max(max(srgb_premul.r, max(srgb_premul.g, srgb_premul.b)), gizmo_cov));
    float3 straight_rgb = (alpha > 1e-4) ? saturate(srgb_premul / alpha) : float3(0.0, 0.0, 0.0);

    return float4(straight_rgb, alpha);
}
