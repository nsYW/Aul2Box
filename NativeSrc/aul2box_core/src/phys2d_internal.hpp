#pragma once
#include "aul2box_common.hpp"
#include <array>
#include <deque>
#include <map>
#include <unordered_map>
#include <vector>

namespace sgfx {

struct P2Vec {
    double x = 0.0, y = 0.0;
    constexpr P2Vec() = default;
    constexpr P2Vec(double x_, double y_) : x(x_), y(y_) {}
    constexpr P2Vec operator+(const P2Vec& o) const noexcept { return {x + o.x, y + o.y}; }
    constexpr P2Vec operator-(const P2Vec& o) const noexcept { return {x - o.x, y - o.y}; }
    constexpr P2Vec operator-() const noexcept { return {-x, -y}; }
    constexpr P2Vec operator*(double s) const noexcept { return {x * s, y * s}; }
    P2Vec& operator+=(const P2Vec& o) noexcept { x += o.x; y += o.y; return *this; }
    P2Vec& operator-=(const P2Vec& o) noexcept { x -= o.x; y -= o.y; return *this; }
};

inline constexpr double p2_dot(const P2Vec& a, const P2Vec& b) noexcept { return a.x * b.x + a.y * b.y; }
inline constexpr double p2_cross(const P2Vec& a, const P2Vec& b) noexcept { return a.x * b.y - a.y * b.x; }
inline constexpr P2Vec p2_cross_sv(double s, const P2Vec& v) noexcept { return {-s * v.y, s * v.x}; }
inline double p2_len2(const P2Vec& v) noexcept { return p2_dot(v, v); }
inline P2Vec p2_norm(const P2Vec& v) noexcept {
    double l = std::sqrt(p2_len2(v));
    return (l > 1e-12) ? P2Vec(v.x / l, v.y / l) : P2Vec(1.0, 0.0);
}
inline P2Vec p2_rot(const P2Vec& v, double c, double s) noexcept {
    return {v.x * c - v.y * s, v.x * s + v.y * c};
}
inline P2Vec p2_out_normal(const P2Vec& e) noexcept {
    return p2_norm(P2Vec(e.y, -e.x));
}

struct P2Plane {
    P2Vec normal{0.0, -1.0};
    P2Vec point{0.0, 0.0};
    double friction = 0.5;
    double restitution = 0.6;
};

struct P2Body {
    int id = 0;
    int body_type = 1; // 1=dynamic, 2=static
    int shape = 1;     // 1=box, 2=circle, 3=rounded_box, 4=capsule, 5=triangle
    P2Vec pos{};
    P2Vec vel{};
    double angle = 0.0;
    double angvel = 0.0;
    double sx = 1.0, sy = 1.0;
    P2Vec gravity{0.0, 9.8};
    double friction = 0.5;
    double restitution = 0.6;
    double inv_mass = 1.0;
    double inv_inertia = 1.0;
    std::array<P2Vec, 8> local_verts{};
    int vert_count = 0;
    double radius = 0.5;
    double half_shaft = 0.5;

    void build_geometry() {
        double w = std::max(0.01, sx);
        double h = std::max(0.01, sy);
        vert_count = 0;
        double inertia = 1.0;
        if (shape == 2) {
            radius = 0.5 * w;
            inertia = 0.5 * radius * radius;
        } else if (shape == 4) {
            radius = 0.5 * w;
            half_shaft = 0.5 * h;
            double m_rect = w * h;
            double m_semi = 0.5 * PI_D * radius * radius;
            double m_tot = std::max(1e-6, m_rect + 2.0 * m_semi);
            double d_semi = half_shaft + (4.0 * radius) / (3.0 * PI_D);
            inertia = (m_rect / m_tot) * (w * w + h * h) / 12.0 +
                      2.0 * (m_semi / m_tot) * (0.5 * radius * radius + d_semi * d_semi);
        } else if (shape == 5) {
            vert_count = 3;
            local_verts[0] = {0.0, -2.0 * h / 3.0};
            local_verts[1] = {+0.5 * w, +h / 3.0};
            local_verts[2] = {-0.5 * w, +h / 3.0};
            inertia = (w * w + h * h) / 18.0;
        } else if (shape == 3) {
            double hx = 0.5 * w, hy = 0.5 * h, b = 0.15 * std::min(hx, hy);
            vert_count = 8;
            local_verts[0] = {-hx + b, -hy}; local_verts[1] = {+hx - b, -hy};
            local_verts[2] = {+hx, -hy + b}; local_verts[3] = {+hx, +hy - b};
            local_verts[4] = {+hx - b, +hy}; local_verts[5] = {-hx + b, +hy};
            local_verts[6] = {-hx, +hy - b}; local_verts[7] = {-hx, -hy + b};
            inertia = (w * w + h * h) / 12.0;
        } else {
            double hx = 0.5 * w, hy = 0.5 * h;
            vert_count = 4;
            local_verts[0] = {-hx, -hy}; local_verts[1] = {+hx, -hy};
            local_verts[2] = {+hx, +hy}; local_verts[3] = {-hx, +hy};
            inertia = (w * w + h * h) / 12.0;
        }
        if (body_type == 1 && inv_mass > 0.0) {
            double I = std::max(1e-5, (1.0 / inv_mass) * inertia);
            inv_inertia = 1.0 / I;
        } else {
            inv_mass = 0.0;
            inv_inertia = 0.0;
        }
    }

    int world_verts(std::array<P2Vec, 8>& out) const noexcept {
        double c = std::cos(angle), s = std::sin(angle);
        for (int i = 0; i < vert_count; ++i) {
            out[static_cast<size_t>(i)] = pos + p2_rot(local_verts[static_cast<size_t>(i)], c, s);
        }
        return vert_count;
    }

    void capsule_endpoints(P2Vec& p0, P2Vec& p1) const noexcept {
        P2Vec axis = p2_rot(P2Vec(0.0, half_shaft), std::cos(angle), std::sin(angle));
        p0 = pos - axis;
        p1 = pos + axis;
    }

    void compute_aabb(P2Vec& bmin, P2Vec& bmax) const noexcept {
        if (shape == 2) {
            bmin = {pos.x - radius, pos.y - radius};
            bmax = {pos.x + radius, pos.y + radius};
        } else if (shape == 4) {
            P2Vec a, b; capsule_endpoints(a, b);
            bmin = {std::min(a.x, b.x) - radius, std::min(a.y, b.y) - radius};
            bmax = {std::max(a.x, b.x) + radius, std::max(a.y, b.y) + radius};
        } else {
            std::array<P2Vec, 8> wv;
            int n = world_verts(wv);
            bmin = {+1e30, +1e30}; bmax = {-1e30, -1e30};
            for (int i = 0; i < n; ++i) {
                bmin.x = std::min(bmin.x, wv[static_cast<size_t>(i)].x);
                bmin.y = std::min(bmin.y, wv[static_cast<size_t>(i)].y);
                bmax.x = std::max(bmax.x, wv[static_cast<size_t>(i)].x);
                bmax.y = std::max(bmax.y, wv[static_cast<size_t>(i)].y);
            }
        }
    }
};

// Joint types:
// 0 = Distance (rigid/compliant fixed distance)
// 1 = Spring   (soft spring-damper)
// 2 = Revolute (pin hinge)
// 3 = Weld     (fixed relative position + angle)
// 4 = Rope     (max-distance unilateral constraint)
struct P2Joint {
    int id = 0;
    int idxA = -1;       // index in bodies vector (always >= 0)
    int idxB = -1;       // index in bodies vector, or -1 for static world anchor
    int type = 0;        // 0..4
    P2Vec localA{};      // local anchor on A
    P2Vec localB{};      // local anchor on B (or world point if idxB < 0)
    double rest_len = 0.0;
    double rest_angle = 0.0;
    double stiffness = 0.0; // >0: spring k or compliance stiffness; <=0: rigid
    double damping = 0.1;
};

struct P2ContactPt {
    P2Vec pos, normal;
    double depth = 0.0;
    uint64_t key = 0;
};

struct P2Manifold {
    int idxA = -1, idxB = -1;
    double friction = 0.5, restitution = 0.6;
    std::array<P2ContactPt, 2> pts{};
    int count = 0;
};

inline uint64_t p2_ckey(int idA, int idB, int feat) noexcept {
    return (static_cast<uint64_t>(static_cast<uint32_t>(idA + 4096)) << 40) |
           (static_cast<uint64_t>(static_cast<uint32_t>(idB + 4096)) << 16) |
           static_cast<uint64_t>(feat & 0xFFFF);
}

inline P2Vec p2_closest_seg(const P2Vec& p, const P2Vec& a, const P2Vec& b) noexcept {
    P2Vec ab = b - a;
    double l2 = p2_len2(ab);
    double t = (l2 > 1e-12) ? std::clamp(p2_dot(p - a, ab) / l2, 0.0, 1.0) : 0.0;
    return a + ab * t;
}

inline void p2_closest_seg_seg(const P2Vec& p1, const P2Vec& q1, const P2Vec& p2, const P2Vec& q2,
                               P2Vec& c1, P2Vec& c2) noexcept {
    P2Vec d1 = q1 - p1, d2 = q2 - p2, r = p1 - p2;
    double a = p2_dot(d1, d1), e = p2_dot(d2, d2), f = p2_dot(d2, r);
    double s = 0.0, t = 0.0;
    if (a <= 1e-12 && e <= 1e-12) { c1 = p1; c2 = p2; return; }
    if (a <= 1e-12) {
        t = std::clamp(f / e, 0.0, 1.0);
    } else {
        double c = p2_dot(d1, r);
        if (e <= 1e-12) {
            s = std::clamp(-c / a, 0.0, 1.0);
        } else {
            double b = p2_dot(d1, d2), denom = a * e - b * b;
            s = (denom > 1e-12) ? std::clamp((b * f - c * e) / denom, 0.0, 1.0) : 0.0;
            t = (b * s + f) / e;
            if (t < 0.0) { t = 0.0; s = std::clamp(-c / a, 0.0, 1.0); }
            else if (t > 1.0) { t = 1.0; s = std::clamp((b - c) / a, 0.0, 1.0); }
        }
    }
    c1 = p1 + d1 * s;
    c2 = p2 + d2 * t;
}

inline bool p2_circle_vs_poly_pt(const P2Vec& cpos, double r, const std::array<P2Vec, 8>& wv, int nv,
                                 P2Vec& out_n, double& out_d, P2Vec& out_pt) noexcept {
    double max_sep = -1e30;
    P2Vec best_n{0.0, -1.0};
    for (int i = 0; i < nv; ++i) {
        P2Vec en = p2_out_normal(wv[(i + 1) % nv] - wv[i]);
        double sep = p2_dot(cpos - wv[i], en);
        if (sep > r) return false;
        if (sep > max_sep) { max_sep = sep; best_n = en; }
    }
    if (max_sep <= 0.0) {
        out_n = best_n; out_d = r - max_sep; out_pt = cpos - best_n * r;
        return true;
    }
    double min_d2 = 1e30;
    P2Vec closest{};
    for (int i = 0; i < nv; ++i) {
        P2Vec cp = p2_closest_seg(cpos, wv[i], wv[(i + 1) % nv]);
        double d2 = p2_len2(cpos - cp);
        if (d2 < min_d2) { min_d2 = d2; closest = cp; }
    }
    if (min_d2 >= r * r) return false;
    double dist = std::sqrt(min_d2);
    out_n = (dist > 1e-9) ? ((cpos - closest) * (1.0 / dist)) : best_n;
    out_d = r - dist;
    out_pt = closest;
    return true;
}

inline int p2_clip_seg(const P2Vec in[2], P2Vec out[2], const P2Vec& n, double off) noexcept {
    int cnt = 0;
    double d0 = p2_dot(n, in[0]) - off;
    double d1 = p2_dot(n, in[1]) - off;
    if (d0 <= 0.0) out[cnt++] = in[0];
    if (d1 <= 0.0) out[cnt++] = in[1];
    if (d0 * d1 < 0.0 && cnt < 2) {
        out[cnt++] = in[0] + (in[1] - in[0]) * (d0 / (d0 - d1));
    }
    return cnt;
}

inline double p2_min_sep_axis(const std::array<P2Vec, 8>& va, int na,
                              const std::array<P2Vec, 8>& vb, int nb,
                              int& best_face) noexcept {
    double best_sep = -1e30;
    best_face = 0;
    for (int i = 0; i < na; ++i) {
        P2Vec n = p2_out_normal(va[(i + 1) % na] - va[i]);
        double min_p = +1e30;
        for (int j = 0; j < nb; ++j) min_p = std::min(min_p, p2_dot(vb[j] - va[i], n));
        if (min_p > best_sep) { best_sep = min_p; best_face = i; }
    }
    return best_sep;
}

inline void p2_collide_plane_body(const P2Plane& pl, int pidx, const P2Body& b, int idxB,
                                  std::vector<P2Manifold>& out) {
    if (b.body_type != 1) return;
    P2Manifold m{};
    m.idxA = -1; m.idxB = idxB;
    m.friction = std::min(pl.friction, b.friction);
    m.restitution = pl.restitution * b.restitution;
    const P2Vec& n = pl.normal;
    if (b.shape == 2) {
        double depth = b.radius - p2_dot(b.pos - pl.point, n);
        if (depth > 0.0) {
            m.pts[0] = {b.pos - n * b.radius, n, depth, p2_ckey(-10 - pidx, b.id, 0)};
            m.count = 1;
            out.push_back(m);
        }
    } else if (b.shape == 4) {
        P2Vec ep[2]; b.capsule_endpoints(ep[0], ep[1]);
        for (int k = 0; k < 2; ++k) {
            double depth = b.radius - p2_dot(ep[k] - pl.point, n);
            if (depth > 0.0) {
                m.pts[m.count++] = {ep[k] - n * b.radius, n, depth, p2_ckey(-10 - pidx, b.id, k)};
            }
        }
        if (m.count > 0) out.push_back(m);
    } else {
        std::array<P2Vec, 8> wv;
        int nv = b.world_verts(wv);
        struct Hit { int vi; double d; P2Vec pt; };
        Hit hits[8];
        int nh = 0;
        for (int i = 0; i < nv; ++i) {
            double depth = -p2_dot(wv[i] - pl.point, n);
            if (std::isfinite(depth) && depth > 0.0) hits[nh++] = {i, depth, wv[i]};
        }
        if (nh > 0) {
            std::sort(hits, hits + nh, [](const Hit& a, const Hit& c) { return a.d > c.d; });
            int keep = std::min(nh, 2);
            for (int k = 0; k < keep; ++k) {
                m.pts[k] = {hits[k].pt, n, hits[k].d, p2_ckey(-10 - pidx, b.id, hits[k].vi)};
            }
            m.count = keep;
            out.push_back(m);
        }
    }
}

inline void p2_collide_bodies(const P2Body& a, int idxA, const P2Body& b, int idxB,
                              std::vector<P2Manifold>& out) {
    if (a.body_type != 1 && b.body_type != 1) return;
    P2Vec amin, amax, bmin, bmax;
    a.compute_aabb(amin, amax);
    b.compute_aabb(bmin, bmax);
    if (amax.x < bmin.x || bmax.x < amin.x || amax.y < bmin.y || bmax.y < amin.y) return;

    P2Manifold m{};
    m.idxA = idxA; m.idxB = idxB;
    m.friction = std::min(a.friction, b.friction);
    m.restitution = a.restitution * b.restitution;

    bool ac = (a.shape == 2), bc = (b.shape == 2);
    bool ap = (a.shape == 4), bp = (b.shape == 4);

    if ((ac || ap) && (bc || bp)) {
        P2Vec a0 = a.pos, a1 = a.pos, b0 = b.pos, b1 = b.pos;
        if (ap) a.capsule_endpoints(a0, a1);
        if (bp) b.capsule_endpoints(b0, b1);
        P2Vec ca, cb; p2_closest_seg_seg(a0, a1, b0, b1, ca, cb);
        P2Vec d = cb - ca;
        double rsum = a.radius + b.radius, d2 = p2_len2(d);
        if (d2 < rsum * rsum) {
            double dist = std::sqrt(d2);
            P2Vec n = (dist > 1e-9) ? (d * (1.0 / dist)) : P2Vec(0.0, -1.0);
            double dep = rsum - dist;
            m.pts[0] = {ca + n * (a.radius - 0.5 * dep), n, dep, p2_ckey(a.id, b.id, 0)};
            m.count = 1;
        }
    } else if (ac || bc || ap || bp) {
        const bool a_is_round = (ac || ap);
        const P2Body& rnd = a_is_round ? a : b;
        const P2Body& ply = a_is_round ? b : a;
        const bool flip = !a_is_round;
        std::array<P2Vec, 8> wv;
        int nv = ply.world_verts(wv);
        P2Vec e0 = rnd.pos, e1 = rnd.pos;
        if (rnd.shape == 4) rnd.capsule_endpoints(e0, e1);
        P2Vec ntmp, ptmp; double dtmp = 0.0;
        if (rnd.shape == 2) {
            if (p2_circle_vs_poly_pt(e0, rnd.radius, wv, nv, ntmp, dtmp, ptmp)) {
                m.pts[0] = {ptmp, flip ? ntmp : -ntmp, dtmp, p2_ckey(a.id, b.id, 0)};
                m.count = 1;
            }
        } else {
            struct Cand { P2Vec pt, n; double d; int f; };
            Cand cands[12]; int nc = 0;
            if (p2_circle_vs_poly_pt(e0, rnd.radius, wv, nv, ntmp, dtmp, ptmp)) cands[nc++] = {ptmp, ntmp, dtmp, 100};
            if (p2_circle_vs_poly_pt(e1, rnd.radius, wv, nv, ntmp, dtmp, ptmp)) cands[nc++] = {ptmp, ntmp, dtmp, 101};
            for (int i = 0; i < nv && nc < 12; ++i) {
                P2Vec cs, ce; p2_closest_seg_seg(e0, e1, wv[i], wv[(i + 1) % nv], cs, ce);
                if (p2_circle_vs_poly_pt(cs, rnd.radius, wv, nv, ntmp, dtmp, ptmp)) cands[nc++] = {ptmp, ntmp, dtmp, i};
            }
            if (nc > 0) {
                std::sort(cands, cands + nc, [](const Cand& x, const Cand& y) { return x.d > y.d; });
                m.pts[0] = {cands[0].pt, flip ? cands[0].n : -cands[0].n, cands[0].d, p2_ckey(a.id, b.id, cands[0].f)};
                m.count = 1;
                for (int i = 1; i < nc; ++i) {
                    if (p2_len2(cands[i].pt - cands[0].pt) > 1e-4 && p2_dot(cands[i].n, cands[0].n) > 0.7) {
                        m.pts[1] = {cands[i].pt, flip ? cands[i].n : -cands[i].n, cands[i].d, p2_ckey(a.id, b.id, cands[i].f)};
                        m.count = 2;
                        break;
                    }
                }
            }
        }
    } else {
        std::array<P2Vec, 8> va, vb;
        int na = a.world_verts(va), nb = b.world_verts(vb);
        int faceA = 0, faceB = 0;
        double sepA = p2_min_sep_axis(va, na, vb, nb, faceA);
        if (sepA > 0.0) return;
        double sepB = p2_min_sep_axis(vb, nb, va, na, faceB);
        if (sepB > 0.0) return;

        bool ref_is_A = (sepA >= sepB - 1e-4);
        const auto& vref = ref_is_A ? va : vb;
        const int nref = ref_is_A ? na : nb;
        const auto& vinc = ref_is_A ? vb : va;
        const int ninc = ref_is_A ? nb : na;
        const int rface = ref_is_A ? faceA : faceB;

        P2Vec r0 = vref[rface], r1 = vref[(rface + 1) % nref];
        P2Vec rdir = p2_norm(r1 - r0), rnorm = p2_out_normal(r1 - r0);
        int iface = 0; double min_d = +1e30;
        for (int i = 0; i < ninc; ++i) {
            double d = p2_dot(p2_out_normal(vinc[(i + 1) % ninc] - vinc[i]), rnorm);
            if (d < min_d) { min_d = d; iface = i; }
        }
        P2Vec iseg[2] = {vinc[iface], vinc[(iface + 1) % ninc]}, c1[2], c2[2];
        if (p2_clip_seg(iseg, c1, -rdir, -p2_dot(rdir, r0)) < 2) return;
        if (p2_clip_seg(c1, c2, rdir, p2_dot(rdir, r1)) < 2) return;
        double roff = p2_dot(rnorm, r0);
        P2Vec n_ab = ref_is_A ? rnorm : -rnorm;
        for (int k = 0; k < 2; ++k) {
            double sep = p2_dot(rnorm, c2[k]) - roff;
            if (sep <= 0.0) {
                m.pts[m.count++] = {c2[k], n_ab, -sep, p2_ckey(a.id, b.id, (rface << 4) | (iface << 1) | k)};
            }
        }
    }
    if (m.count > 0) out.push_back(m);
}

struct Phys2DWorldResource : IManagedResource {
    struct WarmImp { double jn = 0.0, jt = 0.0; };
    struct Snap {
        int frame = 0;
        std::vector<P2Body> bodies;
        std::unordered_map<uint64_t, WarmImp> warm;
    };

    double scale = 1.0;
    int current_frame = 0;
    std::vector<P2Plane> planes;
    std::vector<P2Body> initial_bodies;
    std::vector<P2Body> bodies;
    std::vector<P2Joint> joints;
    std::unordered_map<uint64_t, WarmImp> warm_cache;
    std::map<int, Snap> snapshots;
    std::deque<int> snap_order;
    static constexpr size_t kMaxSnapshots = 512;

    size_t approx_bytes() const noexcept override {
        return sizeof(*this) + bodies.size() * sizeof(P2Body) * 2 + joints.size() * sizeof(P2Joint) + snapshots.size() * 2048;
    }

    int find_body_index(int body_id) const noexcept {
        for (size_t i = 0; i < initial_bodies.size(); ++i) {
            if (initial_bodies[i].id == body_id) return static_cast<int>(i);
        }
        return -1;
    }

    void save_snapshot(int f) {
        Snap s{f, bodies, warm_cache};
        auto it = snapshots.find(f);
        if (it != snapshots.end()) { it->second = std::move(s); return; }
        snapshots.emplace(f, std::move(s));
        snap_order.push_back(f);
        while (snapshots.size() > kMaxSnapshots && !snap_order.empty()) {
            int ev = snap_order.front();
            snap_order.pop_front();
            if (ev == 0) { snap_order.push_back(0); continue; }
            snapshots.erase(ev);
        }
    }

    void reset_to_zero() {
        bodies = initial_bodies;
        warm_cache.clear();
        snapshots.clear();
        snap_order.clear();
        current_frame = 0;
        save_snapshot(0);
    }

    void solve_joints_velocity(double dt) {
        if (joints.empty() || dt <= 1e-9) return;
        const double inv_dt = 1.0 / dt;
        const size_t nb = bodies.size();
        for (const auto& j : joints) {
            if (j.idxA < 0 || static_cast<size_t>(j.idxA) >= nb) continue;
            P2Body& A = bodies[static_cast<size_t>(j.idxA)];
            P2Body* B = (j.idxB >= 0 && static_cast<size_t>(j.idxB) < nb)
                      ? &bodies[static_cast<size_t>(j.idxB)] : nullptr;
            double imA = A.inv_mass, iiA = A.inv_inertia;
            double imB = B ? B->inv_mass : 0.0;
            double iiB = B ? B->inv_inertia : 0.0;
            if (imA + imB + iiA + iiB <= 1e-12) continue;

            P2Vec rA = p2_rot(j.localA, std::cos(A.angle), std::sin(A.angle));
            P2Vec pA = A.pos + rA;
            P2Vec rB = B ? p2_rot(j.localB, std::cos(B->angle), std::sin(B->angle)) : P2Vec{};
            P2Vec pB = B ? (B->pos + rB) : j.localB;

            P2Vec vA = A.vel + p2_cross_sv(A.angvel, rA);
            P2Vec vB = B ? (B->vel + p2_cross_sv(B->angvel, rB)) : P2Vec{};

            if (j.type == 0 || j.type == 1 || j.type == 4) {
                // Distance (0), Spring (1), Rope (4)
                P2Vec d = pB - pA;
                double dist = std::sqrt(p2_len2(d));
                P2Vec u = (dist > 1e-9) ? (d * (1.0 / dist)) : P2Vec{1.0, 0.0};
                double C = dist - j.rest_len;
                if (j.type == 4 && C <= 0.0) continue; // slack rope

                double rnA = p2_cross(rA, u);
                double rnB = p2_cross(rB, u);
                double K = imA + imB + rnA * rnA * iiA + rnB * rnB * iiB;
                if (K <= 1e-12) continue;

                double vrel = p2_dot(vB - vA, u);
                double jn = 0.0;
                if (j.type == 1) {
                    // Compliant spring-damper (semi-implicit XPBD-stabilized)
                    double k_stiff = (j.stiffness > 0.0) ? j.stiffness : 25.0;
                    double c_damp = std::max(0.0, j.damping);
                    double gamma = 1.0 / std::max(k_stiff * dt + c_damp, 1e-12);
                    double denom = K + gamma * inv_dt;
                    jn = -(vrel + (k_stiff * gamma) * C * inv_dt) / std::max(denom, 1e-12);
                } else {
                    // Rigid or compliant Distance / Rope
                    double compliance = (j.stiffness > 1e-6) ? (1.0 / (j.stiffness * dt * dt)) : 0.0;
                    double baum = 0.25 * inv_dt * C;
                    double damp_term = std::clamp(j.damping, 0.0, 0.95) * vrel;
                    jn = -(vrel + baum + 0.1 * damp_term) / std::max(K + compliance, 1e-12);
                    if (j.type == 4 && jn > 0.0) jn = 0.0; // pull-only
                }
                P2Vec imp = u * jn;
                if (imA > 0.0) { A.vel -= imp * imA; A.angvel -= p2_cross(rA, imp) * iiA; }
                if (B && imB > 0.0) { B->vel += imp * imB; B->angvel += p2_cross(rB, imp) * iiB; }
            } else {
                // Revolute (2) or Weld (3): 2x2 pin constraint
                double k00 = imA + imB + rA.y * rA.y * iiA + rB.y * rB.y * iiB;
                double k01 = -rA.x * rA.y * iiA - rB.x * rB.y * iiB;
                double k11 = imA + imB + rA.x * rA.x * iiA + rB.x * rB.x * iiB;
                double compliance = (j.stiffness > 1e-6) ? (1.0 / (j.stiffness * dt * dt)) : 0.0;
                k00 += compliance;
                k11 += compliance;
                double det = k00 * k11 - k01 * k01;
                if (std::fabs(det) > 1e-12) {
                    P2Vec Cpos = pB - pA;
                    P2Vec rhs = -((vB - vA) + Cpos * (0.3 * inv_dt));
                    double inv_det = 1.0 / det;
                    P2Vec imp{
                        ( k11 * rhs.x - k01 * rhs.y) * inv_det,
                        (-k01 * rhs.x + k00 * rhs.y) * inv_det
                    };
                    if (imA > 0.0) { A.vel -= imp * imA; A.angvel -= p2_cross(rA, imp) * iiA; }
                    if (B && imB > 0.0) { B->vel += imp * imB; B->angvel += p2_cross(rB, imp) * iiB; }
                }
                if (j.type == 3) {
                    // Angular lock for Weld
                    double K_ang = iiA + iiB + compliance;
                    if (K_ang > 1e-12) {
                        double angB = B ? B->angle : 0.0;
                        double angvelB = B ? B->angvel : 0.0;
                        double C_ang = std::remainder((angB - A.angle) - j.rest_angle, TAU_D);
                        if (!std::isfinite(C_ang)) C_ang = 0.0;
                        double w_rel = angvelB - A.angvel;
                        double j_ang = -(w_rel + 0.3 * inv_dt * C_ang) / K_ang;
                        if (iiA > 0.0) A.angvel -= j_ang * iiA;
                        if (B && iiB > 0.0) B->angvel += j_ang * iiB;
                    }
                }
            }
        }
    }

    void solve_joints_position() {
        if (joints.empty()) return;
        const size_t nb = bodies.size();
        for (int iter = 0; iter < 4; ++iter) {
            for (const auto& j : joints) {
                if (j.type == 1) continue; // springs are soft, no hard position snap
                if (j.idxA < 0 || static_cast<size_t>(j.idxA) >= nb) continue;
                P2Body& A = bodies[static_cast<size_t>(j.idxA)];
                P2Body* B = (j.idxB >= 0 && static_cast<size_t>(j.idxB) < nb)
                          ? &bodies[static_cast<size_t>(j.idxB)] : nullptr;
                double imA = A.inv_mass, iiA = A.inv_inertia;
                double imB = B ? B->inv_mass : 0.0;
                double iiB = B ? B->inv_inertia : 0.0;
                if (imA + imB + iiA + iiB <= 1e-12) continue;

                P2Vec rA = p2_rot(j.localA, std::cos(A.angle), std::sin(A.angle));
                P2Vec pA = A.pos + rA;
                P2Vec rB = B ? p2_rot(j.localB, std::cos(B->angle), std::sin(B->angle)) : P2Vec{};
                P2Vec pB = B ? (B->pos + rB) : j.localB;

                if (j.type == 0 || j.type == 4) {
                    P2Vec d = pB - pA;
                    double dist = std::sqrt(p2_len2(d));
                    double C = dist - j.rest_len;
                    if (j.type == 4 && C <= 0.0) continue;
                    if (std::fabs(C) < 1e-6) continue;
                    P2Vec u = (dist > 1e-9) ? (d * (1.0 / dist)) : P2Vec{1.0, 0.0};
                    double rnA = p2_cross(rA, u), rnB = p2_cross(rB, u);
                    double K = imA + imB + rnA * rnA * iiA + rnB * rnB * iiB;
                    if (K <= 1e-12) continue;
                    double lam = -0.5 * C / K;
                    P2Vec dp = u * lam;
                    if (imA > 0.0) { A.pos -= dp * imA; A.angle -= p2_cross(rA, dp) * iiA; }
                    if (B && imB > 0.0) { B->pos += dp * imB; B->angle += p2_cross(rB, dp) * iiB; }
                } else {
                    P2Vec Cpos = pB - pA;
                    if (p2_len2(Cpos) > 1e-12) {
                        double k00 = imA + imB + rA.y * rA.y * iiA + rB.y * rB.y * iiB;
                        double k01 = -rA.x * rA.y * iiA - rB.x * rB.y * iiB;
                        double k11 = imA + imB + rA.x * rA.x * iiA + rB.x * rB.x * iiB;
                        double det = k00 * k11 - k01 * k01;
                        if (std::fabs(det) > 1e-12) {
                            double inv_det = 1.0 / det;
                            P2Vec dp{
                                (-0.5 * ( k11 * Cpos.x - k01 * Cpos.y)) * inv_det,
                                (-0.5 * (-k01 * Cpos.x + k00 * Cpos.y)) * inv_det
                            };
                            if (imA > 0.0) { A.pos -= dp * imA; A.angle -= p2_cross(rA, dp) * iiA; }
                            if (B && imB > 0.0) { B->pos += dp * imB; B->angle += p2_cross(rB, dp) * iiB; }
                        }
                    }
                    if (j.type == 3 && (iiA + iiB) > 1e-12) {
                        double angB = B ? B->angle : 0.0;
                        double C_ang = std::remainder((angB - A.angle) - j.rest_angle, TAU_D);
                        if (!std::isfinite(C_ang)) C_ang = 0.0;
                        double da = -0.5 * C_ang / (iiA + iiB);
                        if (iiA > 0.0) A.angle -= da * iiA;
                        if (B && iiB > 0.0) B->angle += da * iiB;
                    }
                }
            }
        }
    }

    void simulate_substep(double dt) {
        const size_t nb = bodies.size();
        for (size_t i = 0; i < nb; ++i) {
            if (bodies[i].body_type != 1) continue;
            bodies[i].vel += bodies[i].gravity * dt;
            double damp = std::max(0.0, 1.0 - 0.002 * dt);
            bodies[i].vel = bodies[i].vel * damp;
            bodies[i].angvel *= damp;
        }
        std::vector<P2Manifold> manifolds;
        manifolds.reserve(nb * 4 + 16);
        for (size_t i = 0; i < nb; ++i) {
            for (size_t p = 0; p < planes.size(); ++p) {
                p2_collide_plane_body(planes[p], static_cast<int>(p), bodies[i], static_cast<int>(i), manifolds);
            }
        }
        for (size_t i = 0; i < nb; ++i) {
            for (size_t j = i + 1; j < nb; ++j) {
                p2_collide_bodies(bodies[i], static_cast<int>(i), bodies[j], static_cast<int>(j), manifolds);
            }
        }

        struct SC {
            int idxA, idxB;
            P2Vec rA, rB, n, t;
            double inv_kn, inv_kt, bounce_bias, depth, mu, jn, jt;
            uint64_t key;
        };
        std::vector<SC> scs;
        scs.reserve(manifolds.size() * 2);
        for (const auto& m : manifolds) {
            bool hasA = (m.idxA >= 0);
            P2Body* A = hasA ? &bodies[static_cast<size_t>(m.idxA)] : nullptr;
            P2Body& B = bodies[static_cast<size_t>(m.idxB)];
            for (int k = 0; k < m.count; ++k) {
                const auto& cp = m.pts[static_cast<size_t>(k)];
                SC sc{};
                sc.idxA = m.idxA; sc.idxB = m.idxB;
                sc.n = cp.normal; sc.t = {-cp.normal.y, cp.normal.x};
                sc.rA = hasA ? (cp.pos - A->pos) : P2Vec{};
                sc.rB = cp.pos - B.pos;
                sc.depth = cp.depth; sc.mu = m.friction; sc.key = cp.key;
                double imA = hasA ? A->inv_mass : 0.0, iiA = hasA ? A->inv_inertia : 0.0;
                double rnA = p2_cross(sc.rA, sc.n), rnB = p2_cross(sc.rB, sc.n);
                double rtA = p2_cross(sc.rA, sc.t), rtB = p2_cross(sc.rB, sc.t);
                double kn = imA + B.inv_mass + rnA * rnA * iiA + rnB * rnB * B.inv_inertia;
                double kt = imA + B.inv_mass + rtA * rtA * iiA + rtB * rtB * B.inv_inertia;
                sc.inv_kn = (kn > 1e-12) ? (1.0 / kn) : 0.0;
                sc.inv_kt = (kt > 1e-12) ? (1.0 / kt) : 0.0;
                P2Vec vA = hasA ? (A->vel + p2_cross_sv(A->angvel, sc.rA)) : P2Vec{};
                P2Vec vB = B.vel + p2_cross_sv(B.angvel, sc.rB);
                double vn = p2_dot(vB - vA, sc.n);
                sc.bounce_bias = (vn < -0.35) ? (-m.restitution * vn) : 0.0;

                auto wit = warm_cache.find(sc.key);
                if (wit != warm_cache.end() && sc.bounce_bias == 0.0) {
                    sc.jn = wit->second.jn * 0.85;
                    sc.jt = wit->second.jt * 0.85;
                    P2Vec imp = sc.n * sc.jn + sc.t * sc.jt;
                    if (hasA && A->inv_mass > 0.0) {
                        A->vel -= imp * A->inv_mass;
                        A->angvel -= p2_cross(sc.rA, imp) * A->inv_inertia;
                    }
                    if (B.inv_mass > 0.0) {
                        B.vel += imp * B.inv_mass;
                        B.angvel += p2_cross(sc.rB, imp) * B.inv_inertia;
                    }
                }
                scs.push_back(sc);
            }
        }

        for (int iter = 0; iter < 12; ++iter) {
            solve_joints_velocity(dt);
            for (auto& sc : scs) {
                P2Body* A = (sc.idxA >= 0) ? &bodies[static_cast<size_t>(sc.idxA)] : nullptr;
                P2Body& B = bodies[static_cast<size_t>(sc.idxB)];
                {
                    P2Vec vA = A ? (A->vel + p2_cross_sv(A->angvel, sc.rA)) : P2Vec{};
                    P2Vec vB = B.vel + p2_cross_sv(B.angvel, sc.rB);
                    double djn = (sc.bounce_bias - p2_dot(vB - vA, sc.n)) * sc.inv_kn;
                    double jn_new = std::max(0.0, sc.jn + djn);
                    djn = jn_new - sc.jn;
                    sc.jn = jn_new;
                    P2Vec imp = sc.n * djn;
                    if (A && A->inv_mass > 0.0) { A->vel -= imp * A->inv_mass; A->angvel -= p2_cross(sc.rA, imp) * A->inv_inertia; }
                    if (B.inv_mass > 0.0) { B.vel += imp * B.inv_mass; B.angvel += p2_cross(sc.rB, imp) * B.inv_inertia; }
                }
                {
                    P2Vec vA = A ? (A->vel + p2_cross_sv(A->angvel, sc.rA)) : P2Vec{};
                    P2Vec vB = B.vel + p2_cross_sv(B.angvel, sc.rB);
                    double djt = -p2_dot(vB - vA, sc.t) * sc.inv_kt;
                    double maxf = sc.mu * sc.jn;
                    double jt_new = std::clamp(sc.jt + djt, -maxf, +maxf);
                    djt = jt_new - sc.jt;
                    sc.jt = jt_new;
                    P2Vec imp = sc.t * djt;
                    if (A && A->inv_mass > 0.0) { A->vel -= imp * A->inv_mass; A->angvel -= p2_cross(sc.rA, imp) * A->inv_inertia; }
                    if (B.inv_mass > 0.0) { B.vel += imp * B.inv_mass; B.angvel += p2_cross(sc.rB, imp) * B.inv_inertia; }
                }
            }
        }
        warm_cache.clear();
        for (const auto& sc : scs) warm_cache[sc.key] = {sc.jn, sc.jt};

        for (auto& b : bodies) {
            if (b.body_type != 1) continue;
            if (!std::isfinite(b.vel.x) || !std::isfinite(b.vel.y)) b.vel = {};
            if (!std::isfinite(b.angvel)) b.angvel = 0.0;
            b.pos += b.vel * dt;
            b.angle += b.angvel * dt;
            if (!std::isfinite(b.pos.x) || !std::isfinite(b.pos.y)) { b.pos = {}; b.vel = {}; }
            if (!std::isfinite(b.angle)) { b.angle = 0.0; b.angvel = 0.0; }
        }
        solve_joints_position();
        for (const auto& sc : scs) {
            double err = sc.depth - 0.001;
            if (err <= 0.0) continue;
            P2Body* A = (sc.idxA >= 0) ? &bodies[static_cast<size_t>(sc.idxA)] : nullptr;
            P2Body& B = bodies[static_cast<size_t>(sc.idxB)];
            double imA = A ? A->inv_mass : 0.0, inv_sum = imA + B.inv_mass;
            if (inv_sum <= 1e-12) continue;
            P2Vec dp = sc.n * (std::min(0.45 * err, 0.2) / inv_sum);
            if (A && imA > 0.0) A->pos -= dp * imA;
            if (B.inv_mass > 0.0) B.pos += dp * B.inv_mass;
        }
    }

    void step_to(int target_frame, double fps, int substeps) {
        fps = safe_clamp(fps, 1.0, 240.0, 60.0);
        substeps = std::clamp(substeps, 1, 32);
        const double sub_dt = (1.0 / fps) / substeps;

        if (target_frame <= 0) {
            reset_to_zero();
            return;
        }
        if (target_frame == current_frame && !snapshots.empty()) return;

        auto exact = snapshots.find(target_frame);
        if (exact != snapshots.end() && target_frame <= current_frame) {
            bodies = exact->second.bodies;
            warm_cache = exact->second.warm;
            current_frame = target_frame;
            return;
        }
        if (target_frame < current_frame || snapshots.empty()) {
            auto ub = snapshots.upper_bound(target_frame);
            if (ub != snapshots.begin()) {
                --ub;
                bodies = ub->second.bodies;
                warm_cache = ub->second.warm;
                current_frame = ub->first;
            } else {
                reset_to_zero();
            }
        }

        constexpr int kMaxCatchUpFrames = 6000;
        int steps = 0;
        while (current_frame < target_frame && steps < kMaxCatchUpFrames) {
            for (int s = 0; s < substeps; ++s) simulate_substep(sub_dt);
            ++current_frame;
            ++steps;
            if ((current_frame % 5) == 0 || current_frame == target_frame) {
                save_snapshot(current_frame);
            }
        }
    }
};

} // namespace sgfx
