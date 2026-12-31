#include "volumetric_light.hpp"

namespace mesh3d {
namespace {

constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;

struct Vec3 {
    float x, y, z;
};

inline Vec3 operator+(Vec3 a, Vec3 b) noexcept { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
inline Vec3 operator-(Vec3 a, Vec3 b) noexcept { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
inline Vec3 operator-(Vec3 a) noexcept         { return { -a.x, -a.y, -a.z }; }
inline Vec3 operator*(Vec3 a, float s) noexcept { return { a.x * s, a.y * s, a.z * s }; }
inline Vec3 operator*(float s, Vec3 a) noexcept { return { a.x * s, a.y * s, a.z * s }; }
inline Vec3 operator/(Vec3 a, float s) noexcept { return { a.x / s, a.y / s, a.z / s }; }

inline float vdot(Vec3 a, Vec3 b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3  vcross(Vec3 a, Vec3 b) noexcept {
    return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x };
}
inline float vlen(Vec3 a) noexcept { return std::sqrt(vdot(a, a)); }
inline Vec3  vnorm(Vec3 a, Vec3 fallback) noexcept {
    float l = vlen(a);
    return (l > 1e-6f && std::isfinite(l)) ? (a * (1.0f / l)) : fallback;
}
inline float saturate_f(float x) noexcept { return std::clamp(x, 0.0f, 1.0f); }
inline float smoothstep_f(float e0, float e1, float x) noexcept {
    float d = e1 - e0;
    if (std::abs(d) < 1e-8f) return (x < e0) ? 0.0f : 1.0f;
    float t = saturate_f((x - e0) / d);
    return t * t * (3.0f - 2.0f * t);
}
inline Vec3 vlerp(Vec3 a, Vec3 b, float t) noexcept { return a + (b - a) * t; }

inline float linear_to_srgb_s(float c) noexcept {
    c = saturate_f(c);
    return (c <= 0.0031308f) ? (c * 12.92f) : (1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f);
}

inline uint8_t to_u8(float x) noexcept {
    return static_cast<uint8_t>(std::clamp(std::lround(saturate_f(x) * 255.0f), 0L, 255L));
}

inline float dust_density_3d(Vec3 q) noexcept {
    Vec3 p = q * 4.5f;
    float n1 = std::sin(p.x * 1.13f + std::sin(p.y * 1.37f + p.z * 0.89f))
             * std::cos(p.y * 1.07f + std::cos(p.z * 1.29f - p.x * 0.91f));
    float n2 = std::sin(p.z * 2.31f - p.x * 1.73f + std::cos(p.y * 2.11f)) * 0.5f;
    return saturate_f(0.76f + 0.24f * (n1 * 0.7f + n2 * 0.5f));
}

inline bool intersect_sphere(Vec3 ro, Vec3 rd, Vec3 c, float r, float& t0, float& t1) noexcept {
    Vec3 oc = ro - c;
    float b = vdot(oc, rd);
    float cc = vdot(oc, oc) - r * r;
    float disc = b * b - cc;
    if (disc <= 0.0f) { t0 = t1 = 0.0f; return false; }
    float s = std::sqrt(disc);
    t0 = (std::max)(0.0f, -b - s);
    t1 = -b + s;
    return (t1 > t0);
}

inline float ray_segment_dist(Vec3 ro, Vec3 rd, Vec3 a, Vec3 b, float& t_hit, float& u_seg) noexcept {
    Vec3 e = b - a;
    Vec3 r = ro - a;
    float eb = vdot(rd, e);
    float ee = vdot(e, e);
    float dr = vdot(rd, r);
    float er = vdot(e, r);
    float denom = (std::max)(ee - eb * eb, 0.0f);
    float u = (denom > 1e-8f) ? saturate_f((er - eb * dr) / denom) : 0.0f;
    float t = (std::max)(0.0f, eb * u - dr);
    u = (ee > 1e-8f) ? saturate_f((eb * t + er) / ee) : 0.0f;
    t = (std::max)(0.0f, eb * u - dr);
    t_hit = t;
    u_seg = u;
    return vlen((ro + rd * t) - (a + e * u));
}

inline float eval_segment_3d(Vec3 ro, Vec3 rd, Vec3 a, Vec3 b, float px_scale, float width_px, float& t_hit) noexcept {
    float u_seg = 0.0f;
    float dist = ray_segment_dist(ro, rd, a, b, t_hit, u_seg);
    if (t_hit <= 1e-4f) return 0.0f;
    float hw = (std::max)(1e-4f, t_hit * px_scale * width_px);
    return smoothstep_f(hw * 1.65f, hw * 0.25f, dist);
}

inline float eval_ring_3d(Vec3 ro, Vec3 rd, Vec3 center, Vec3 nrm, float radius, float px_scale, float width_px, float& t_hit) noexcept {
    float best_d = 1e30f;
    t_hit = 1e30f;
    float denom = vdot(rd, nrm);
    if (std::abs(denom) > 0.06f) {
        float tp = vdot(center - ro, nrm) / denom;
        if (tp > 0.0f) {
            Vec3 pp = ro + rd * tp - center;
            pp = pp - nrm * vdot(pp, nrm);
            float pl = vlen(pp);
            if (pl > 1e-6f) {
                Vec3 q = center + (pp * (radius / pl));
                float tr = (std::max)(0.0f, vdot(q - ro, rd));
                Vec3 vr = (ro + rd * tr) - center;
                vr = vr - nrm * vdot(vr, nrm);
                float vl = vlen(vr);
                if (vl > 1e-6f) {
                    q = center + (vr * (radius / vl));
                    tr = (std::max)(0.0f, vdot(q - ro, rd));
                }
                if (tr > 1e-4f) {
                    best_d = vlen((ro + rd * tr) - q);
                    t_hit = tr;
                }
            }
        }
    }
    if (std::abs(denom) <= 0.25f) {
        float tc = (std::max)(0.0f, vdot(center - ro, rd));
        for (int k = -1; k <= 1; k += 2) {
            float ts = (std::max)(0.0f, tc + static_cast<float>(k) * radius * 0.72f);
            Vec3 vr = (ro + rd * ts) - center;
            vr = vr - nrm * vdot(vr, nrm);
            float vl = vlen(vr);
            if (vl > 1e-6f) {
                Vec3 q = center + (vr * (radius / vl));
                float tr = (std::max)(0.0f, vdot(q - ro, rd));
                if (tr > 1e-4f) {
                    float d = vlen((ro + rd * tr) - q);
                    if (d < best_d) { best_d = d; t_hit = tr; }
                }
            }
        }
    }
    if (t_hit >= 1e29f) return 0.0f;
    float hw = (std::max)(1e-4f, t_hit * px_scale * width_px);
    return smoothstep_f(hw * 1.65f, hw * 0.25f, best_d);
}

inline float eval_arrow_3d(Vec3 ro, Vec3 rd, Vec3 origin, Vec3 dir, Vec3 b_ax, Vec3 v_ax,
                           float len_a, float head_len, float px_scale, float width_px, float& t_best) noexcept {
    Vec3 tip = origin + dir * len_a;
    float t0 = 1e30f;
    float cov = eval_segment_3d(ro, rd, origin, tip, px_scale, width_px, t0);
    t_best = (cov > 0.001f) ? t0 : 1e30f;
    Vec3 hbase = tip - dir * head_len;
    float hw = head_len * 0.38f;
    const Vec3 barbs[4] = {
        hbase + b_ax * hw, hbase - b_ax * hw, hbase + v_ax * hw, hbase - v_ax * hw
    };
    for (int i = 0; i < 4; ++i) {
        float ti = 1e30f;
        float ci = eval_segment_3d(ro, rd, tip, barbs[i], px_scale, width_px * 0.85f, ti);
        if (ci > 0.001f) {
            cov = (std::max)(cov, ci);
            t_best = (std::min)(t_best, ti);
        }
    }
    return cov;
}

inline bool intersect_finite_cone(Vec3 ro, Vec3 rd, Vec3 apex, Vec3 dir, float cos_t, float tan_t, float H,
                                  float& t_enter, float& t_exit) noexcept {
    Vec3 co = ro - apex;
    float dv = vdot(rd, dir);
    float cov = vdot(co, dir);
    float cos2 = cos_t * cos_t;
    float A = dv * dv - cos2;
    float B = dv * cov - cos2 * vdot(rd, co);
    float C = cov * cov - cos2 * vdot(co, co);

    float ts[5]{};
    int n = 0;
    if (cov >= 0.0f && cov <= H) {
        Vec3 perp = co - dir * cov;
        float max_r = cov * tan_t;
        if (vdot(perp, perp) <= max_r * max_r + 1e-6f) ts[n++] = 0.0f;
    }
    if (std::abs(A) > 1e-7f) {
        float disc = B * B - A * C;
        if (disc >= 0.0f) {
            float s = std::sqrt(disc);
            float r0 = (-B - s) / A;
            float r1 = (-B + s) / A;
            if (r0 > 0.0f) {
                float z0 = cov + r0 * dv;
                if (z0 >= 0.0f && z0 <= H) ts[n++] = r0;
            }
            if (r1 > 0.0f) {
                float z1 = cov + r1 * dv;
                if (z1 >= 0.0f && z1 <= H) ts[n++] = r1;
            }
        }
    } else if (std::abs(B) > 1e-7f) {
        float r0 = -0.5f * C / B;
        if (r0 > 0.0f) {
            float z0 = cov + r0 * dv;
            if (z0 >= 0.0f && z0 <= H) ts[n++] = r0;
        }
    }
    if (std::abs(dv) > 1e-6f) {
        float tc = (H - cov) / dv;
        if (tc > 0.0f) {
            Vec3 pc = (co + rd * tc) - dir * H;
            float cap_r = H * tan_t;
            if (vdot(pc, pc) <= cap_r * cap_r) ts[n++] = tc;
        }
    }
    if (n < 2) { t_enter = t_exit = 0.0f; return false; }
    t_enter = 1e30f;
    t_exit = 0.0f;
    for (int i = 0; i < n; ++i) {
        t_enter = (std::min)(t_enter, ts[i]);
        t_exit  = (std::max)(t_exit,  ts[i]);
    }
    if (t_exit <= t_enter + 1e-5f) return false;
    float tm = 0.5f * (t_enter + t_exit);
    float zm = cov + tm * dv;
    if (zm < -1e-4f || zm > H + 1e-4f) return false;
    Vec3 pm = (co + rd * tm) - dir * zm;
    float rm = (std::max)(0.0f, zm) * tan_t;
    return vdot(pm, pm) <= rm * rm * 1.04f + 1e-4f;
}

inline bool intersect_finite_cylinder(Vec3 ro, Vec3 rd, Vec3 origin, Vec3 dir, float radius, float H,
                                      float& t_enter, float& t_exit) noexcept {
    Vec3 co = ro - origin;
    float dv = vdot(rd, dir);
    float cov = vdot(co, dir);
    Vec3 d_perp = rd - dir * dv;
    Vec3 c_perp = co - dir * cov;
    float a = vdot(d_perp, d_perp);
    float b = vdot(d_perp, c_perp);
    float c = vdot(c_perp, c_perp) - radius * radius;
    float t_cyl0 = 0.0f, t_cyl1 = 1e20f;
    if (a > 1e-8f) {
        float disc = b * b - a * c;
        if (disc < 0.0f) { t_enter = t_exit = 0.0f; return false; }
        float s = std::sqrt(disc);
        t_cyl0 = (-b - s) / a;
        t_cyl1 = (-b + s) / a;
    } else if (c > 0.0f) {
        t_enter = t_exit = 0.0f;
        return false;
    }
    float t_z0 = 0.0f, t_z1 = 1e20f;
    if (std::abs(dv) > 1e-7f) {
        float za = (0.0f - cov) / dv;
        float zb = (H - cov) / dv;
        t_z0 = (std::min)(za, zb);
        t_z1 = (std::max)(za, zb);
    } else if (cov < 0.0f || cov > H) {
        t_enter = t_exit = 0.0f;
        return false;
    }
    t_enter = (std::max)(0.0f, (std::max)(t_cyl0, t_z0));
    t_exit = (std::min)(t_cyl1, t_z1);
    return (t_exit > t_enter + 1e-5f);
}

} // namespace

void pack_light3d_cb(const Light3DParams& p, int w, int h, CBLight3D& out) noexcept {
    out = {};
    const int kind = clamp_i(p.kind, 0, 2);
    const Vec3 L{ safe_finite_f(p.lx, 0.0f), safe_finite_f(p.ly, 0.0f), safe_finite_f(p.lz, 0.0f) };
    const Vec3 T{ safe_finite_f(p.tx, 0.0f), safe_finite_f(p.ty, 0.0f), safe_finite_f(p.tz, 100.0f) };
    const float range = clamp_f(safe_finite_f(p.range, 1600.0f), 1.0f, 100000.0f);
    const float intensity = clamp_f(safe_finite_f(p.intensity, 1.4f), 0.0f, 50.0f);
    const float cone_deg = clamp_f(safe_finite_f(p.cone_deg, 45.0f), 2.0f, 170.0f);
    const float half_cone = cone_deg * 0.5f * kDegToRad;

    const Vec3 diff = T - L;
    const float dist_lt = vlen(diff);
    const Vec3 dir = (dist_lt > 1e-4f) ? (diff * (1.0f / dist_lt)) : Vec3{ 0.0f, 0.0f, 1.0f };
    const Vec3 ref = (std::abs(dir.y) > 0.92f) ? Vec3{ 1.0f, 0.0f, 0.0f } : Vec3{ 0.0f, 1.0f, 0.0f };
    const Vec3 b_ax = vnorm(vcross(ref, dir), { 1.0f, 0.0f, 0.0f });
    const Vec3 v_ax = vnorm(vcross(dir, b_ax), { 0.0f, 1.0f, 0.0f });

    float beam_len = range * 0.65f;
    float geom_rad = range * 0.068f;
    if (kind == 1) {
        beam_len = (dist_lt > range * 0.05f) ? clamp_f(dist_lt, range * 0.25f, range) : (range * 0.65f);
        geom_rad = clamp_f(range * 0.10f, beam_len * 0.10f, beam_len * 0.35f);
    } else if (kind == 2) {
        beam_len = (dist_lt > range * 0.05f) ? clamp_f(dist_lt * 1.15f, range * 0.30f, range) : (range * 0.75f);
        geom_rad = clamp_f(beam_len * 0.065f, range * 0.025f, range * 0.09f);
    }

    const Vec3 cam_pos{ safe_finite_f(p.cam_x, 0.0f), safe_finite_f(p.cam_y, 0.0f), safe_finite_f(p.cam_z, -1024.0f) };
    const Vec3 cam_tgt{ safe_finite_f(p.cam_tx, 0.0f), safe_finite_f(p.cam_ty, 0.0f), safe_finite_f(p.cam_tz, 0.0f) };
    const Vec3 cam_up_in{ safe_finite_f(p.cam_ux, 0.0f), safe_finite_f(p.cam_uy, -1.0f), safe_finite_f(p.cam_uz, 0.0f) };

    const Vec3 cam_fwd = vnorm(cam_tgt - cam_pos, { 0.0f, 0.0f, 1.0f });
    Vec3 up_use = (vlen(cam_up_in) > 1e-5f) ? vnorm(cam_up_in, { 0.0f, -1.0f, 0.0f }) : Vec3{ 0.0f, -1.0f, 0.0f };
    Vec3 right_raw = vcross(cam_fwd, up_use);
    if (vlen(right_raw) < 1e-5f) {
        up_use = (std::abs(cam_fwd.z) > 0.95f) ? Vec3{ 1.0f, 0.0f, 0.0f } : Vec3{ 0.0f, 0.0f, 1.0f };
        right_raw = vcross(cam_fwd, up_use);
    }
    const Vec3 cam_right = vnorm(right_raw, { 1.0f, 0.0f, 0.0f });
    const Vec3 cam_up    = vnorm(vcross(cam_right, cam_fwd), { 0.0f, -1.0f, 0.0f });

    const float fov_deg = clamp_f((p.cam_fov > 0.0f && std::isfinite(p.cam_fov)) ? p.cam_fov : 45.0f, 5.0f, 150.0f);
    const float tan_half = std::tan(fov_deg * 0.5f * kDegToRad);
    const float aspect = static_cast<float>((std::max)(w, 1)) / static_cast<float>((std::max)(h, 1));
    const float px_scale = (2.0f * tan_half) / static_cast<float>((std::max)(h, 1));

    const uint32_t flags = (p.show_gizmo ? 1u : 0u) | (p.show_volumetric ? 2u : 0u);

    out.light_pos_kind[0]   = L.x;        out.light_pos_kind[1]   = L.y;        out.light_pos_kind[2]   = L.z;        out.light_pos_kind[3]   = static_cast<float>(kind);
    out.light_dir_len[0]    = dir.x;      out.light_dir_len[1]    = dir.y;      out.light_dir_len[2]    = dir.z;      out.light_dir_len[3]    = beam_len;
    out.light_right_cone[0] = b_ax.x;     out.light_right_cone[1] = b_ax.y;     out.light_right_cone[2] = b_ax.z;     out.light_right_cone[3] = half_cone;
    out.light_up_range[0]   = v_ax.x;     out.light_up_range[1]   = v_ax.y;     out.light_up_range[2]   = v_ax.z;     out.light_up_range[3]   = range;
    out.color_intensity[0]  = srgb_to_linear_scalar(p.r);
    out.color_intensity[1]  = srgb_to_linear_scalar(p.g);
    out.color_intensity[2]  = srgb_to_linear_scalar(p.b);
    out.color_intensity[3]  = intensity;
    out.cam_pos_tan[0]      = cam_pos.x;  out.cam_pos_tan[1]      = cam_pos.y;  out.cam_pos_tan[2]      = cam_pos.z;  out.cam_pos_tan[3]      = tan_half;
    out.cam_fwd_aspect[0]   = cam_fwd.x;  out.cam_fwd_aspect[1]   = cam_fwd.y;  out.cam_fwd_aspect[2]   = cam_fwd.z;  out.cam_fwd_aspect[3]   = aspect;
    out.cam_right_px[0]     = cam_right.x;out.cam_right_px[1]     = cam_right.y;out.cam_right_px[2]     = cam_right.z;out.cam_right_px[3]     = px_scale;
    out.cam_up_flags[0]     = cam_up.x;   out.cam_up_flags[1]     = cam_up.y;   out.cam_up_flags[2]     = cam_up.z;   out.cam_up_flags[3]     = static_cast<float>(flags);
    out.target_pos_rad[0]   = T.x;        out.target_pos_rad[1]   = T.y;        out.target_pos_rad[2]   = T.z;        out.target_pos_rad[3]   = geom_rad;
}

void render_light_3d_cpu(PIXEL_RGBA* dst, int w, int h, const CBLight3D& cb) noexcept {
    if (!dst || w <= 0 || h <= 0) return;

    const uint32_t flags = static_cast<uint32_t>(cb.cam_up_flags[3] + 0.5f);
    const bool show_gizmo = (flags & 1u) != 0u;
    const bool show_vol   = (flags & 2u) != 0u;
    if (!show_gizmo && !show_vol) {
        std::memset(dst, 0, static_cast<size_t>(w) * static_cast<size_t>(h) * sizeof(PIXEL_RGBA));
        return;
    }

    const int   kind      = static_cast<int>(cb.light_pos_kind[3] + 0.5f);
    const Vec3  L         = { cb.light_pos_kind[0],   cb.light_pos_kind[1],   cb.light_pos_kind[2] };
    const Vec3  dir       = { cb.light_dir_len[0],    cb.light_dir_len[1],    cb.light_dir_len[2] };
    const float beam_len  = cb.light_dir_len[3];
    const Vec3  b_ax      = { cb.light_right_cone[0], cb.light_right_cone[1], cb.light_right_cone[2] };
    const float half_cone = cb.light_right_cone[3];
    const Vec3  v_ax      = { cb.light_up_range[0],   cb.light_up_range[1],   cb.light_up_range[2] };
    const Vec3  col       = { cb.color_intensity[0],  cb.color_intensity[1],  cb.color_intensity[2] };
    const float intensity = cb.color_intensity[3];
    const Vec3  ro        = { cb.cam_pos_tan[0],      cb.cam_pos_tan[1],      cb.cam_pos_tan[2] };
    const float tan_half  = cb.cam_pos_tan[3];
    const Vec3  cam_fwd   = { cb.cam_fwd_aspect[0],   cb.cam_fwd_aspect[1],   cb.cam_fwd_aspect[2] };
    const float aspect    = cb.cam_fwd_aspect[3];
    const Vec3  cam_right = { cb.cam_right_px[0],     cb.cam_right_px[1],     cb.cam_right_px[2] };
    const float px_scale  = cb.cam_right_px[3];
    const Vec3  cam_up    = { cb.cam_up_flags[0],     cb.cam_up_flags[1],     cb.cam_up_flags[2] };
    const float rad       = cb.target_pos_rad[3];

    const Vec3 hot_col     = vlerp(col, { 1.0f, 0.99f, 0.96f }, 0.72f);
    const Vec3 warm_accent = vlerp(col, { 1.0f, 0.88f, 0.42f }, 0.55f);
    const float inten_vis  = clamp_f(intensity, 0.05f, 8.0f);
    const float inten_gain = 0.42f + 0.58f * std::pow(inten_vis, 0.72f);

    const float cos_t = std::cos(half_cone);
    const float sin_t = std::sin(half_cone);
    const float tan_t = std::tan(half_cone);
    const float inv_w = 1.0f / static_cast<float>(w);
    const float inv_h = 1.0f / static_cast<float>(h);

    for (int y = 0; y < h; ++y) {
        const float ndc_y = 1.0f - (static_cast<float>(y) + 0.5f) * inv_h * 2.0f;
        const Vec3 base_ray = cam_fwd + cam_up * (ndc_y * tan_half);
        PIXEL_RGBA* row = dst + static_cast<size_t>(y) * static_cast<size_t>(w);

        for (int x = 0; x < w; ++x) {
            const float ndc_x = (static_cast<float>(x) + 0.5f) * inv_w * 2.0f - 1.0f;
            const Vec3 rd = vnorm(base_ray + cam_right * (ndc_x * aspect * tan_half), cam_fwd);

            Vec3 accum{ 0.0f, 0.0f, 0.0f };
            float gizmo_cov = 0.0f;

            if (kind == 0) {
                const float r_orb = (std::max)(rad, 1e-3f);
                const float r_core = r_orb * 0.36f;
                const float r_halo = r_orb * 2.85f;
                const float t_center = vdot(L - ro, rd);
                float orb_trans = 1.0f;

                if (show_vol) {
                    const Vec3 lo = L - ro;
                    const float d2 = (std::max)(0.0f, vdot(lo, lo) - t_center * t_center);
                    const float t_min = (std::max)(0.0f, t_center - r_halo);
                    const float t_max = t_center + r_halo;
                    if (t_max > t_min && d2 < r_halo * r_halo) {
                        const float s = r_orb * 0.58f;
                        const float a = std::sqrt(d2 + s * s);
                        const float integral = (std::atan((t_max - t_center) / a) - std::atan((t_min - t_center) / a)) / (std::max)(a, 1e-5f);
                        const float ef = smoothstep_f(r_halo, r_orb * 0.45f, std::sqrt(d2));
                        const float edge_fade = ef * ef;
                        accum = accum + col * (integral * s * 0.58f * edge_fade * inten_gain);
                    }
                    float t0, t1;
                    if (intersect_sphere(ro, rd, L, r_orb, t0, t1)) {
                        const Vec3 n0 = vnorm((ro + rd * t0) - L, { 0.0f, 1.0f, 0.0f });
                        const float ndotv = std::abs(vdot(n0, -rd));
                        const float fresnel = std::pow(1.0f - ndotv, 2.2f);
                        const float chord = saturate_f((t1 - t0) / (2.0f * r_orb));
                        const float body = (1.0f - std::exp(-chord * 2.1f)) * 0.72f;
                        accum = accum + vlerp(col, hot_col, fresnel * 0.35f + chord * 0.25f) * ((body + fresnel * 1.35f) * inten_gain);
                        orb_trans = std::exp(-chord * 1.45f);
                    }
                    float c0, c1;
                    if (intersect_sphere(ro, rd, L, r_core, c0, c1)) {
                        const float chord_c = saturate_f((c1 - c0) / (2.0f * r_core));
                        accum = accum + hot_col * (std::pow(chord_c, 0.85f) * 2.6f * inten_gain);
                        orb_trans *= std::exp(-chord_c * 2.5f);
                    }
                }
                if (show_gizmo) {
                    const float r_cage = r_orb * 1.18f;
                    const Vec3 normals[3] = { {0,0,1}, {0,1,0}, {1,0,0} };
                    for (int i = 0; i < 3; ++i) {
                        float tr = 1e30f;
                        float c = eval_ring_3d(ro, rd, L, normals[i], r_cage, px_scale, 1.35f, tr);
                        if (c > 0.001f) {
                            float ds = (tr < t_center) ? 1.0f : (0.38f * orb_trans + 0.14f);
                            accum = accum + vlerp(col, hot_col, (tr < t_center) ? 0.35f : 0.05f) * (c * ds * 1.15f);
                            gizmo_cov = (std::max)(gizmo_cov, c * ds * 0.92f);
                        }
                    }
                    const float r_in = r_cage * 1.16f, r_out = r_cage * 1.62f;
                    constexpr float inv_s3 = 0.57735027f;
                    for (int sx = -1; sx <= 1; sx += 2) {
                        for (int sy = -1; sy <= 1; sy += 2) {
                            for (int sz = -1; sz <= 1; sz += 2) {
                                const Vec3 rdir{ sx * inv_s3, sy * inv_s3, sz * inv_s3 };
                                float ts = 1e30f;
                                float cs = eval_segment_3d(ro, rd, L + rdir * r_in, L + rdir * r_out, px_scale, 1.15f, ts);
                                if (cs > 0.001f) {
                                    float ds = (ts < t_center) ? 1.0f : 0.42f;
                                    accum = accum + warm_accent * (cs * ds * 1.05f);
                                    gizmo_cov = (std::max)(gizmo_cov, cs * ds * 0.85f);
                                }
                            }
                        }
                    }
                }
            } else if (kind == 1) {
                const float r_disc = (std::max)(rad, 1e-3f);
                float t_disc = 1e30f;
                float disc_alpha = 0.0f;
                const float denom = vdot(rd, dir);
                if (std::abs(denom) > 1e-5f) {
                    const float td = vdot(L - ro, dir) / denom;
                    if (td > 0.0f) {
                        const float rho = vlen((ro + rd * td) - L);
                        if (rho <= r_disc * 1.45f) {
                            t_disc = td;
                            const float rn = rho / r_disc;
                            const float facing = 0.45f + 0.55f * std::abs(denom);
                            if (show_vol) {
                                const float core_d = smoothstep_f(0.62f, 0.0f, rn);
                                const float disc_body = smoothstep_f(1.02f, 0.25f, rn);
                                const float rim = std::exp(-std::pow((rn - 0.88f) / 0.14f, 2.0f));
                                const float corona = std::exp(-rn * rn * 2.4f) * 0.55f;
                                accum = accum + vlerp(col, hot_col, core_d * 0.82f + rim * 0.35f)
                                              * ((disc_body * 1.15f + rim * 0.95f + corona) * facing * inten_gain);
                                disc_alpha = saturate_f(disc_body * 0.85f);
                            }
                        }
                    }
                }
                if (show_vol) {
                    float te, tx;
                    const float r_cyl = r_disc * 1.12f;
                    if (intersect_finite_cylinder(ro, rd, L, dir, r_cyl, beam_len, te, tx)) {
                        constexpr int kSteps = 12;
                        const float dt = (tx - te) / static_cast<float>(kSteps);
                        Vec3 vol_sum{ 0.0f, 0.0f, 0.0f };
                        const float view_perp = std::sqrt((std::max)(0.0f, 1.0f - denom * denom));
                        const float phase = 0.58f + 0.42f * view_perp;
                        for (int s = 0; s < kSteps; ++s) {
                            const float t = te + (static_cast<float>(s) + 0.5f) * dt;
                            const Vec3 rel = (ro + rd * t) - L;
                            const float z = vdot(rel, dir);
                            const float u = saturate_f(z / (std::max)(beam_len, 1e-4f));
                            const Vec3 perp = rel - dir * z;
                            const float rn = saturate_f(vlen(perp) / r_cyl);
                            const float ang = std::atan2(vdot(perp, v_ax), vdot(perp, b_ax));
                            const float shafts = 0.72f + 0.28f * std::pow(0.5f + 0.5f * std::cos(ang * 5.0f), 2.0f);
                            const float rad_fall = std::pow((std::max)(0.0f, 1.0f - rn * rn), 1.35f);
                            const float axial = smoothstep_f(0.0f, 0.08f, u) * smoothstep_f(1.0f, 0.15f, u) / (1.0f + u * 1.35f);
                            const float dust = dust_density_3d(rel / (std::max)(beam_len, 1e-3f));
                            vol_sum = vol_sum + col * (rad_fall * axial * shafts * dust * (dt / (std::max)(r_cyl * 1.75f, 1e-4f)));
                        }
                        accum = accum + vol_sum * (phase * 1.05f * inten_gain);
                    }
                }
                if (show_gizmo) {
                    float tr = 1e30f;
                    float cr = eval_ring_3d(ro, rd, L, dir, r_disc, px_scale, 1.45f, tr);
                    if (cr > 0.001f) {
                        accum = accum + warm_accent * (cr * 1.25f);
                        gizmo_cov = (std::max)(gizmo_cov, cr * 0.92f);
                    }
                    const float t_ref = vdot((L + dir * (beam_len * 0.5f)) - ro, rd);
                    const float head = clamp_f(r_disc * 0.45f, beam_len * 0.08f, beam_len * 0.22f);
                    float ta = 1e30f;
                    float ca = eval_arrow_3d(ro, rd, L, dir, b_ax, v_ax, beam_len, head, px_scale, 1.45f, ta);
                    if (ca > 0.001f) {
                        float shade = (ta <= t_disc + r_disc * 0.2f) ? 1.0f : (1.0f - disc_alpha * 0.45f);
                        accum = accum + warm_accent * (ca * shade * 1.25f);
                        gizmo_cov = (std::max)(gizmo_cov, ca * shade * 0.92f);
                    }
                    const float off_r = r_disc * 0.78f;
                    const float cs4[4] = { 0.70710678f, -0.70710678f, -0.70710678f,  0.70710678f };
                    const float sn4[4] = { 0.70710678f,  0.70710678f, -0.70710678f, -0.70710678f };
                    for (int k = 0; k < 4; ++k) {
                        const Vec3 o_k = L + (b_ax * cs4[k] + v_ax * sn4[k]) * off_r;
                        float tk = 1e30f;
                        float ck = eval_arrow_3d(ro, rd, o_k, dir, b_ax, v_ax, beam_len * 0.82f, head * 0.78f, px_scale, 1.05f, tk);
                        if (ck > 0.001f) {
                            float df = saturate_f(1.15f - 0.35f * saturate_f((tk - t_ref) / (std::max)(r_disc * 2.0f, 1e-3f)));
                            accum = accum + col * (ck * df * 0.95f);
                            gizmo_cov = (std::max)(gizmo_cov, ck * df * 0.78f);
                        }
                    }
                }
            } else {
                const float r_lamp = (std::max)(rad, 1e-3f);
                const float r_far = beam_len * tan_t;
                if (show_vol) {
                    float te, tx;
                    if (intersect_finite_cone(ro, rd, L, dir, cos_t, tan_t, beam_len, te, tx)) {
                        constexpr int kSteps = 16;
                        const float dt = (tx - te) / static_cast<float>(kSteps);
                        Vec3 vol_sum{ 0.0f, 0.0f, 0.0f };
                        const float cos_phase = vdot(rd, -dir);
                        const float hg_phase = 0.72f + 0.35f * saturate_f(0.5f + 0.5f * cos_phase);
                        for (int s = 0; s < kSteps; ++s) {
                            const float t = te + (static_cast<float>(s) + 0.5f) * dt;
                            const Vec3 rel = (ro + rd * t) - L;
                            const float z = vdot(rel, dir);
                            const float u = saturate_f(z / (std::max)(beam_len, 1e-4f));
                            const Vec3 perp = rel - dir * z;
                            const float rz = (std::max)(r_lamp * 0.28f, z * tan_t);
                            const float rn = saturate_f(vlen(perp) / rz);
                            const float soft_rad = std::pow((std::max)(0.0f, 1.0f - rn * rn), 1.45f);
                            const float edge_fr = smoothstep_f(0.55f, 0.94f, rn) * smoothstep_f(1.0f, 0.90f, rn) * 0.42f;
                            const float axial = (1.0f / (1.0f + u * u * 5.2f))
                                              * smoothstep_f(0.0f, 0.04f, u)
                                              * smoothstep_f(1.0f, 0.68f, u);
                            const float dust = dust_density_3d(rel / (std::max)(beam_len, 1e-3f));
                            const float norm_len = (std::max)(rz * 1.45f, r_lamp * 1.2f);
                            vol_sum = vol_sum + col * ((soft_rad + edge_fr) * axial * dust * (dt / norm_len));
                        }
                        if (te > 1e-4f) {
                            const Vec3 pe = (ro + rd * te) - L;
                            const float ze = vdot(pe, dir);
                            if (ze > r_lamp * 0.15f && ze < beam_len * 0.98f) {
                                const Vec3 perp_e = pe - dir * ze;
                                const float pl = vlen(perp_e);
                                if (pl > 1e-5f) {
                                    const Vec3 n_cone = vnorm((perp_e * (1.0f / pl)) * cos_t - dir * sin_t, dir);
                                    const float fr = std::pow(1.0f - std::abs(vdot(n_cone, -rd)), 2.2f);
                                    const float ue = saturate_f(ze / (std::max)(beam_len, 1e-4f));
                                    const float att = (1.0f / (1.0f + ue * ue * 4.0f)) * smoothstep_f(1.0f, 0.72f, ue);
                                    vol_sum = vol_sum + vlerp(col, hot_col, 0.25f) * (fr * att * 0.36f);
                                }
                            }
                        }
                        accum = accum + vol_sum * (hg_phase * 1.42f * inten_gain);
                    }
                    const float denom = vdot(rd, dir);
                    if (std::abs(denom) > 1e-5f) {
                        const float tl = vdot(L - ro, dir) / denom;
                        if (tl > 0.0f) {
                            const float rho = vlen((ro + rd * tl) - L);
                            if (rho <= r_lamp * 1.25f) {
                                const float rn = rho / r_lamp;
                                const float body = smoothstep_f(1.04f, 0.25f, rn);
                                const float core = smoothstep_f(0.60f, 0.0f, rn);
                                if (denom < 0.0f) {
                                    accum = accum + vlerp(col, hot_col, 0.55f + 0.45f * core) * ((body * 1.5f + core * 1.6f) * inten_gain);
                                } else {
                                    const float rim = smoothstep_f(0.45f, 0.98f, rn) * smoothstep_f(1.08f, 0.90f, rn);
                                    accum = accum + col * ((0.28f * body + 0.85f * rim) * inten_gain);
                                }
                            }
                        }
                    }
                    const float t_apex = vdot(L - ro, rd);
                    if (t_apex > 0.0f) {
                        const Vec3 lo = L - ro;
                        const float d2 = (std::max)(0.0f, vdot(lo, lo) - t_apex * t_apex);
                        const float halo_r = r_lamp * 2.2f;
                        if (d2 < halo_r * halo_r) {
                            accum = accum + hot_col * (std::exp(-d2 / (std::max)(r_lamp * r_lamp * 1.1f, 1e-4f)) * 0.65f * inten_gain);
                        }
                    }
                }
                if (show_gizmo) {
                    const float t_ref = vdot((L + dir * (beam_len * 0.5f)) - ro, rd);
                    float t0 = 1e30f;
                    float c0 = eval_ring_3d(ro, rd, L, dir, r_lamp, px_scale, 1.35f, t0);
                    if (c0 > 0.001f) { accum = accum + hot_col * (c0 * 1.25f); gizmo_cov = (std::max)(gizmo_cov, c0 * 0.92f); }
                    float tm = 1e30f;
                    float cm = eval_ring_3d(ro, rd, L + dir * (beam_len * 0.45f), dir, r_far * 0.45f, px_scale, 1.05f, tm);
                    if (cm > 0.001f) { accum = accum + col * (cm * 0.68f); gizmo_cov = (std::max)(gizmo_cov, cm * 0.62f); }
                    float tf = 1e30f;
                    float cf = eval_ring_3d(ro, rd, L + dir * (beam_len * 0.96f), dir, r_far * 0.96f, px_scale, 1.25f, tf);
                    if (cf > 0.001f) {
                        float df = saturate_f(1.10f - 0.35f * saturate_f((tf - t_ref) / (std::max)(beam_len, 1e-3f)));
                        accum = accum + col * (cf * df * 0.92f);
                        gizmo_cov = (std::max)(gizmo_cov, cf * df * 0.80f);
                    }
                    const float cs4[4] = { 1.0f, -1.0f, 0.0f,  0.0f };
                    const float sn4[4] = { 0.0f,  0.0f, 1.0f, -1.0f };
                    for (int k = 0; k < 4; ++k) {
                        const Vec3 radial = b_ax * cs4[k] + v_ax * sn4[k];
                        float tr = 1e30f;
                        float cr = eval_segment_3d(ro, rd, L + radial * (r_lamp * 0.55f),
                                                   L + dir * (beam_len * 0.96f) + radial * (r_far * 0.96f),
                                                   px_scale, 1.05f, tr);
                        if (cr > 0.001f) { accum = accum + col * (cr * 0.78f); gizmo_cov = (std::max)(gizmo_cov, cr * 0.70f); }
                    }
                    float ta = 1e30f;
                    const float head = clamp_f(r_lamp * 1.1f, beam_len * 0.06f, beam_len * 0.16f);
                    float ca = eval_arrow_3d(ro, rd, L, dir, b_ax, v_ax, beam_len * 0.96f, head, px_scale, 1.25f, ta);
                    if (ca > 0.001f) { accum = accum + warm_accent * (ca * 1.12f); gizmo_cov = (std::max)(gizmo_cov, ca * 0.88f); }
                }
            }

            const float peak = (std::max)(accum.x, (std::max)(accum.y, accum.z));
            if (peak <= 1e-5f && gizmo_cov <= 1e-5f) {
                row[x] = { 0, 0, 0, 0 };
                continue;
            }
            Vec3 tm{
                accum.x / (1.0f + 0.62f * accum.x),
                accum.y / (1.0f + 0.62f * accum.y),
                accum.z / (1.0f + 0.62f * accum.z)
            };
            const float core_whiten = saturate_f((peak - 1.35f) * 0.28f);
            tm = vlerp(tm, { 1.0f, 1.0f, 1.0f }, core_whiten * 0.55f);
            const float sr = linear_to_srgb_s(tm.x);
            const float sg = linear_to_srgb_s(tm.y);
            const float sb = linear_to_srgb_s(tm.z);
            const float alpha = saturate_f((std::max)((std::max)(sr, (std::max)(sg, sb)), gizmo_cov));
            const float inv_a = (alpha > 1e-4f) ? (1.0f / alpha) : 0.0f;
            row[x] = { to_u8(sr * inv_a), to_u8(sg * inv_a), to_u8(sb * inv_a), to_u8(alpha) };
        }
    }
}

} // namespace mesh3d
