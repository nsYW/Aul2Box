#include "vector_tess.hpp"

#include <deque>

namespace textvec {

namespace {

void flatten_cubic_rec(Vec2 p0, Vec2 p1, Vec2 p2, Vec2 p3, float tol2, int depth, std::vector<Vec2>& out) {
    Vec2 d = p3 - p0;
    float d2 = len2_sq(d);
    float err2 = 0.0f;
    if (d2 > 1e-8f) {
        float inv_d2 = 1.0f / d2;
        float c1 = cross2(p1 - p0, d);
        float c2 = cross2(p2 - p0, d);
        err2 = (std::max)(c1 * c1, c2 * c2) * inv_d2;
    } else {
        err2 = (std::max)(len2_sq(p1 - p0), len2_sq(p2 - p0));
    }

    if (err2 <= tol2 || depth >= 10) {
        out.push_back(p3);
        return;
    }

    Vec2 p01   = (p0 + p1) * 0.5f;
    Vec2 p12   = (p1 + p2) * 0.5f;
    Vec2 p23   = (p2 + p3) * 0.5f;
    Vec2 p012  = (p01 + p12) * 0.5f;
    Vec2 p123  = (p12 + p23) * 0.5f;
    Vec2 p0123 = (p012 + p123) * 0.5f;

    flatten_cubic_rec(p0, p01, p012, p0123, tol2, depth + 1, out);
    flatten_cubic_rec(p0123, p123, p23, p3, tol2, depth + 1, out);
}

void flatten_quad_rec(Vec2 p0, Vec2 p1, Vec2 p2, float tol2, int depth, std::vector<Vec2>& out) {
    Vec2 mid = (p0 + p2) * 0.5f;
    float err2 = len2_sq(p1 - mid) * 0.25f;
    if (err2 <= tol2 || depth >= 10) {
        out.push_back(p2);
        return;
    }
    Vec2 p01  = (p0 + p1) * 0.5f;
    Vec2 p12  = (p1 + p2) * 0.5f;
    Vec2 p012 = (p01 + p12) * 0.5f;
    flatten_quad_rec(p0, p01, p012, tol2, depth + 1, out);
    flatten_quad_rec(p012, p12, p2, tol2, depth + 1, out);
}

void dedup_polyline(Polyline2D& pl) {
    if (pl.pts.size() < 2) return;
    std::vector<Vec2> clean;
    clean.reserve(pl.pts.size());
    clean.push_back(pl.pts[0]);
    for (size_t i = 1; i < pl.pts.size(); ++i) {
        if (len2_sq(pl.pts[i] - clean.back()) > 1e-6f) {
            clean.push_back(pl.pts[i]);
        }
    }
    if (pl.closed && clean.size() > 2 && len2_sq(clean.back() - clean.front()) <= 1e-6f) {
        clean.pop_back();
    }
    pl.pts = std::move(clean);
}

float signed_area_poly(const std::vector<Vec2>& pts) noexcept {
    if (pts.size() < 3) return 0.0f;
    double a = 0.0;
    const size_t n = pts.size();
    for (size_t i = 0, j = n - 1; i < n; j = i++) {
        a += static_cast<double>(pts[j].x) * static_cast<double>(pts[i].y) -
             static_cast<double>(pts[i].x) * static_cast<double>(pts[j].y);
    }
    return static_cast<float>(0.5 * a);
}

bool point_in_poly_eo(Vec2 p, const std::vector<Vec2>& poly) noexcept {
    bool inside = false;
    const size_t n = poly.size();
    const double px = static_cast<double>(p.x);
    const double py = static_cast<double>(p.y);
    for (size_t i = 0, j = n - 1; i < n; j = i++) {
        const double ay = static_cast<double>(poly[i].y);
        const double by = static_cast<double>(poly[j].y);
        if ((ay > py) != (by > py)) {
            const double ax = static_cast<double>(poly[i].x);
            const double bx = static_cast<double>(poly[j].x);
            if (px < (bx - ax) * (py - ay) / (by - ay) + ax) {
                inside = !inside;
            }
        }
    }
    return inside;
}

struct EarNode {
    uint32_t i      = 0;
    float    x      = 0.0f;
    float    y      = 0.0f;
    EarNode* prev   = nullptr;
    EarNode* next   = nullptr;
    int32_t  z      = 0;
    EarNode* prevZ  = nullptr;
    EarNode* nextZ  = nullptr;
    bool     steiner = false;
};

class EarcutSolver {
public:
    void triangulate(
        const std::vector<Vec2>&              outer,
        const std::vector<std::vector<Vec2>>& holes,
        std::vector<Vec2>&                    out_verts,
        std::vector<uint32_t>&                out_indices)
    {
        if (outer.size() < 3) return;
        m_pool.clear();

        uint32_t base_v = static_cast<uint32_t>(out_verts.size());
        for (const auto& p : outer) out_verts.push_back(p);

        EarNode* outer_node = linked_list(outer, base_v, true);
        if (!outer_node || outer_node->next == outer_node->prev) return;
        outer_node = filter_points(outer_node);
        if (!outer_node || outer_node->next == outer_node->prev) return;

        float min_x = outer[0].x, max_x = outer[0].x;
        float min_y = outer[0].y, max_y = outer[0].y;
        for (const auto& p : outer) {
            min_x = (std::min)(min_x, p.x); max_x = (std::max)(max_x, p.x);
            min_y = (std::min)(min_y, p.y); max_y = (std::max)(max_y, p.y);
        }
        m_min_x = min_x;
        m_min_y = min_y;
        float span = (std::max)(max_x - min_x, max_y - min_y);
        m_inv_size = (span > 1e-6f) ? (32767.0f / span) : 0.0f;

        if (!holes.empty()) {
            outer_node = eliminate_holes(holes, outer_node, out_verts);
        }

        int split_budget = kMaxEarcutSplits;
        earcut_linked(outer_node, out_indices, 0, 0, split_budget);
    }

private:
    static constexpr int kMaxEarcutDepth  = 32;
    static constexpr int kMaxEarcutSplits = 256;

    // Pointer-stable container: split_polygon() calls alloc_node() while raw EarNode* pointers are live!
    std::deque<EarNode> m_pool;
    float m_min_x    = 0.0f;
    float m_min_y    = 0.0f;
    float m_inv_size = 0.0f;

    EarNode* alloc_node(uint32_t idx, float x, float y) {
        m_pool.push_back(EarNode{ idx, x, y, nullptr, nullptr, 0, nullptr, nullptr, false });
        return &m_pool.back();
    }

    static float area(const EarNode* p, const EarNode* q, const EarNode* r) noexcept {
        return (q->y - p->y) * (r->x - q->x) - (q->x - p->x) * (r->y - q->y);
    }

    static bool eq(const EarNode* a, const EarNode* b) noexcept {
        return std::abs(a->x - b->x) < 1e-6f && std::abs(a->y - b->y) < 1e-6f;
    }

    EarNode* insert_node(uint32_t idx, float x, float y, EarNode* last) {
        EarNode* p = alloc_node(idx, x, y);
        if (!last) {
            p->prev = p;
            p->next = p;
        } else {
            p->next = last->next;
            p->prev = last;
            last->next->prev = p;
            last->next = p;
        }
        return p;
    }

    static void remove_node(EarNode* p) noexcept {
        p->next->prev = p->prev;
        p->prev->next = p->next;
        if (p->prevZ) p->prevZ->nextZ = p->nextZ;
        if (p->nextZ) p->nextZ->prevZ = p->prevZ;
    }

    EarNode* linked_list(const std::vector<Vec2>& ring, uint32_t base_v, bool clockwise) {
        double sum = 0.0;
        const size_t n = ring.size();
        for (size_t i = 0, j = n - 1; i < n; j = i++) {
            sum += static_cast<double>(ring[j].x - ring[i].x) * static_cast<double>(ring[i].y + ring[j].y);
        }
        EarNode* last = nullptr;
        if (clockwise == (sum > 0.0)) {
            for (size_t i = 0; i < n; ++i) {
                last = insert_node(base_v + static_cast<uint32_t>(i), ring[i].x, ring[i].y, last);
            }
        } else {
            for (size_t i = n; i-- > 0;) {
                last = insert_node(base_v + static_cast<uint32_t>(i), ring[i].x, ring[i].y, last);
            }
        }
        if (last && eq(last, last->next)) {
            remove_node(last);
            last = last->next;
        }
        return last;
    }

    static EarNode* filter_points(EarNode* start, EarNode* end = nullptr) noexcept {
        if (!start) return start;
        if (!end) end = start;
        EarNode* p = start;
        bool again = false;
        do {
            again = false;
            if (!p->steiner && (eq(p, p->next) || std::abs(area(p->prev, p, p->next)) < 1e-7f)) {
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

    static bool point_in_triangle(float ax, float ay, float bx, float by, float cx, float cy, float px, float py) noexcept {
        return (cx - px) * (ay - py) >= (ax - px) * (cy - py) &&
               (ax - px) * (by - py) >= (bx - px) * (ay - py) &&
               (bx - px) * (cy - py) >= (cx - px) * (by - py);
    }

    static bool locally_inside(const EarNode* a, const EarNode* b) noexcept {
        return area(a->prev, a, a->next) < 0.0f
            ? (area(a, b, a->next) >= 0.0f && area(a, a->prev, b) >= 0.0f)
            : (area(a, b, a->prev) < 0.0f || area(a, a->next, b) < 0.0f);
    }

    static bool sector_contains_sector(const EarNode* m, const EarNode* p) noexcept {
        return area(m->prev, m, p->prev) < 0.0f && area(p->next, m, m->next) < 0.0f;
    }

    int32_t z_order(float x, float y) const noexcept {
        int32_t ix = clamp_i(static_cast<int32_t>((x - m_min_x) * m_inv_size), 0, 32767);
        int32_t iy = clamp_i(static_cast<int32_t>((y - m_min_y) * m_inv_size), 0, 32767);
        ix = (ix | (ix << 8)) & 0x00FF00FF;
        ix = (ix | (ix << 4)) & 0x0F0F0F0F;
        ix = (ix | (ix << 2)) & 0x33333333;
        ix = (ix | (ix << 1)) & 0x55555555;
        iy = (iy | (iy << 8)) & 0x00FF00FF;
        iy = (iy | (iy << 4)) & 0x0F0F0F0F;
        iy = (iy | (iy << 2)) & 0x33333333;
        iy = (iy | (iy << 1)) & 0x55555555;
        return ix | (iy << 1);
    }

    static EarNode* sort_linked_z(EarNode* list) noexcept {
        int in_size = 1;
        for (;;) {
            EarNode* p = list;
            list = nullptr;
            EarNode* tail = nullptr;
            int num_merges = 0;

            while (p) {
                ++num_merges;
                EarNode* q = p;
                int p_size = 0;
                for (int i = 0; i < in_size; ++i) {
                    ++p_size;
                    q = q->nextZ;
                    if (!q) break;
                }
                int q_size = in_size;
                while (p_size > 0 || (q_size > 0 && q)) {
                    EarNode* e = nullptr;
                    if (p_size != 0 && (q_size == 0 || !q || p->z <= q->z)) {
                        e = p;
                        p = p->nextZ;
                        --p_size;
                    } else {
                        e = q;
                        q = q->nextZ;
                        --q_size;
                    }
                    if (tail) tail->nextZ = e;
                    else list = e;
                    e->prevZ = tail;
                    tail = e;
                }
                p = q;
            }
            if (tail) tail->nextZ = nullptr;
            if (num_merges <= 1) return list;
            in_size *= 2;
        }
    }

    void index_curve(EarNode* start) noexcept {
        EarNode* p = start;
        do {
            if (p->z == 0) p->z = z_order(p->x, p->y);
            p->prevZ = p->prev;
            p->nextZ = p->next;
            p = p->next;
        } while (p != start);
        p->prevZ->nextZ = nullptr;
        p->prevZ = nullptr;
        sort_linked_z(p);
    }

    static EarNode* get_leftmost(EarNode* start) noexcept {
        EarNode* p = start;
        EarNode* left = start;
        do {
            if (p->x < left->x || (p->x == left->x && p->y < left->y)) left = p;
            p = p->next;
        } while (p != start);
        return left;
    }

    EarNode* split_polygon(EarNode* a, EarNode* b) {
        EarNode* a2 = alloc_node(a->i, a->x, a->y);
        EarNode* b2 = alloc_node(b->i, b->x, b->y);
        EarNode* an = a->next;
        EarNode* bp = b->prev;

        a->next = b;   b->prev = a;
        a2->next = an; an->prev = a2;
        b2->next = a2; a2->prev = b2;
        bp->next = b2; b2->prev = bp;
        return b2;
    }

    static EarNode* find_hole_bridge(EarNode* hole, EarNode* outer_node) noexcept {
        EarNode* p = outer_node;
        float hx = hole->x;
        float hy = hole->y;
        float qx = -1e30f;
        EarNode* m = nullptr;

        do {
            if (hy <= p->y && hy >= p->next->y && p->next->y != p->y) {
                float x = p->x + (hy - p->y) * (p->next->x - p->x) / (p->next->y - p->y);
                if (x <= hx && x > qx) {
                    qx = x;
                    m = (p->x < p->next->x) ? p : p->next;
                    if (std::abs(x - hx) < 1e-6f) return m;
                }
            }
            p = p->next;
        } while (p != outer_node);

        if (!m) return nullptr;

        EarNode* stop = m;
        float mx = m->x;
        float my = m->y;
        float tan_min = 1e30f;

        p = m;
        do {
            if (hx >= p->x && p->x >= mx && hx != p->x &&
                point_in_triangle(hy < my ? hx : qx, hy, mx, my, hy < my ? qx : hx, hy, p->x, p->y)) {
                float tan_v = std::abs(hy - p->y) / (hx - p->x);
                if (locally_inside(p, hole) &&
                    (tan_v < tan_min || (tan_v == tan_min && (p->x > m->x || sector_contains_sector(m, p))))) {
                    m = p;
                    tan_min = tan_v;
                }
            }
            p = p->next;
        } while (p != stop);

        return m;
    }

    EarNode* eliminate_holes(
        const std::vector<std::vector<Vec2>>& holes,
        EarNode*                              outer_node,
        std::vector<Vec2>&                    out_verts)
    {
        std::vector<EarNode*> queue;
        queue.reserve(holes.size());
        for (const auto& h : holes) {
            if (h.size() < 3) continue;
            uint32_t bv = static_cast<uint32_t>(out_verts.size());
            for (const auto& p : h) out_verts.push_back(p);
            EarNode* list = linked_list(h, bv, false);
            if (!list) continue;
            if (list == list->next) list->steiner = true;
            queue.push_back(get_leftmost(list));
        }

        std::sort(queue.begin(), queue.end(), [](const EarNode* a, const EarNode* b) {
            return a->x < b->x;
        });

        for (EarNode* hole : queue) {
            EarNode* bridge = find_hole_bridge(hole, outer_node);
            if (bridge) {
                EarNode* b = split_polygon(bridge, hole);
                EarNode* filtered_a = filter_points(bridge, bridge->next);
                filter_points(b, b->next);
                outer_node = filtered_a ? filtered_a : b;
            }
        }
        return outer_node;
    }

    bool is_ear(EarNode* ear) const noexcept {
        EarNode* a = ear->prev;
        EarNode* b = ear;
        EarNode* c = ear->next;
        if (area(a, b, c) >= 0.0f) return false;

        float ax = a->x, ay = a->y;
        float bx = b->x, by = b->y;
        float cx = c->x, cy = c->y;

        float x0 = (std::min)(ax, (std::min)(bx, cx));
        float y0 = (std::min)(ay, (std::min)(by, cy));
        float x1 = (std::max)(ax, (std::max)(bx, cx));
        float y1 = (std::max)(ay, (std::max)(by, cy));

        EarNode* p = c->next;
        while (p != a) {
            if (p->x >= x0 && p->x <= x1 && p->y >= y0 && p->y <= y1 &&
                point_in_triangle(ax, ay, bx, by, cx, cy, p->x, p->y) &&
                area(p->prev, p, p->next) >= 0.0f) {
                return false;
            }
            p = p->next;
        }
        return true;
    }

    bool is_ear_hashed(EarNode* ear) const noexcept {
        EarNode* a = ear->prev;
        EarNode* b = ear;
        EarNode* c = ear->next;
        if (area(a, b, c) >= 0.0f) return false;

        float ax = a->x, ay = a->y;
        float bx = b->x, by = b->y;
        float cx = c->x, cy = c->y;

        float x0 = (std::min)(ax, (std::min)(bx, cx));
        float y0 = (std::min)(ay, (std::min)(by, cy));
        float x1 = (std::max)(ax, (std::max)(bx, cx));
        float y1 = (std::max)(ay, (std::max)(by, cy));

        int32_t minZ = z_order(x0, y0);
        int32_t maxZ = z_order(x1, y1);

        EarNode* p = ear->prevZ;
        EarNode* n = ear->nextZ;

        while (p && p->z >= minZ && n && n->z <= maxZ) {
            if (p != a && p != c &&
                p->x >= x0 && p->x <= x1 && p->y >= y0 && p->y <= y1 &&
                point_in_triangle(ax, ay, bx, by, cx, cy, p->x, p->y) &&
                area(p->prev, p, p->next) >= 0.0f) {
                return false;
            }
            p = p->prevZ;

            if (n != a && n != c &&
                n->x >= x0 && n->x <= x1 && n->y >= y0 && n->y <= y1 &&
                point_in_triangle(ax, ay, bx, by, cx, cy, n->x, n->y) &&
                area(n->prev, n, n->next) >= 0.0f) {
                return false;
            }
            n = n->nextZ;
        }
        while (p && p->z >= minZ) {
            if (p != a && p != c &&
                p->x >= x0 && p->x <= x1 && p->y >= y0 && p->y <= y1 &&
                point_in_triangle(ax, ay, bx, by, cx, cy, p->x, p->y) &&
                area(p->prev, p, p->next) >= 0.0f) {
                return false;
            }
            p = p->prevZ;
        }
        while (n && n->z <= maxZ) {
            if (n != a && n != c &&
                n->x >= x0 && n->x <= x1 && n->y >= y0 && n->y <= y1 &&
                point_in_triangle(ax, ay, bx, by, cx, cy, n->x, n->y) &&
                area(n->prev, n, n->next) >= 0.0f) {
                return false;
            }
            n = n->nextZ;
        }
        return true;
    }

    static bool intersects(const EarNode* p1, const EarNode* q1, const EarNode* p2, const EarNode* q2) noexcept {
        auto sign_v = [](float v) { return (v > 0.0f) ? 1 : ((v < 0.0f) ? -1 : 0); };
        int o1 = sign_v(area(p1, q1, p2));
        int o2 = sign_v(area(p1, q1, q2));
        int o3 = sign_v(area(p2, q2, p1));
        int o4 = sign_v(area(p2, q2, q1));
        return (o1 != o2 && o3 != o4);
    }

    static bool intersects_polygon(const EarNode* a, const EarNode* b) noexcept {
        const EarNode* p = a;
        do {
            if (p->i != a->i && p->next->i != a->i && p->i != b->i && p->next->i != b->i &&
                intersects(p, p->next, a, b)) {
                return true;
            }
            p = p->next;
        } while (p != a);
        return false;
    }

    static bool middle_inside(const EarNode* a, const EarNode* b) noexcept {
        const EarNode* p = a;
        bool inside = false;
        float px = 0.5f * (a->x + b->x);
        float py = 0.5f * (a->y + b->y);
        do {
            if (((p->y > py) != (p->next->y > py)) && p->next->y != p->y &&
                (px < (p->next->x - p->x) * (py - p->y) / (p->next->y - p->y) + p->x)) {
                inside = !inside;
            }
            p = p->next;
        } while (p != a);
        return inside;
    }

    static bool is_valid_diagonal(const EarNode* a, const EarNode* b) noexcept {
        return a->next->i != b->i && a->prev->i != b->i &&
               !intersects_polygon(a, b) &&
               ((locally_inside(a, b) && locally_inside(b, a) && middle_inside(a, b) &&
                 (area(a->prev, a, b->prev) != 0.0f || area(a, b->prev, b) != 0.0f)) ||
                (eq(a, b) && area(a->prev, a, a->next) > 0.0f && area(b->prev, b, b->next) > 0.0f));
    }

    EarNode* cure_local_intersections(EarNode* start, std::vector<uint32_t>& out_indices) {
        EarNode* p = start;
        do {
            EarNode* a = p->prev;
            EarNode* b = p->next->next;
            if (!eq(a, b) && intersects(a, p, p->next, b) && locally_inside(a, b) && locally_inside(b, a)) {
                out_indices.push_back(a->i);
                out_indices.push_back(p->i);
                out_indices.push_back(b->i);
                remove_node(p);
                remove_node(p->next);
                p = start = b;
            }
            p = p->next;
        } while (p != start);
        return filter_points(p);
    }

    void split_earcut(EarNode* start, std::vector<uint32_t>& out_indices, int depth, int& split_budget) {
        if (!start || depth >= kMaxEarcutDepth || split_budget <= 0) return;
        EarNode* a = start;
        do {
            EarNode* b = a->next->next;
            while (b != a->prev) {
                if (a->i != b->i && is_valid_diagonal(a, b)) {
                    --split_budget;
                    EarNode* c = split_polygon(a, b);
                    a = filter_points(a, a->next);
                    c = filter_points(c, c->next);
                    earcut_linked(a, out_indices, 0, depth + 1, split_budget);
                    earcut_linked(c, out_indices, 0, depth + 1, split_budget);
                    return;
                }
                b = b->next;
            }
            a = a->next;
        } while (a != start);
    }

    void earcut_linked(EarNode* ear, std::vector<uint32_t>& out_indices, int pass, int depth, int& split_budget) {
        if (!ear || depth >= kMaxEarcutDepth) return;
        const bool use_hash = (m_inv_size > 0.0f && m_pool.size() > 80);
        if (pass == 0 && use_hash) {
            index_curve(ear);
        }

        EarNode* stop = ear;
        int guard = 0;
        const int max_iter = static_cast<int>(m_pool.size()) * 4 + 64;

        while (ear->prev != ear->next && ++guard < max_iter) {
            EarNode* prev = ear->prev;
            EarNode* next = ear->next;

            if (use_hash ? is_ear_hashed(ear) : is_ear(ear)) {
                out_indices.push_back(prev->i);
                out_indices.push_back(ear->i);
                out_indices.push_back(next->i);

                remove_node(ear);
                ear = next->next;
                stop = next->next;
                continue;
            }

            ear = next;
            if (ear == stop) {
                if (pass == 0) {
                    earcut_linked(filter_points(ear), out_indices, 1, depth, split_budget);
                } else if (pass == 1) {
                    ear = cure_local_intersections(filter_points(ear), out_indices);
                    earcut_linked(ear, out_indices, 2, depth, split_budget);
                } else if (pass == 2) {
                    split_earcut(ear, out_indices, depth, split_budget);
                }
                break;
            }
        }
    }
};

void emit_fan_arc(
    Vec2                   center,
    Vec2                   from_dir,
    Vec2                   to_dir,
    float                  radius,
    bool                   ccw_dir,
    std::vector<Vec2>&     verts,
    std::vector<uint32_t>& indices)
{
    if (!std::isfinite(center.x) || !std::isfinite(center.y) || !std::isfinite(radius) || radius <= 0.0f) return;
    float a0 = std::atan2(from_dir.y, from_dir.x);
    float a1 = std::atan2(to_dir.y, to_dir.x);
    if (!std::isfinite(a0) || !std::isfinite(a1)) return;
    float diff = a1 - a0;
    if (ccw_dir) {
        while (diff < 0.0f) diff += kTwoPi;
        if (diff > kPi + 0.05f) diff = diff - kTwoPi;
    } else {
        while (diff > 0.0f) diff -= kTwoPi;
        if (diff < -kPi - 0.05f) diff = diff + kTwoPi;
    }
    int steps = clamp_i(static_cast<int>(std::ceil(std::abs(diff) * (std::max)(radius, 4.0f) * 0.25f)), 2, 24);
    uint32_t ci = static_cast<uint32_t>(verts.size());
    verts.push_back(center);

    uint32_t prev_i = static_cast<uint32_t>(verts.size());
    verts.push_back(center + Vec2(std::cos(a0), std::sin(a0)) * radius);

    for (int s = 1; s <= steps; ++s) {
        float ang = a0 + diff * (static_cast<float>(s) / static_cast<float>(steps));
        uint32_t cur_i = static_cast<uint32_t>(verts.size());
        verts.push_back(center + Vec2(std::cos(ang), std::sin(ang)) * radius);
        indices.push_back(ci);
        indices.push_back(prev_i);
        indices.push_back(cur_i);
        prev_i = cur_i;
    }
}

void push_quad(Vec2 a, Vec2 b, Vec2 c, Vec2 d, std::vector<Vec2>& verts, std::vector<uint32_t>& indices) {
    uint32_t base = static_cast<uint32_t>(verts.size());
    verts.push_back(a);
    verts.push_back(b);
    verts.push_back(c);
    verts.push_back(d);
    indices.push_back(base + 0); indices.push_back(base + 1); indices.push_back(base + 2);
    indices.push_back(base + 0); indices.push_back(base + 2); indices.push_back(base + 3);
}

void add_circle_contour(VectorShape& sh, float cx, float cy, float rx, float ry) {
    constexpr float kKappa = 0.5522847498307936f;
    float kx = rx * kKappa;
    float ky = ry * kKappa;
    PathSubContour c;
    c.closed = true;
    c.segs.push_back({ SegKind::Cubic, {cx + rx, cy}, {cx + rx, cy + ky}, {cx + kx, cy + ry}, {cx, cy + ry} });
    c.segs.push_back({ SegKind::Cubic, {cx, cy + ry}, {cx - kx, cy + ry}, {cx - rx, cy + ky}, {cx - rx, cy} });
    c.segs.push_back({ SegKind::Cubic, {cx - rx, cy}, {cx - rx, cy - ky}, {cx - kx, cy - ry}, {cx, cy - ry} });
    c.segs.push_back({ SegKind::Cubic, {cx, cy - ry}, {cx + kx, cy - ry}, {cx + rx, cy - ky}, {cx + rx, cy} });
    sh.contours.push_back(std::move(c));
}

void add_rounded_rect_contour(VectorShape& sh, float cx, float cy, float w, float h, float r) {
    if (w <= 0.0f || h <= 0.0f) return;
    float hw = w * 0.5f;
    float hh = h * 0.5f;
    r = clamp_f(r, 0.0f, (std::min)(hw, hh));
    PathSubContour c;
    c.closed = true;
    if (r < 0.25f) {
        Vec2 p0{ cx - hw, cy - hh }, p1{ cx + hw, cy - hh }, p2{ cx + hw, cy + hh }, p3{ cx - hw, cy + hh };
        c.segs.push_back({ SegKind::Line, p0, p1, {}, {} });
        c.segs.push_back({ SegKind::Line, p1, p2, {}, {} });
        c.segs.push_back({ SegKind::Line, p2, p3, {}, {} });
        c.segs.push_back({ SegKind::Line, p3, p0, {}, {} });
    } else {
        constexpr float kKappa = 0.5522847498307936f;
        float k = r * kKappa;
        float x0 = cx - hw, x1 = cx + hw, y0 = cy - hh, y1 = cy + hh;
        c.segs.push_back({ SegKind::Line,  {x0 + r, y0}, {x1 - r, y0}, {}, {} });
        c.segs.push_back({ SegKind::Cubic, {x1 - r, y0}, {x1 - r + k, y0}, {x1, y0 + r - k}, {x1, y0 + r} });
        c.segs.push_back({ SegKind::Line,  {x1, y0 + r}, {x1, y1 - r}, {}, {} });
        c.segs.push_back({ SegKind::Cubic, {x1, y1 - r}, {x1, y1 - r + k}, {x1 - r + k, y1}, {x1 - r, y1} });
        c.segs.push_back({ SegKind::Line,  {x1 - r, y1}, {x0 + r, y1}, {}, {} });
        c.segs.push_back({ SegKind::Cubic, {x0 + r, y1}, {x0 + r - k, y1}, {x0, y1 - r + k}, {x0, y1 - r} });
        c.segs.push_back({ SegKind::Line,  {x0, y1 - r}, {x0, y0 + r}, {}, {} });
        c.segs.push_back({ SegKind::Cubic, {x0, y0 + r}, {x0, y0 + r - k}, {x0 + r - k, y0}, {x0 + r, y0} });
    }
    sh.contours.push_back(std::move(c));
}

void add_star_polygon_contour(VectorShape& sh, float cx, float cy, float rx, float ry, int points, float inner_ratio, bool is_star) {
    points = clamp_i(points, 3, 64);
    int total = is_star ? (points * 2) : points;
    PathSubContour c;
    c.closed = true;
    std::vector<Vec2> pts;
    pts.reserve(static_cast<size_t>(total));
    for (int i = 0; i < total; ++i) {
        float ang = -kPi * 0.5f + kTwoPi * (static_cast<float>(i) / static_cast<float>(total));
        float rad_scale = (is_star && (i & 1)) ? clamp_f(inner_ratio, 0.05f, 0.98f) : 1.0f;
        pts.push_back({ cx + std::cos(ang) * rx * rad_scale, cy + std::sin(ang) * ry * rad_scale });
    }
    for (size_t i = 0; i < pts.size(); ++i) {
        c.segs.push_back({ SegKind::Line, pts[i], pts[(i + 1) % pts.size()], {}, {} });
    }
    sh.contours.push_back(std::move(c));
}

}

Polyline2D flatten_contour(const PathSubContour& c, const Mat2D& xform, float flat_tol_px) {
    Polyline2D pl;
    pl.closed = c.closed;
    if (c.segs.empty()) return pl;

    auto is_finite_v2 = [](Vec2 p) noexcept {
        return std::isfinite(p.x) && std::isfinite(p.y);
    };

    float tol2 = (std::max)(flat_tol_px * flat_tol_px, 0.02f);

    for (const auto& s : c.segs) {
        Vec2 q0 = xform.apply(s.p0);
        if (!is_finite_v2(q0)) continue;
        if (pl.pts.empty() || len2_sq(q0 - pl.pts.back()) > 1e-4f) {
            pl.pts.push_back(q0);
        }
        if (s.kind == SegKind::Line) {
            Vec2 q1 = xform.apply(s.p1);
            if (is_finite_v2(q1)) pl.pts.push_back(q1);
        } else if (s.kind == SegKind::Quad) {
            Vec2 q1 = xform.apply(s.p1);
            Vec2 q2 = xform.apply(s.p2);
            if (is_finite_v2(q1) && is_finite_v2(q2)) {
                flatten_quad_rec(q0, q1, q2, tol2, 0, pl.pts);
            }
        } else {
            Vec2 q1 = xform.apply(s.p1);
            Vec2 q2 = xform.apply(s.p2);
            Vec2 q3 = xform.apply(s.p3);
            if (is_finite_v2(q1) && is_finite_v2(q2) && is_finite_v2(q3)) {
                flatten_cubic_rec(q0, q1, q2, q3, tol2, 0, pl.pts);
            }
        }
    }
    dedup_polyline(pl);
    return pl;
}

std::vector<Polyline2D> apply_path_offset(const std::vector<Polyline2D>& polys, float offset_px) {
    if (std::abs(offset_px) < 1e-4f) return polys;
    std::vector<Polyline2D> out;
    out.reserve(polys.size());

    for (const auto& pl : polys) {
        if (pl.pts.size() < 2) continue;
        Polyline2D res;
        res.closed = pl.closed;
        const size_t n = pl.pts.size();
        res.pts.reserve(n);

        float sign = 1.0f;
        if (pl.closed && n >= 3 && signed_area_poly(pl.pts) < 0.0f) {
            sign = -1.0f;
        }
        float off = offset_px * sign;

        for (size_t i = 0; i < n; ++i) {
            Vec2 p = pl.pts[i];
            Vec2 d_prev{}, d_next{};
            bool has_prev = (i > 0) || pl.closed;
            bool has_next = (i + 1 < n) || pl.closed;
            if (has_prev) d_prev = norm2(p - pl.pts[(i + n - 1) % n]);
            if (has_next) d_next = norm2(pl.pts[(i + 1) % n] - p);

            Vec2 n_prev{ d_prev.y, -d_prev.x };
            Vec2 n_next{ d_next.y, -d_next.x };

            Vec2 disp{};
            if (has_prev && has_next) {
                Vec2 bis = n_prev + n_next;
                float bl = len2(bis);
                if (bl < 1e-4f) {
                    disp = n_next * off;
                } else {
                    bis = bis / bl;
                    float cos_h = clamp_f(dot2(bis, n_next), 0.25f, 1.0f);
                    disp = bis * (off / cos_h);
                }
            } else if (has_next) {
                disp = n_next * off;
            } else {
                disp = n_prev * off;
            }
            res.pts.push_back(p + disp);
        }
        out.push_back(std::move(res));
    }
    return out;
}

std::vector<Polyline2D> apply_path_wiggle(const std::vector<Polyline2D>& polys, float amp_px, float freq, float phase) {
    if (!std::isfinite(amp_px) || std::abs(amp_px) < 1e-4f) return polys;
    freq  = clamp_f(freq, 0.1f, 100.0f);
    phase = safe_finite_f(phase, 0.0f);
    std::vector<Polyline2D> out;
    out.reserve(polys.size());

    for (const auto& pl : polys) {
        if (pl.pts.size() < 2) continue;
        Polyline2D sub;
        sub.closed = pl.closed;
        const size_t segs = pl.closed ? pl.pts.size() : (pl.pts.size() - 1);
        float total_len = 0.0f;
        for (size_t i = 0; i < segs; ++i) {
            total_len += len2(pl.pts[(i + 1) % pl.pts.size()] - pl.pts[i]);
        }
        float step_len = (std::max)(total_len / 96.0f, 4.0f);
        for (size_t i = 0; i < segs; ++i) {
            Vec2 a = pl.pts[i];
            Vec2 b = pl.pts[(i + 1) % pl.pts.size()];
            float sl = len2(b - a);
            int divs = clamp_i(static_cast<int>(std::ceil(sl / step_len)), 1, 24);
            for (int k = 0; k < divs; ++k) {
                float t = static_cast<float>(k) / static_cast<float>(divs);
                sub.pts.push_back(a + (b - a) * t);
            }
        }
        if (!pl.closed) sub.pts.push_back(pl.pts.back());

        const size_t m = sub.pts.size();
        Polyline2D res;
        res.closed = sub.closed;
        res.pts.reserve(m);
        float accum = 0.0f;
        float inv_tot = (total_len > 1e-4f) ? (1.0f / total_len) : 1.0f;
        float cycles = (std::max)(1.0f, std::round(freq));

        for (size_t i = 0; i < m; ++i) {
            if (i > 0) accum += len2(sub.pts[i] - sub.pts[i - 1]);
            Vec2 prev = sub.pts[(i + m - 1) % m];
            Vec2 next = sub.pts[(i + 1) % m];
            Vec2 tang = (i == 0 && !sub.closed) ? (next - sub.pts[0])
                      : ((i + 1 == m && !sub.closed) ? (sub.pts[m - 1] - prev) : (next - prev));
            Vec2 dir = norm2(tang);
            Vec2 nrm{ -dir.y, dir.x };
            float u = accum * inv_tot;
            float w = std::sin(u * kTwoPi * cycles + phase) * 0.68f +
                      std::cos(u * kTwoPi * (cycles * 2.0f) - phase * 1.37f) * 0.32f;
            res.pts.push_back(sub.pts[i] + nrm * (w * amp_px));
        }
        out.push_back(std::move(res));
    }
    return out;
}

static Polyline2D slice_polyline_arclen(const Polyline2D& pl, float s_dist, float e_dist) {
    Polyline2D out;
    out.closed = false;
    if (pl.pts.size() < 2 || e_dist <= s_dist + 1e-5f) return out;

    const size_t n = pl.pts.size();
    const size_t seg_count = pl.closed ? n : (n - 1);
    float acc = 0.0f;

    for (size_t i = 0; i < seg_count; ++i) {
        Vec2 a = pl.pts[i];
        Vec2 b = pl.pts[(i + 1) % n];
        float sl = len2(b - a);
        if (sl < 1e-6f) continue;

        float next_acc = acc + sl;
        if (next_acc >= s_dist && acc <= e_dist) {
            float t0 = clamp_f((s_dist - acc) / sl, 0.0f, 1.0f);
            float t1 = clamp_f((e_dist - acc) / sl, 0.0f, 1.0f);
            Vec2 q0 = a + (b - a) * t0;
            Vec2 q1 = a + (b - a) * t1;
            if (out.pts.empty() || len2_sq(q0 - out.pts.back()) > 1e-6f) {
                out.pts.push_back(q0);
            }
            if (len2_sq(q1 - out.pts.back()) > 1e-6f) {
                out.pts.push_back(q1);
            }
        }
        acc = next_acc;
        if (acc >= e_dist) break;
    }
    return out;
}

std::vector<Polyline2D> apply_trim_paths(
    const std::vector<Polyline2D>& polys,
    float                          trim_start_pct,
    float                          trim_end_pct,
    float                          trim_offset_pct,
    bool                           individual)
{
    float s = clamp_f(trim_start_pct, 0.0f, 100.0f) * 0.01f;
    float e = clamp_f(trim_end_pct,   0.0f, 100.0f) * 0.01f;
    trim_offset_pct = safe_finite_f(trim_offset_pct, 0.0f);
    if (s > e) std::swap(s, e);

    float span = e - s;
    if (span <= 1e-5f) return {};
    if (span >= 0.9999f && std::abs(std::fmod(trim_offset_pct, 100.0f)) < 1e-4f) {
        return polys;
    }

    float off = std::fmod(trim_offset_pct * 0.01f, 1.0f);
    if (off < 0.0f) off += 1.0f;

    float a0 = std::fmod(s + off, 1.0f);
    float b0 = a0 + span;

    struct Interval { float lo, hi; };
    std::vector<Interval> ivs;
    if (b0 <= 1.0f + 1e-5f) {
        ivs.push_back({ a0, (std::min)(b0, 1.0f) });
    } else {
        ivs.push_back({ a0, 1.0f });
        ivs.push_back({ 0.0f, b0 - 1.0f });
    }

    std::vector<Polyline2D> out;

    auto poly_len = [](const Polyline2D& pl) -> float {
        if (pl.pts.size() < 2) return 0.0f;
        const size_t n = pl.pts.size();
        const size_t segs = pl.closed ? n : (n - 1);
        float tot = 0.0f;
        for (size_t i = 0; i < segs; ++i) tot += len2(pl.pts[(i + 1) % n] - pl.pts[i]);
        return tot;
    };

    if (individual || polys.size() <= 1) {
        for (const auto& pl : polys) {
            float L = poly_len(pl);
            if (L < 1e-5f) continue;
            if (ivs.size() == 2 && pl.closed) {
                Polyline2D p1 = slice_polyline_arclen(pl, ivs[0].lo * L, ivs[0].hi * L);
                Polyline2D p2 = slice_polyline_arclen(pl, ivs[1].lo * L, ivs[1].hi * L);
                if (!p1.pts.empty() && !p2.pts.empty()) {
                    for (size_t k = 0; k < p2.pts.size(); ++k) {
                        if (len2_sq(p2.pts[k] - p1.pts.back()) > 1e-6f) p1.pts.push_back(p2.pts[k]);
                    }
                    if (p1.pts.size() >= 2) out.push_back(std::move(p1));
                } else {
                    if (p1.pts.size() >= 2) out.push_back(std::move(p1));
                    if (p2.pts.size() >= 2) out.push_back(std::move(p2));
                }
            } else {
                for (const auto& iv : ivs) {
                    Polyline2D seg = slice_polyline_arclen(pl, iv.lo * L, iv.hi * L);
                    if (seg.pts.size() >= 2) out.push_back(std::move(seg));
                }
            }
        }
    } else {
        std::vector<float> lens(polys.size(), 0.0f);
        float total_L = 0.0f;
        for (size_t i = 0; i < polys.size(); ++i) {
            lens[i] = poly_len(polys[i]);
            total_L += lens[i];
        }
        if (total_L < 1e-5f) return {};

        for (const auto& iv : ivs) {
            float g_lo = iv.lo * total_L;
            float g_hi = iv.hi * total_L;
            float acc = 0.0f;
            for (size_t i = 0; i < polys.size(); ++i) {
                float L = lens[i];
                if (L > 1e-5f) {
                    float lo = (std::max)(g_lo - acc, 0.0f);
                    float hi = (std::min)(g_hi - acc, L);
                    if (hi > lo + 1e-5f) {
                        Polyline2D seg = slice_polyline_arclen(polys[i], lo, hi);
                        if (seg.pts.size() >= 2) out.push_back(std::move(seg));
                    }
                }
                acc += L;
            }
        }
    }
    return out;
}

std::vector<Polyline2D> apply_dash_pattern(
    const std::vector<Polyline2D>& polys,
    const std::vector<float>&      dashes_in,
    float                          dash_offset)
{
    if (dashes_in.empty()) return polys;
    std::vector<float> pattern;
    pattern.reserve(dashes_in.size() * 2);
    float period = 0.0f;
    for (float d : dashes_in) {
        if (std::isfinite(d) && d > 0.0f) {
            pattern.push_back(d);
            period += d;
        }
    }
    if (pattern.empty() || period < 1e-4f) return polys;
    if ((pattern.size() & 1u) != 0u) {
        size_t orig = pattern.size();
        for (size_t i = 0; i < orig; ++i) pattern.push_back(pattern[i]);
        period *= 2.0f;
    }

    float phase = std::fmod(safe_finite_f(dash_offset, 0.0f), period);
    if (phase < 0.0f) phase += period;

    std::vector<Polyline2D> out;
    for (const auto& pl : polys) {
        if (pl.pts.size() < 2) continue;
        const size_t n = pl.pts.size();
        const size_t segs = pl.closed ? n : (n - 1);
        float L = 0.0f;
        for (size_t i = 0; i < segs; ++i) L += len2(pl.pts[(i + 1) % n] - pl.pts[i]);
        if (L < 1e-5f) continue;

        float pos = -phase;
        size_t pat_idx = 0;
        int guard = 0;
        while (pos < L && ++guard < 8192) {
            float dlen = pattern[pat_idx];
            bool draw = ((pat_idx & 1u) == 0u);
            float next_pos = pos + dlen;
            if (draw && next_pos > 0.0f && pos < L) {
                float lo = (std::max)(pos, 0.0f);
                float hi = (std::min)(next_pos, L);
                if (hi > lo + 1e-4f) {
                    Polyline2D seg = slice_polyline_arclen(pl, lo, hi);
                    if (seg.pts.size() >= 2) out.push_back(std::move(seg));
                }
            }
            pos = next_pos;
            pat_idx = (pat_idx + 1) % pattern.size();
        }
    }
    return out;
}

void triangulate_polygons_earcut(
    const std::vector<Polyline2D>& contours,
    FillRule                       fill_rule,
    std::vector<Vec2>&             out_verts,
    std::vector<uint32_t>&         out_indices)
{
    struct RingInfo {
        const std::vector<Vec2>* pts = nullptr;
        float                    abs_area = 0.0f;
        float                    signed_area = 0.0f;
        int                      parent = -1;
        int winding = 0;
        bool is_hole = false, boundary = false;
        Vec2 lo{}, hi{};
        std::vector<size_t> holes;
    };
    std::vector<RingInfo> rings;
    rings.reserve(contours.size());
    for (const auto& c : contours) {
        if (c.pts.size() < 3) continue;
        bool finite_ok = true;
        for (const auto& q : c.pts) {
            if (!std::isfinite(q.x) || !std::isfinite(q.y)) { finite_ok = false; break; }
        }
        if (!finite_ok) continue;
        const float area = signed_area_poly(c.pts);
        if (!std::isfinite(area) || std::abs(area) < 1e-7f) continue;
        RingInfo r;
        r.pts = &c.pts;
        r.abs_area = std::abs(area);
        r.signed_area = area;
        r.lo = r.hi = c.pts.front();
        for (auto q : c.pts) {
            r.lo.x = std::min(r.lo.x, q.x); r.lo.y = std::min(r.lo.y, q.y);
            r.hi.x = std::max(r.hi.x, q.x); r.hi.y = std::max(r.hi.y, q.y);
        }
        rings.push_back(std::move(r));
    }
    std::stable_sort(rings.begin(), rings.end(), [](const RingInfo& a, const RingInfo& b) {
        return a.abs_area > b.abs_area;
    });
    // For non-intersecting contours the smallest enclosing ring is the parent.
    // A 1 -> 2 winding transition changes no pixels. Neither triangulate that
    // boundary nor let it swallow a descendant that really is a hole.
    auto ring_inside_parent = [](const std::vector<Vec2>& child, const std::vector<Vec2>& parent) noexcept {
        if (point_in_poly_eo(child.front(), parent)) return true;
        if (child.size() >= 3) {
            Vec2 mid = (child[0] + child[1]) * 0.5f;
            if (point_in_poly_eo(mid, parent)) return true;
            if (point_in_poly_eo(child[child.size() / 2], parent)) return true;
        }
        return false;
    };
    for (size_t i = 0; i < rings.size(); ++i) {
        auto& r = rings[i];
        int outside = 0;
        for (int j = int(i)-1; j >= 0; --j) {
            const auto& a = rings[j];
            if (r.lo.x < a.lo.x || r.lo.y < a.lo.y || r.hi.x > a.hi.x || r.hi.y > a.hi.y) continue;
            if (!ring_inside_parent(*r.pts, *a.pts)) continue;
            outside = a.winding;
            r.parent = a.boundary ? j : a.parent;
            break;
        }
        r.winding = fill_rule == FillRule::EvenOdd ? (outside ^ 1)
                                                    : outside + (r.signed_area > 0 ? 1 : -1);
        r.boundary = (outside == 0) != (r.winding == 0);
        r.is_hole = r.boundary && r.winding == 0;
        if (r.is_hole && r.parent >= 0) rings[r.parent].holes.push_back(i);
    }

    EarcutSolver solver;
    for (size_t i = 0; i < rings.size(); ++i) {
        if (!rings[i].boundary || rings[i].is_hole) continue;
        std::vector<std::vector<Vec2>> holes;
        holes.reserve(rings[i].holes.size());
        for (size_t k : rings[i].holes) holes.push_back(*rings[k].pts);
        solver.triangulate(*rings[i].pts, holes, out_verts, out_indices);
    }
}

void expand_stroke_polylines(
    const std::vector<Polyline2D>& polys,
    float                          stroke_width,
    LineCap                        cap,
    LineJoin                       join,
    float                          miter_limit,
    std::vector<Vec2>&             out_verts,
    std::vector<uint32_t>&         out_indices)
{
    if (!std::isfinite(stroke_width) || stroke_width <= 1e-4f) return;
    const float hw = stroke_width * 0.5f;
    miter_limit = (std::max)(safe_finite_f(miter_limit, 4.0f), 1.0f);

    for (const auto& pl : polys) {
        if (pl.pts.size() < 2) continue;
        const size_t n = pl.pts.size();
        const size_t seg_count = pl.closed ? n : (n - 1);

        struct SegGeom {
            Vec2 a, b, dir, nrm;
            bool valid = false;
        };
        std::vector<SegGeom> segs;
        segs.reserve(seg_count);
        for (size_t i = 0; i < seg_count; ++i) {
            Vec2 a = pl.pts[i];
            Vec2 b = pl.pts[(i + 1) % n];
            if (!std::isfinite(a.x) || !std::isfinite(a.y) || !std::isfinite(b.x) || !std::isfinite(b.y)) continue;
            float l = len2(b - a);
            if (!std::isfinite(l) || l < 1e-5f) continue;
            Vec2 dir = (b - a) / l;
            Vec2 nrm{ -dir.y, dir.x };
            segs.push_back({ a, b, dir, nrm, true });
        }
        if (segs.empty()) continue;

        for (const auto& s : segs) {
            Vec2 aL = s.a + s.nrm * hw;
            Vec2 aR = s.a - s.nrm * hw;
            Vec2 bR = s.b - s.nrm * hw;
            Vec2 bL = s.b + s.nrm * hw;
            push_quad(aL, aR, bR, bL, out_verts, out_indices);
        }

        if (!pl.closed) {
            const auto& first = segs.front();
            const auto& last  = segs.back();
            if (cap == LineCap::Square) {
                Vec2 s0 = first.a - first.dir * hw;
                push_quad(s0 + first.nrm * hw, s0 - first.nrm * hw,
                          first.a - first.nrm * hw, first.a + first.nrm * hw,
                          out_verts, out_indices);
                Vec2 e1 = last.b + last.dir * hw;
                push_quad(last.b + last.nrm * hw, last.b - last.nrm * hw,
                          e1 - last.nrm * hw, e1 + last.nrm * hw,
                          out_verts, out_indices);
            } else if (cap == LineCap::Round) {
                emit_fan_arc(first.a, first.nrm, first.nrm * -1.0f, hw, true, out_verts, out_indices);
                emit_fan_arc(last.b,  last.nrm * -1.0f, last.nrm,   hw, true, out_verts, out_indices);
            }
        }

        const size_t join_count = pl.closed ? segs.size() : (segs.size() - 1);
        for (size_t i = 0; i < join_count; ++i) {
            const auto& s0 = segs[i];
            const auto& s1 = segs[(i + 1) % segs.size()];
            float cr = cross2(s0.dir, s1.dir);
            float dp = dot2(s0.dir, s1.dir);
            if (std::abs(cr) < 1e-4f && dp > 0.0f) continue;

            float side = (cr > 0.0f) ? -1.0f : 1.0f;
            Vec2 n0 = s0.nrm * side;
            Vec2 n1 = s1.nrm * side;
            Vec2 p  = s0.b;
            Vec2 q0 = p + n0 * hw;
            Vec2 q1 = p + n1 * hw;

            LineJoin eff_join = join;
            if (eff_join == LineJoin::Miter) {
                Vec2 bis = n0 + n1;
                float bl = len2(bis);
                if (bl < 1e-4f) {
                    eff_join = LineJoin::Bevel;
                } else {
                    bis = bis / bl;
                    float cos_h = dot2(bis, n0);
                    if (cos_h < 1e-4f || (1.0f / cos_h) > miter_limit) {
                        eff_join = LineJoin::Bevel;
                    } else {
                        Vec2 miter_pt = p + bis * (hw / cos_h);
                        uint32_t bv = static_cast<uint32_t>(out_verts.size());
                        out_verts.push_back(p);
                        out_verts.push_back(q0);
                        out_verts.push_back(miter_pt);
                        out_verts.push_back(q1);
                        out_indices.push_back(bv + 0); out_indices.push_back(bv + 1); out_indices.push_back(bv + 2);
                        out_indices.push_back(bv + 0); out_indices.push_back(bv + 2); out_indices.push_back(bv + 3);
                    }
                }
            }

            if (eff_join == LineJoin::Bevel) {
                uint32_t bv = static_cast<uint32_t>(out_verts.size());
                out_verts.push_back(p);
                out_verts.push_back(q0);
                out_verts.push_back(q1);
                out_indices.push_back(bv + 0);
                out_indices.push_back(bv + 1);
                out_indices.push_back(bv + 2);
            } else if (eff_join == LineJoin::Round) {
                emit_fan_arc(p, n0, n1, hw, cr > 0.0f, out_verts, out_indices);
            }
        }
    }
}

void tessellate_vector_scene(
    const VectorScene&        scene,
    int                       canvas_w,
    int                       canvas_h,
    const PathModifierParams& mods,
    float                     pos_x,
    float                     pos_y,
    float                     scale,
    float                     rotate_deg,
    float                     hdr_boost,
    float                     global_opacity,
    TessellatedMesh2D&        out_mesh)
{
    out_mesh.vertices.clear();
    out_mesh.indices.clear();
    out_mesh.batches.clear();

    if (scene.shapes.empty() || canvas_w <= 0 || canvas_h <= 0) return;

    float vw = (scene.view_w > 1e-3f) ? scene.view_w : 512.0f;
    float vh = (scene.view_h > 1e-3f) ? scene.view_h : 512.0f;
    float fit_s = (std::min)(static_cast<float>(canvas_w) / vw, static_cast<float>(canvas_h) / vh) * 0.90f;
    float user_s = clamp_f(scale, 0.01f, 100.0f) * fit_s;

    float scene_cx = scene.view_x + vw * 0.5f;
    float scene_cy = scene.view_y + vh * 0.5f;
    float canvas_cx = static_cast<float>(canvas_w) * 0.5f + pos_x;
    float canvas_cy = static_cast<float>(canvas_h) * 0.5f + pos_y;

    Mat2D view_xform = Mat2D::translate(canvas_cx, canvas_cy) *
                       Mat2D::rotate_deg(rotate_deg) *
                       Mat2D::scale(user_s, user_s) *
                       Mat2D::translate(-scene_cx, -scene_cy);

    const bool has_global_trim = (mods.trim_start > 0.01f || mods.trim_end < 99.99f || std::abs(mods.trim_offset) > 0.01f);
    const int  stroke_prec     = active_stroke_precision();
    const float flat_tol       = (stroke_prec == 0) ? 0.75f : ((stroke_prec == 2) ? 0.15f : 0.35f);

    std::vector<Vec2>     tmp_v;
    std::vector<uint32_t> tmp_i;

    for (const auto& shape : scene.shapes) {
        if (shape.node_kind == ShapeNodeKind::MaskedGroupBegin) {
            DrawBatchGPU cmd{};
            cmd.cmd       = BatchCmd::MaskBeginContent;
            cmd.mask_mode = shape.mask_mode;
            out_mesh.batches.push_back(std::move(cmd));
            continue;
        }
        if (shape.node_kind == ShapeNodeKind::MaskedGroupMatte) {
            DrawBatchGPU cmd{};
            cmd.cmd       = BatchCmd::MaskBeginMatte;
            cmd.mask_mode = shape.mask_mode;
            out_mesh.batches.push_back(std::move(cmd));
            continue;
        }
        if (shape.node_kind == ShapeNodeKind::MaskedGroupEnd) {
            DrawBatchGPU cmd{};
            cmd.cmd       = BatchCmd::MaskComposite;
            cmd.mask_mode = shape.mask_mode;
            out_mesh.batches.push_back(std::move(cmd));
            continue;
        }

        if (shape.contours.empty()) continue;
        float shape_op = clamp_f(shape.opacity * global_opacity, 0.0f, 1.0f);
        if (shape_op <= 1e-4f) continue;

        Mat2D xform = view_xform * shape.transform;
        float stroke_xform_scale = xform.avg_scale();

        std::vector<Polyline2D> polys;
        polys.reserve(shape.contours.size());
        for (const auto& c : shape.contours) {
            Polyline2D pl = flatten_contour(c, xform, flat_tol);
            if (pl.pts.size() >= 2) polys.push_back(std::move(pl));
        }
        if (polys.empty()) continue;

        float bx0 = 1e30f, by0 = 1e30f, bx1 = -1e30f, by1 = -1e30f;
        for (const auto& pl : polys) {
            for (const auto& p : pl.pts) {
                bx0 = (std::min)(bx0, p.x); by0 = (std::min)(by0, p.y);
                bx1 = (std::max)(bx1, p.x); by1 = (std::max)(by1, p.y);
            }
        }
        float bw = (std::max)(bx1 - bx0, 1e-3f);
        float bh = (std::max)(by1 - by0, 1e-3f);

        if (std::abs(mods.path_offset) > 1e-4f) {
            polys = apply_path_offset(polys, mods.path_offset * clamp_f(scale, 0.05f, 20.0f));
        }
        if (std::abs(mods.wiggle_amp) > 1e-4f) {
            polys = apply_path_wiggle(polys, mods.wiggle_amp * clamp_f(scale, 0.05f, 20.0f), mods.wiggle_freq, mods.wiggle_phase);
        }

        std::vector<Polyline2D> active_polys = polys;
        if (shape.has_trim) {
            active_polys = apply_trim_paths(active_polys, shape.trim_start, shape.trim_end, shape.trim_offset, shape.trim_indiv);
        }
        if (has_global_trim) {
            active_polys = apply_trim_paths(active_polys, mods.trim_start, mods.trim_end, mods.trim_offset, false);
        }
        if (active_polys.empty()) continue;

        auto emit_clip_geom = [&](const std::vector<Vec2>& verts, const std::vector<uint32_t>& inds,
                                  BatchCmd cmd_kind, uint8_t ref_val) {
            if (verts.empty() || inds.size() < 3) return;
            uint32_t base_v = static_cast<uint32_t>(out_mesh.vertices.size());
            uint32_t base_i = static_cast<uint32_t>(out_mesh.indices.size());
            out_mesh.vertices.reserve(out_mesh.vertices.size() + verts.size());
            for (const auto& v : verts) {
                VecVertexGPU gv{};
                gv.pos[0] = v.x; gv.pos[1] = v.y;
                gv.local[0] = 0.0f; gv.local[1] = 0.0f;
                gv.color[0] = 1.0f; gv.color[1] = 1.0f; gv.color[2] = 1.0f; gv.color[3] = 1.0f;
                out_mesh.vertices.push_back(gv);
            }
            out_mesh.indices.reserve(out_mesh.indices.size() + inds.size());
            for (uint32_t idx : inds) {
                out_mesh.indices.push_back(base_v + idx);
            }
            DrawBatchGPU b{};
            b.cmd          = cmd_kind;
            b.clip_ref_val = ref_val;
            b.index_offset = base_i;
            b.index_count  = static_cast<uint32_t>(inds.size());
            out_mesh.batches.push_back(std::move(b));
        };

        // Hardware 4xMSAA Stencil Clipping (SVG <clipPath>, Lottie Precomp bounds, Lottie Vector Masks)
        bool has_active_clip = false;
        if (!shape.clips.empty()) {
            const auto& first_clip = shape.clips[0];
            const bool first_sub = (first_clip.op == ClipCombineOp::Subtract && !first_clip.inverted) ||
                                   (first_clip.op == ClipCombineOp::Add      &&  first_clip.inverted) ||
                                   (first_clip.op == ClipCombineOp::Intersect && first_clip.inverted);
            uint8_t cur_ref = 1u;

            DrawBatchGPU clr{};
            clr.cmd           = BatchCmd::ClipClear;
            clr.clip_init_val = first_sub ? 1u : 0u;
            out_mesh.batches.push_back(std::move(clr));

            for (size_t ci = 0; ci < shape.clips.size(); ++ci) {
                const auto& cr = shape.clips[ci];
                if (cr.contours.empty()) continue;

                Mat2D cxform = cr.object_bbox_units
                    ? (Mat2D::translate(bx0, by0) * Mat2D::scale(bw, bh) * cr.transform)
                    : (view_xform * cr.transform);

                std::vector<Polyline2D> cpolys;
                cpolys.reserve(cr.contours.size());
                for (const auto& cc : cr.contours) {
                    Polyline2D cpl = flatten_contour(cc, cxform, flat_tol);
                    if (cpl.pts.size() >= 3) {
                        cpl.closed = true;
                        cpolys.push_back(std::move(cpl));
                    }
                }
                if (cpolys.empty()) continue;

                tmp_v.clear();
                tmp_i.clear();
                triangulate_polygons_earcut(cpolys, cr.fill_rule, tmp_v, tmp_i);
                if (tmp_v.empty() || tmp_i.size() < 3) continue;

                if (ci == 0) {
                    if (first_sub) {
                        emit_clip_geom(tmp_v, tmp_i, BatchCmd::ClipWriteSub, 0u);
                    } else {
                        emit_clip_geom(tmp_v, tmp_i, BatchCmd::ClipWriteAdd, cur_ref);
                    }
                } else {
                    if ((cr.op == ClipCombineOp::Add && !cr.inverted) ||
                        (cr.op == ClipCombineOp::Subtract && cr.inverted)) {
                        emit_clip_geom(tmp_v, tmp_i, BatchCmd::ClipWriteAdd, cur_ref);
                    } else if ((cr.op == ClipCombineOp::Subtract && !cr.inverted) ||
                               (cr.op == ClipCombineOp::Add && cr.inverted) ||
                               (cr.op == ClipCombineOp::Intersect && cr.inverted)) {
                        emit_clip_geom(tmp_v, tmp_i, BatchCmd::ClipWriteSub, 0u);
                    } else if (cr.op == ClipCombineOp::Intersect && cur_ref < 254u) {
                        emit_clip_geom(tmp_v, tmp_i, BatchCmd::ClipWriteIntersect, cur_ref);
                        cur_ref = static_cast<uint8_t>(cur_ref + 1u);
                    }
                }
            }

            DrawBatchGPU en{};
            en.cmd          = BatchCmd::ClipEnable;
            en.clip_ref_val = cur_ref;
            out_mesh.batches.push_back(std::move(en));
            has_active_clip = true;
        }

        auto emit_batch = [&](const std::vector<Vec2>& verts, const std::vector<uint32_t>& inds,
                              const PaintDef& paint_in, float op, float boost) {
            if (verts.empty() || inds.size() < 3 || op <= 1e-4f) return;

            PaintDef paint = paint_in;
            if (!paint.object_bbox_units && (paint.kind == PaintKind::LinearGradient || paint.kind == PaintKind::RadialGradient)) {
                Vec2 g0 = xform.apply({ paint.x0, paint.y0 });
                Vec2 g1 = xform.apply({ paint.x1, paint.y1 });
                paint.x0 = g0.x; paint.y0 = g0.y;
                paint.x1 = g1.x; paint.y1 = g1.y;
                paint.radius *= stroke_xform_scale;
            }

            uint32_t base_v = static_cast<uint32_t>(out_mesh.vertices.size());
            uint32_t base_i = static_cast<uint32_t>(out_mesh.indices.size());

            out_mesh.vertices.reserve(out_mesh.vertices.size() + verts.size());
            for (const auto& v : verts) {
                VecVertexGPU gv{};
                gv.pos[0] = v.x;
                gv.pos[1] = v.y;
                if (paint.object_bbox_units) {
                    gv.local[0] = (v.x - bx0) / bw;
                    gv.local[1] = (v.y - by0) / bh;
                } else {
                    gv.local[0] = v.x;
                    gv.local[1] = v.y;
                }
                gv.color[0] = 1.0f; gv.color[1] = 1.0f; gv.color[2] = 1.0f; gv.color[3] = 1.0f;
                out_mesh.vertices.push_back(gv);
            }

            out_mesh.indices.reserve(out_mesh.indices.size() + inds.size());
            for (uint32_t idx : inds) {
                out_mesh.indices.push_back(base_v + idx);
            }

            DrawBatchGPU batch{};
            batch.cmd          = BatchCmd::Draw;
            batch.index_offset = base_i;
            batch.index_count  = static_cast<uint32_t>(inds.size());
            batch.paint        = std::move(paint);
            batch.opacity      = op;
            batch.hdr_boost    = boost;
            out_mesh.batches.push_back(std::move(batch));
        };

        // 1. Fill Pass (O(N log N) Earcut with Holes)
        if (shape.fill.kind != PaintKind::None && shape.fill_opacity > 1e-4f) {
            tmp_v.clear();
            tmp_i.clear();
            triangulate_polygons_earcut(active_polys, shape.fill_rule, tmp_v, tmp_i);
            emit_batch(tmp_v, tmp_i, shape.fill, shape_op * shape.fill_opacity, shape.hdr_boost * hdr_boost);
        }

        float eff_sw = shape.stroke_width * stroke_xform_scale * clamp_f(mods.stroke_scale, 0.0f, 50.0f);
        if (shape.stroke.kind != PaintKind::None && eff_sw > 0.05f && shape.stroke_opacity > 1e-4f) {
            std::vector<float> dashes;
            float dash_off = 0.0f;
            if (mods.dash_len > 0.05f) {
                float gap = (mods.dash_gap > 0.05f) ? mods.dash_gap : mods.dash_len;
                dashes.push_back(mods.dash_len * clamp_f(scale, 0.05f, 20.0f));
                dashes.push_back(gap * clamp_f(scale, 0.05f, 20.0f));
                dash_off = mods.dash_offset * clamp_f(scale, 0.05f, 20.0f);
            } else if (!shape.dash_array.empty()) {
                dashes.reserve(shape.dash_array.size());
                for (float d : shape.dash_array) dashes.push_back(d * stroke_xform_scale);
                dash_off = (shape.dash_offset + mods.dash_offset) * stroke_xform_scale;
            }

            std::vector<Polyline2D> stroke_polys = dashes.empty()
                ? active_polys
                : apply_dash_pattern(active_polys, dashes, dash_off);

            tmp_v.clear();
            tmp_i.clear();
            expand_stroke_polylines(stroke_polys, eff_sw, shape.line_cap, shape.line_join, shape.miter_limit, tmp_v, tmp_i);
            emit_batch(tmp_v, tmp_i, shape.stroke, shape_op * shape.stroke_opacity, shape.hdr_boost * hdr_boost);
        }

        if (has_active_clip) {
            DrawBatchGPU dis{};
            dis.cmd = BatchCmd::ClipDisable;
            out_mesh.batches.push_back(std::move(dis));
        }
    }
}

void build_preset_scene(int preset, float time_sec, VectorScene& out_scene) {
    out_scene = VectorScene{};
    out_scene.view_x = 0.0f;
    out_scene.view_y = 0.0f;
    out_scene.view_w = 512.0f;
    out_scene.view_h = 512.0f;
    out_scene.fps    = 60.0f;
    out_scene.duration_sec = 4.0f;
    out_scene.layer_count  = 3;
    out_scene.valid        = true;

    preset = clamp_i(preset, 0, 2);

    if (preset == 0) {
        VectorShape bg;
        add_circle_contour(bg, 256.0f, 256.0f, 210.0f, 210.0f);
        // Inner cutout hole to exercise Earcut hole bridging!
        add_circle_contour(bg, 256.0f, 256.0f, 178.0f, 178.0f);
        bg.fill_rule = FillRule::EvenOdd;
        bg.fill.kind = PaintKind::LinearGradient;
        bg.fill.object_bbox_units = true;
        bg.fill.x0 = 0.0f; bg.fill.y0 = 0.0f; bg.fill.x1 = 1.0f; bg.fill.y1 = 1.0f;
        bg.fill.stops = {
            { 0.0f, ColorRGBA::from_srgb_u8(56, 204, 255) },
            { 0.5f, ColorRGBA::from_srgb_u8(128, 96, 255) },
            { 1.0f, ColorRGBA::from_srgb_u8(255, 64, 152) }
        };
        bg.stroke.kind  = PaintKind::Solid;
        bg.stroke.solid = ColorRGBA::from_srgb_u8(245, 248, 255);
        bg.stroke_width = 4.0f;
        bg.line_cap     = LineCap::Round;
        bg.line_join    = LineJoin::Round;
        out_scene.shapes.push_back(std::move(bg));

        VectorShape star;
        add_star_polygon_contour(star, 256.0f, 256.0f, 145.0f, 145.0f, 5, 0.44f, true);
        star.transform = Mat2D::translate(256.0f, 256.0f) * Mat2D::rotate_deg(time_sec * 18.0f) * Mat2D::translate(-256.0f, -256.0f);
        star.fill.kind = PaintKind::RadialGradient;
        star.fill.object_bbox_units = true;
        star.fill.x0 = 0.5f; star.fill.y0 = 0.45f; star.fill.radius = 0.55f;
        star.fill.stops = {
            { 0.0f, ColorRGBA::from_srgb_u8(255, 248, 196) },
            { 0.6f, ColorRGBA::from_srgb_u8(255, 176, 48) },
            { 1.0f, ColorRGBA::from_srgb_u8(240, 72, 112) }
        };
        star.stroke.kind  = PaintKind::Solid;
        star.stroke.solid = ColorRGBA::from_srgb_u8(255, 255, 255);
        star.stroke_width = 6.0f;
        star.line_join    = LineJoin::Round;
        star.hdr_boost    = 1.25f;
        out_scene.shapes.push_back(std::move(star));
    } else if (preset == 1) {
        for (int i = 0; i < 3; ++i) {
            VectorShape ring;
            float r = 90.0f + static_cast<float>(i) * 58.0f;
            add_circle_contour(ring, 256.0f, 256.0f, r, r);
            ring.stroke.kind = PaintKind::Solid;
            ring.stroke.solid = (i == 0) ? ColorRGBA::from_srgb_u8(64, 224, 255)
                              : ((i == 1) ? ColorRGBA::from_srgb_u8(255, 110, 199) : ColorRGBA::from_srgb_u8(255, 220, 96));
            ring.stroke_width = 14.0f - static_cast<float>(i) * 2.5f;
            ring.line_cap = LineCap::Round;
            ring.has_trim = true;
            ring.trim_start = 10.0f;
            ring.trim_end   = 75.0f;
            ring.trim_offset = std::fmod(time_sec * (35.0f - static_cast<float>(i) * 14.0f) + static_cast<float>(i) * 33.0f, 100.0f);
            ring.hdr_boost = 1.4f;
            out_scene.shapes.push_back(std::move(ring));
        }
    } else {
        VectorShape diamond;
        add_star_polygon_contour(diamond, 256.0f, 256.0f, 195.0f, 195.0f, 4, 0.28f, true);
        diamond.transform = Mat2D::translate(256.0f, 256.0f) * Mat2D::rotate_deg(time_sec * 12.0f) * Mat2D::translate(-256.0f, -256.0f);
        diamond.fill.kind = PaintKind::LinearGradient;
        diamond.fill.object_bbox_units = true;
        diamond.fill.x0 = 0.0f; diamond.fill.y0 = 0.0f; diamond.fill.x1 = 0.0f; diamond.fill.y1 = 1.0f;
        diamond.fill.stops = {
            { 0.0f, ColorRGBA::from_srgb_u8(96, 240, 220) },
            { 1.0f, ColorRGBA::from_srgb_u8(36, 98, 220) }
        };
        diamond.stroke.kind = PaintKind::Solid;
        diamond.stroke.solid = ColorRGBA::from_srgb_u8(255, 255, 255);
        diamond.stroke_width = 5.0f;
        diamond.line_join = LineJoin::Miter;
        out_scene.shapes.push_back(std::move(diamond));

        VectorShape frame;
        add_rounded_rect_contour(frame, 256.0f, 256.0f, 320.0f, 320.0f, 48.0f);
        frame.stroke.kind = PaintKind::Solid;
        frame.stroke.solid = ColorRGBA::from_srgb_u8(255, 210, 90);
        frame.stroke_width = 8.0f;
        frame.line_cap = LineCap::Round;
        frame.dash_array = { 28.0f, 14.0f };
        frame.dash_offset = time_sec * 40.0f;
        out_scene.shapes.push_back(std::move(frame));
    }
}

void build_parametric_shape_scene(const ShapeLayerRequest& req, float , VectorScene& out_scene) {
    out_scene = VectorScene{};
    out_scene.view_x = -256.0f;
    out_scene.view_y = -256.0f;
    out_scene.view_w = 512.0f;
    out_scene.view_h = 512.0f;
    out_scene.fps    = 60.0f;
    out_scene.layer_count = 1;
    out_scene.valid  = true;

    VectorShape sh;
    float w = clamp_f(req.size_w, 8.0f, 4096.0f);
    float h = clamp_f(req.size_h, 8.0f, 4096.0f);
    int stype = clamp_i(req.shape_type, 0, 4);

    if (stype == 0) {
        add_rounded_rect_contour(sh, 0.0f, 0.0f, w, h, req.corner_radius);
    } else if (stype == 1) {
        add_star_polygon_contour(sh, 0.0f, 0.0f, w * 0.5f, h * 0.5f, req.points, req.inner_ratio, true);
    } else if (stype == 2) {
        add_star_polygon_contour(sh, 0.0f, 0.0f, w * 0.5f, h * 0.5f, req.points, 1.0f, false);
    } else if (stype == 3) {
        add_circle_contour(sh, 0.0f, 0.0f, w * 0.5f, h * 0.5f);
        float ir = clamp_f(req.inner_ratio, 0.1f, 0.92f);
        add_circle_contour(sh, 0.0f, 0.0f, w * 0.5f * ir, h * 0.5f * ir);
        sh.fill_rule = FillRule::EvenOdd;
    } else {
        int teeth = clamp_i(req.points, 4, 32);
        float r_out = w * 0.5f;
        float r_in  = r_out * clamp_f(req.inner_ratio, 0.25f, 0.92f);
        PathSubContour c;
        c.closed = true;
        std::vector<Vec2> pts;
        pts.reserve(static_cast<size_t>(teeth) * 4);
        for (int i = 0; i < teeth; ++i) {
            float a0 = kTwoPi * (static_cast<float>(i) + 0.00f) / static_cast<float>(teeth);
            float a1 = kTwoPi * (static_cast<float>(i) + 0.22f) / static_cast<float>(teeth);
            float a2 = kTwoPi * (static_cast<float>(i) + 0.45f) / static_cast<float>(teeth);
            float a3 = kTwoPi * (static_cast<float>(i) + 0.72f) / static_cast<float>(teeth);
            pts.push_back({ std::cos(a0) * r_in,  std::sin(a0) * r_in });
            pts.push_back({ std::cos(a1) * r_out, std::sin(a1) * r_out });
            pts.push_back({ std::cos(a2) * r_out, std::sin(a2) * r_out });
            pts.push_back({ std::cos(a3) * r_in,  std::sin(a3) * r_in });
        }
        for (size_t i = 0; i < pts.size(); ++i) {
            c.segs.push_back({ SegKind::Line, pts[i], pts[(i + 1) % pts.size()], {}, {} });
        }
        sh.contours.push_back(std::move(c));
    }

    ColorRGBA c1 = ColorRGBA::from_srgb_f(req.fill_rgb1[0], req.fill_rgb1[1], req.fill_rgb1[2], 1.0f);
    ColorRGBA c2 = ColorRGBA::from_srgb_f(req.fill_rgb2[0], req.fill_rgb2[1], req.fill_rgb2[2], 1.0f);
    if (req.fill_mode == 0) {
        sh.fill.kind  = PaintKind::Solid;
        sh.fill.solid = c1;
    } else if (req.fill_mode == 1) {
        float rad = req.grad_angle * kDegToRad;
        float dx = std::cos(rad) * 0.5f;
        float dy = std::sin(rad) * 0.5f;
        sh.fill.kind = PaintKind::LinearGradient;
        sh.fill.object_bbox_units = true;
        sh.fill.x0 = 0.5f - dx; sh.fill.y0 = 0.5f - dy;
        sh.fill.x1 = 0.5f + dx; sh.fill.y1 = 0.5f + dy;
        sh.fill.stops = { { 0.0f, c1 }, { 1.0f, c2 } };
    } else if (req.fill_mode == 2) {
        sh.fill.kind = PaintKind::RadialGradient;
        sh.fill.object_bbox_units = true;
        sh.fill.x0 = 0.5f; sh.fill.y0 = 0.5f; sh.fill.radius = 0.55f;
        sh.fill.stops = { { 0.0f, c1 }, { 1.0f, c2 } };
    } else {
        sh.fill.kind = PaintKind::None;
    }
    sh.fill_opacity = clamp_f(req.fill_opacity, 0.0f, 1.0f);

    if (req.stroke_width > 0.05f) {
        sh.stroke.kind  = PaintKind::Solid;
        sh.stroke.solid = ColorRGBA::from_srgb_f(req.stroke_rgb[0], req.stroke_rgb[1], req.stroke_rgb[2], 1.0f);
        sh.stroke_width = req.stroke_width;
        sh.line_cap     = static_cast<LineCap>(clamp_i(req.line_cap, 0, 2));
        sh.line_join    = static_cast<LineJoin>(clamp_i(req.line_join, 0, 2));
        sh.hdr_boost    = clamp_f(req.stroke_hdr, 0.1f, 16.0f);
    }

    out_scene.shapes.push_back(std::move(sh));
}

}
