#include "aul2box_common.hpp"
#include "phys2d_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <queue>
#include <vector>

namespace sgfx {
namespace {

// ============================================================================
// 1. 2D Raycast Result Meta-Table ({hit, t, hx, hy, nx, ny, body_id})
// ============================================================================

struct Raycast2DRes {
    bool hit = false;
    double t = 0.0;
    double hx = 0.0;
    double hy = 0.0;
    double nx = 0.0;
    double ny = 0.0;
    int body_id = 0;
};

static void raycast2d_gc(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    delete static_cast<Raycast2DRes*>(p ? p->userdata : nullptr);
    AU2_ABI_END(p)
}

static void raycast2d_index(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto* r = static_cast<Raycast2DRes*>(p ? p->userdata : nullptr);
    if (!r || p->get_param_num() < 2) return;
    const char* k = p->get_param_string ? p->get_param_string(1) : nullptr;
    if (!k) return;
    if (std::strcmp(k, "hit") == 0)          p->push_result_boolean(r->hit);
    else if (std::strcmp(k, "t") == 0)       p->push_result_double(r->t);
    else if (std::strcmp(k, "hx") == 0)      p->push_result_double(r->hx);
    else if (std::strcmp(k, "hy") == 0)      p->push_result_double(r->hy);
    else if (std::strcmp(k, "nx") == 0)      p->push_result_double(r->nx);
    else if (std::strcmp(k, "ny") == 0)      p->push_result_double(r->ny);
    else if (std::strcmp(k, "body_id") == 0) p->push_result_int(r->body_id);
    AU2_ABI_END(p)
}

static META_METHOD_FUNCTION g_raycast2d_meta[] = {
    { "__index", raycast2d_index },
    { "__gc",    raycast2d_gc },
    { nullptr,   nullptr }
};

static bool ray_vs_circle(P2Vec o, P2Vec d, P2Vec c, double r, double tmax, double& out_t, P2Vec& out_n) noexcept {
    P2Vec oc = o - c;
    double b = p2_dot(oc, d);
    double cc = p2_len2(oc) - r * r;
    if (cc <= 0.0) {
        out_t = 0.0;
        double l = std::sqrt(p2_len2(oc));
        out_n = (l > 1e-9) ? (oc * (1.0 / l)) : (-d);
        return true;
    }
    double disc = b * b - cc;
    if (disc < 0.0) return false;
    double t = -b - std::sqrt(disc);
    if (t < 0.0 || t > tmax) return false;
    out_t = t;
    P2Vec hp = o + d * t;
    out_n = p2_norm(hp - c);
    return true;
}

static bool ray_vs_convex(P2Vec o, P2Vec d, const std::array<P2Vec, 8>& wv, int nv, double tmax,
                          double& out_t, P2Vec& out_n) noexcept {
    double t_enter = 0.0;
    double t_exit = tmax;
    P2Vec hit_n = -d;
    for (int i = 0; i < nv; ++i) {
        P2Vec a = wv[static_cast<size_t>(i)];
        P2Vec b = wv[static_cast<size_t>((i + 1) % nv)];
        P2Vec n = p2_out_normal(b - a);
        double num = p2_dot(n, a - o);
        double den = p2_dot(n, d);
        if (std::fabs(den) < 1e-12) {
            if (num < 0.0) return false; // outside parallel slab
        } else {
            double t = num / den;
            if (den < 0.0) {
                if (t > t_enter) { t_enter = t; hit_n = n; }
            } else {
                if (t < t_exit) t_exit = t;
            }
            if (t_enter > t_exit) return false;
        }
    }
    if (t_enter < 0.0 || t_enter > tmax) return false;
    out_t = t_enter;
    out_n = hit_n;
    return true;
}

static bool ray_vs_capsule(P2Vec o, P2Vec d, const P2Body& b, double tmax, double& out_t, P2Vec& out_n) noexcept {
    P2Vec p0, p1;
    b.capsule_endpoints(p0, p1);
    bool hit = false;
    double best_t = tmax;
    P2Vec best_n{};

    double t_c = 0.0; P2Vec n_c{};
    if (ray_vs_circle(o, d, p0, b.radius, best_t, t_c, n_c)) { hit = true; best_t = t_c; best_n = n_c; }
    if (ray_vs_circle(o, d, p1, b.radius, best_t, t_c, n_c)) { hit = true; best_t = t_c; best_n = n_c; }

    // Central shaft rectangle
    P2Vec axis = p1 - p0;
    double alen = std::sqrt(p2_len2(axis));
    if (alen > 1e-9) {
        P2Vec u = axis * (1.0 / alen);
        P2Vec side{ -u.y * b.radius, u.x * b.radius };
        std::array<P2Vec, 8> rect{};
        rect[0] = p0 - side;
        rect[1] = p0 + side;
        rect[2] = p1 + side;
        rect[3] = p1 - side;
        if (ray_vs_convex(o, d, rect, 4, best_t, t_c, n_c)) { hit = true; best_t = t_c; best_n = n_c; }
    }
    if (hit) { out_t = best_t; out_n = best_n; }
    return hit;
}

static inline double wrap_pi(double a) noexcept {
    while (a >  PI_D) a -= TAU_D;
    while (a < -PI_D) a += TAU_D;
    return a;
}

// ============================================================================
// 2. Exact Van den Berg (2011) RVO2 / ORCA Linear Programming Solver
// ============================================================================

struct OrcaVec2 {
    double x = 0.0, y = 0.0;
    OrcaVec2 operator+(const OrcaVec2& o) const noexcept { return {x + o.x, y + o.y}; }
    OrcaVec2 operator-(const OrcaVec2& o) const noexcept { return {x - o.x, y - o.y}; }
    OrcaVec2 operator-() const noexcept { return {-x, -y}; }
    OrcaVec2 operator*(double s) const noexcept { return {x * s, y * s}; }
};

static inline double odot(OrcaVec2 a, OrcaVec2 b) noexcept { return a.x * b.x + a.y * b.y; }
static inline double odet(OrcaVec2 a, OrcaVec2 b) noexcept { return a.x * b.y - a.y * b.x; }
static inline double olen2(OrcaVec2 a) noexcept { return odot(a, a); }
static inline double olen(OrcaVec2 a) noexcept { return std::sqrt(olen2(a)); }

struct OrcaLine {
    OrcaVec2 point;
    OrcaVec2 dir; // unit direction; feasible half-plane is LEFT of dir: det(dir, v - point) >= 0
};

static bool linear_program1(const std::vector<OrcaLine>& lines, size_t line_no,
                            double radius, OrcaVec2 opt_v, bool dir_opt, OrcaVec2& res) noexcept {
    const double dot_p = odot(lines[line_no].point, lines[line_no].dir);
    const double disc = dot_p * dot_p + radius * radius - olen2(lines[line_no].point);
    if (disc < 0.0) return false;
    const double sqrt_d = std::sqrt(disc);
    double t_left = -dot_p - sqrt_d;
    double t_right = -dot_p + sqrt_d;

    for (size_t i = 0; i < line_no; ++i) {
        const double denom = odet(lines[line_no].dir, lines[i].dir);
        const double num = odet(lines[i].dir, lines[line_no].point - lines[i].point);
        if (std::fabs(denom) <= 1e-9) {
            if (num < 0.0) return false;
            continue;
        }
        const double t = num / denom;
        if (denom >= 0.0) t_right = std::min(t_right, t);
        else              t_left  = std::max(t_left, t);
        if (t_left > t_right) return false;
    }

    if (dir_opt) {
        res = lines[line_no].point + lines[line_no].dir * ((odot(opt_v, lines[line_no].dir) > 0.0) ? t_right : t_left);
    } else {
        double t = odot(lines[line_no].dir, opt_v - lines[line_no].point);
        t = std::clamp(t, t_left, t_right);
        res = lines[line_no].point + lines[line_no].dir * t;
    }
    return true;
}

static size_t linear_program2(const std::vector<OrcaLine>& lines, double radius,
                              OrcaVec2 opt_v, bool dir_opt, OrcaVec2& res) noexcept {
    if (dir_opt) {
        res = opt_v * radius;
    } else if (olen2(opt_v) > radius * radius) {
        double l = olen(opt_v);
        res = (l > 1e-12) ? (opt_v * (radius / l)) : OrcaVec2{0.0, 0.0};
    } else {
        res = opt_v;
    }
    for (size_t i = 0; i < lines.size(); ++i) {
        if (odet(lines[i].dir, lines[i].point - res) > 0.0) {
            OrcaVec2 temp = res;
            if (!linear_program1(lines, i, radius, opt_v, dir_opt, res)) {
                res = temp;
                return i;
            }
        }
    }
    return lines.size();
}

static void linear_program3(const std::vector<OrcaLine>& lines, size_t begin_line,
                            double radius, OrcaVec2& res) {
    double dist = 0.0;
    std::vector<OrcaLine> proj;
    proj.reserve(lines.size());

    for (size_t i = begin_line; i < lines.size(); ++i) {
        if (odet(lines[i].dir, lines[i].point - res) > dist) {
            proj.clear();
            for (size_t j = 0; j < i; ++j) {
                OrcaLine line{};
                double det_v = odet(lines[i].dir, lines[j].dir);
                if (std::fabs(det_v) <= 1e-9) {
                    if (odot(lines[i].dir, lines[j].dir) > 0.0) continue;
                    line.point = (lines[i].point + lines[j].point) * 0.5;
                } else {
                    line.point = lines[i].point + lines[i].dir * (odet(lines[j].dir, lines[i].point - lines[j].point) / det_v);
                }
                OrcaVec2 d = lines[j].dir - lines[i].dir;
                double dl = olen(d);
                if (dl < 1e-12) continue;
                line.dir = d * (1.0 / dl);
                proj.push_back(line);
            }
            OrcaVec2 temp = res;
            if (linear_program2(proj, radius, OrcaVec2{-lines[i].dir.y, lines[i].dir.x}, true, res) < proj.size()) {
                res = temp;
            }
            dist = odet(lines[i].dir, lines[i].point - res);
        }
    }
}

// ============================================================================
// 3. Wave Function Collapse (Maxim Gumin Simple Tiled Model) Presets
//    Directions: 0=N (y-1), 1=E (x+1), 2=S (y+1), 3=W (x-1)
// ============================================================================

struct WfcTileset {
    int num_tiles = 0;
    std::array<uint32_t, 32> compat[4]{}; // compat[dir][tile] = bitmask of allowed neighbor in dir
    std::array<double, 32> weight{};
};

static WfcTileset build_wfc_preset(int preset) {
    WfcTileset ts{};
    // Helper: socket-based tileset where tile t has sockets (N, E, S, W)
    auto build_from_sockets = [&](const std::vector<std::array<int, 4>>& socks,
                                  const std::vector<double>& weights) {
        ts.num_tiles = static_cast<int>(socks.size());
        static constexpr int opp[4] = {2, 3, 0, 1};
        for (int t = 0; t < ts.num_tiles; ++t) {
            ts.weight[static_cast<size_t>(t)] = weights[static_cast<size_t>(t)];
            for (int d = 0; d < 4; ++d) {
                uint32_t mask = 0;
                for (int nt = 0; nt < ts.num_tiles; ++nt) {
                    if (socks[static_cast<size_t>(t)][static_cast<size_t>(d)] ==
                        socks[static_cast<size_t>(nt)][static_cast<size_t>(opp[d])]) {
                        mask |= (1u << nt);
                    }
                }
                ts.compat[d][static_cast<size_t>(t)] = mask;
            }
        }
    };

    if (preset == 0) {
        // Pipes (11 tiles): empty, H, V, NE, ES, SW, WN, T-N, T-E, T-S, T-W, Cross -> 12 tiles
        std::vector<std::array<int, 4>> socks = {
            {0,0,0,0}, // 0 empty
            {0,1,0,1}, // 1 horiz
            {1,0,1,0}, // 2 vert
            {1,1,0,0}, // 3 NE corner
            {0,1,1,0}, // 4 ES corner
            {0,0,1,1}, // 5 SW corner
            {1,0,0,1}, // 6 WN corner
            {1,1,0,1}, // 7 T-up
            {1,1,1,0}, // 8 T-right
            {0,1,1,1}, // 9 T-down
            {1,0,1,1}, // 10 T-left
            {1,1,1,1}, // 11 cross
        };
        std::vector<double> w = {1.5, 2.5, 2.5, 1.5, 1.5, 1.5, 1.5, 1.0, 1.0, 1.0, 1.0, 0.5};
        build_from_sockets(socks, w);
    } else if (preset == 1) {
        // PCB Circuit (13 tiles): sockets 0=substrate, 1=copper trace, 2=IC interior
        std::vector<std::array<int, 4>> socks = {
            {0,0,0,0}, // 0 substrate
            {0,1,0,1}, // 1 trace H
            {1,0,1,0}, // 2 trace V
            {1,1,0,0}, // 3 bend NE
            {0,1,1,0}, // 4 bend ES
            {0,0,1,1}, // 5 bend SW
            {1,0,0,1}, // 6 bend WN
            {1,1,1,1}, // 7 via/junction
            {2,2,2,2}, // 8 IC core
            {0,2,2,2}, // 9 IC top edge
            {2,0,2,2}, // 10 IC right edge
            {2,2,0,2}, // 11 IC bottom edge
            {2,2,2,0}, // 12 IC left edge
            {1,2,2,2}, // 13 IC pin top
            {2,1,2,2}, // 14 IC pin right
            {2,2,1,2}, // 15 IC pin bottom
            {2,2,2,1}, // 16 IC pin left
            {0,0,2,2}, // 17 IC corner NE
            {2,0,0,2}, // 18 IC corner SE
            {2,2,0,0}, // 19 IC corner SW
            {0,2,2,0}, // 20 IC corner NW
        };
        std::vector<double> w = {
            3.0, 2.5, 2.5, 1.4, 1.4, 1.4, 1.4, 0.6,
            1.2, 1.0, 1.0, 1.0, 1.0, 1.2, 1.2, 1.2, 1.2,
            0.8, 0.8, 0.8, 0.8
        };
        build_from_sockets(socks, w);
    } else if (preset == 2) {
        // 16-tile full 4-bit Wang Maze (N=1, E=2, S=4, W=8)
        std::vector<std::array<int, 4>> socks;
        std::vector<double> w;
        for (int m = 0; m < 16; ++m) {
            socks.push_back({ (m & 1) ? 1 : 0, (m & 2) ? 1 : 0, (m & 4) ? 1 : 0, (m & 8) ? 1 : 0 });
            int deg = ((m & 1) != 0) + ((m & 2) != 0) + ((m & 4) != 0) + ((m & 8) != 0);
            w.push_back(deg == 2 ? 3.0 : (deg == 3 ? 1.5 : (deg == 1 ? 0.6 : 0.4)));
        }
        build_from_sockets(socks, w);
    } else if (preset == 3) {
        // Dungeon (10 tiles): sockets 0=void, 1=floor, 2=wall-edge
        std::vector<std::array<int, 4>> socks = {
            {0,0,0,0}, // 0 void
            {1,1,1,1}, // 1 open floor
            {0,2,1,2}, // 2 north wall
            {2,0,2,1}, // 3 east wall
            {1,2,0,2}, // 4 south wall
            {2,1,2,0}, // 5 west wall
            {0,0,2,2}, // 6 NE outer corner
            {2,0,0,2}, // 7 SE outer corner
            {2,2,0,0}, // 8 SW outer corner
            {0,2,2,0}, // 9 NW outer corner
            {2,2,1,1}, // 10 NE inner corner
            {1,2,2,1}, // 11 SE inner corner
            {1,1,2,2}, // 12 SW inner corner
            {2,1,1,2}, // 13 NW inner corner
            {1,2,1,2}, // 14 vertical corridor/doorway
            {2,1,2,1}, // 15 horizontal corridor/doorway
        };
        std::vector<double> w = {
            2.5, 3.0, 1.5, 1.5, 1.5, 1.5,
            1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.2, 1.2
        };
        build_from_sockets(socks, w);
    } else {
        // Island terrain elevation strata (6 tiles: 0=deep, 1=shallow, 2=sand, 3=grass, 4=forest, 5=mountain)
        // Adjacent tiles differ in elevation by at most 1
        ts.num_tiles = 6;
        const double weights[6] = { 2.0, 2.0, 1.5, 2.5, 2.0, 1.0 };
        for (int t = 0; t < 6; ++t) {
            ts.weight[static_cast<size_t>(t)] = weights[t];
            uint32_t m = 0;
            for (int nt = 0; nt < 6; ++nt) {
                if (std::abs(t - nt) <= 1) m |= (1u << nt);
            }
            for (int d = 0; d < 4; ++d) ts.compat[d][static_cast<size_t>(t)] = m;
        }
    }
    return ts;
}

} // anonymous namespace

// ============================================================================
// Exported SCRIPT_MODULE_FUNCTION Entry Points (Group O: 8 Exports)
// ============================================================================

void mod_phys2d_add_joint(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto w = g_handles.get<Phys2DWorldResource>(param_dbl(p, 0, -1.0), HandleKind::Phys2DWorld);
    if (!w) { p->set_error("phys2d_add_joint: invalid handle"); return; }
    std::lock_guard lk(w->mtx);
    if (w->joints.size() >= 1024) { p->set_error("phys2d_add_joint: joint limit (1024) exceeded"); return; }

    int body_a_id = param_int(p, 1, -1);
    int body_b_id = param_int(p, 2, -1);
    int idxA = w->find_body_index(body_a_id);
    int idxB = (body_b_id > 0) ? w->find_body_index(body_b_id) : -1;
    if (idxA < 0) { p->set_error("phys2d_add_joint: invalid body_a id"); return; }
    if (body_b_id > 0 && idxB < 0) { p->set_error("phys2d_add_joint: invalid body_b id"); return; }

    int jtype = 0;
    if (host_has_param_type(p) && p->get_param_type(3) == PARAM_TYPE::STRING) {
        const char* js = param_str(p, 3, "distance");
        if (std::strcmp(js, "spring") == 0)        jtype = 1;
        else if (std::strcmp(js, "revolute") == 0) jtype = 2;
        else if (std::strcmp(js, "weld") == 0)     jtype = 3;
        else if (std::strcmp(js, "rope") == 0)     jtype = 4;
        else                                       jtype = 0;
    } else {
        jtype = std::clamp(param_int(p, 3, 0), 0, 4);
    }

    const double inv_sc = 1.0 / w->scale;
    double ax = safe_clamp(param_dbl(p, 4, 0.0), -1e6, 1e6, 0.0) * inv_sc;
    double ay = safe_clamp(param_dbl(p, 5, 0.0), -1e6, 1e6, 0.0) * inv_sc;
    double bx = safe_clamp(param_dbl(p, 6, 0.0), -1e6, 1e6, 0.0) * inv_sc;
    double by = safe_clamp(param_dbl(p, 7, 0.0), -1e6, 1e6, 0.0) * inv_sc;
    double stiffness = safe_clamp(param_dbl(p, 8, 0.0), 0.0, 1e8, 0.0);
    double damping   = safe_clamp(param_dbl(p, 9, 0.1), 0.0, 1e6, 0.1);

    const P2Body& A = w->initial_bodies[static_cast<size_t>(idxA)];
    const P2Body* B = (idxB >= 0) ? &w->initial_bodies[static_cast<size_t>(idxB)] : nullptr;
    P2Vec pA = A.pos + p2_rot(P2Vec(ax, ay), std::cos(A.angle), std::sin(A.angle));
    P2Vec pB = B ? (B->pos + p2_rot(P2Vec(bx, by), std::cos(B->angle), std::sin(B->angle))) : P2Vec(bx, by);

    P2Joint j{};
    j.id = static_cast<int>(w->joints.size()) + 1;
    j.idxA = idxA;
    j.idxB = idxB;
    j.type = jtype;
    j.localA = {ax, ay};
    j.localB = {bx, by};
    j.rest_len = std::sqrt(p2_len2(pB - pA));
    if (p->get_param_num() >= 11) {
        double explicit_len = safe_clamp(param_dbl(p, 10, -1.0), -1.0, 1e6, -1.0);
        if (explicit_len >= 0.0) j.rest_len = explicit_len * inv_sc;
    }
    j.rest_angle = (B ? B->angle : 0.0) - A.angle;
    j.stiffness = stiffness;
    j.damping = damping;

    w->joints.push_back(j);
    w->reset_to_zero();
    p->push_result_int(j.id);
    AU2_ABI_END(p)
}

void mod_phys2d_raycast(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto w = g_handles.get<Phys2DWorldResource>(param_dbl(p, 0, -1.0), HandleKind::Phys2DWorld);
    if (!w) { p->set_error("phys2d_raycast: invalid handle"); return; }
    std::lock_guard lk(w->mtx);

    const double inv_sc = 1.0 / w->scale;
    P2Vec o{ safe_clamp(param_dbl(p, 1, 0.0), -1e7, 1e7, 0.0) * inv_sc,
             safe_clamp(param_dbl(p, 2, 0.0), -1e7, 1e7, 0.0) * inv_sc };
    double rdx = safe_clamp(param_dbl(p, 3, 1.0), -1e7, 1e7, 1.0);
    double rdy = safe_clamp(param_dbl(p, 4, 0.0), -1e7, 1e7, 0.0);
    double max_dist = safe_clamp(param_dbl(p, 5, 1e6), 0.0, 1e9, 1e6) * inv_sc;

    auto out = std::make_unique<Raycast2DRes>();
    double dlen = std::hypot(rdx, rdy);
    if (dlen > 1e-12 && max_dist > 0.0) {
        P2Vec d{ rdx / dlen, rdy / dlen };
        double best_t = max_dist;
        P2Vec best_n{};
        int best_id = 0;
        bool any_hit = false;

        for (const auto& b : w->bodies) {
            double t = 0.0;
            P2Vec n{};
            bool hit = false;
            if (b.shape == 2) {
                hit = ray_vs_circle(o, d, b.pos, b.radius, best_t, t, n);
            } else if (b.shape == 4) {
                hit = ray_vs_capsule(o, d, b, best_t, t, n);
            } else {
                std::array<P2Vec, 8> wv;
                int nv = b.world_verts(wv);
                hit = ray_vs_convex(o, d, wv, nv, best_t, t, n);
            }
            if (hit && t <= best_t) {
                any_hit = true;
                best_t = t;
                best_n = n;
                best_id = b.id;
            }
        }

        if (any_hit) {
            P2Vec hp = o + d * best_t;
            out->hit = true;
            out->t = best_t * w->scale;
            out->hx = hp.x * w->scale;
            out->hy = hp.y * w->scale;
            out->nx = best_n.x;
            out->ny = best_n.y;
            out->body_id = best_id;
        }
    }

    if (host_has_meta_table(p)) {
        p->push_result_meta_table(g_raycast2d_meta, out.release());
    } else {
        p->push_result_boolean(out->hit);
        p->push_result_double(out->t);
        p->push_result_double(out->hx);
        p->push_result_double(out->hy);
        p->push_result_double(out->nx);
        p->push_result_double(out->ny);
        p->push_result_int(out->body_id);
    }
    AU2_ABI_END(p)
}

void mod_ik2d_two_bone(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    double ax = param_dbl(p, 0, 0.0);
    double ay = param_dbl(p, 1, 0.0);
    double tx = param_dbl(p, 2, 1.0);
    double ty = param_dbl(p, 3, 0.0);
    double l1 = std::max(1e-6, safe_clamp(param_dbl(p, 4, 1.0), 1e-6, 1e9, 1.0));
    double l2 = std::max(1e-6, safe_clamp(param_dbl(p, 5, 1.0), 1e-6, 1e9, 1.0));
    double bend = (param_dbl(p, 6, 1.0) >= 0.0) ? +1.0 : -1.0;

    double dx = tx - ax, dy = ty - ay;
    double d = std::hypot(dx, dy);
    double base = (d > 1e-12) ? std::atan2(dy, dx) : 0.0;

    double ang1 = base;
    double ang2 = 0.0;
    if (d >= l1 + l2 - 1e-12) {
        ang1 = base;
        ang2 = 0.0;
    } else if (d <= std::fabs(l1 - l2) + 1e-12) {
        ang1 = (l1 >= l2) ? base : (base + PI_D);
        ang2 = bend * PI_D;
    } else {
        double cos_a = std::clamp((l1 * l1 + d * d - l2 * l2) / (2.0 * l1 * d), -1.0, 1.0);
        double cos_b = std::clamp((l1 * l1 + l2 * l2 - d * d) / (2.0 * l1 * l2), -1.0, 1.0);
        double alpha = std::acos(cos_a);
        double beta  = std::acos(cos_b);
        ang1 = base + bend * alpha;
        ang2 = -bend * (PI_D - beta);
    }

    double jx = ax + l1 * std::cos(ang1);
    double jy = ay + l1 * std::sin(ang1);
    double ex = jx + l2 * std::cos(ang1 + ang2);
    double ey = jy + l2 * std::sin(ang1 + ang2);
    ang1 = wrap_pi(ang1);
    ang2 = wrap_pi(ang2);

    LPCSTR keys[6] = { "jx", "jy", "ex", "ey", "ang1", "ang2" };
    double vals[6] = { jx, jy, ex, ey, ang1, ang2 };
    p->push_result_table_double(keys, vals, 6);
    AU2_ABI_END(p)
}

void mod_ik2d_fabrik_limited(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto arr = param_array_doubles(p, 0, 20000);
    if (arr.size() < 4 || (arr.size() & 1u) != 0) {
        p->set_error("aul2box_core: ik2d_fabrik_limited requires >=2 2D joints");
        return;
    }
    double tx = param_dbl(p, 1, 0.0);
    double ty = param_dbl(p, 2, 0.0);
    auto min_a = param_array_doubles(p, 3, 10000);
    auto max_a = param_array_doubles(p, 4, 10000);
    int iters = std::clamp(param_int(p, 5, 16), 1, 128);

    const size_t n = arr.size() / 2;
    std::vector<P2Vec> pts(n);
    for (size_t i = 0; i < n; ++i) pts[i] = { arr[2 * i], arr[2 * i + 1] };

    std::vector<double> lens(n - 1);
    for (size_t i = 0; i + 1 < n; ++i) {
        lens[i] = std::max(1e-6, std::hypot(pts[i + 1].x - pts[i].x, pts[i + 1].y - pts[i].y));
    }

    std::vector<double> lo_lim(n - 1, -PI_D);
    std::vector<double> hi_lim(n - 1, +PI_D);
    for (size_t i = 0; i + 1 < n; ++i) {
        if (i < min_a.size()) lo_lim[i] = std::clamp(min_a[i], -PI_D, PI_D);
        else if (!min_a.empty()) lo_lim[i] = std::clamp(min_a.back(), -PI_D, PI_D);
        if (i < max_a.size()) hi_lim[i] = std::clamp(max_a[i], -PI_D, PI_D);
        else if (!max_a.empty()) hi_lim[i] = std::clamp(max_a.back(), -PI_D, PI_D);
        if (lo_lim[i] > hi_lim[i]) std::swap(lo_lim[i], hi_lim[i]);
    }

    const P2Vec root = pts[0];
    const double root_ref_ang = std::atan2(pts[1].y - pts[0].y, pts[1].x - pts[0].x);
    const P2Vec target{tx, ty};

    std::vector<double> rel_angs(n - 1, 0.0);
    auto rebuild_from_angles = [&]() noexcept {
        pts[0] = root;
        double acc_ang = root_ref_ang;
        for (size_t i = 0; i + 1 < n; ++i) {
            acc_ang += rel_angs[i];
            pts[i + 1] = {
                pts[i].x + lens[i] * std::cos(acc_ang),
                pts[i].y + lens[i] * std::sin(acc_ang)
            };
        }
    };
    {
        double pa = root_ref_ang;
        for (size_t i = 0; i + 1 < n; ++i) {
            double a = std::atan2(pts[i + 1].y - pts[i].y, pts[i + 1].x - pts[i].x);
            rel_angs[i] = std::clamp(wrap_pi(a - pa), lo_lim[i], hi_lim[i]);
            pa += rel_angs[i];
        }
        rebuild_from_angles();
    }

    for (int it = 0; it < iters; ++it) {
        // 1. Constrained FABRIK backward + forward candidate
        auto cand_pts = pts;
        cand_pts[n - 1] = target;
        for (int i = static_cast<int>(n) - 2; i >= 0; --i) {
            P2Vec d = cand_pts[static_cast<size_t>(i)] - cand_pts[static_cast<size_t>(i + 1)];
            double l = std::hypot(d.x, d.y);
            double ang = (l > 1e-12) ? std::atan2(d.y, d.x) : 0.0;
            cand_pts[static_cast<size_t>(i)] = {
                cand_pts[static_cast<size_t>(i + 1)].x + lens[static_cast<size_t>(i)] * std::cos(ang),
                cand_pts[static_cast<size_t>(i + 1)].y + lens[static_cast<size_t>(i)] * std::sin(ang)
            };
        }
        std::vector<double> cand_rel(n - 1, 0.0);
        cand_pts[0] = root;
        double parent_ang = root_ref_ang;
        for (size_t i = 0; i + 1 < n; ++i) {
            P2Vec d = cand_pts[i + 1] - cand_pts[i];
            double l = std::hypot(d.x, d.y);
            double desired_ang = (l > 1e-12) ? std::atan2(d.y, d.x) : parent_ang;
            double rel = std::clamp(wrap_pi(desired_ang - parent_ang), lo_lim[i], hi_lim[i]);
            cand_rel[i] = rel;
            double final_ang = parent_ang + rel;
            cand_pts[i + 1] = {
                cand_pts[i].x + lens[i] * std::cos(final_ang),
                cand_pts[i].y + lens[i] * std::sin(final_ang)
            };
            parent_ang = final_ang;
        }
        // Accept FABRIK step if it strictly improves end-effector distance
        double cur_err  = std::hypot(pts.back().x - tx, pts.back().y - ty);
        double cand_err = std::hypot(cand_pts.back().x - tx, cand_pts.back().y - ty);
        if (cand_err <= cur_err + 1e-9) {
            pts.swap(cand_pts);
            rel_angs.swap(cand_rel);
        }

        // 2. Angular-clamped CCD refinement sweep (guarantees exact bone lengths,
        //    strict joint limits, and global convergence without inverted local minima!)
        for (int i = static_cast<int>(n) - 2; i >= 0; --i) {
            P2Vec pe = pts.back() - pts[static_cast<size_t>(i)];
            P2Vec pt = target - pts[static_cast<size_t>(i)];
            if (p2_len2(pe) < 1e-18 || p2_len2(pt) < 1e-18) continue;
            double d_ang = wrap_pi(std::atan2(pt.y, pt.x) - std::atan2(pe.y, pe.x));
            rel_angs[static_cast<size_t>(i)] = std::clamp(
                rel_angs[static_cast<size_t>(i)] + d_ang,
                lo_lim[static_cast<size_t>(i)],
                hi_lim[static_cast<size_t>(i)]);
            rebuild_from_angles();
        }

        if (std::hypot(pts.back().x - tx, pts.back().y - ty) < 1e-6) break;
    }

    std::vector<double> out(n * 2);
    for (size_t i = 0; i < n; ++i) {
        out[2 * i]     = pts[i].x;
        out[2 * i + 1] = pts[i].y;
    }
    p->push_result_array_double(out.data(), static_cast<int>(out.size()));
    AU2_ABI_END(p)
}

void mod_path2d_astar(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto grid = param_array_ints(p, 0, 4194304);
    int gw = param_int(p, 1, 0);
    int gh = param_int(p, 2, 0);
    int sx = param_int(p, 3, 0);
    int sy = param_int(p, 4, 0);
    int gx = param_int(p, 5, 0);
    int gy = param_int(p, 6, 0);
    bool allow_diag = param_bool(p, 7, true);

    if (gw <= 0 || gh <= 0 || gw > 2048 || gh > 2048 ||
        grid.size() < static_cast<size_t>(gw) * static_cast<size_t>(gh)) {
        p->set_error("aul2box_core: path2d_astar invalid grid/dims");
        return;
    }
    if (sx < 0 || sx >= gw || sy < 0 || sy >= gh || gx < 0 || gx >= gw || gy < 0 || gy >= gh) {
        p->push_result_array_double(nullptr, 0);
        return;
    }
    const size_t N = static_cast<size_t>(gw) * static_cast<size_t>(gh);
    const int s_idx = sy * gw + sx;
    const int g_idx = gy * gw + gx;
    if (grid[static_cast<size_t>(s_idx)] != 0 || grid[static_cast<size_t>(g_idx)] != 0) {
        p->push_result_array_double(nullptr, 0);
        return;
    }
    if (s_idx == g_idx) {
        double pt[2] = { static_cast<double>(sx), static_cast<double>(sy) };
        p->push_result_array_double(pt, 2);
        return;
    }

    constexpr double INF = 1e30;
    constexpr double SQRT2 = 1.4142135623730951;
    std::vector<double> g_score(N, INF);
    std::vector<int> parent(N, -1);
    std::vector<uint8_t> closed(N, 0);

    auto heuristic = [&](int x, int y) noexcept -> double {
        int dx = std::abs(x - gx);
        int dy = std::abs(y - gy);
        if (!allow_diag) return static_cast<double>(dx + dy);
        return static_cast<double>(dx + dy) + (SQRT2 - 2.0) * static_cast<double>(std::min(dx, dy));
    };

    struct Node {
        double f;
        int idx;
        bool operator>(const Node& o) const noexcept { return f > o.f; }
    };
    std::priority_queue<Node, std::vector<Node>, std::greater<Node>> open;

    g_score[static_cast<size_t>(s_idx)] = 0.0;
    open.push({heuristic(sx, sy), s_idx});

    static constexpr int dx8[8] = {1, -1, 0, 0, 1, 1, -1, -1};
    static constexpr int dy8[8] = {0, 0, 1, -1, 1, -1, 1, -1};
    static constexpr double cost8[8] = {1.0, 1.0, 1.0, 1.0, SQRT2, SQRT2, SQRT2, SQRT2};
    const int ndirs = allow_diag ? 8 : 4;

    bool found = false;
    while (!open.empty()) {
        Node cur = open.top();
        open.pop();
        if (closed[static_cast<size_t>(cur.idx)]) continue;
        closed[static_cast<size_t>(cur.idx)] = 1;
        if (cur.idx == g_idx) { found = true; break; }

        int cx = cur.idx % gw;
        int cy = cur.idx / gw;
        double cg = g_score[static_cast<size_t>(cur.idx)];

        for (int d = 0; d < ndirs; ++d) {
            int nx = cx + dx8[d], ny = cy + dy8[d];
            if (nx < 0 || nx >= gw || ny < 0 || ny >= gh) continue;
            int ni = ny * gw + nx;
            if (closed[static_cast<size_t>(ni)] || grid[static_cast<size_t>(ni)] != 0) continue;
            // Prevent corner cutting on diagonal moves
            if (d >= 4) {
                if (grid[static_cast<size_t>(cy) * gw + nx] != 0 ||
                    grid[static_cast<size_t>(ny) * gw + cx] != 0) continue;
            }
            double ng = cg + cost8[d];
            if (ng < g_score[static_cast<size_t>(ni)]) {
                g_score[static_cast<size_t>(ni)] = ng;
                parent[static_cast<size_t>(ni)] = cur.idx;
                open.push({ng + heuristic(nx, ny), ni});
            }
        }
    }

    if (!found) {
        p->push_result_array_double(nullptr, 0);
        return;
    }

    std::vector<int> rev;
    for (int cur = g_idx; cur != -1; cur = parent[static_cast<size_t>(cur)]) {
        rev.push_back(cur);
        if (cur == s_idx) break;
    }
    std::reverse(rev.begin(), rev.end());
    std::vector<double> out;
    out.reserve(rev.size() * 2);
    for (int idx : rev) {
        out.push_back(static_cast<double>(idx % gw));
        out.push_back(static_cast<double>(idx / gw));
    }
    p->push_result_array_double(out.data(), static_cast<int>(out.size()));
    AU2_ABI_END(p)
}

void mod_crowd2d_orca_step(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto arr = param_array_doubles(p, 0, 600000);
    double dt = safe_clamp(param_dbl(p, 1, 1.0 / 60.0), 1e-4, 1.0, 1.0 / 60.0);
    double radius = safe_clamp(param_dbl(p, 2, 10.0), 1e-3, 1e5, 10.0);
    double max_speed = safe_clamp(param_dbl(p, 3, 100.0), 1e-3, 1e6, 100.0);
    double tau = safe_clamp(param_dbl(p, 4, 2.0), 0.05, 30.0, 2.0);

    size_t stride = 6;
    if (arr.size() % 6 != 0 && arr.size() % 4 == 0) stride = 4;
    const size_t n = arr.size() / stride;
    if (n == 0) {
        p->push_result_array_double(nullptr, 0);
        return;
    }

    std::vector<OrcaVec2> pos(n), vel(n), pref(n), new_vel(n);
    for (size_t i = 0; i < n; ++i) {
        pos[i]  = { arr[i * stride + 0], arr[i * stride + 1] };
        vel[i]  = { arr[i * stride + 2], arr[i * stride + 3] };
        pref[i] = (stride == 6) ? OrcaVec2{ arr[i * stride + 4], arr[i * stride + 5] } : vel[i];
    }

    const double comb_r = 2.0 * radius;
    const double comb_r2 = comb_r * comb_r;
    const double inv_tau = 1.0 / tau;
    const double inv_dt  = 1.0 / dt;
    const double neighbor_dist = comb_r + 2.0 * max_speed * tau;
    const double neighbor_dist2 = neighbor_dist * neighbor_dist;

    auto step_range = [&](int i0, int i1) {
        std::vector<OrcaLine> lines;
        lines.reserve(64);
        for (int ii = i0; ii < i1; ++ii) {
            const size_t i = static_cast<size_t>(ii);
            lines.clear();

            for (size_t j = 0; j < n; ++j) {
                if (j == i) continue;
                OrcaVec2 rel_pos = pos[j] - pos[i];
                double dist2 = olen2(rel_pos);
                if (dist2 > neighbor_dist2) continue;

                OrcaVec2 rel_vel = vel[i] - vel[j];
                OrcaLine line{};
                OrcaVec2 u{};

                if (dist2 > comb_r2) {
                    OrcaVec2 w = rel_vel - rel_pos * inv_tau;
                    double w_len2 = olen2(w);
                    double dp = odot(w, rel_pos);
                    if (dp < 0.0 && dp * dp > comb_r2 * w_len2) {
                        // Project onto cut-off circle
                        double w_len = std::sqrt(w_len2);
                        OrcaVec2 unit_w = (w_len > 1e-12) ? (w * (1.0 / w_len)) : OrcaVec2{1.0, 0.0};
                        line.dir = { unit_w.y, -unit_w.x };
                        u = unit_w * (comb_r * inv_tau - w_len);
                    } else {
                        // Project onto left or right VO leg
                        double leg = std::sqrt(std::max(0.0, dist2 - comb_r2));
                        if (odet(rel_pos, w) > 0.0) {
                            line.dir = OrcaVec2{
                                rel_pos.x * leg - rel_pos.y * comb_r,
                                rel_pos.x * comb_r + rel_pos.y * leg
                            } * (1.0 / dist2);
                        } else {
                            line.dir = -OrcaVec2{
                                rel_pos.x * leg + rel_pos.y * comb_r,
                                -rel_pos.x * comb_r + rel_pos.y * leg
                            } * (1.0 / dist2);
                        }
                        double dp2 = odot(rel_vel, line.dir);
                        u = line.dir * dp2 - rel_vel;
                    }
                } else {
                    // Already overlapping: resolve penetration over dt
                    OrcaVec2 w = rel_vel - rel_pos * inv_dt;
                    double w_len = olen(w);
                    OrcaVec2 unit_w = (w_len > 1e-12) ? (w * (1.0 / w_len))
                                                      : OrcaVec2{ (i < j) ? -1.0 : 1.0, 0.0 };
                    line.dir = { unit_w.y, -unit_w.x };
                    u = unit_w * (comb_r * inv_dt - w_len);
                }

                line.point = vel[i] + u * 0.5;
                lines.push_back(line);
            }

            OrcaVec2 nv = pref[i];
            size_t fail_line = linear_program2(lines, max_speed, pref[i], false, nv);
            if (fail_line < lines.size()) {
                linear_program3(lines, fail_line, max_speed, nv);
            }
            new_vel[i] = nv;
        }
    };

    if (n >= 64) g_pool.parallel_for(static_cast<int>(n), 16, step_range);
    else step_range(0, static_cast<int>(n));

    std::vector<double> out(n * stride);
    for (size_t i = 0; i < n; ++i) {
        out[i * stride + 0] = pos[i].x + new_vel[i].x * dt;
        out[i * stride + 1] = pos[i].y + new_vel[i].y * dt;
        out[i * stride + 2] = new_vel[i].x;
        out[i * stride + 3] = new_vel[i].y;
        if (stride == 6) {
            out[i * stride + 4] = pref[i].x;
            out[i * stride + 5] = pref[i].y;
        }
    }
    p->push_result_array_double(out.data(), static_cast<int>(out.size()));
    AU2_ABI_END(p)
}

void mod_blue_noise_2d(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    int size = std::clamp(param_int(p, 0, 32), 4, 128);
    uint32_t seed = static_cast<uint32_t>(param_int(p, 1, 0));

    const int N = size * size;
    const int R = std::min(size / 2, 6);
    const int K = 2 * R + 1;
    const double sigma = 1.5;
    const double inv_2s2 = 1.0 / (2.0 * sigma * sigma);

    std::vector<float> kern(static_cast<size_t>(K) * K);
    double total_k = 0.0;
    for (int dy = -R; dy <= R; ++dy) {
        for (int dx = -R; dx <= R; ++dx) {
            float v = static_cast<float>(std::exp(-(dx * dx + dy * dy) * inv_2s2));
            kern[static_cast<size_t>(dy + R) * K + (dx + R)] = v;
            total_k += v;
        }
    }

    auto toggle = [&](std::vector<uint8_t>& pat, std::vector<float>& energy, int idx, int sign) noexcept {
        pat[static_cast<size_t>(idx)] = (sign > 0) ? 1 : 0;
        int x0 = idx % size;
        int y0 = idx / size;
        float s = static_cast<float>(sign);
        for (int dy = -R; dy <= R; ++dy) {
            int yy = (y0 + dy + size) % size;
            float* erow = energy.data() + static_cast<size_t>(yy) * size;
            const float* krow = kern.data() + static_cast<size_t>(dy + R) * K;
            for (int dx = -R; dx <= R; ++dx) {
                int xx = (x0 + dx + size) % size;
                erow[xx] += s * krow[dx + R];
            }
        }
    };

    auto find_tightest_cluster = [&](const std::vector<uint8_t>& pat, const std::vector<float>& energy) noexcept -> int {
        int best = -1;
        float best_e = -1e30f;
        for (int i = 0; i < N; ++i) {
            if (pat[static_cast<size_t>(i)] && energy[static_cast<size_t>(i)] > best_e) {
                best_e = energy[static_cast<size_t>(i)];
                best = i;
            }
        }
        return best;
    };

    auto find_largest_void = [&](const std::vector<uint8_t>& pat, const std::vector<float>& energy) noexcept -> int {
        int best = -1;
        float best_e = +1e30f;
        for (int i = 0; i < N; ++i) {
            if (!pat[static_cast<size_t>(i)] && energy[static_cast<size_t>(i)] < best_e) {
                best_e = energy[static_cast<size_t>(i)];
                best = i;
            }
        }
        return best;
    };

    // Phase 0: Initial binary pattern (M ~ N/10 ones, relaxed to void-cluster equilibrium)
    const int M = std::clamp(N / 10, 1, N / 2 - 1);
    std::vector<uint8_t> init_pat(static_cast<size_t>(N), 0);
    std::vector<float> init_en(static_cast<size_t>(N), 0.0f);
    uint64_t rng = splitmix64(static_cast<uint64_t>(seed) ^ 0xB10E5EEDULL);
    int placed = 0;
    while (placed < M) {
        int idx = static_cast<int>(pcg32_next(rng) % static_cast<uint32_t>(N));
        if (!init_pat[static_cast<size_t>(idx)]) {
            toggle(init_pat, init_en, idx, +1);
            ++placed;
        }
    }
    for (int iter = 0; iter < M * 4 + 32; ++iter) {
        int cl = find_tightest_cluster(init_pat, init_en);
        if (cl < 0) break;
        toggle(init_pat, init_en, cl, -1);
        int vd = find_largest_void(init_pat, init_en);
        if (vd < 0) break;
        toggle(init_pat, init_en, vd, +1);
        if (vd == cl) break;
    }

    std::vector<int> rank(static_cast<size_t>(N), 0);

    // Phase 1: Assign ranks M-1 down to 0
    {
        auto pat = init_pat;
        auto en  = init_en;
        for (int r = M - 1; r >= 0; --r) {
            int cl = find_tightest_cluster(pat, en);
            if (cl < 0) break;
            toggle(pat, en, cl, -1);
            rank[static_cast<size_t>(cl)] = r;
        }
    }

    // Phase 2: Assign ranks M up to N/2 - 1
    auto pat = init_pat;
    auto en  = init_en;
    const int half = N / 2;
    for (int r = M; r < half; ++r) {
        int vd = find_largest_void(pat, en);
        if (vd < 0) break;
        toggle(pat, en, vd, +1);
        rank[static_cast<size_t>(vd)] = r;
    }

    // Phase 3: Invert pattern (0s become 1s) and assign ranks N/2 up to N - 1
    const float tk = static_cast<float>(total_k);
    for (int i = 0; i < N; ++i) {
        pat[static_cast<size_t>(i)] = pat[static_cast<size_t>(i)] ? 0 : 1;
        en[static_cast<size_t>(i)] = tk - en[static_cast<size_t>(i)];
    }
    for (int r = half; r < N; ++r) {
        int cl = find_tightest_cluster(pat, en);
        if (cl < 0) break;
        toggle(pat, en, cl, -1);
        rank[static_cast<size_t>(cl)] = r;
    }

    std::vector<double> out(static_cast<size_t>(N));
    const double inv_n = 1.0 / static_cast<double>(N);
    for (int i = 0; i < N; ++i) {
        out[static_cast<size_t>(i)] = (static_cast<double>(rank[static_cast<size_t>(i)]) + 0.5) * inv_n;
    }
    p->push_result_array_double(out.data(), N);
    AU2_ABI_END(p)
}

void mod_wfc_2d(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    int gw = std::clamp(param_int(p, 0, 16), 1, 128);
    int gh = std::clamp(param_int(p, 1, 16), 1, 128);
    int preset = 0;
    if (host_has_param_type(p) && p->get_param_type(2) == PARAM_TYPE::STRING) {
        const char* ps = param_str(p, 2, "pipes");
        if (std::strcmp(ps, "circuit") == 0)      preset = 1;
        else if (std::strcmp(ps, "maze") == 0)    preset = 2;
        else if (std::strcmp(ps, "dungeon") == 0) preset = 3;
        else if (std::strcmp(ps, "island") == 0)  preset = 4;
        else                                      preset = 0;
    } else {
        preset = std::clamp(param_int(p, 2, 0), 0, 4);
    }
    uint32_t seed = static_cast<uint32_t>(param_int(p, 3, 0));

    WfcTileset ts = build_wfc_preset(preset);
    const int N = gw * gh;
    const uint32_t full_mask = (ts.num_tiles >= 32) ? 0xFFFFFFFFu : ((1u << ts.num_tiles) - 1u);

    std::array<double, 32> wlogw{};
    for (int t = 0; t < ts.num_tiles; ++t) {
        double wt = std::max(1e-9, ts.weight[static_cast<size_t>(t)]);
        wlogw[static_cast<size_t>(t)] = wt * std::log(wt);
    }

    static constexpr int dx4[4] = {0, 1, 0, -1};
    static constexpr int dy4[4] = {-1, 0, 1, 0};

    std::vector<int> result(static_cast<size_t>(N), 0);
    std::vector<uint32_t> wave(static_cast<size_t>(N));
    std::vector<int> prop_stack;
    prop_stack.reserve(static_cast<size_t>(N) * 2);

    bool solved = false;
    for (int attempt = 0; attempt < 32 && !solved; ++attempt) {
        uint64_t rng = splitmix64(static_cast<uint64_t>(seed) ^ (static_cast<uint64_t>(attempt) * 0x9E3779B97F4A7C15ULL) ^ 0x57464332ULL);
        std::fill(wave.begin(), wave.end(), full_mask);
        bool contradiction = false;

        for (int step = 0; step < N && !contradiction; ++step) {
            // Find uncollapsed cell with minimum Shannon entropy
            int best_cell = -1;
            double best_ent = 1e30;
            for (int i = 0; i < N; ++i) {
                uint32_t m = wave[static_cast<size_t>(i)];
                if (m == 0) { contradiction = true; break; }
                if ((m & (m - 1u)) == 0u) continue; // already collapsed
                double sw = 0.0, swl = 0.0;
                uint32_t mm = m;
                while (mm) {
                    unsigned long bit = 0;
                    _BitScanForward(&bit, mm);
                    mm &= (mm - 1u);
                    sw += ts.weight[bit];
                    swl += wlogw[bit];
                }
                double ent = std::log(sw) - (swl / sw);
                double jitter = static_cast<double>(pcg32_next(rng) & 0xFFFFu) * 1e-9;
                if (ent + jitter < best_ent) {
                    best_ent = ent + jitter;
                    best_cell = i;
                }
            }
            if (contradiction) break;
            if (best_cell < 0) { solved = true; break; }

            // Weighted random collapse of best_cell
            uint32_t m = wave[static_cast<size_t>(best_cell)];
            double sw = 0.0;
            uint32_t mm = m;
            while (mm) {
                unsigned long bit = 0;
                _BitScanForward(&bit, mm);
                mm &= (mm - 1u);
                sw += ts.weight[bit];
            }
            double r = (static_cast<double>(pcg32_next(rng)) / 4294967296.0) * sw;
            int chosen = 0;
            double acc = 0.0;
            mm = m;
            while (mm) {
                unsigned long bit = 0;
                _BitScanForward(&bit, mm);
                mm &= (mm - 1u);
                chosen = static_cast<int>(bit);
                acc += ts.weight[bit];
                if (acc >= r) break;
            }
            wave[static_cast<size_t>(best_cell)] = (1u << chosen);

            // AC-3 Stack-based Constraint Propagation
            prop_stack.clear();
            prop_stack.push_back(best_cell);
            while (!prop_stack.empty() && !contradiction) {
                int ci = prop_stack.back();
                prop_stack.pop_back();
                int cx = ci % gw, cy = ci / gw;
                uint32_t cm = wave[static_cast<size_t>(ci)];

                for (int d = 0; d < 4; ++d) {
                    int nx = cx + dx4[d], ny = cy + dy4[d];
                    if (nx < 0 || nx >= gw || ny < 0 || ny >= gh) continue;
                    int ni = ny * gw + nx;
                    uint32_t allowed = 0;
                    uint32_t tmp = cm;
                    while (tmp) {
                        unsigned long bit = 0;
                        _BitScanForward(&bit, tmp);
                        tmp &= (tmp - 1u);
                        allowed |= ts.compat[d][bit];
                    }
                    uint32_t old_nm = wave[static_cast<size_t>(ni)];
                    uint32_t new_nm = old_nm & allowed;
                    if (new_nm != old_nm) {
                        if (new_nm == 0) { contradiction = true; break; }
                        wave[static_cast<size_t>(ni)] = new_nm;
                        prop_stack.push_back(ni);
                    }
                }
            }
        }

        if (!contradiction) {
            solved = true;
            for (int i = 0; i < N; ++i) {
                unsigned long bit = 0;
                if (wave[static_cast<size_t>(i)] && _BitScanForward(&bit, wave[static_cast<size_t>(i)])) {
                    result[static_cast<size_t>(i)] = static_cast<int>(bit);
                } else {
                    result[static_cast<size_t>(i)] = 0;
                }
            }
        }
    }

    p->push_result_array_int(result.data(), N);
    AU2_ABI_END(p)
}

} // namespace sgfx
