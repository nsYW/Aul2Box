#include "aul2box_common.hpp"
#include <fstream>
#include <sstream>
#include <unordered_map>

namespace sgfx {

namespace {

class DequeEarcut {
public:
    struct Node {
        int i = 0;
        double x = 0.0;
        double y = 0.0;
        Node* prev = nullptr;
        Node* next = nullptr;
        int32_t z = 0;
        Node* prevZ = nullptr;
        Node* nextZ = nullptr;
        bool steiner = false;
    };

    static constexpr int kMaxDepth = 32;
    std::vector<int> indices;

    void run(const std::vector<double>& outer_xy,
             const std::vector<std::vector<double>>& holes_xy) {
        indices.clear();
        nodes_.clear();
        size_t n_outer = outer_xy.size() / 2;
        if (n_outer < 3) return;
        for (double v : outer_xy) { if (!std::isfinite(v)) return; }
        for (const auto& h : holes_xy) {
            for (double v : h) { if (!std::isfinite(v)) return; }
        }

        size_t total_pts = n_outer;
        for (const auto& h : holes_xy) total_pts += h.size() / 2;

        Node* outer_node = linked_list(outer_xy, 0, true);
        if (!outer_node || outer_node->next == outer_node->prev) return;

        double min_x = 0.0, min_y = 0.0, inv_size = 0.0;
        if (!holes_xy.empty()) {
            outer_node = eliminate_holes(holes_xy, outer_node, static_cast<int>(n_outer));
        }

        if (total_pts > 80) {
            double max_x = outer_xy[0], max_y = outer_xy[1];
            min_x = max_x; min_y = max_y;
            for (size_t i = 0; i < n_outer; ++i) {
                double px = outer_xy[2 * i], py = outer_xy[2 * i + 1];
                if (px < min_x) min_x = px;
                if (py < min_y) min_y = py;
                if (px > max_x) max_x = px;
                if (py > max_y) max_y = py;
            }
            inv_size = std::max(max_x - min_x, max_y - min_y);
            inv_size = (inv_size > 1e-12) ? (32767.0 / inv_size) : 0.0;
        }

        earcut_linked(outer_node, 0, min_x, min_y, inv_size, 0);
    }

private:
    std::deque<Node> nodes_;

    Node* create_node(int i, double x, double y) {
        nodes_.emplace_back();
        Node& nd = nodes_.back();
        nd.i = i; nd.x = x; nd.y = y;
        return &nd;
    }

    static double signed_area(const std::vector<double>& xy) noexcept {
        size_t n = xy.size() / 2;
        double sum = 0.0;
        for (size_t i = 0, j = n - 1; i < n; j = i++) {
            sum += (xy[2 * j] - xy[2 * i]) * (xy[2 * i + 1] + xy[2 * j + 1]);
        }
        return sum;
    }

    Node* insert_node(int i, double x, double y, Node* last) {
        Node* p = create_node(i, x, y);
        if (!last) {
            p->prev = p; p->next = p;
        } else {
            p->next = last->next;
            p->prev = last;
            last->next->prev = p;
            last->next = p;
        }
        return p;
    }

    static void remove_node(Node* p) noexcept {
        p->next->prev = p->prev;
        p->prev->next = p->next;
        if (p->prevZ) p->prevZ->nextZ = p->nextZ;
        if (p->nextZ) p->nextZ->prevZ = p->prevZ;
    }

    static bool equals(const Node* a, const Node* b) noexcept {
        return a->x == b->x && a->y == b->y;
    }

    static double area(const Node* p, const Node* q, const Node* r) noexcept {
        return (q->y - p->y) * (r->x - q->x) - (q->x - p->x) * (r->y - q->y);
    }

    static bool point_in_tri(double ax, double ay, double bx, double by,
                             double cx, double cy, double px, double py) noexcept {
        return (cx - px) * (ay - py) >= (ax - px) * (cy - py) &&
               (ax - px) * (by - py) >= (bx - px) * (ay - py) &&
               (bx - px) * (cy - py) >= (cx - px) * (by - py);
    }

    static int sign(double v) noexcept { return (v > 0.0) ? 1 : ((v < 0.0) ? -1 : 0); }

    static bool on_segment(const Node* p, const Node* q, const Node* r) noexcept {
        return q->x <= std::max(p->x, r->x) && q->x >= std::min(p->x, r->x) &&
               q->y <= std::max(p->y, r->y) && q->y >= std::min(p->y, r->y);
    }

    static bool intersects(const Node* p1, const Node* q1, const Node* p2, const Node* q2) noexcept {
        int o1 = sign(area(p1, q1, p2)), o2 = sign(area(p1, q1, q2));
        int o3 = sign(area(p2, q2, p1)), o4 = sign(area(p2, q2, q1));
        if (o1 != o2 && o3 != o4) return true;
        if (o1 == 0 && on_segment(p1, p2, q1)) return true;
        if (o2 == 0 && on_segment(p1, q2, q1)) return true;
        if (o3 == 0 && on_segment(p2, p1, q2)) return true;
        if (o4 == 0 && on_segment(p2, q1, q2)) return true;
        return false;
    }

    static bool locally_inside(const Node* a, const Node* b) noexcept {
        return area(a->prev, a, a->next) < 0.0
             ? area(a, b, a->next) >= 0.0 && area(a, a->prev, b) >= 0.0
             : area(a, b, a->prev) < 0.0 || area(a, a->next, b) < 0.0;
    }

    static bool middle_inside(const Node* a, const Node* b) noexcept {
        const Node* p = a;
        bool inside = false;
        double px = 0.5 * (a->x + b->x), py = 0.5 * (a->y + b->y);
        do {
            if (((p->y > py) != (p->next->y > py)) && p->next->y != p->y &&
                (px < (p->next->x - p->x) * (py - p->y) / (p->next->y - p->y) + p->x)) {
                inside = !inside;
            }
            p = p->next;
        } while (p != a);
        return inside;
    }

    static bool intersects_polygon(const Node* a, const Node* b) noexcept {
        const Node* p = a;
        do {
            if (p->i != a->i && p->next->i != a->i && p->i != b->i && p->next->i != b->i &&
                intersects(p, p->next, a, b)) return true;
            p = p->next;
        } while (p != a);
        return false;
    }

    static bool is_valid_diagonal(const Node* a, const Node* b) noexcept {
        return a->next->i != b->i && a->prev->i != b->i && !intersects_polygon(a, b) &&
               ((locally_inside(a, b) && locally_inside(b, a) && middle_inside(a, b) &&
                 (area(a->prev, a, b->prev) != 0.0 || area(a, b->prev, b) != 0.0)) ||
                (equals(a, b) && area(a->prev, a, a->next) > 0.0 && area(b->prev, b, b->next) > 0.0));
    }

    static bool sector_contains_sector(const Node* m, const Node* p) noexcept {
        return area(m->prev, m, p->prev) < 0.0 && area(p->next, m, m->next) < 0.0;
    }

    Node* linked_list(const std::vector<double>& xy, int base_idx, bool clockwise) {
        Node* last = nullptr;
        size_t n = xy.size() / 2;
        bool is_cw = signed_area(xy) > 0.0;
        if (clockwise == is_cw) {
            for (size_t i = 0; i < n; ++i)
                last = insert_node(base_idx + static_cast<int>(i), xy[2 * i], xy[2 * i + 1], last);
        } else {
            for (size_t i = n; i-- > 0;)
                last = insert_node(base_idx + static_cast<int>(i), xy[2 * i], xy[2 * i + 1], last);
        }
        if (last && equals(last, last->next)) {
            remove_node(last);
            last = last->next;
        }
        return last;
    }

    static Node* filter_points(Node* start, Node* end = nullptr) noexcept {
        if (!start) return start;
        if (!end) end = start;
        Node* p = start;
        bool again = false;
        do {
            again = false;
            if (!p->steiner && (equals(p, p->next) || area(p->prev, p, p->next) == 0.0)) {
                remove_node(p);
                p = end = p->prev;
                if (p == p->next) break;
                again = true;
            } else {
                p = p->next;
            }
        } while (again || p != end);
        return end;
    }

    static Node* get_leftmost(Node* start) noexcept {
        Node* p = start;
        Node* leftmost = start;
        do {
            if (p->x < leftmost->x || (p->x == leftmost->x && p->y < leftmost->y)) leftmost = p;
            p = p->next;
        } while (p != start);
        return leftmost;
    }

    Node* split_polygon(Node* a, Node* b) {
        Node* a2 = create_node(a->i, a->x, a->y);
        Node* b2 = create_node(b->i, b->x, b->y);
        Node* an = a->next;
        Node* bp = b->prev;
        a->next = b; b->prev = a;
        a2->next = an; an->prev = a2;
        b2->next = a2; a2->prev = b2;
        bp->next = b2; b2->prev = bp;
        return b2;
    }

    static Node* find_hole_bridge(Node* hole, Node* outer_node) noexcept {
        Node* p = outer_node;
        double hx = hole->x, hy = hole->y, qx = -1e300;
        Node* m = nullptr;
        do {
            if (hy <= p->y && hy >= p->next->y && p->next->y != p->y) {
                double x = p->x + (hy - p->y) * (p->next->x - p->x) / (p->next->y - p->y);
                if (x <= hx && x > qx) {
                    qx = x;
                    m = (p->x < p->next->x) ? p : p->next;
                    if (x == hx) return m;
                }
            }
            p = p->next;
        } while (p != outer_node);
        if (!m) return nullptr;
        Node* stop = m;
        double mx = m->x, my = m->y, tan_min = 1e300;
        p = m;
        do {
            if (hx >= p->x && p->x >= mx && hx != p->x &&
                point_in_tri(hy < my ? hx : qx, hy, mx, my, hy < my ? qx : hx, hy, p->x, p->y)) {
                double tv = std::fabs(hy - p->y) / (hx - p->x);
                if (locally_inside(p, hole) &&
                    (tv < tan_min || (tv == tan_min && (p->x > m->x || sector_contains_sector(m, p))))) {
                    m = p; tan_min = tv;
                }
            }
            p = p->next;
        } while (p != stop);
        return m;
    }

    Node* eliminate_hole(Node* hole, Node* outer_node) {
        Node* bridge = find_hole_bridge(hole, outer_node);
        if (!bridge) return outer_node;
        Node* bridge_rev = split_polygon(bridge, hole);
        filter_points(bridge_rev, bridge_rev->next);
        return filter_points(bridge, bridge->next);
    }

    Node* eliminate_holes(const std::vector<std::vector<double>>& holes_xy, Node* outer_node, int offset) {
        std::vector<Node*> queue;
        for (const auto& h : holes_xy) {
            size_t hn = h.size() / 2;
            if (hn >= 3) {
                Node* list = linked_list(h, offset, false);
                if (list) {
                    if (list == list->next) list->steiner = true;
                    queue.push_back(get_leftmost(list));
                }
            }
            offset += static_cast<int>(hn);
        }
        std::sort(queue.begin(), queue.end(), [](const Node* a, const Node* b) { return a->x < b->x; });
        for (Node* h : queue) outer_node = eliminate_hole(h, outer_node);
        return outer_node;
    }

    static int32_t z_order(double x, double y, double min_x, double min_y, double inv_size) noexcept {
        uint32_t xx = static_cast<uint32_t>(safe_clamp((x - min_x) * inv_size, 0.0, 32767.0, 0.0));
        uint32_t yy = static_cast<uint32_t>(safe_clamp((y - min_y) * inv_size, 0.0, 32767.0, 0.0));
        xx = (xx | (xx << 8)) & 0x00FF00FFu; xx = (xx | (xx << 4)) & 0x0F0F0F0Fu;
        xx = (xx | (xx << 2)) & 0x33333333u; xx = (xx | (xx << 1)) & 0x55555555u;
        yy = (yy | (yy << 8)) & 0x00FF00FFu; yy = (yy | (yy << 4)) & 0x0F0F0F0Fu;
        yy = (yy | (yy << 2)) & 0x33333333u; yy = (yy | (yy << 1)) & 0x55555555u;
        return static_cast<int32_t>(xx | (yy << 1));
    }

    static Node* sort_linked(Node* list) noexcept {
        int in_size = 1;
        while (true) {
            Node* p = list;
            list = nullptr;
            Node* tail = nullptr;
            int num_merges = 0;
            while (p) {
                ++num_merges;
                Node* q = p;
                int p_size = 0;
                for (int i = 0; i < in_size; ++i) { ++p_size; q = q->nextZ; if (!q) break; }
                int q_size = in_size;
                while (p_size > 0 || (q_size > 0 && q)) {
                    Node* e = nullptr;
                    if (p_size == 0) { e = q; q = q->nextZ; --q_size; }
                    else if (q_size == 0 || !q) { e = p; p = p->nextZ; --p_size; }
                    else if (p->z <= q->z) { e = p; p = p->nextZ; --p_size; }
                    else { e = q; q = q->nextZ; --q_size; }
                    if (tail) tail->nextZ = e; else list = e;
                    e->prevZ = tail; tail = e;
                }
                p = q;
            }
            if (tail) tail->nextZ = nullptr;
            if (num_merges <= 1) return list;
            in_size *= 2;
        }
    }

    static void index_curve(Node* start, double min_x, double min_y, double inv_size) noexcept {
        Node* p = start;
        do {
            if (p->z == 0) p->z = z_order(p->x, p->y, min_x, min_y, inv_size);
            p->prevZ = p->prev; p->nextZ = p->next; p = p->next;
        } while (p != start);
        p->prevZ->nextZ = nullptr;
        p->prevZ = nullptr;
        sort_linked(p);
    }

    static bool is_ear(const Node* ear) noexcept {
        const Node *a = ear->prev, *b = ear, *c = ear->next;
        if (area(a, b, c) >= 0.0) return false;
        double ax = a->x, bx = b->x, cx = c->x, ay = a->y, by = b->y, cy = c->y;
        double x0 = std::min({ax, bx, cx}), y0 = std::min({ay, by, cy});
        double x1 = std::max({ax, bx, cx}), y1 = std::max({ay, by, cy});
        const Node* p = c->next;
        while (p != a) {
            if (p->x >= x0 && p->x <= x1 && p->y >= y0 && p->y <= y1 &&
                point_in_tri(ax, ay, bx, by, cx, cy, p->x, p->y) &&
                area(p->prev, p, p->next) >= 0.0) return false;
            p = p->next;
        }
        return true;
    }

    static bool is_ear_hashed(const Node* ear, double min_x, double min_y, double inv_size) noexcept {
        const Node *a = ear->prev, *b = ear, *c = ear->next;
        if (area(a, b, c) >= 0.0) return false;
        double ax = a->x, bx = b->x, cx = c->x, ay = a->y, by = b->y, cy = c->y;
        double x0 = std::min({ax, bx, cx}), y0 = std::min({ay, by, cy});
        double x1 = std::max({ax, bx, cx}), y1 = std::max({ay, by, cy});
        int32_t minZ = z_order(x0, y0, min_x, min_y, inv_size);
        int32_t maxZ = z_order(x1, y1, min_x, min_y, inv_size);
        const Node *p = ear->prevZ, *n = ear->nextZ;
        while (p && p->z >= minZ && n && n->z <= maxZ) {
            if (p->x >= x0 && p->x <= x1 && p->y >= y0 && p->y <= y1 && p != a && p != c &&
                point_in_tri(ax, ay, bx, by, cx, cy, p->x, p->y) && area(p->prev, p, p->next) >= 0.0) return false;
            p = p->prevZ;
            if (n->x >= x0 && n->x <= x1 && n->y >= y0 && n->y <= y1 && n != a && n != c &&
                point_in_tri(ax, ay, bx, by, cx, cy, n->x, n->y) && area(n->prev, n, n->next) >= 0.0) return false;
            n = n->nextZ;
        }
        while (p && p->z >= minZ) {
            if (p->x >= x0 && p->x <= x1 && p->y >= y0 && p->y <= y1 && p != a && p != c &&
                point_in_tri(ax, ay, bx, by, cx, cy, p->x, p->y) && area(p->prev, p, p->next) >= 0.0) return false;
            p = p->prevZ;
        }
        while (n && n->z <= maxZ) {
            if (n->x >= x0 && n->x <= x1 && n->y >= y0 && n->y <= y1 && n != a && n != c &&
                point_in_tri(ax, ay, bx, by, cx, cy, n->x, n->y) && area(n->prev, n, n->next) >= 0.0) return false;
            n = n->nextZ;
        }
        return true;
    }

    Node* cure_local_intersections(Node* start) {
        Node* p = start;
        do {
            Node* a = p->prev;
            Node* b = p->next->next;
            if (!equals(a, b) && intersects(a, p, p->next, b) &&
                locally_inside(a, b) && locally_inside(b, a)) {
                indices.push_back(a->i); indices.push_back(p->i); indices.push_back(b->i);
                remove_node(p); remove_node(p->next);
                p = start = b;
            }
            p = p->next;
        } while (p != start);
        return filter_points(p);
    }

    void split_earcut(Node* start, double min_x, double min_y, double inv_size, int depth) {
        if (!start || depth >= kMaxDepth) return;
        Node* a = start;
        do {
            Node* b = a->next->next;
            while (b != a->prev) {
                if (a->i != b->i && is_valid_diagonal(a, b)) {
                    Node* c = split_polygon(a, b);
                    a = filter_points(a, a->next);
                    c = filter_points(c, c->next);
                    earcut_linked(a, 0, min_x, min_y, inv_size, depth + 1);
                    earcut_linked(c, 0, min_x, min_y, inv_size, depth + 1);
                    return;
                }
                b = b->next;
            }
            a = a->next;
        } while (a != start);
    }

    void earcut_linked(Node* ear, int pass, double min_x, double min_y, double inv_size, int depth) {
        if (!ear || depth >= kMaxDepth) return;
        if (pass == 0 && inv_size > 0.0) index_curve(ear, min_x, min_y, inv_size);
        Node* stop = ear;
        while (ear->prev != ear->next) {
            Node* prev = ear->prev;
            Node* next = ear->next;
            bool ok = (inv_size > 0.0) ? is_ear_hashed(ear, min_x, min_y, inv_size) : is_ear(ear);
            if (ok) {
                indices.push_back(prev->i); indices.push_back(ear->i); indices.push_back(next->i);
                remove_node(ear);
                ear = next->next;
                stop = next->next;
                continue;
            }
            ear = next;
            if (ear == stop) {
                if (pass == 0) earcut_linked(filter_points(ear), 1, min_x, min_y, inv_size, depth + 1);
                else if (pass == 1) {
                    ear = cure_local_intersections(filter_points(ear));
                    earcut_linked(ear, 2, min_x, min_y, inv_size, depth + 1);
                } else if (pass == 2) {
                    split_earcut(ear, min_x, min_y, inv_size, depth + 1);
                }
                break;
            }
        }
    }
};

}

std::vector<int> earcut_triangulate_2d(const std::vector<double>& outer_xy,
                                       const std::vector<std::vector<double>>& holes_xy) {
    DequeEarcut ec;
    ec.run(outer_xy, holes_xy);
    return std::move(ec.indices);
}

// 2. Physically Based BRDF (Cook-Torrance Aniso GGX + Turquin Multi-Scattering
//    + Clearcoat + Charlie Sheen + Belcour-Barla Iridescence + Burley Diffuse
//    + L2 SH IBL + PCF Shadow Map)
namespace {

struct PBRMaterial {
    Vec3  base_color{0.8f, 0.8f, 0.8f};
    float metallic = 0.0f;
    float roughness = 0.4f;
    float anisotropy = 0.0f;
    float clearcoat = 0.0f;
    float clearcoat_roughness = 0.1f;
    Vec3  sheen_color{0.0f, 0.0f, 0.0f};
    float sheen_roughness = 0.5f;
    float iridescence = 0.0f;
    float film_thickness_nm = 400.0f;
    float film_ior = 1.3f;
    float normal_bump_strength = 0.0f;
    float normal_bump_freq = 12.0f;
    Vec3  emissive{0.0f, 0.0f, 0.0f};
};

struct PBRLight {
    int   kind = 0;
    Vec3  pos_dir{0.577f, 0.577f, 0.577f};
    Vec3  spot_dir{0.0f, -1.0f, 0.0f};
    Vec3  color{3.0f, 3.0f, 3.0f};
    float radius = 10.0f;
    float spot_cos_inner = 0.9063f;
    float spot_cos_outer = 0.7071f;
    bool  cast_shadow = true;
};

struct Vertex3D {
    Vec3 pos;
    Vec3 norm{0, 1, 0};
    Vec3 tan{1, 0, 0};
    float u = 0, v = 0;
};

struct Mesh3D {
    std::vector<Vertex3D> verts;
    std::vector<uint32_t> indices;
    PBRMaterial mat;
    Mat4 model = Mat4::identity();
};

static inline float ggx_ess_approx(float NoV, float roughness) noexcept {
    // Karis / Lazarov analytical DFG sum (dfg.x + dfg.y)
    const float r = std::clamp(roughness, 0.045f, 1.0f);
    const float x = 1.0f - r;
    const float c0 = -1.0f * r + 1.0f;
    const float a004 = std::min(r * r, std::exp2(-9.28f * NoV)) * r + 0.04f;
    float dfg_y = 1.04f * a004 + (1.0f - a004) * (1.0f - 0.35f * r * r);
    float ess = std::clamp(0.05f + 0.95f * (dfg_y * (0.7f + 0.3f * x) + 0.15f * c0 * NoV), 0.15f, 1.0f);
    return ess;
}

static inline Vec3 fresnel_schlick(const Vec3& F0, float VoH) noexcept {
    float f = 1.0f - std::clamp(VoH, 0.0f, 1.0f);
    float f2 = f * f;
    float f5 = f2 * f2 * f;
    return {
        F0.x + (1.0f - F0.x) * f5,
        F0.y + (1.0f - F0.y) * f5,
        F0.z + (1.0f - F0.z) * f5
    };
}

static inline float charlie_L(float x, float r) noexcept {
    float t = (1.0f - r) * (1.0f - r);
    float a = 21.5473f + (25.3245f - 21.5473f) * t;
    float b = 3.82987f + (3.32435f - 3.82987f) * t;
    float c = 0.19823f + (0.16801f - 0.19823f) * t;
    float d = -1.97760f + (-1.27393f + 1.97760f) * t;
    float e = -4.32054f + (-4.85967f + 4.32054f) * t;
    return a / (1.0f + b * std::pow(std::max(x, 1e-4f), c)) + d * x + e;
}

static inline float charlie_lambda(float mu, float r) noexcept {
    if (mu < 0.5f) return std::exp(charlie_L(mu, r));
    return std::exp(2.0f * charlie_L(0.5f, r) - charlie_L(1.0f - mu, r));
}

// Belcour & Barla (SIGGRAPH 2017) Thin-Film Iridescence
static inline Vec3 eval_sensitivity_xyz_to_rgb(float opd_nm, const Vec3& shift_rad) noexcept {
    const float phase = TAU_F * opd_nm * 1.0e-9f;
    const float p2 = phase * phase;
    auto eval_c = [&](float val, float pos, float var, float sh) noexcept {
        return val * std::sqrt(TAU_F * var) * std::cos(pos * phase + sh) * std::exp(-p2 * var);
    };
    float X = eval_c(5.4856e-13f, 1.6810e6f, 4.3278e9f, shift_rad.x)
            + eval_c(9.7470e-14f, 2.2399e6f, 4.5282e9f, shift_rad.x);
    float Y = eval_c(4.4201e-13f, 1.7953e6f, 9.3046e9f, shift_rad.y);
    float Z = eval_c(5.2481e-13f, 2.2084e6f, 6.6121e9f, shift_rad.z);
    X /= 1.0685e-7f; Y /= 1.0685e-7f; Z /= 1.0685e-7f;
    return {
         3.2404542f * X - 1.5371385f * Y - 0.4985314f * Z,
        -0.9692660f * X + 1.8760108f * Y + 0.0415560f * Z,
         0.0556434f * X - 0.2040259f * Y + 1.0572252f * Z
    };
}

static inline Vec3 eval_iridescence(float cosTheta1, float filmThicknessNm, float filmIOR, const Vec3& baseF0) noexcept {
    const float outIOR = 1.0f;
    float sin2_sq = (outIOR / filmIOR) * (outIOR / filmIOR) * (1.0f - cosTheta1 * cosTheta1);
    float cos2_sq = 1.0f - sin2_sq;
    if (cos2_sq <= 0.0f) return {1.0f, 1.0f, 1.0f};
    float cos2 = std::sqrt(cos2_sq);
    float r0_12 = (filmIOR - outIOR) / (filmIOR + outIOR);
    r0_12 *= r0_12;
    float f1 = 1.0f - cosTheta1; float f1_5 = f1 * f1 * f1 * f1 * f1;
    float R12 = r0_12 + (1.0f - r0_12) * f1_5;
    float T121 = 1.0f - R12;
    float phi12 = (filmIOR < outIOR) ? PI_F : 0.0f;
    float phi21 = PI_F - phi12;
    Vec3 R23 = fresnel_schlick(baseF0, cos2);
    float opd = 2.0f * filmIOR * filmThicknessNm * cos2;
    Vec3 phi{phi21, phi21, phi21};

    Vec3 R123{std::clamp(R12 * R23.x, 1e-5f, 0.9999f),
              std::clamp(R12 * R23.y, 1e-5f, 0.9999f),
              std::clamp(R12 * R23.z, 1e-5f, 0.9999f)};
    Vec3 r123{std::sqrt(R123.x), std::sqrt(R123.y), std::sqrt(R123.z)};
    Vec3 Rs{T121 * T121 * R23.x / (1.0f - R123.x),
            T121 * T121 * R23.y / (1.0f - R123.y),
            T121 * T121 * R23.z / (1.0f - R123.z)};
    Vec3 I{R12 + Rs.x, R12 + Rs.y, R12 + Rs.z};
    Vec3 Cm{Rs.x - T121, Rs.y - T121, Rs.z - T121};
    for (int m = 1; m <= 2; ++m) {
        Cm = Cm * r123;
        Vec3 Sm = eval_sensitivity_xyz_to_rgb(float(m) * opd, phi * float(m)) * 2.0f;
        I += Cm * Sm;
    }
    return {std::clamp(I.x, 0.0f, 1.0f), std::clamp(I.y, 0.0f, 1.0f), std::clamp(I.z, 0.0f, 1.0f)};
}

static inline Vec3 eval_sh_l2(const Vec3 sh[9], const Vec3& n) noexcept {
    constexpr float c0 = 0.282095f;
    constexpr float c1 = 0.488603f;
    constexpr float c2 = 1.092548f;
    constexpr float c3 = 0.315392f;
    constexpr float c4 = 0.546274f;
    Vec3 e = sh[0] * (c0 * 1.0f)
           + sh[1] * (c1 * (2.0f / 3.0f) * n.y)
           + sh[2] * (c1 * (2.0f / 3.0f) * n.z)
           + sh[3] * (c1 * (2.0f / 3.0f) * n.x)
           + sh[4] * (c2 * 0.25f * n.x * n.y)
           + sh[5] * (c2 * 0.25f * n.y * n.z)
           + sh[6] * (c3 * 0.25f * (3.0f * n.z * n.z - 1.0f))
           + sh[7] * (c2 * 0.25f * n.x * n.z)
           + sh[8] * (c4 * 0.25f * (n.x * n.x - n.y * n.y));
    return {std::max(0.0f, e.x), std::max(0.0f, e.y), std::max(0.0f, e.z)};
}

static inline Vec3 eval_pbr_direct(const PBRMaterial& mat, const Vec3& N, const Vec3& T, const Vec3& B,
                                   const Vec3& V, const Vec3& L, const Vec3& radiance) noexcept {
    float NoL = dot(N, L);
    if (NoL <= 1e-4f) return {0, 0, 0};
    float NoV = std::max(dot(N, V), 1e-4f);
    Vec3 H = normalize(V + L);
    float NoH = std::max(dot(N, H), 0.0f);
    float VoH = std::max(dot(V, H), 0.0f);

    float r = std::clamp(mat.roughness, 0.045f, 1.0f);
    float alpha = r * r;
    float ax = std::max(1e-3f, alpha * (1.0f + std::clamp(mat.anisotropy, -0.95f, 0.95f)));
    float ay = std::max(1e-3f, alpha * (1.0f - std::clamp(mat.anisotropy, -0.95f, 0.95f)));

    // Anisotropic GGX NDF + Heitz (2014) Height-Correlated Smith G2 Visibility
    float ToH = dot(T, H), BoH = dot(B, H);
    float d_denom = (ToH * ToH) / (ax * ax) + (BoH * BoH) / (ay * ay) + NoH * NoH;
    float D = 1.0f / (PI_F * ax * ay * d_denom * d_denom + 1e-7f);

    float ToV = dot(T, V), BoV = dot(B, V);
    float ToL = dot(T, L), BoL = dot(B, L);
    float lv = NoL * std::sqrt(ax * ax * ToV * ToV + ay * ay * BoV * BoV + NoV * NoV);
    float ll = NoV * std::sqrt(ax * ax * ToL * ToL + ay * ay * BoL * BoL + NoL * NoL);
    float Vis = 0.5f / (lv + ll + 1e-7f);

    Vec3 F0 = lerp({0.04f, 0.04f, 0.04f}, mat.base_color, std::clamp(mat.metallic, 0.0f, 1.0f));
    Vec3 F = fresnel_schlick(F0, VoH);
    if (mat.iridescence > 1e-4f) {
        Vec3 F_irid = eval_iridescence(VoH, mat.film_thickness_nm, mat.film_ior, F0);
        F = lerp(F, F_irid, std::clamp(mat.iridescence, 0.0f, 1.0f));
    }

    float Ess = ggx_ess_approx(NoV, r);
    float ms_k = (1.0f - Ess) / std::max(Ess, 0.05f);
    Vec3 F_ms{1.0f + F0.x * ms_k, 1.0f + F0.y * ms_k, 1.0f + F0.z * ms_k};
    Vec3 spec = F * (D * Vis) * F_ms;

    float fd90 = 0.5f + 2.0f * r * VoH * VoH;
    float fl = 1.0f + (fd90 - 1.0f) * std::pow(1.0f - NoL, 5.0f);
    float fv = 1.0f + (fd90 - 1.0f) * std::pow(1.0f - NoV, 5.0f);
    Vec3 kD{(1.0f - F.x) * (1.0f - mat.metallic),
            (1.0f - F.y) * (1.0f - mat.metallic),
            (1.0f - F.z) * (1.0f - mat.metallic)};
    Vec3 diff = mat.base_color * kD * (fl * fv / PI_F);

    Vec3 brdf = diff + spec;

    if (mat.sheen_color.x > 0.0f || mat.sheen_color.y > 0.0f || mat.sheen_color.z > 0.0f) {
        float sr = std::clamp(mat.sheen_roughness, 0.05f, 1.0f);
        float inv_a = 1.0f / std::max(sr * sr, 1e-3f);
        float sin2h = std::max(1.0f - NoH * NoH, 0.0078125f);
        float D_sh = (2.0f + inv_a) * std::pow(sin2h, inv_a * 0.5f) / TAU_F;
        float V_sh = 1.0f / (4.0f * NoV * NoL * (1.0f + charlie_lambda(NoV, sr) + charlie_lambda(NoL, sr)) + 1e-5f);
        brdf += mat.sheen_color * (D_sh * V_sh);
    }

    if (mat.clearcoat > 1e-4f) {
        float cr = std::clamp(mat.clearcoat_roughness, 0.045f, 1.0f);
        float ca = cr * cr;
        float ca2 = ca * ca;
        float cd = NoH * NoH * (ca2 - 1.0f) + 1.0f;
        float D_cc = ca2 / (PI_F * cd * cd + 1e-7f);
        float V_cc = 0.25f / (VoH * VoH + 1e-5f);
        float F_cc = 0.04f + 0.96f * std::pow(1.0f - VoH, 5.0f);
        float cc_w = std::clamp(mat.clearcoat, 0.0f, 1.0f);
        brdf = brdf * (1.0f - cc_w * F_cc) + Vec3{D_cc * V_cc * F_cc * cc_w, D_cc * V_cc * F_cc * cc_w, D_cc * V_cc * F_cc * cc_w};
    }

    return brdf * radiance * NoL;
}

static inline Vec3 tonemap_pbr_neutral_v(Vec3 c) noexcept {
    c.x = std::max(0.0f, safe_finite_f(c.x));
    c.y = std::max(0.0f, safe_finite_f(c.y));
    c.z = std::max(0.0f, safe_finite_f(c.z));
    float x = std::min(c.x, std::min(c.y, c.z));
    float off = (x < 0.08f) ? (x - 6.25f * x * x) : 0.04f;
    c.x -= off; c.y -= off; c.z -= off;
    float peak = std::max(c.x, std::max(c.y, c.z));
    if (peak < 0.76f) return {std::clamp(c.x, 0.0f, 1.0f), std::clamp(c.y, 0.0f, 1.0f), std::clamp(c.z, 0.0f, 1.0f)};
    const float d = 0.24f;
    float newPeak = 1.0f - (d * d) / (peak + d - 0.76f);
    c *= (newPeak / peak);
    float g = 1.0f - 1.0f / (0.15f * (peak - newPeak) + 1.0f);
    return {std::clamp(c.x + (1.0f - c.x) * g, 0.0f, 1.0f),
            std::clamp(c.y + (1.0f - c.y) * g, 0.0f, 1.0f),
            std::clamp(c.z + (1.0f - c.z) * g, 0.0f, 1.0f)};
}

static inline Vec3 tonemap_aces_v(Vec3 x) noexcept {
    auto f = [](float v) noexcept {
        v = std::max(0.0f, safe_finite_f(v));
        return std::clamp((v * (2.51f * v + 0.03f)) / (v * (2.43f * v + 0.59f) + 0.14f), 0.0f, 1.0f);
    };
    return {linear_to_srgb_f(f(x.x)), linear_to_srgb_f(f(x.y)), linear_to_srgb_f(f(x.z))};
}

static Mesh3D make_sphere_mesh(float radius, int segs, int rings) {
    segs = std::clamp(segs, 6, 128);
    rings = std::clamp(rings, 4, 64);
    Mesh3D m;
    for (int y = 0; y <= rings; ++y) {
        float v = static_cast<float>(y) / rings;
        float theta = v * PI_F;
        float st = std::sin(theta), ct = std::cos(theta);
        for (int x = 0; x <= segs; ++x) {
            float u = static_cast<float>(x) / segs;
            float phi = u * TAU_F;
            float sp = std::sin(phi), cp = std::cos(phi);
            Vertex3D vt;
            vt.norm = {st * cp, ct, st * sp};
            vt.pos  = vt.norm * radius;
            vt.tan  = normalize({-sp, 0.0f, cp});
            vt.u = u; vt.v = v;
            m.verts.push_back(vt);
        }
    }
    int stride = segs + 1;
    for (int y = 0; y < rings; ++y) {
        for (int x = 0; x < segs; ++x) {
            uint32_t i0 = static_cast<uint32_t>(y * stride + x);
            uint32_t i1 = i0 + 1;
            uint32_t i2 = i0 + static_cast<uint32_t>(stride);
            uint32_t i3 = i2 + 1;
            m.indices.push_back(i0); m.indices.push_back(i2); m.indices.push_back(i1);
            m.indices.push_back(i1); m.indices.push_back(i2); m.indices.push_back(i3);
        }
    }
    return m;
}

static Mesh3D make_cube_mesh(float half_ext) {
    Mesh3D m;
    struct Face { Vec3 n, t, b; };
    const Face faces[6] = {
        {{ 0, 0, 1}, { 1, 0, 0}, {0, 1, 0}},
        {{ 0, 0,-1}, {-1, 0, 0}, {0, 1, 0}},
        {{ 1, 0, 0}, { 0, 0,-1}, {0, 1, 0}},
        {{-1, 0, 0}, { 0, 0, 1}, {0, 1, 0}},
        {{ 0, 1, 0}, { 1, 0, 0}, {0, 0,-1}},
        {{ 0,-1, 0}, { 1, 0, 0}, {0, 0, 1}},
    };
    for (int f = 0; f < 6; ++f) {
        uint32_t base = static_cast<uint32_t>(m.verts.size());
        const Vec3& n = faces[f].n;
        const Vec3& t = faces[f].t;
        const Vec3& b = faces[f].b;
        const float uvs[4][2] = {{-1,-1},{1,-1},{1,1},{-1,1}};
        for (int c = 0; c < 4; ++c) {
            Vertex3D vt;
            vt.pos = (n + t * uvs[c][0] + b * uvs[c][1]) * half_ext;
            vt.norm = n;
            vt.tan = t;
            vt.u = 0.5f * (uvs[c][0] + 1.0f);
            vt.v = 0.5f * (uvs[c][1] + 1.0f);
            m.verts.push_back(vt);
        }
        m.indices.push_back(base + 0); m.indices.push_back(base + 1); m.indices.push_back(base + 2);
        m.indices.push_back(base + 0); m.indices.push_back(base + 2); m.indices.push_back(base + 3);
    }
    return m;
}

static Mesh3D make_torus_mesh(float R, float r, int segs, int sides) {
    segs = std::clamp(segs, 8, 128);
    sides = std::clamp(sides, 6, 64);
    Mesh3D m;
    for (int i = 0; i <= segs; ++i) {
        float u = static_cast<float>(i) / segs;
        float phi = u * TAU_F;
        float cp = std::cos(phi), sp = std::sin(phi);
        for (int j = 0; j <= sides; ++j) {
            float v = static_cast<float>(j) / sides;
            float th = v * TAU_F;
            float ct = std::cos(th), st = std::sin(th);
            Vertex3D vt;
            float rr = R + r * ct;
            vt.pos = {rr * cp, r * st, rr * sp};
            vt.norm = normalize({ct * cp, st, ct * sp});
            vt.tan = normalize({-sp, 0.0f, cp});
            vt.u = u; vt.v = v;
            m.verts.push_back(vt);
        }
    }
    int stride = sides + 1;
    for (int i = 0; i < segs; ++i) {
        for (int j = 0; j < sides; ++j) {
            uint32_t i0 = static_cast<uint32_t>(i * stride + j);
            uint32_t i1 = i0 + 1;
            uint32_t i2 = i0 + static_cast<uint32_t>(stride);
            uint32_t i3 = i2 + 1;
            m.indices.push_back(i0); m.indices.push_back(i2); m.indices.push_back(i1);
            m.indices.push_back(i1); m.indices.push_back(i2); m.indices.push_back(i3);
        }
    }
    return m;
}

static Mesh3D make_plane_mesh(float size, int subdiv) {
    subdiv = std::clamp(subdiv, 1, 64);
    Mesh3D m;
    for (int z = 0; z <= subdiv; ++z) {
        float v = static_cast<float>(z) / subdiv;
        for (int x = 0; x <= subdiv; ++x) {
            float u = static_cast<float>(x) / subdiv;
            Vertex3D vt;
            vt.pos = {(u - 0.5f) * size, 0.0f, (v - 0.5f) * size};
            vt.norm = {0, 1, 0};
            vt.tan = {1, 0, 0};
            vt.u = u; vt.v = v;
            m.verts.push_back(vt);
        }
    }
    int stride = subdiv + 1;
    for (int z = 0; z < subdiv; ++z) {
        for (int x = 0; x < subdiv; ++x) {
            uint32_t i0 = static_cast<uint32_t>(z * stride + x);
            uint32_t i1 = i0 + 1;
            uint32_t i2 = i0 + static_cast<uint32_t>(stride);
            uint32_t i3 = i2 + 1;
            m.indices.push_back(i0); m.indices.push_back(i2); m.indices.push_back(i1);
            m.indices.push_back(i1); m.indices.push_back(i2); m.indices.push_back(i3);
        }
    }
    return m;
}

static void compute_mesh_normals(Mesh3D& m) {
    for (auto& v : m.verts) v.norm = {0, 0, 0};
    for (size_t i = 0; i + 2 < m.indices.size(); i += 3) {
        uint32_t a = m.indices[i], b = m.indices[i + 1], c = m.indices[i + 2];
        if (a >= m.verts.size() || b >= m.verts.size() || c >= m.verts.size()) continue;
        Vec3 n = cross(m.verts[b].pos - m.verts[a].pos, m.verts[c].pos - m.verts[a].pos);
        m.verts[a].norm += n; m.verts[b].norm += n; m.verts[c].norm += n;
    }
    for (auto& v : m.verts) {
        v.norm = normalize(v.norm);
        Vec3 up = (std::fabs(v.norm.y) < 0.9f) ? Vec3{0, 1, 0} : Vec3{1, 0, 0};
        v.tan = normalize(cross(up, v.norm));
    }
}

struct PBRSceneResource : IManagedResource {
    int width = 512, height = 512;
    Vec3 cam_pos{0, 1.5f, 4.0f};
    Vec3 cam_target{0, 0, 0};
    Vec3 cam_up{0, 1, 0};
    float fov_deg = 45.0f;
    float z_near = 0.1f;
    float z_far = 100.0f;
    Vec3 bg_color{0.02f, 0.025f, 0.035f};
    float bg_alpha = 0.0f;

    std::vector<Mesh3D> meshes;
    std::vector<PBRLight> lights;
    Vec3 sh_ibl[9] = {
        {0.18f, 0.20f, 0.25f},
        {0.06f, 0.08f, 0.12f},
        {0.03f, 0.03f, 0.04f},
        {0.02f, 0.02f, 0.02f},
        {0,0,0}, {0,0,0}, {0,0,0}, {0,0,0}, {0,0,0}
    };

    int shadow_res = 256;
    std::vector<float> shadow_depth;
    Mat4 shadow_vp = Mat4::identity();
    bool has_shadow = false;

    std::vector<float> fb_r, fb_g, fb_b, fb_a, fb_z;

    size_t approx_bytes() const noexcept override {
        size_t b = sizeof(*this) + shadow_depth.size() * sizeof(float)
                 + (fb_r.size() * 5) * sizeof(float);
        for (const auto& m : meshes) {
            b += m.verts.size() * sizeof(Vertex3D) + m.indices.size() * sizeof(uint32_t);
        }
        return b;
    }

    struct ProjTri {
        float sx[3], sy[3], sz[3], inv_w[3];
        Vec3 wp[3], wn[3], wt[3];
        float u[3], v[3];
        int mesh_idx = 0;
        int min_x = 0, max_x = 0, min_y = 0, max_y = 0;
        float area = 0.0f;
    };

    void render_shadow_map(const Vec3& light_dir) {
        shadow_depth.assign(static_cast<size_t>(shadow_res) * shadow_res, 1.0f);
        Vec3 ldir = normalize(light_dir);
        Vec3 up = (std::fabs(ldir.y) < 0.9f) ? Vec3{0, 1, 0} : Vec3{1, 0, 0};
        Mat4 view = Mat4::look_at(ldir * 10.0f, {0, 0, 0}, up);
        Mat4 proj = Mat4::ortho(-5.0f, 5.0f, -5.0f, 5.0f, 0.5f, 25.0f);
        shadow_vp = proj * view;
        has_shadow = true;

        auto edge = [](float ax, float ay, float bx, float by, float cx, float cy) noexcept {
            return (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
        };

        for (const auto& mesh : meshes) {
            Mat4 mvp = shadow_vp * mesh.model;
            for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
                Vec4 c[3];
                float sx[3], sy[3], sz[3];
                bool skip = false;
                for (int k = 0; k < 3; ++k) {
                    const Vec3& p = mesh.verts[mesh.indices[i + k]].pos;
                    c[k] = mvp.mul({p.x, p.y, p.z, 1.0f});
                    if (c[k].w <= 1e-5f) { skip = true; break; }
                    float iw = 1.0f / c[k].w;
                    sx[k] = (c[k].x * iw * 0.5f + 0.5f) * shadow_res;
                    sy[k] = (0.5f - c[k].y * iw * 0.5f) * shadow_res;
                    sz[k] = c[k].z * iw * 0.5f + 0.5f;
                }
                if (skip) continue;
                float area = edge(sx[0], sy[0], sx[1], sy[1], sx[2], sy[2]);
                if (!std::isfinite(area) || std::fabs(area) < 1e-5f ||
                    !std::isfinite(sx[0]) || !std::isfinite(sx[1]) || !std::isfinite(sx[2]) ||
                    !std::isfinite(sy[0]) || !std::isfinite(sy[1]) || !std::isfinite(sy[2]) ||
                    !std::isfinite(sz[0]) || !std::isfinite(sz[1]) || !std::isfinite(sz[2])) continue;
                if (area < 0.0f) {
                    std::swap(sx[1], sx[2]); std::swap(sy[1], sy[2]); std::swap(sz[1], sz[2]);
                    area = -area;
                }
                const float smax_f = static_cast<float>(shadow_res - 1);
                float min_sx = std::min({sx[0], sx[1], sx[2]}), max_sx = std::max({sx[0], sx[1], sx[2]});
                float min_sy = std::min({sy[0], sy[1], sy[2]}), max_sy = std::max({sy[0], sy[1], sy[2]});
                if (max_sx < 0.0f || min_sx > smax_f || max_sy < 0.0f || min_sy > smax_f) continue;
                int x0 = static_cast<int>(std::floor(std::clamp(min_sx, 0.0f, smax_f)));
                int x1 = static_cast<int>(std::ceil(std::clamp(max_sx, 0.0f, smax_f)));
                int y0 = static_cast<int>(std::floor(std::clamp(min_sy, 0.0f, smax_f)));
                int y1 = static_cast<int>(std::ceil(std::clamp(max_sy, 0.0f, smax_f)));
                x0 = std::clamp(x0, 0, shadow_res - 1);
                x1 = std::clamp(x1, 0, shadow_res - 1);
                y0 = std::clamp(y0, 0, shadow_res - 1);
                y1 = std::clamp(y1, 0, shadow_res - 1);
                float inv_a = 1.0f / area;
                for (int py = y0; py <= y1; ++py) {
                    float fy = py + 0.5f;
                    for (int px = x0; px <= x1; ++px) {
                        float fx = px + 0.5f;
                        float w0 = edge(sx[1], sy[1], sx[2], sy[2], fx, fy);
                        float w1 = edge(sx[2], sy[2], sx[0], sy[0], fx, fy);
                        float w2 = edge(sx[0], sy[0], sx[1], sy[1], fx, fy);
                        if (w0 >= 0.0f && w1 >= 0.0f && w2 >= 0.0f) {
                            float z = (w0 * sz[0] + w1 * sz[1] + w2 * sz[2]) * inv_a;
                            float& dst = shadow_depth[static_cast<size_t>(py) * shadow_res + px];
                            if (z < dst) dst = z;
                        }
                    }
                }
            }
        }
    }

    float sample_shadow_pcf(const Vec3& wp, float NoL) const noexcept {
        if (!has_shadow || shadow_depth.empty()) return 1.0f;
        Vec4 sc = shadow_vp.mul({wp.x, wp.y, wp.z, 1.0f});
        if (sc.w <= 1e-5f) return 1.0f;
        float iw = 1.0f / sc.w;
        float u = sc.x * iw * 0.5f + 0.5f;
        float v = 0.5f - sc.y * iw * 0.5f;
        float z = sc.z * iw * 0.5f + 0.5f;
        if (!(u > 0.01f && u < 0.99f && v > 0.01f && v < 0.99f && z >= 0.0f && z <= 1.0f)) return 1.0f;
        float bias = std::max(0.004f * (1.0f - NoL), 0.0015f);
        float vis = 0.0f;
        float inv_res = 1.5f / static_cast<float>(shadow_res);
        for (int k = 0; k < 16; ++k) {
            float r = std::sqrt((k + 0.5f) / 16.0f) * inv_res;
            float th = k * 2.39996323f;
            float su = safe_clamp_f(u + r * std::cos(th), 0.0f, 0.9999f, 0.5f);
            float sv = safe_clamp_f(v + r * std::sin(th), 0.0f, 0.9999f, 0.5f);
            int ix = std::clamp(static_cast<int>(su * shadow_res), 0, shadow_res - 1);
            int iy = std::clamp(static_cast<int>(sv * shadow_res), 0, shadow_res - 1);
            float smz = shadow_depth[static_cast<size_t>(iy) * shadow_res + ix];
            vis += (z - bias <= smz) ? 1.0f : 0.0f;
        }
        return vis * (1.0f / 16.0f);
    }

    void render(PIXEL_RGBA* dst, int w, int h, int tonemap_mode, float exposure, float punchy, float bg_alpha_override = -1.0f) {
        width = w; height = h;
        size_t npix = static_cast<size_t>(w) * h;
        const float eff_bg_a = (bg_alpha_override >= 0.0f) ? std::clamp(bg_alpha_override, 0.0f, 1.0f) : std::clamp(bg_alpha, 0.0f, 1.0f);
        if (eff_bg_a <= 1e-5f) {
            fb_r.assign(npix, 0.0f);
            fb_g.assign(npix, 0.0f);
            fb_b.assign(npix, 0.0f);
            fb_a.assign(npix, 0.0f);
        } else {
            fb_r.assign(npix, bg_color.x);
            fb_g.assign(npix, bg_color.y);
            fb_b.assign(npix, bg_color.z);
            fb_a.assign(npix, eff_bg_a);
        }
        fb_z.assign(npix, 1.0f);

        has_shadow = false;
        for (const auto& l : lights) {
            if (l.kind == 0 && l.cast_shadow) {
                render_shadow_map(l.pos_dir);
                break;
            }
        }

        Mat4 view = Mat4::look_at(cam_pos, cam_target, cam_up);
        Mat4 proj = Mat4::perspective(fov_deg * (PI_F / 180.0f), static_cast<float>(w) / std::max(1, h), z_near, z_far);
        Mat4 vp = proj * view;

        std::vector<ProjTri> ptris;
        ptris.reserve(4096);
        auto edge = [](float ax, float ay, float bx, float by, float cx, float cy) noexcept {
            return (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
        };

        for (int mi = 0; mi < static_cast<int>(meshes.size()); ++mi) {
            const auto& mesh = meshes[mi];
            for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
                uint32_t idx[3] = {mesh.indices[i], mesh.indices[i + 1], mesh.indices[i + 2]};
                if (idx[0] >= mesh.verts.size() || idx[1] >= mesh.verts.size() || idx[2] >= mesh.verts.size()) continue;
                ProjTri pt{};
                pt.mesh_idx = mi;
                bool clipped = false;
                for (int k = 0; k < 3; ++k) {
                    const Vertex3D& vt = mesh.verts[idx[k]];
                    Vec4 wp4 = mesh.model.mul({vt.pos.x, vt.pos.y, vt.pos.z, 1.0f});
                    Vec4 wn4 = mesh.model.mul({vt.norm.x, vt.norm.y, vt.norm.z, 0.0f});
                    Vec4 wt4 = mesh.model.mul({vt.tan.x, vt.tan.y, vt.tan.z, 0.0f});
                    pt.wp[k] = {wp4.x, wp4.y, wp4.z};
                    pt.wn[k] = normalize({wn4.x, wn4.y, wn4.z});
                    pt.wt[k] = normalize({wt4.x, wt4.y, wt4.z});
                    pt.u[k] = vt.u; pt.v[k] = vt.v;
                    Vec4 cc = vp.mul(wp4);
                    if (cc.w <= z_near * 0.5f) { clipped = true; break; }
                    float iw = 1.0f / cc.w;
                    pt.inv_w[k] = iw;
                    pt.sx[k] = (cc.x * iw * 0.5f + 0.5f) * w;
                    pt.sy[k] = (0.5f - cc.y * iw * 0.5f) * h;
                    pt.sz[k] = cc.z * iw * 0.5f + 0.5f;
                }
                if (clipped) continue;
                float area = edge(pt.sx[0], pt.sy[0], pt.sx[1], pt.sy[1], pt.sx[2], pt.sy[2]);
                if (!std::isfinite(area) || std::fabs(area) <= 1e-4f ||
                    !std::isfinite(pt.sx[0]) || !std::isfinite(pt.sx[1]) || !std::isfinite(pt.sx[2]) ||
                    !std::isfinite(pt.sy[0]) || !std::isfinite(pt.sy[1]) || !std::isfinite(pt.sy[2]) ||
                    !std::isfinite(pt.sz[0]) || !std::isfinite(pt.sz[1]) || !std::isfinite(pt.sz[2])) continue;
                if (area < 0.0f) {
                    std::swap(pt.sx[1], pt.sx[2]);
                    std::swap(pt.sy[1], pt.sy[2]);
                    std::swap(pt.sz[1], pt.sz[2]);
                    std::swap(pt.inv_w[1], pt.inv_w[2]);
                    std::swap(pt.wp[1], pt.wp[2]);
                    std::swap(pt.wn[1], pt.wn[2]);
                    std::swap(pt.wt[1], pt.wt[2]);
                    std::swap(pt.u[1], pt.u[2]);
                    std::swap(pt.v[1], pt.v[2]);
                    area = -area;
                }
                pt.area = area;
                const float wmax_f = static_cast<float>(w - 1), hmax_f = static_cast<float>(h - 1);
                float min_sx = std::min({pt.sx[0], pt.sx[1], pt.sx[2]}), max_sx = std::max({pt.sx[0], pt.sx[1], pt.sx[2]});
                float min_sy = std::min({pt.sy[0], pt.sy[1], pt.sy[2]}), max_sy = std::max({pt.sy[0], pt.sy[1], pt.sy[2]});
                if (max_sx < 0.0f || min_sx > wmax_f || max_sy < 0.0f || min_sy > hmax_f) continue;
                pt.min_x = std::clamp(static_cast<int>(std::floor(std::clamp(min_sx, 0.0f, wmax_f))), 0, w - 1);
                pt.max_x = std::clamp(static_cast<int>(std::ceil(std::clamp(max_sx, 0.0f, wmax_f))), 0, w - 1);
                pt.min_y = std::clamp(static_cast<int>(std::floor(std::clamp(min_sy, 0.0f, hmax_f))), 0, h - 1);
                pt.max_y = std::clamp(static_cast<int>(std::ceil(std::clamp(max_sy, 0.0f, hmax_f))), 0, h - 1);
                if (pt.min_x > pt.max_x || pt.min_y > pt.max_y) continue;
                ptris.push_back(pt);
            }
        }

        constexpr int TILE = 8;
        int tiles_x = (w + TILE - 1) / TILE;
        int tiles_y = (h + TILE - 1) / TILE;
        int total_tiles = tiles_x * tiles_y;
        std::vector<std::vector<int>> tile_bins(static_cast<size_t>(total_tiles));
        for (int ti = 0; ti < static_cast<int>(ptris.size()); ++ti) {
            const auto& pt = ptris[ti];
            int tx0 = pt.min_x / TILE, tx1 = pt.max_x / TILE;
            int ty0 = pt.min_y / TILE, ty1 = pt.max_y / TILE;
            for (int ty = ty0; ty <= ty1; ++ty) {
                for (int tx = tx0; tx <= tx1; ++tx) {
                    tile_bins[static_cast<size_t>(ty) * tiles_x + tx].push_back(ti);
                }
            }
        }

        g_pool.parallel_for(total_tiles, 16, [&](int t_start, int t_end) {
            for (int tid = t_start; tid < t_end; ++tid) {
                const auto& bin = tile_bins[tid];
                if (bin.empty()) continue;
                int tx = tid % tiles_x;
                int ty = tid / tiles_x;
                int x0 = tx * TILE, y0 = ty * TILE;
                int x1 = std::min(w, x0 + TILE);
                int y1 = std::min(h, y0 + TILE);

                for (int tri_idx : bin) {
                    const auto& pt = ptris[tri_idx];
                    const PBRMaterial& mat = meshes[pt.mesh_idx].mat;
                    int rx0 = std::max(x0, pt.min_x), rx1 = std::min(x1 - 1, pt.max_x);
                    int ry0 = std::max(y0, pt.min_y), ry1 = std::min(y1 - 1, pt.max_y);
                    float inv_a = 1.0f / pt.area;

                    auto is_top_left = [](float ax, float ay, float bx, float by) noexcept {
                        return (ay == by && bx < ax) || (by < ay);
                    };
                    float b0 = is_top_left(pt.sx[1], pt.sy[1], pt.sx[2], pt.sy[2]) ? 0.0f : -1e-6f;
                    float b1 = is_top_left(pt.sx[2], pt.sy[2], pt.sx[0], pt.sy[0]) ? 0.0f : -1e-6f;
                    float b2 = is_top_left(pt.sx[0], pt.sy[0], pt.sx[1], pt.sy[1]) ? 0.0f : -1e-6f;

                    for (int py = ry0; py <= ry1; ++py) {
                        float fy = py + 0.5f;
                        size_t row_off = static_cast<size_t>(py) * w;
                        for (int px = rx0; px <= rx1; ++px) {
                            float fx = px + 0.5f;
                            float e0 = edge(pt.sx[1], pt.sy[1], pt.sx[2], pt.sy[2], fx, fy);
                            float e1 = edge(pt.sx[2], pt.sy[2], pt.sx[0], pt.sy[0], fx, fy);
                            float e2 = edge(pt.sx[0], pt.sy[0], pt.sx[1], pt.sy[1], fx, fy);
                            if (e0 < b0 || e1 < b1 || e2 < b2) continue;

                            float w0 = e0 * inv_a, w1 = e1 * inv_a, w2 = e2 * inv_a;
                            float z = w0 * pt.sz[0] + w1 * pt.sz[1] + w2 * pt.sz[2];
                            size_t pidx = row_off + px;
                            if (z < 0.0f || z >= fb_z[pidx]) continue;

                            float p0 = w0 * pt.inv_w[0], p1 = w1 * pt.inv_w[1], p2 = w2 * pt.inv_w[2];
                            float inv_sum = 1.0f / std::max(p0 + p1 + p2, 1e-8f);
                            p0 *= inv_sum; p1 *= inv_sum; p2 *= inv_sum;

                            auto ortho_tangent = [](const Vec3& tin, const Vec3& nrm) noexcept -> Vec3 {
                                Vec3 to = tin - nrm * dot(tin, nrm);
                                if (dot(to, to) > 1e-8f) return normalize(to);
                                Vec3 ref = (std::fabs(nrm.y) < 0.9f) ? Vec3{0.0f, 1.0f, 0.0f} : Vec3{1.0f, 0.0f, 0.0f};
                                return normalize(cross(ref, nrm));
                            };
                            Vec3 wp = pt.wp[0] * p0 + pt.wp[1] * p1 + pt.wp[2] * p2;
                            Vec3 N = normalize(pt.wn[0] * p0 + pt.wn[1] * p1 + pt.wn[2] * p2);
                            Vec3 T = ortho_tangent(pt.wt[0] * p0 + pt.wt[1] * p1 + pt.wt[2] * p2, N);
                            Vec3 B = cross(N, T);
                            float uu = pt.u[0] * p0 + pt.u[1] * p1 + pt.u[2] * p2;
                            float vv = pt.v[0] * p0 + pt.v[1] * p1 + pt.v[2] * p2;

                            if (mat.normal_bump_strength > 1e-5f) {
                                float nv, ndx, ndy;
                                simplex2s_2d_eval(uu * mat.normal_bump_freq, vv * mat.normal_bump_freq, 777u, nv, ndx, ndy);
                                N = normalize(N - (T * ndx + B * ndy) * mat.normal_bump_strength);
                                T = ortho_tangent(T, N);
                                B = cross(N, T);
                            }

                            Vec3 V = normalize(cam_pos - wp);
                            Vec3 ibl = eval_sh_l2(sh_ibl, N);
                            Vec3 F0 = lerp({0.04f, 0.04f, 0.04f}, mat.base_color, mat.metallic);
                            Vec3 col = mat.base_color * ibl * (1.0f - mat.metallic)
                                     + F0 * eval_sh_l2(sh_ibl, normalize(N * (2.0f * dot(N, V)) - V)) * (1.0f - 0.5f * mat.roughness)
                                     + mat.emissive;

                            bool first_shadow_used = false;
                            for (const auto& light : lights) {
                                Vec3 L;
                                float atten = 1.0f;
                                if (light.kind == 0) {
                                    L = normalize(light.pos_dir);
                                    if (light.cast_shadow && !first_shadow_used) {
                                        atten = sample_shadow_pcf(wp, std::max(dot(N, L), 0.0f));
                                        first_shadow_used = true;
                                    }
                                } else {
                                    Vec3 diff_l = light.pos_dir - wp;
                                    float d2 = dot(diff_l, diff_l);
                                    float d = std::sqrt(std::max(d2, 1e-6f));
                                    L = diff_l * (1.0f / d);
                                    atten = 1.0f / (1.0f + d2 / std::max(light.radius * light.radius, 0.01f));
                                    if (light.kind == 2) {
                                        float cos_theta = dot(Vec3{-L.x, -L.y, -L.z}, light.spot_dir);
                                        float denom = std::max(light.spot_cos_inner - light.spot_cos_outer, 1e-4f);
                                        float t_cone = std::clamp((cos_theta - light.spot_cos_outer) / denom, 0.0f, 1.0f);
                                        float smooth_cone = t_cone * t_cone * (3.0f - 2.0f * t_cone);
                                        atten *= smooth_cone;
                                    }
                                }
                                if (atten > 1e-4f) {
                                    col += eval_pbr_direct(mat, N, T, B, V, L, light.color * atten);
                                }
                            }

                            fb_z[pidx] = z;
                            fb_r[pidx] = safe_clamp_f(col.x, 0.0f, 65000.0f, 0.0f);
                            fb_g[pidx] = safe_clamp_f(col.y, 0.0f, 65000.0f, 0.0f);
                            fb_b[pidx] = safe_clamp_f(col.z, 0.0f, 65000.0f, 0.0f);
                            fb_a[pidx] = 1.0f;
                        }
                    }
                }
            }
        });

        // Final Tone Map -> PIXEL_RGBA (uses AVX2 AgX batch when tonemap_mode==0!)
        const auto& simd = active_simd();
        if (tonemap_mode == 0 && simd.agx_tonemap_rgba_batch) {
            simd.agx_tonemap_rgba_batch(fb_r.data(), fb_g.data(), fb_b.data(), fb_a.data(),
                                        static_cast<int>(npix), exposure, punchy, dst);
        } else {
            float exp_mul = std::pow(2.0f, safe_clamp_f(exposure, -16.0f, 16.0f, 0.0f));
            for (size_t i = 0; i < npix; ++i) {
                Vec3 lin{fb_r[i] * exp_mul, fb_g[i] * exp_mul, fb_b[i] * exp_mul};
                Vec3 out;
                if (tonemap_mode == 1) {
                    Vec3 n = tonemap_pbr_neutral_v(lin);
                    out = {linear_to_srgb_f(n.x), linear_to_srgb_f(n.y), linear_to_srgb_f(n.z)};
                } else if (tonemap_mode == 2) {
                    out = tonemap_aces_v(lin);
                } else {
                    out = {linear_to_srgb_f(lin.x), linear_to_srgb_f(lin.y), linear_to_srgb_f(lin.z)};
                }
                dst[i].r = float_to_u8(out.x);
                dst[i].g = float_to_u8(out.y);
                dst[i].b = float_to_u8(out.z);
                dst[i].a = float_to_u8(fb_a[i]);
            }
        }
    }
};

struct AABB {
    Vec3 bmin{1e30f, 1e30f, 1e30f};
    Vec3 bmax{-1e30f, -1e30f, -1e30f};
    void grow(const Vec3& p) noexcept {
        bmin.x = std::min(bmin.x, p.x); bmin.y = std::min(bmin.y, p.y); bmin.z = std::min(bmin.z, p.z);
        bmax.x = std::max(bmax.x, p.x); bmax.y = std::max(bmax.y, p.y); bmax.z = std::max(bmax.z, p.z);
    }
    void grow(const AABB& o) noexcept { grow(o.bmin); grow(o.bmax); }
    float area() const noexcept {
        Vec3 e = bmax - bmin;
        if (e.x < 0 || e.y < 0 || e.z < 0) return 0.0f;
        return 2.0f * (e.x * e.y + e.y * e.z + e.z * e.x);
    }
};

struct BVHResource : IManagedResource {
    struct Tri {
        Vec3 v0, v1, v2, centroid;
        uint32_t orig_idx = 0;
    };
    struct Node {
        AABB bounds;
        uint32_t left_first = 0;
        uint32_t count = 0;
    };

    std::vector<Tri> tris;
    std::vector<Node> nodes;

    size_t approx_bytes() const noexcept override {
        return sizeof(*this) + tris.size() * sizeof(Tri) + nodes.size() * sizeof(Node);
    }

    void build(const std::vector<Vec3>& verts, const std::vector<uint32_t>& indices) {
        size_t nt = indices.size() / 3;
        tris.clear();
        tris.reserve(nt);
        for (size_t i = 0; i < nt; ++i) {
            uint32_t a = indices[3 * i], b = indices[3 * i + 1], c = indices[3 * i + 2];
            if (a >= verts.size() || b >= verts.size() || c >= verts.size()) continue;
            Tri t;
            t.v0 = verts[a]; t.v1 = verts[b]; t.v2 = verts[c];
            t.centroid = (t.v0 + t.v1 + t.v2) * (1.0f / 3.0f);
            t.orig_idx = static_cast<uint32_t>(i);
            tris.push_back(t);
        }
        nodes.clear();
        if (tris.empty()) return;
        nodes.reserve(tris.size() * 2);
        Node root{};
        root.left_first = 0;
        root.count = static_cast<uint32_t>(tris.size());
        nodes.push_back(root);
        update_bounds(0);
        subdivide(0);
    }

    void update_bounds(uint32_t ni) noexcept {
        Node& nd = nodes[ni];
        nd.bounds = AABB{};
        for (uint32_t i = 0; i < nd.count; ++i) {
            const Tri& t = tris[nd.left_first + i];
            nd.bounds.grow(t.v0); nd.bounds.grow(t.v1); nd.bounds.grow(t.v2);
        }
    }

    void subdivide(uint32_t ni, int depth = 0) {
        if (nodes[ni].count <= 2 || depth >= 60) return;
        constexpr int BINS = 16;
        struct Bin { AABB bounds; uint32_t count = 0; };

        uint32_t first = nodes[ni].left_first;
        uint32_t count = nodes[ni].count;
        float parent_area = nodes[ni].bounds.area();
        float parent_cost = parent_area * count;

        int best_axis = -1;
        float best_pos = 0.0f;
        float best_cost = parent_cost;

        AABB cbox;
        for (uint32_t i = 0; i < count; ++i) cbox.grow(tris[first + i].centroid);

        for (int axis = 0; axis < 3; ++axis) {
            float bmin = (axis == 0) ? cbox.bmin.x : (axis == 1 ? cbox.bmin.y : cbox.bmin.z);
            float bmax = (axis == 0) ? cbox.bmax.x : (axis == 1 ? cbox.bmax.y : cbox.bmax.z);
            if (!std::isfinite(bmin) || !std::isfinite(bmax) || bmax - bmin < 1e-6f) continue;

            Bin bins[BINS];
            float scale = static_cast<float>(BINS) / (bmax - bmin);
            for (uint32_t i = 0; i < count; ++i) {
                const Tri& t = tris[first + i];
                float cv = (axis == 0) ? t.centroid.x : (axis == 1 ? t.centroid.y : t.centroid.z);
                int bi = std::clamp(static_cast<int>(safe_clamp_f((cv - bmin) * scale, 0.0f, static_cast<float>(BINS - 1), 0.0f)), 0, BINS - 1);
                bins[bi].count++;
                bins[bi].bounds.grow(t.v0); bins[bi].bounds.grow(t.v1); bins[bi].bounds.grow(t.v2);
            }

            float left_area[BINS - 1], right_area[BINS - 1];
            uint32_t left_cnt[BINS - 1], right_cnt[BINS - 1];
            AABB lb, rb;
            uint32_t ls = 0, rs = 0;
            for (int i = 0; i < BINS - 1; ++i) {
                ls += bins[i].count;
                if (bins[i].count) lb.grow(bins[i].bounds);
                left_cnt[i] = ls;
                left_area[i] = lb.area();

                int ri = BINS - 1 - i;
                rs += bins[ri].count;
                if (bins[ri].count) rb.grow(bins[ri].bounds);
                right_cnt[BINS - 2 - i] = rs;
                right_area[BINS - 2 - i] = rb.area();
            }

            float step = (bmax - bmin) / BINS;
            for (int i = 0; i < BINS - 1; ++i) {
                if (left_cnt[i] == 0 || right_cnt[i] == 0) continue;
                float cost = 0.125f * parent_area + left_cnt[i] * left_area[i] + right_cnt[i] * right_area[i];
                if (cost < best_cost) {
                    best_cost = cost;
                    best_axis = axis;
                    best_pos = bmin + step * (i + 1);
                }
            }
        }
        if (best_axis < 0) return;

        auto mid_it = std::partition(tris.begin() + first, tris.begin() + first + count,
            [&](const Tri& t) {
                float cv = (best_axis == 0) ? t.centroid.x : (best_axis == 1 ? t.centroid.y : t.centroid.z);
                return cv < best_pos;
            });
        uint32_t left_count = static_cast<uint32_t>(mid_it - (tris.begin() + first));
        if (left_count == 0 || left_count == count) return;

        uint32_t left_idx = static_cast<uint32_t>(nodes.size());
        nodes.push_back(Node{AABB{}, first, left_count});
        nodes.push_back(Node{AABB{}, first + left_count, count - left_count});
        nodes[ni].left_first = left_idx;
        nodes[ni].count = 0;
        update_bounds(left_idx);
        update_bounds(left_idx + 1);
        subdivide(left_idx, depth + 1);
        subdivide(left_idx + 1, depth + 1);
    }

    static inline float intersect_aabb(const AABB& b, const Vec3& o, const Vec3& d, const Vec3& inv_d, float t_best) noexcept {
        float tmin = 0.0f;
        float tmax = t_best;
        const float o_arr[3] = {o.x, o.y, o.z};
        const float d_arr[3] = {d.x, d.y, d.z};
        const float inv_arr[3] = {inv_d.x, inv_d.y, inv_d.z};
        const float bmin_arr[3] = {b.bmin.x, b.bmin.y, b.bmin.z};
        const float bmax_arr[3] = {b.bmax.x, b.bmax.y, b.bmax.z};
        for (int k = 0; k < 3; ++k) {
            if (std::fabs(d_arr[k]) <= 1e-12f) {
                if (o_arr[k] < bmin_arr[k] || o_arr[k] > bmax_arr[k]) return 1e30f;
            } else {
                float t1 = (bmin_arr[k] - o_arr[k]) * inv_arr[k];
                float t2 = (bmax_arr[k] - o_arr[k]) * inv_arr[k];
                tmin = std::max(tmin, std::min(t1, t2));
                tmax = std::min(tmax, std::max(t1, t2));
                if (tmax < tmin) return 1e30f;
            }
        }
        return (tmin < t_best) ? tmin : 1e30f;
    }

    struct Hit {
        bool hit = false;
        float t = 1e30f;
        float u = 0, v = 0;
        uint32_t tri_idx = 0;
        Vec3 normal{0, 0, 0};
    };

    Hit raycast(const Vec3& o, const Vec3& d, float t_max = 1e30f) const noexcept {
        Hit best; best.t = t_max;
        if (nodes.empty()) return best;
        if (!std::isfinite(o.x) || !std::isfinite(o.y) || !std::isfinite(o.z) ||
            !std::isfinite(d.x) || !std::isfinite(d.y) || !std::isfinite(d.z) ||
            dot(d, d) <= 1e-24f) {
            return best;
        }
        Vec3 inv_d{
            std::fabs(d.x) > 1e-12f ? 1.0f / d.x : 0.0f,
            std::fabs(d.y) > 1e-12f ? 1.0f / d.y : 0.0f,
            std::fabs(d.z) > 1e-12f ? 1.0f / d.z : 0.0f
        };
        uint32_t stack[64];
        int sp = 0;
        if (intersect_aabb(nodes[0].bounds, o, d, inv_d, best.t) >= 1e29f) return best;
        stack[sp++] = 0;

        while (sp > 0) {
            const Node& nd = nodes[stack[--sp]];
            if (nd.count > 0) {
                for (uint32_t i = 0; i < nd.count; ++i) {
                    const Tri& tr = tris[nd.left_first + i];
                    Vec3 e1 = tr.v1 - tr.v0;
                    Vec3 e2 = tr.v2 - tr.v0;
                    Vec3 h = cross(d, e2);
                    float a = dot(e1, h);
                    if (std::fabs(a) < 1e-8f) continue;
                    float f = 1.0f / a;
                    Vec3 s = o - tr.v0;
                    float u = f * dot(s, h);
                    if (u < 0.0f || u > 1.0f) continue;
                    Vec3 q = cross(s, e1);
                    float v = f * dot(d, q);
                    if (v < 0.0f || u + v > 1.0f) continue;
                    float t = f * dot(e2, q);
                    if (t > 1e-6f && t < best.t) {
                        best.hit = true;
                        best.t = t;
                        best.u = u;
                        best.v = v;
                        best.tri_idx = tr.orig_idx;
                        best.normal = normalize(cross(e1, e2));
                    }
                }
            } else {
                uint32_t c1 = nd.left_first, c2 = nd.left_first + 1;
                float d1 = intersect_aabb(nodes[c1].bounds, o, d, inv_d, best.t);
                float d2 = intersect_aabb(nodes[c2].bounds, o, d, inv_d, best.t);
                if (d1 > d2) { std::swap(d1, d2); std::swap(c1, c2); }
                if (d2 < 1e29f && sp < 64) stack[sp++] = c2;
                if (d1 < 1e29f && sp < 64) stack[sp++] = c1;
            }
        }
        return best;
    }
};

static void loop_subdivide_once(std::vector<Vec3>& verts, std::vector<uint32_t>& indices) {
    uint32_t n_old = static_cast<uint32_t>(verts.size());
    size_t n_tris = indices.size() / 3;
    if (n_old < 3 || n_tris == 0) return;

    struct EdgeInfo {
        uint32_t opp[2] = {0, 0};
        int count = 0;
        uint32_t mid_idx = 0;
    };
    auto edge_key = [](uint32_t a, uint32_t b) noexcept -> uint64_t {
        if (a > b) std::swap(a, b);
        return (uint64_t(a) << 32) | uint64_t(b);
    };

    std::unordered_map<uint64_t, EdgeInfo> edges;
    edges.reserve(n_tris * 3);
    std::vector<std::vector<uint32_t>> adj(n_old);

    for (size_t t = 0; t < n_tris; ++t) {
        uint32_t v[3] = {indices[3 * t], indices[3 * t + 1], indices[3 * t + 2]};
        for (int k = 0; k < 3; ++k) {
            uint32_t a = v[k], b = v[(k + 1) % 3], c = v[(k + 2) % 3];
            auto& ei = edges[edge_key(a, b)];
            if (ei.count < 2) ei.opp[ei.count] = c;
            ei.count++;
            adj[a].push_back(b);
            adj[b].push_back(a);
        }
    }

    std::vector<std::vector<uint32_t>> bnd_adj(n_old);
    for (const auto& kv : edges) {
        if (kv.second.count == 1) {
            uint32_t a = static_cast<uint32_t>(kv.first >> 32);
            uint32_t b = static_cast<uint32_t>(kv.first & 0xFFFFFFFFu);
            bnd_adj[a].push_back(b);
            bnd_adj[b].push_back(a);
        }
    }

    std::vector<Vec3> new_verts(n_old);
    for (uint32_t i = 0; i < n_old; ++i) {
        auto& nb = adj[i];
        std::sort(nb.begin(), nb.end());
        nb.erase(std::unique(nb.begin(), nb.end()), nb.end());
        if (bnd_adj[i].size() == 2) {
            new_verts[i] = verts[i] * 0.75f + (verts[bnd_adj[i][0]] + verts[bnd_adj[i][1]]) * 0.125f;
        } else if (!nb.empty()) {
            int n = static_cast<int>(nb.size());
            float beta = (n == 3) ? (3.0f / 16.0f) : (3.0f / (8.0f * n));
            Vec3 sum{0, 0, 0};
            for (uint32_t j : nb) sum += verts[j];
            new_verts[i] = verts[i] * (1.0f - n * beta) + sum * beta;
        } else {
            new_verts[i] = verts[i];
        }
    }

    for (auto& kv : edges) {
        uint32_t a = static_cast<uint32_t>(kv.first >> 32);
        uint32_t b = static_cast<uint32_t>(kv.first & 0xFFFFFFFFu);
        Vec3 pos;
        if (kv.second.count == 2) {
            pos = (verts[a] + verts[b]) * 0.375f + (verts[kv.second.opp[0]] + verts[kv.second.opp[1]]) * 0.125f;
        } else {
            pos = (verts[a] + verts[b]) * 0.5f;
        }
        kv.second.mid_idx = static_cast<uint32_t>(new_verts.size());
        new_verts.push_back(pos);
    }

    std::vector<uint32_t> new_indices;
    new_indices.reserve(n_tris * 12);
    for (size_t t = 0; t < n_tris; ++t) {
        uint32_t v0 = indices[3 * t], v1 = indices[3 * t + 1], v2 = indices[3 * t + 2];
        uint32_t m01 = edges[edge_key(v0, v1)].mid_idx;
        uint32_t m12 = edges[edge_key(v1, v2)].mid_idx;
        uint32_t m20 = edges[edge_key(v2, v0)].mid_idx;
        new_indices.insert(new_indices.end(), {v0, m01, m20,  v1, m12, m01,  v2, m20, m12,  m01, m12, m20});
    }
    verts = std::move(new_verts);
    indices = std::move(new_indices);
}

}

void mod_pbr_scene_create(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    int w = std::clamp(param_int(p, 0, 512), 1, 4096);
    int h = std::clamp(param_int(p, 1, 512), 1, 4096);
    if (!validate_image_dims(w, h)) { p->set_error("gfxlib: invalid PBR scene dimensions"); return; }
    auto sc = std::make_shared<PBRSceneResource>();
    sc->width = w; sc->height = h;
    if (p->get_param_num() >= 5) {
        sc->bg_color = {
            static_cast<float>(safe_clamp(param_dbl(p, 2, 0.02), 0.0, 10.0, 0.02)),
            static_cast<float>(safe_clamp(param_dbl(p, 3, 0.025), 0.0, 10.0, 0.025)),
            static_cast<float>(safe_clamp(param_dbl(p, 4, 0.035), 0.0, 10.0, 0.035))
        };
    }
    if (p->get_param_num() >= 6) {
        sc->bg_alpha = static_cast<float>(safe_clamp(param_dbl(p, 5, 0.0), 0.0, 1.0, 0.0));
    }
    auto hnd = g_handles.insert(HandleKind::PBRScene, sc);
    p->push_result_double(hnd.to_double());
    AU2_ABI_END(p)
}

static inline float dbl_to_f32(double v, float def = 0.0f) noexcept {
    return static_cast<float>(safe_clamp(v, -1e15, 1e15, static_cast<double>(def)));
}

void mod_pbr_set_camera(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto sc = g_handles.get<PBRSceneResource>(param_dbl(p, 0, -1.0), HandleKind::PBRScene);
    if (!sc) { p->set_error("gfxlib: invalid PBR scene handle"); return; }
    std::lock_guard<std::mutex> lk(sc->mtx);
    sc->cam_pos = {dbl_to_f32(param_dbl(p, 1, 0.0), 0.0f),
                   dbl_to_f32(param_dbl(p, 2, 1.5), 1.5f),
                   dbl_to_f32(param_dbl(p, 3, 4.0), 4.0f)};
    sc->cam_target = {dbl_to_f32(param_dbl(p, 4, 0.0), 0.0f),
                      dbl_to_f32(param_dbl(p, 5, 0.0), 0.0f),
                      dbl_to_f32(param_dbl(p, 6, 0.0), 0.0f)};
    sc->fov_deg = static_cast<float>(safe_clamp(param_dbl(p, 7, 45.0), 5.0, 160.0, 45.0));
    sc->z_near  = static_cast<float>(safe_clamp(param_dbl(p, 8, 0.1), 1e-3, 100.0, 0.1));
    double min_far = static_cast<double>(sc->z_near) + 0.01;
    sc->z_far   = static_cast<float>(safe_clamp(param_dbl(p, 9, 100.0), min_far, 1e5, std::max(100.0, min_far)));
    p->push_result_boolean(true);
    AU2_ABI_END(p)
}

void mod_pbr_add_light(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto sc = g_handles.get<PBRSceneResource>(param_dbl(p, 0, -1.0), HandleKind::PBRScene);
    if (!sc) { p->set_error("gfxlib: invalid PBR scene handle"); return; }
    std::lock_guard<std::mutex> lk(sc->mtx);
    if (sc->lights.size() >= 16) { p->set_error("gfxlib: max 16 PBR lights"); return; }
    PBRLight l;
    l.kind = std::clamp(param_int(p, 1, 0), 0, 2);
    l.pos_dir = {dbl_to_f32(param_dbl(p, 2, 1.0), 1.0f),
                 dbl_to_f32(param_dbl(p, 3, 2.0), 2.0f),
                 dbl_to_f32(param_dbl(p, 4, 2.0), 2.0f)};
    l.color = {static_cast<float>(safe_clamp(param_dbl(p, 5, 3.0), 0.0, 1e6, 3.0)),
               static_cast<float>(safe_clamp(param_dbl(p, 6, 3.0), 0.0, 1e6, 3.0)),
               static_cast<float>(safe_clamp(param_dbl(p, 7, 3.0), 0.0, 1e6, 3.0))};
    l.radius = static_cast<float>(safe_clamp(param_dbl(p, 8, 10.0), 0.1, 1000.0, 10.0));
    l.cast_shadow = param_bool(p, 9, true);
    if (l.kind == 2) {
        if (p->get_param_num() >= 13) {
            Vec3 sd{dbl_to_f32(param_dbl(p, 10, 0.0), 0.0f),
                    dbl_to_f32(param_dbl(p, 11, -1.0), -1.0f),
                    dbl_to_f32(param_dbl(p, 12, 0.0), 0.0f)};
            l.spot_dir = (length(sd) > 1e-6f) ? normalize(sd) : Vec3{0.0f, -1.0f, 0.0f};
        } else {
            Vec3 to_origin{-l.pos_dir.x, -l.pos_dir.y, -l.pos_dir.z};
            l.spot_dir = (length(to_origin) > 1e-6f) ? normalize(to_origin) : Vec3{0.0f, -1.0f, 0.0f};
        }
        float inner_deg = static_cast<float>(safe_clamp(param_dbl(p, 13, 25.0), 0.5, 89.0, 25.0));
        float outer_deg = static_cast<float>(safe_clamp(param_dbl(p, 14, 45.0), inner_deg + 0.1, 89.5, 45.0));
        l.spot_cos_inner = std::cos(inner_deg * (PI_F / 180.0f));
        l.spot_cos_outer = std::cos(outer_deg * (PI_F / 180.0f));
    }
    sc->lights.push_back(l);
    p->push_result_int(static_cast<int>(sc->lights.size()) - 1);
    AU2_ABI_END(p)
}

void mod_pbr_set_ibl_sh(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto sc = g_handles.get<PBRSceneResource>(param_dbl(p, 0, -1.0), HandleKind::PBRScene);
    if (!sc) { p->set_error("gfxlib: invalid PBR scene handle"); return; }
    std::lock_guard<std::mutex> lk(sc->mtx);
    auto coeffs = param_array_doubles(p, 1, 27);
    if (coeffs.size() < 27) { p->set_error("gfxlib: pbr_set_ibl_sh requires 27 floats (9 RGB)"); return; }
    for (int i = 0; i < 9; ++i) {
        sc->sh_ibl[i] = {dbl_to_f32(coeffs[3 * i]),
                         dbl_to_f32(coeffs[3 * i + 1]),
                         dbl_to_f32(coeffs[3 * i + 2])};
    }
    p->push_result_boolean(true);
    AU2_ABI_END(p)
}

void mod_pbr_bake_sh_from_env(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto* data = static_cast<const PIXEL_RGBA*>(p->get_param_data(0));
    int w = param_int(p, 1, 0), h = param_int(p, 2, 0);
    if (!validate_image_ptr_dims(data, w, h)) { p->set_error("gfxlib: invalid env image"); return; }
    double sh[27] = {};
    double wsum = 0.0;
    for (int y = 0; y < h; ++y) {
        double theta = (y + 0.5) * PI_D / h;
        double st = std::sin(theta), ct = std::cos(theta);
        double domega = (TAU_D / w) * (PI_D / h) * st;
        for (int x = 0; x < w; ++x) {
            double phi = (x + 0.5) * TAU_D / w;
            double nx = st * std::cos(phi), ny = ct, nz = st * std::sin(phi);
            const PIXEL_RGBA& px = data[static_cast<size_t>(y) * w + x];
            double r = srgb_to_linear_f(px.r / 255.0f);
            double g = srgb_to_linear_f(px.g / 255.0f);
            double b = srgb_to_linear_f(px.b / 255.0f);
            double Y[9] = {
                0.282095,
                0.488603 * ny,
                0.488603 * nz,
                0.488603 * nx,
                1.092548 * nx * ny,
                1.092548 * ny * nz,
                0.315392 * (3.0 * nz * nz - 1.0),
                1.092548 * nx * nz,
                0.546274 * (nx * nx - ny * ny)
            };
            for (int k = 0; k < 9; ++k) {
                double wt = Y[k] * domega;
                sh[3 * k + 0] += r * wt;
                sh[3 * k + 1] += g * wt;
                sh[3 * k + 2] += b * wt;
            }
            wsum += domega;
        }
    }
    if (wsum > 1e-9) {
        double norm = (4.0 * PI_D) / wsum;
        for (double& v : sh) v *= norm;
    }
    p->push_result_array_double(sh, 27);
    AU2_ABI_END(p)
}

void mod_pbr_add_primitive(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto sc = g_handles.get<PBRSceneResource>(param_dbl(p, 0, -1.0), HandleKind::PBRScene);
    if (!sc) { p->set_error("gfxlib: invalid PBR scene handle"); return; }
    std::lock_guard<std::mutex> lk(sc->mtx);
    std::string kind = param_str(p, 1, "sphere");
    float p0 = static_cast<float>(safe_clamp(param_dbl(p, 2, 1.0), 0.01, 100.0, 1.0));
    float p1 = static_cast<float>(safe_clamp(param_dbl(p, 3, 0.35), 0.01, 100.0, 0.35));
    int segs = param_int(p, 4, 24);
    int rings = param_int(p, 5, 16);
    float tx = dbl_to_f32(param_dbl(p, 6, 0.0));
    float ty = dbl_to_f32(param_dbl(p, 7, 0.0));
    float tz = dbl_to_f32(param_dbl(p, 8, 0.0));

    Mesh3D m;
    if (kind == "cube") m = make_cube_mesh(p0);
    else if (kind == "torus") m = make_torus_mesh(p0, p1, segs, rings);
    else if (kind == "plane") m = make_plane_mesh(p0, segs);
    else m = make_sphere_mesh(p0, segs, rings);

    m.model.m[12] = tx; m.model.m[13] = ty; m.model.m[14] = tz;
    sc->meshes.push_back(std::move(m));
    p->push_result_int(static_cast<int>(sc->meshes.size()) - 1);
    AU2_ABI_END(p)
}

void mod_pbr_add_mesh(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto sc = g_handles.get<PBRSceneResource>(param_dbl(p, 0, -1.0), HandleKind::PBRScene);
    if (!sc) { p->set_error("gfxlib: invalid PBR scene handle"); return; }
    std::lock_guard<std::mutex> lk(sc->mtx);
    auto v_arr = param_array_doubles(p, 1, 1500000);
    auto i_arr = param_array_ints(p, 2, 1500000);
    if (v_arr.size() < 9 || v_arr.size() % 3 != 0 || i_arr.size() < 3 || i_arr.size() % 3 != 0) {
        p->set_error("gfxlib: invalid vertex/index arrays for pbr_add_mesh"); return;
    }
    Mesh3D m;
    size_t nv = v_arr.size() / 3;
    m.verts.resize(nv);
    for (size_t i = 0; i < nv; ++i) {
        m.verts[i].pos = {dbl_to_f32(v_arr[3 * i]), dbl_to_f32(v_arr[3 * i + 1]), dbl_to_f32(v_arr[3 * i + 2])};
    }
    m.indices.reserve(i_arr.size());
    for (int id : i_arr) {
        if (id < 0 || static_cast<size_t>(id) >= nv) { p->set_error("gfxlib: mesh index out of range"); return; }
        m.indices.push_back(static_cast<uint32_t>(id));
    }
    compute_mesh_normals(m);
    sc->meshes.push_back(std::move(m));
    p->push_result_int(static_cast<int>(sc->meshes.size()) - 1);
    AU2_ABI_END(p)
}

void mod_pbr_load_obj(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto sc = g_handles.get<PBRSceneResource>(param_dbl(p, 0, -1.0), HandleKind::PBRScene);
    if (!sc) { p->set_error("gfxlib: invalid PBR scene handle"); return; }
    std::lock_guard<std::mutex> lk(sc->mtx);
    const char* src = param_str(p, 1, "");
    bool is_text = param_bool(p, 2, false);
    std::string text;
    if (is_text) {
        text = src;
    } else {
        if (!read_file_utf8_path(src, text)) { p->set_error("gfxlib: failed to open OBJ file"); return; }
    }
    std::vector<Vec3> pos_list, norm_list;
    std::vector<Vec2> uv_list;
    Mesh3D m;
    std::istringstream iss(text);
    std::string line;
    bool any_face_norm = false;
    bool all_face_norm = true;
    auto resolve_obj_idx = [](int raw, size_t list_len) noexcept -> int64_t {
        if (raw > 0) return static_cast<int64_t>(raw);
        if (raw < 0) return static_cast<int64_t>(list_len) + 1LL + static_cast<int64_t>(raw);
        return 0;
    };
    while (std::getline(iss, line)) {
        if (line.size() < 2 || line[0] == '#') continue;
        std::istringstream ls(line);
        std::string tok; ls >> tok;
        if (tok == "v") {
            float x = 0, y = 0, z = 0; ls >> x >> y >> z;
            pos_list.push_back({safe_finite_f(x), safe_finite_f(y), safe_finite_f(z)});
        } else if (tok == "vn") {
            float x = 0, y = 1, z = 0; ls >> x >> y >> z;
            norm_list.push_back(normalize({safe_finite_f(x), safe_finite_f(y), safe_finite_f(z)}));
        } else if (tok == "vt") {
            float u = 0, v = 0; ls >> u >> v;
            uv_list.push_back({safe_finite_f(u), safe_finite_f(v)});
        } else if (tok == "f") {
            std::vector<uint32_t> face_verts;
            std::string fv;
            while (ls >> fv) {
                int vi_raw = 0, vti_raw = 0, vni_raw = 0;
                if (sscanf_s(fv.c_str(), "%d/%d/%d", &vi_raw, &vti_raw, &vni_raw) == 3) {
                    // v/vt/vn
                } else if (sscanf_s(fv.c_str(), "%d//%d", &vi_raw, &vni_raw) == 2) {
                    vti_raw = 0;
                } else if (sscanf_s(fv.c_str(), "%d/%d", &vi_raw, &vti_raw) == 2) {
                    vni_raw = 0;
                } else if (sscanf_s(fv.c_str(), "%d", &vi_raw) == 1) {
                    vti_raw = 0; vni_raw = 0;
                } else {
                    continue;
                }
                int64_t vi  = resolve_obj_idx(vi_raw,  pos_list.size());
                int64_t vti = resolve_obj_idx(vti_raw, uv_list.size());
                int64_t vni = resolve_obj_idx(vni_raw, norm_list.size());
                if (vi <= 0 || static_cast<size_t>(vi) > pos_list.size()) continue;
                Vertex3D vt;
                vt.pos = pos_list[static_cast<size_t>(vi - 1)];
                if (vni > 0 && static_cast<size_t>(vni) <= norm_list.size()) {
                    vt.norm = norm_list[static_cast<size_t>(vni - 1)];
                    any_face_norm = true;
                } else {
                    all_face_norm = false;
                }
                if (vti > 0 && static_cast<size_t>(vti) <= uv_list.size()) {
                    vt.u = uv_list[static_cast<size_t>(vti - 1)].x;
                    vt.v = uv_list[static_cast<size_t>(vti - 1)].y;
                }
                face_verts.push_back(static_cast<uint32_t>(m.verts.size()));
                m.verts.push_back(vt);
            }
            for (size_t k = 1; k + 1 < face_verts.size(); ++k) {
                m.indices.push_back(face_verts[0]);
                m.indices.push_back(face_verts[k]);
                m.indices.push_back(face_verts[k + 1]);
            }
        }
    }
    if (!any_face_norm || !all_face_norm) compute_mesh_normals(m);
    else {
        for (auto& v : m.verts) {
            Vec3 up = (std::fabs(v.norm.y) < 0.9f) ? Vec3{0, 1, 0} : Vec3{1, 0, 0};
            v.tan = normalize(cross(up, v.norm));
        }
    }
    sc->meshes.push_back(std::move(m));
    p->push_result_int(static_cast<int>(sc->meshes.size()) - 1);
    AU2_ABI_END(p)
}

void mod_pbr_set_material(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto sc = g_handles.get<PBRSceneResource>(param_dbl(p, 0, -1.0), HandleKind::PBRScene);
    if (!sc) { p->set_error("gfxlib: invalid PBR scene handle"); return; }
    std::lock_guard<std::mutex> lk(sc->mtx);
    int mi = param_int(p, 1, 0);
    if (mi < 0 || static_cast<size_t>(mi) >= sc->meshes.size()) { p->set_error("gfxlib: mesh index out of bounds"); return; }
    PBRMaterial& m = sc->meshes[mi].mat;
    m.base_color = {static_cast<float>(safe_clamp(param_dbl(p, 2, 0.8), 0.0, 10.0, 0.8)),
                    static_cast<float>(safe_clamp(param_dbl(p, 3, 0.8), 0.0, 10.0, 0.8)),
                    static_cast<float>(safe_clamp(param_dbl(p, 4, 0.8), 0.0, 10.0, 0.8))};
    m.metallic   = static_cast<float>(safe_clamp(param_dbl(p, 5, 0.0), 0.0, 1.0, 0.0));
    m.roughness  = static_cast<float>(safe_clamp(param_dbl(p, 6, 0.4), 0.045, 1.0, 0.4));
    m.anisotropy = static_cast<float>(safe_clamp(param_dbl(p, 7, 0.0), -0.95, 0.95, 0.0));
    m.clearcoat  = static_cast<float>(safe_clamp(param_dbl(p, 8, 0.0), 0.0, 1.0, 0.0));
    m.sheen_color = {static_cast<float>(safe_clamp(param_dbl(p, 9, 0.0), 0.0, 1.0, 0.0)),
                     static_cast<float>(safe_clamp(param_dbl(p, 9, 0.0), 0.0, 1.0, 0.0)),
                     static_cast<float>(safe_clamp(param_dbl(p, 9, 0.0), 0.0, 1.0, 0.0))};
    m.iridescence = static_cast<float>(safe_clamp(param_dbl(p, 10, 0.0), 0.0, 1.0, 0.0));
    m.film_thickness_nm = static_cast<float>(safe_clamp(param_dbl(p, 11, 400.0), 50.0, 1500.0, 400.0));
    m.normal_bump_strength = static_cast<float>(safe_clamp(param_dbl(p, 12, 0.0), 0.0, 5.0, 0.0));
    p->push_result_boolean(true);
    AU2_ABI_END(p)
}

void mod_pbr_skin_dq(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto verts = param_array_doubles(p, 0, 1500000);
    auto bidx  = param_array_ints(p, 1, 2000000);
    auto bwts  = param_array_doubles(p, 2, 2000000);
    auto bdqs  = param_array_doubles(p, 3, 65536);
    if (verts.empty() || verts.size() % 3 != 0 || bdqs.size() < 8 || bdqs.size() % 8 != 0) {
        p->set_error("gfxlib: invalid pbr_skin_dq input arrays"); return;
    }
    size_t nv = verts.size() / 3;
    size_t nb = bdqs.size() / 8;
    if (bidx.size() < nv * 4 || bwts.size() < nv * 4) {
        p->set_error("gfxlib: bone index/weight array length mismatch"); return;
    }
    std::vector<DualQuat> bones(nb);
    for (size_t b = 0; b < nb; ++b) {
        bones[b].r = {dbl_to_f32(bdqs[8 * b + 0]), dbl_to_f32(bdqs[8 * b + 1]),
                      dbl_to_f32(bdqs[8 * b + 2]), dbl_to_f32(bdqs[8 * b + 3])};
        bones[b].d = {dbl_to_f32(bdqs[8 * b + 4]), dbl_to_f32(bdqs[8 * b + 5]),
                      dbl_to_f32(bdqs[8 * b + 6]), dbl_to_f32(bdqs[8 * b + 7])};
        bones[b] = bones[b].normalized();
    }
    std::vector<double> out(verts.size());
    for (size_t i = 0; i < nv; ++i) {
        DualQuat blend{{0,0,0,0}, {0,0,0,0}};
        Quat ref{0, 0, 0, 1};
        bool has_ref = false;
        for (int k = 0; k < 4; ++k) {
            float w = dbl_to_f32(bwts[4 * i + k]);
            if (w <= 1e-6f) continue;
            int bi = bidx[4 * i + k];
            if (bi < 0 || static_cast<size_t>(bi) >= nb) continue;
            const DualQuat& dq = bones[bi];
            if (!has_ref) { ref = dq.r; has_ref = true; }
            float sign = ((dq.r.x * ref.x + dq.r.y * ref.y + dq.r.z * ref.z + dq.r.w * ref.w) < 0.0f) ? -1.0f : 1.0f;
            float sw = w * sign;
            blend.r.x += dq.r.x * sw; blend.r.y += dq.r.y * sw; blend.r.z += dq.r.z * sw; blend.r.w += dq.r.w * sw;
            blend.d.x += dq.d.x * sw; blend.d.y += dq.d.y * sw; blend.d.z += dq.d.z * sw; blend.d.w += dq.d.w * sw;
        }
        Vec3 vp{dbl_to_f32(verts[3 * i]), dbl_to_f32(verts[3 * i + 1]), dbl_to_f32(verts[3 * i + 2])};
        Vec3 tp = has_ref ? blend.normalized().transform_point(vp) : vp;
        out[3 * i + 0] = tp.x;
        out[3 * i + 1] = tp.y;
        out[3 * i + 2] = tp.z;
    }
    p->push_result_array_double(out.data(), static_cast<int>(out.size()));
    AU2_ABI_END(p)
}

void mod_pbr_render(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto sc = g_handles.get<PBRSceneResource>(param_dbl(p, 0, -1.0), HandleKind::PBRScene);
    if (!sc) { p->set_error("gfxlib: invalid PBR scene handle"); return; }
    std::lock_guard<std::mutex> lk(sc->mtx);
    auto* dst = static_cast<PIXEL_RGBA*>(p->get_param_data(1));
    int w = param_int(p, 2, sc->width);
    int h = param_int(p, 3, sc->height);
    if (!validate_image_ptr_dims(dst, w, h)) { p->set_error("gfxlib: invalid render buffer/dimensions"); return; }
    int tonemap = std::clamp(param_int(p, 4, 0), 0, 3); // 0=AgX, 1=PBR Neutral, 2=ACES, 3=sRGB
    float exposure = static_cast<float>(safe_clamp(param_dbl(p, 5, 0.0), -16.0, 16.0, 0.0));
    float punchy   = static_cast<float>(safe_clamp(param_dbl(p, 6, 0.0), 0.0, 1.0, 0.0));
    float bg_a_ovr = (p->get_param_num() >= 8) ? static_cast<float>(safe_clamp(param_dbl(p, 7, 0.0), 0.0, 1.0, 0.0)) : -1.0f;
    sc->render(dst, w, h, tonemap, exposure, punchy, bg_a_ovr);
    p->push_result_boolean(true);
    AU2_ABI_END(p)
}

void mod_geom_earcut(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto pts = param_array_doubles(p, 0, 200000);
    if (pts.size() < 6 || pts.size() % 2 != 0) { p->set_error("gfxlib: earcut requires >=3 2D points"); return; }
    auto tris = earcut_triangulate_2d(pts, {});
    p->push_result_array_int(tris.data(), static_cast<int>(tris.size()));
    AU2_ABI_END(p)
}

void mod_geom_extrude_bevel(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto poly = param_array_doubles(p, 0, 100000);
    float depth = static_cast<float>(safe_clamp(param_dbl(p, 1, 0.5), 0.001, 1000.0, 0.5));
    float bevel = static_cast<float>(safe_clamp(param_dbl(p, 2, 0.05), 0.0, depth * 0.45, 0.05));
    if (poly.size() < 6 || poly.size() % 2 != 0) { p->set_error("gfxlib: extrude requires >=3 2D points"); return; }

    size_t n = poly.size() / 2;
    auto cap_tris = earcut_triangulate_2d(poly, {});
    std::vector<double> inset(poly.size());
    double cx = 0, cy = 0;
    for (size_t i = 0; i < n; ++i) { cx += poly[2 * i]; cy += poly[2 * i + 1]; }
    cx /= n; cy /= n;
    for (size_t i = 0; i < n; ++i) {
        double dx = cx - poly[2 * i], dy = cy - poly[2 * i + 1];
        double l = std::sqrt(dx * dx + dy * dy);
        double s = (l > 1e-6) ? std::min<double>(bevel, l * 0.4) / l : 0.0;
        inset[2 * i] = poly[2 * i] + dx * s;
        inset[2 * i + 1] = poly[2 * i + 1] + dy * s;
    }

    float hz = depth * 0.5f;
    float zs[4] = {hz, hz - bevel, -hz + bevel, -hz};
    std::vector<double> verts;
    verts.reserve(n * 4 * 3);
    for (int r = 0; r < 4; ++r) {
        const auto& src = (r == 0 || r == 3) ? inset : poly;
        for (size_t i = 0; i < n; ++i) {
            verts.push_back(src[2 * i]);
            verts.push_back(src[2 * i + 1]);
            verts.push_back(zs[r]);
        }
    }
    std::vector<int> idx;
    for (size_t i = 0; i + 2 < cap_tris.size(); i += 3) {
        idx.push_back(cap_tris[i]); idx.push_back(cap_tris[i + 1]); idx.push_back(cap_tris[i + 2]);
        int base = static_cast<int>(3 * n);
        idx.push_back(base + cap_tris[i]); idx.push_back(base + cap_tris[i + 2]); idx.push_back(base + cap_tris[i + 1]);
    }
    double area2 = 0.0;
    for (size_t i = 0; i < n; ++i) {
        size_t j = (i + 1) % n;
        area2 += poly[2 * i] * poly[2 * j + 1] - poly[2 * j] * poly[2 * i + 1];
    }
    const bool is_cw = (area2 < 0.0);
    for (int r = 0; r < 3; ++r) {
        int b0 = r * static_cast<int>(n);
        int b1 = (r + 1) * static_cast<int>(n);
        for (size_t i = 0; i < n; ++i) {
            int j = static_cast<int>((i + 1) % n);
            int ii = static_cast<int>(i);
            if (!is_cw) {
                idx.push_back(b0 + ii); idx.push_back(b1 + ii); idx.push_back(b0 + j);
                idx.push_back(b0 + j);  idx.push_back(b1 + ii); idx.push_back(b1 + j);
            } else {
                idx.push_back(b0 + ii); idx.push_back(b0 + j);  idx.push_back(b1 + ii);
                idx.push_back(b0 + j);  idx.push_back(b1 + j);  idx.push_back(b1 + ii);
            }
        }
    }
    p->push_result_array_double(verts.data(), static_cast<int>(verts.size()));
    p->push_result_array_int(idx.data(), static_cast<int>(idx.size()));
    AU2_ABI_END(p)
}

void mod_geom_subdivide_loop(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto v_arr = param_array_doubles(p, 0, 600000);
    auto i_arr = param_array_ints(p, 1, 600000);
    int levels = std::clamp(param_int(p, 2, 1), 1, 4);
    if (v_arr.size() < 9 || v_arr.size() % 3 != 0 || i_arr.size() < 3 || i_arr.size() % 3 != 0) {
        p->set_error("gfxlib: invalid mesh for Loop subdivision"); return;
    }
    std::vector<Vec3> verts(v_arr.size() / 3);
    for (size_t i = 0; i < verts.size(); ++i) {
        verts[i] = {dbl_to_f32(v_arr[3 * i]), dbl_to_f32(v_arr[3 * i + 1]), dbl_to_f32(v_arr[3 * i + 2])};
    }
    std::vector<uint32_t> indices(i_arr.size());
    for (size_t i = 0; i < i_arr.size(); ++i) {
        if (i_arr[i] < 0 || static_cast<size_t>(i_arr[i]) >= verts.size()) { p->set_error("gfxlib: index OOB"); return; }
        indices[i] = static_cast<uint32_t>(i_arr[i]);
    }
    for (int l = 0; l < levels; ++l) {
        if (indices.size() > 600000) break;
        loop_subdivide_once(verts, indices);
    }
    std::vector<double> ov(verts.size() * 3);
    for (size_t i = 0; i < verts.size(); ++i) {
        ov[3 * i] = verts[i].x; ov[3 * i + 1] = verts[i].y; ov[3 * i + 2] = verts[i].z;
    }
    std::vector<int> oi(indices.begin(), indices.end());
    p->push_result_array_double(ov.data(), static_cast<int>(ov.size()));
    p->push_result_array_int(oi.data(), static_cast<int>(oi.size()));
    AU2_ABI_END(p)
}

void mod_geom_marching_squares(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto field = param_array_doubles(p, 0, 1000000);
    int w = param_int(p, 1, 0), h = param_int(p, 2, 0);
    double iso = param_dbl(p, 3, 0.5);
    if (w < 2 || h < 2 || static_cast<size_t>(w) * h > field.size()) {
        p->set_error("gfxlib: invalid field dimensions for marching squares"); return;
    }
    std::vector<double> segs;
    auto interp = [&](double v0, double v1) noexcept {
        double d = v1 - v0;
        return (std::fabs(d) > 1e-12) ? std::clamp((iso - v0) / d, 0.0, 1.0) : 0.5;
    };
    for (int y = 0; y < h - 1; ++y) {
        for (int x = 0; x < w - 1; ++x) {
            double v0 = field[static_cast<size_t>(y) * w + x];
            double v1 = field[static_cast<size_t>(y) * w + (x + 1)];
            double v2 = field[static_cast<size_t>(y + 1) * w + (x + 1)];
            double v3 = field[static_cast<size_t>(y + 1) * w + x];
            int mask = (v0 >= iso ? 1 : 0) | (v1 >= iso ? 2 : 0) | (v2 >= iso ? 4 : 0) | (v3 >= iso ? 8 : 0);
            if (mask == 0 || mask == 15) continue;
            double ex[4] = {x + interp(v0, v1), double(x + 1), x + interp(v3, v2), double(x)};
            double ey[4] = {double(y), y + interp(v1, v2), double(y + 1), y + interp(v0, v3)};
            auto emit = [&](int a, int b) {
                segs.push_back(ex[a]); segs.push_back(ey[a]);
                segs.push_back(ex[b]); segs.push_back(ey[b]);
            };
            double center = 0.25 * (v0 + v1 + v2 + v3);
            switch (mask) {
                case 1: case 14: emit(3, 0); break;
                case 2: case 13: emit(0, 1); break;
                case 3: case 12: emit(3, 1); break;
                case 4: case 11: emit(1, 2); break;
                case 5: if (center >= iso) { emit(3, 2); emit(0, 1); } else { emit(3, 0); emit(1, 2); } break;
                case 6: case 9:  emit(0, 2); break;
                case 7: case 8:  emit(3, 2); break;
                case 10: if (center >= iso) { emit(3, 0); emit(1, 2); } else { emit(3, 2); emit(0, 1); } break;
            }
        }
    }
    p->push_result_array_double(segs.data(), static_cast<int>(segs.size()));
    AU2_ABI_END(p)
}

void mod_geom_poisson_disk(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    double w = safe_clamp(param_dbl(p, 0, 100.0), 1.0, 16384.0, 100.0);
    double h = safe_clamp(param_dbl(p, 1, 100.0), 1.0, 16384.0, 100.0);
    double r = safe_clamp(param_dbl(p, 2, 10.0), 0.5, 4096.0, 10.0);
    uint64_t rng = splitmix64(static_cast<uint64_t>(param_int(p, 3, 42)) + 1ULL);
    int max_pts = std::clamp(param_int(p, 4, 20000), 1, 100000);

    double cell = r / std::sqrt(2.0);
    int gw = std::max(1, static_cast<int>(std::ceil(w / cell)));
    int gh = std::max(1, static_cast<int>(std::ceil(h / cell)));
    if (uint64_t(gw) * gh > 4000000ULL) { p->set_error("gfxlib: poisson grid too large"); return; }
    std::vector<int> grid(static_cast<size_t>(gw) * gh, -1);
    std::vector<double> pts;
    std::vector<int> active;
    auto rand01 = [&]() noexcept { return (pcg32_next(rng) >> 8) * (1.0 / 16777216.0); };

    double x0 = rand01() * w, y0 = rand01() * h;
    pts.push_back(x0); pts.push_back(y0);
    active.push_back(0);
    grid[static_cast<size_t>(std::min(gh - 1, int(y0 / cell))) * gw + std::min(gw - 1, int(x0 / cell))] = 0;

    while (!active.empty() && static_cast<int>(pts.size() / 2) < max_pts) {
        size_t ai = pcg32_next(rng) % active.size();
        int pid = active[ai];
        double px = pts[2 * pid], py = pts[2 * pid + 1];
        bool found = false;
        for (int k = 0; k < 30; ++k) {
            double ang = rand01() * TAU_D;
            double rad = r * (1.0 + rand01());
            double nx = px + rad * std::cos(ang), ny = py + rad * std::sin(ang);
            if (nx < 0.0 || ny < 0.0 || nx >= w || ny >= h) continue;
            int gx = std::clamp(static_cast<int>(nx / cell), 0, gw - 1);
            int gy = std::clamp(static_cast<int>(ny / cell), 0, gh - 1);
            bool ok = true;
            for (int dy = -2; dy <= 2 && ok; ++dy) {
                int cy = gy + dy; if (cy < 0 || cy >= gh) continue;
                for (int dx = -2; dx <= 2; ++dx) {
                    int cx = gx + dx; if (cx < 0 || cx >= gw) continue;
                    int nid = grid[static_cast<size_t>(cy) * gw + cx];
                    if (nid >= 0) {
                        double ddx = pts[2 * nid] - nx, ddy = pts[2 * nid + 1] - ny;
                        if (ddx * ddx + ddy * ddy < r * r) { ok = false; break; }
                    }
                }
            }
            if (ok) {
                int nid = static_cast<int>(pts.size() / 2);
                pts.push_back(nx); pts.push_back(ny);
                active.push_back(nid);
                grid[static_cast<size_t>(gy) * gw + gx] = nid;
                found = true;
                break;
            }
        }
        if (!found) {
            active[ai] = active.back();
            active.pop_back();
        }
    }
    p->push_result_array_double(pts.data(), static_cast<int>(pts.size()));
    AU2_ABI_END(p)
}

void mod_geom_fibonacci_sphere(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    int n = std::clamp(param_int(p, 0, 128), 1, 200000);
    std::vector<double> out(static_cast<size_t>(n) * 3);
    constexpr double ga = 2.39996322972865332;
    for (int i = 0; i < n; ++i) {
        double z = 1.0 - (2.0 * i + 1.0) / n;
        double r = std::sqrt(std::max(0.0, 1.0 - z * z));
        double phi = ga * i;
        out[3 * i + 0] = r * std::cos(phi);
        out[3 * i + 1] = z;
        out[3 * i + 2] = r * std::sin(phi);
    }
    p->push_result_array_double(out.data(), static_cast<int>(out.size()));
    AU2_ABI_END(p)
}

void mod_bvh_build(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto v_arr = param_array_doubles(p, 0, 3000000);
    auto i_arr = param_array_ints(p, 1, 3000000);
    if (v_arr.size() < 9 || v_arr.size() % 3 != 0 || i_arr.size() < 3 || i_arr.size() % 3 != 0) {
        p->set_error("gfxlib: invalid BVH mesh inputs"); return;
    }
    std::vector<Vec3> verts(v_arr.size() / 3);
    for (size_t i = 0; i < verts.size(); ++i) {
        verts[i] = {dbl_to_f32(v_arr[3 * i]), dbl_to_f32(v_arr[3 * i + 1]), dbl_to_f32(v_arr[3 * i + 2])};
    }
    std::vector<uint32_t> indices(i_arr.size());
    for (size_t i = 0; i < i_arr.size(); ++i) {
        if (i_arr[i] < 0 || static_cast<size_t>(i_arr[i]) >= verts.size()) { p->set_error("gfxlib: BVH index OOB"); return; }
        indices[i] = static_cast<uint32_t>(i_arr[i]);
    }
    auto bvh = std::make_shared<BVHResource>();
    bvh->build(verts, indices);
    auto hnd = g_handles.insert(HandleKind::BVH, bvh);
    p->push_result_double(hnd.to_double());
    AU2_ABI_END(p)
}

void mod_bvh_raycast(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto bvh = g_handles.get<BVHResource>(param_dbl(p, 0, -1.0), HandleKind::BVH);
    if (!bvh) { p->set_error("gfxlib: invalid BVH handle"); return; }
    std::lock_guard<std::mutex> lk(bvh->mtx);
    Vec3 o{dbl_to_f32(param_dbl(p, 1, 0.0), 0.0f), dbl_to_f32(param_dbl(p, 2, 0.0), 0.0f), dbl_to_f32(param_dbl(p, 3, 0.0), 0.0f)};
    Vec3 d{dbl_to_f32(param_dbl(p, 4, 0.0), 0.0f), dbl_to_f32(param_dbl(p, 5, 0.0), 0.0f), dbl_to_f32(param_dbl(p, 6, -1.0), -1.0f)};
    float tmax = static_cast<float>(safe_clamp(param_dbl(p, 7, 1e6), 1e-4, 1e12, 1e6));
    auto h = bvh->raycast(o, d, tmax);
    p->push_result_boolean(h.hit);
    p->push_result_double(h.hit ? h.t : -1.0);
    p->push_result_int(h.hit ? static_cast<int>(h.tri_idx) : -1);
    p->push_result_double(h.u);
    p->push_result_double(h.v);
    p->push_result_double(h.normal.x);
    p->push_result_double(h.normal.y);
    p->push_result_double(h.normal.z);
    AU2_ABI_END(p)
}

}
