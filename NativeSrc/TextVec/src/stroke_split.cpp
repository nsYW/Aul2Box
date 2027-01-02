#include "stroke_split.hpp"

#include <numeric>

namespace textvec {

namespace {

struct RingInfo {
    std::vector<Vec2> pts;
    double            signed_area = 0.0;
    double            abs_area    = 0.0;
    float             min_x       = 0.0f;
    float             min_y       = 0.0f;
    float             max_x       = 0.0f;
    float             max_y       = 0.0f;
};

void flatten_quad_rec(Vec2 p0, Vec2 p1, Vec2 p2, float tol_sq, int depth, int max_depth, std::vector<Vec2>& out) {
    Vec2 mid = (p0 + p2) * 0.5f;
    Vec2 d   = p1 - mid;
    if (depth >= max_depth || len2_sq(d) <= tol_sq) {
        out.push_back(p2);
        return;
    }
    Vec2 p01  = (p0 + p1) * 0.5f;
    Vec2 p12  = (p1 + p2) * 0.5f;
    Vec2 p012 = (p01 + p12) * 0.5f;
    flatten_quad_rec(p0, p01, p012, tol_sq, depth + 1, max_depth, out);
    flatten_quad_rec(p012, p12, p2, tol_sq, depth + 1, max_depth, out);
}

void flatten_cubic_rec(Vec2 p0, Vec2 p1, Vec2 p2, Vec2 p3, float tol_sq, int depth, int max_depth, std::vector<Vec2>& out) {
    // Distance of control points from chord p0->p3
    Vec2 chord = p3 - p0;
    float c2   = len2_sq(chord);
    float d1_sq = 0.0f, d2_sq = 0.0f;
    if (c2 > 1e-8f) {
        float cr1 = cross2(p1 - p0, chord);
        float cr2 = cross2(p2 - p0, chord);
        d1_sq = (cr1 * cr1) / c2;
        d2_sq = (cr2 * cr2) / c2;
    } else {
        d1_sq = len2_sq(p1 - p0);
        d2_sq = len2_sq(p2 - p0);
    }
    if (depth >= max_depth || (d1_sq <= tol_sq && d2_sq <= tol_sq)) {
        out.push_back(p3);
        return;
    }
    Vec2 p01   = (p0 + p1) * 0.5f;
    Vec2 p12   = (p1 + p2) * 0.5f;
    Vec2 p23   = (p2 + p3) * 0.5f;
    Vec2 p012  = (p01 + p12) * 0.5f;
    Vec2 p123  = (p12 + p23) * 0.5f;
    Vec2 p0123 = (p012 + p123) * 0.5f;
    flatten_cubic_rec(p0, p01, p012, p0123, tol_sq, depth + 1, max_depth, out);
    flatten_cubic_rec(p0123, p123, p23, p3, tol_sq, depth + 1, max_depth, out);
}

std::vector<Vec2> flatten_subcontour(const PathSubContour& c, float flat_tol, int max_depth) {
    std::vector<Vec2> raw;
    if (c.segs.empty()) return raw;
    raw.reserve(c.segs.size() * 4 + 4);
    raw.push_back(c.segs[0].p0);
    const float tol_sq = flat_tol * flat_tol;
    for (const auto& s : c.segs) {
        if (s.kind == SegKind::Line) {
            raw.push_back(s.p1);
        } else if (s.kind == SegKind::Quad) {
            flatten_quad_rec(s.p0, s.p1, s.p2, tol_sq, 0, max_depth, raw);
        } else {
            flatten_cubic_rec(s.p0, s.p1, s.p2, s.p3, tol_sq, 0, max_depth, raw);
        }
    }

    // Deduplicate consecutive near-identical vertices
    std::vector<Vec2> clean;
    clean.reserve(raw.size());
    for (const auto& p : raw) {
        if (clean.empty() || len2_sq(p - clean.back()) > 1e-4f) {
            clean.push_back(p);
        }
    }
    while (clean.size() >= 2 && len2_sq(clean.front() - clean.back()) <= 1e-4f) {
        clean.pop_back();
    }
    return clean;
}

double compute_signed_area(const std::vector<Vec2>& pts) noexcept {
    const size_t n = pts.size();
    if (n < 3) return 0.0;
    double a = 0.0;
    for (size_t i = 0, j = n - 1; i < n; j = i++) {
        a += static_cast<double>(pts[j].x) * static_cast<double>(pts[i].y)
           - static_cast<double>(pts[i].x) * static_cast<double>(pts[j].y);
    }
    return 0.5 * a;
}

void compute_bbox(const std::vector<Vec2>& pts, float& min_x, float& min_y, float& max_x, float& max_y) noexcept {
    if (pts.empty()) {
        min_x = min_y = max_x = max_y = 0.0f;
        return;
    }
    min_x = max_x = pts[0].x;
    min_y = max_y = pts[0].y;
    for (size_t i = 1; i < pts.size(); ++i) {
        min_x = (std::min)(min_x, pts[i].x);
        min_y = (std::min)(min_y, pts[i].y);
        max_x = (std::max)(max_x, pts[i].x);
        max_y = (std::max)(max_y, pts[i].y);
    }
}

bool point_in_ring(Vec2 pt, const std::vector<Vec2>& ring) noexcept {
    const size_t n = ring.size();
    if (n < 3) return false;
    bool inside = false;
    for (size_t i = 0, j = n - 1; i < n; j = i++) {
        const float yi = ring[i].y;
        const float yj = ring[j].y;
        if (((yi > pt.y) != (yj > pt.y))) {
            const float denom = yj - yi;
            const float x_int = (ring[j].x - ring[i].x) * (pt.y - yi) / denom + ring[i].x;
            if (pt.x < x_int) {
                inside = !inside;
            }
        }
    }
    return inside;
}

bool ring_contained_in(const RingInfo& inner, const RingInfo& outer) noexcept {
    constexpr float kEps = 0.35f;
    if (inner.min_x < outer.min_x - kEps || inner.max_x > outer.max_x + kEps ||
        inner.min_y < outer.min_y - kEps || inner.max_y > outer.max_y + kEps) {
        return false;
    }
    const size_t n = inner.pts.size();
    if (n < 3) return false;

    // Majority vote across up to 5 evenly spaced vertices + centroid for grazing-touch robustness
    int inside_cnt = 0;
    int total_cnt  = 0;
    const size_t samples = (std::min<size_t>)(n, 5);
    for (size_t s = 0; s < samples; ++s) {
        const size_t idx = (s * n) / samples;
        if (point_in_ring(inner.pts[idx], outer.pts)) ++inside_cnt;
        ++total_cnt;
    }
    return (inside_cnt * 2) > total_cnt;
}

// Segment-segment intersection helpers for Mode 1 concave partitioning

int orient_sign(Vec2 a, Vec2 b, Vec2 c, float eps = 1e-4f) noexcept {
    const float cr = cross2(b - a, c - a);
    if (cr > eps)  return  1;
    if (cr < -eps) return -1;
    return 0;
}

bool segments_intersect_strict_or_touch(Vec2 a, Vec2 b, Vec2 c, Vec2 d) noexcept {
    // Fast AABB reject
    if ((std::max)(a.x, b.x) < (std::min)(c.x, d.x) - 1e-4f ||
        (std::max)(c.x, d.x) < (std::min)(a.x, b.x) - 1e-4f ||
        (std::max)(a.y, b.y) < (std::min)(c.y, d.y) - 1e-4f ||
        (std::max)(c.y, d.y) < (std::min)(a.y, b.y) - 1e-4f) {
        return false;
    }
    const int o1 = orient_sign(a, b, c);
    const int o2 = orient_sign(a, b, d);
    const int o3 = orient_sign(c, d, a);
    const int o4 = orient_sign(c, d, b);
    if (o1 != o2 && o3 != o4) return true;

    auto on_seg = [](Vec2 p, Vec2 q, Vec2 r) noexcept {
        return r.x >= (std::min)(p.x, q.x) - 1e-4f && r.x <= (std::max)(p.x, q.x) + 1e-4f &&
               r.y >= (std::min)(p.y, q.y) - 1e-4f && r.y <= (std::max)(p.y, q.y) + 1e-4f;
    };
    if (o1 == 0 && on_seg(a, b, c)) return true;
    if (o2 == 0 && on_seg(a, b, d)) return true;
    if (o3 == 0 && on_seg(c, d, a)) return true;
    if (o4 == 0 && on_seg(c, d, b)) return true;
    return false;
}

bool ray_segment_hit(Vec2 ro, Vec2 rd, Vec2 a, Vec2 b, float& out_t, float& out_u) noexcept {
    const Vec2 e = b - a;
    const float denom = cross2(rd, e);
    if (std::abs(denom) < 1e-6f) return false;
    const Vec2 diff = a - ro;
    const float t = cross2(diff, e) / denom;
    const float u = cross2(diff, rd) / denom;
    if (t > 0.5f && u >= 0.0f && u <= 1.0f) {
        out_t = t;
        out_u = u;
        return true;
    }
    return false;
}

Vec2 sample_along_poly(const std::vector<Vec2>& pts, size_t start_idx, float dist, int step_dir) noexcept {
    const size_t n = pts.size();
    if (n == 0) return {};
    size_t cur = start_idx;
    float rem = dist;
    for (size_t iter = 0; iter < n; ++iter) {
        const size_t nxt = (step_dir > 0) ? ((cur + 1) % n) : ((cur + n - 1) % n);
        const Vec2 seg = pts[nxt] - pts[cur];
        const float sl = len2(seg);
        if (sl >= rem && sl > 1e-6f) {
            return pts[cur] + seg * (rem / sl);
        }
        rem -= sl;
        cur = nxt;
        if (rem <= 1e-4f) break;
    }
    return pts[cur];
}

// Compute interior angle (degrees, 0..360) for a positive-area polygon in Y-down space.
// Convex corners < 180 deg, reflex (concave) corners > 180 deg.
float interior_angle_deg(Vec2 d_in, Vec2 d_out) noexcept {
    const float cr = cross2(d_in, d_out);
    const float dt = dot2(d_in, d_out);
    if (cr < 0.0f) {
        return 180.0f + std::atan2(-cr, dt) * (180.0f / kPi);
    }
    return 180.0f - std::atan2(cr, dt) * (180.0f / kPi);
}

// Verify that vector v from vertex idx lies strictly inside the local interior cone of P (positive area, Y-down).
bool dir_in_interior_cone(const std::vector<Vec2>& P, size_t idx, Vec2 v) noexcept {
    const size_t n = P.size();
    const Vec2 e_prev = norm2(P[idx] - P[(idx + n - 1) % n]);
    const Vec2 e_next = norm2(P[(idx + 1) % n] - P[idx]);
    const Vec2 vn     = norm2(v);
    const float turn  = cross2(e_prev, e_next);
    const float c1    = cross2(e_prev, vn);
    const float c2    = cross2(e_next, vn);
    if (turn < 0.0f) {
        // Reflex corner: interior spans > 180 deg -> exterior is (c1 <= 0 && c2 <= 0)
        return (c1 > -1e-3f) || (c2 > -1e-3f);
    }
    // Convex/flat corner: interior requires both c1 > 0 && c2 > 0
    return (c1 > 1e-3f) && (c2 > 1e-3f);
}

bool chord_is_valid_interior(
    const std::vector<Vec2>& P,
    Vec2                     a,
    Vec2                     b,
    size_t                   skip_e0,
    size_t                   skip_e1,
    size_t                   skip_e2,
    size_t                   skip_e3) noexcept
{
    const size_t n = P.size();
    // Sample 3 interior points along chord
    const float ts[3] = { 0.2f, 0.5f, 0.8f };
    for (float t : ts) {
        Vec2 q = a + (b - a) * t;
        if (!point_in_ring(q, P)) return false;
    }
    // Ensure chord doesn't cross any non-adjacent polygon edge
    for (size_t k = 0; k < n; ++k) {
        if (k == skip_e0 || k == skip_e1 || k == skip_e2 || k == skip_e3) continue;
        if (segments_intersect_strict_or_touch(a, b, P[k], P[(k + 1) % n])) {
            return false;
        }
    }
    return true;
}

struct ReflexCandidate {
    size_t idx = 0;
    float  ang = 0.0f;
    Vec2   d_in_s{};
    Vec2   d_out_s{};
};

bool try_split_concave_once(
    const std::vector<Vec2>& P,
    float                    font_size,
    double                   min_piece_area,
    float                    reflex_thresh_deg,
    std::vector<Vec2>&       out_p1,
    std::vector<Vec2>&       out_p2)
{
    const size_t n = P.size();
    if (n < 6) return false;

    const double orig_area = compute_signed_area(P);
    if (orig_area < min_piece_area * 2.0) return false;

    float min_x, min_y, max_x, max_y;
    compute_bbox(P, min_x, min_y, max_x, max_y);
    const float glyph_dim     = (std::max)(max_x - min_x, max_y - min_y);
    const float arc_window    = clamp_f(font_size * 0.045f, 2.0f, 7.5f);
    const float min_arc_sep   = clamp_f(font_size * 0.14f,  6.0f, 24.0f);

    // Cumulative perimeter arc lengths
    std::vector<float> cum_arc(n + 1, 0.0f);
    for (size_t i = 0; i < n; ++i) {
        cum_arc[i + 1] = cum_arc[i] + len2(P[(i + 1) % n] - P[i]);
    }
    const float total_perim = cum_arc[n];
    if (total_perim < min_arc_sep * 2.5f) return false;

    // Estimate actual stroke width directly from ribbon geometry (t ~= 2 * Area / Perimeter)
    const float est_sw        = clamp_f(2.0f * static_cast<float>(orig_area) / (std::max)(total_perim, 1.0f),
                                        font_size * 0.055f, font_size * 0.17f);
    const float max_chord_rr  = clamp_f((std::min)(est_sw * 1.55f, font_size * 0.24f), 4.0f, glyph_dim * 0.48f);
    const float max_chord_re  = clamp_f((std::min)(est_sw * 1.35f, font_size * 0.21f), 4.0f, glyph_dim * 0.42f);

    auto cyclic_arc_dist = [&](size_t i, size_t j) noexcept {
        float d = std::abs(cum_arc[i] - cum_arc[j]);
        return (std::min)(d, total_perim - d);
    };

    // 1. Score all vertices for genuine macroscopic concavity (smoothed angle >= 218 deg)
    std::vector<float> eff_ang(n, 0.0f);
    std::vector<Vec2>  d_in_sm(n);
    std::vector<Vec2>  d_out_sm(n);

    for (size_t i = 0; i < n; ++i) {
        const Vec2 d_in_loc  = norm2(P[i] - P[(i + n - 1) % n]);
        const Vec2 d_out_loc = norm2(P[(i + 1) % n] - P[i]);
        const float ang_loc  = interior_angle_deg(d_in_loc, d_out_loc);

        const Vec2 p_back = sample_along_poly(P, i, arc_window, -1);
        const Vec2 p_fwd  = sample_along_poly(P, i, arc_window, +1);
        d_in_sm[i]        = norm2(P[i] - p_back);
        d_out_sm[i]       = norm2(p_fwd - P[i]);
        const float ang_s = interior_angle_deg(d_in_sm[i], d_out_sm[i]);

        if (ang_loc > 182.0f && ang_s >= reflex_thresh_deg) {
            eff_ang[i] = ang_s;
        }
    }

    // Non-maximum suppression along small curved fillets
    std::vector<ReflexCandidate> reflexes;
    const float nms_radius = arc_window * 0.85f;
    for (size_t i = 0; i < n; ++i) {
        if (eff_ang[i] < reflex_thresh_deg) continue;
        bool is_local_max = true;
        for (size_t j = 0; j < n; ++j) {
            if (i == j || eff_ang[j] < reflex_thresh_deg) continue;
            if (cyclic_arc_dist(i, j) < nms_radius) {
                if (eff_ang[j] > eff_ang[i] || (eff_ang[j] == eff_ang[i] && j < i)) {
                    is_local_max = false;
                    break;
                }
            }
        }
        if (is_local_max) {
            reflexes.push_back({ i, eff_ang[i], d_in_sm[i], d_out_sm[i] });
        }
    }

    if (reflexes.empty()) return false;

    float best_score = 1e30f;
    std::vector<Vec2> best_p1, best_p2;

    auto eval_split_polys = [&](std::vector<Vec2>&& cand1, std::vector<Vec2>&& cand2, float score) {
        if (score >= best_score) return;
        if (cand1.size() < 3 || cand2.size() < 3) return;
        const double a1 = compute_signed_area(cand1);
        const double a2 = compute_signed_area(cand2);
        if (a1 < min_piece_area || a2 < min_piece_area) return;
        if (std::abs((a1 + a2) - orig_area) > (std::max)(1.5, orig_area * 0.015)) return;

        auto piece_dims_ok = [&](const std::vector<Vec2>& poly) noexcept {
            float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
            compute_bbox(poly, x0, y0, x1, y1);
            const float pw = x1 - x0;
            const float ph = y1 - y0;
            const float min_short = (std::max)(3.0f, font_size * 0.045f);
            const float min_long  = (std::max)(6.0f, font_size * 0.14f);
            return (std::min)(pw, ph) >= min_short && (std::max)(pw, ph) >= min_long;
        };
        if (!piece_dims_ok(cand1) || !piece_dims_ok(cand2)) return;

        best_score = score;
        best_p1 = std::move(cand1);
        best_p2 = std::move(cand2);
    };

    auto make_vertex_split = [&](size_t ia, size_t ib, std::vector<Vec2>& p1, std::vector<Vec2>& p2) {
        if (ia > ib) std::swap(ia, ib);
        p1.clear(); p2.clear();
        p1.reserve(ib - ia + 1);
        for (size_t k = ia; k <= ib; ++k) p1.push_back(P[k]);
        p2.reserve(n - (ib - ia) + 1);
        for (size_t k = ib; k < n; ++k) p2.push_back(P[k]);
        for (size_t k = 0; k <= ia; ++k) p2.push_back(P[k]);
    };

    // Priority A: Reflex-to-Reflex chords (cuts symmetric crosses like 十 / 木 / 大 / 王)
    for (size_t a = 0; a < reflexes.size(); ++a) {
        for (size_t b = a + 1; b < reflexes.size(); ++b) {
            const size_t ia = reflexes[a].idx;
            const size_t ib = reflexes[b].idx;
            const size_t idx_gap = (std::min)((ib + n - ia) % n, (ia + n - ib) % n);
            if (idx_gap < 2) continue;
            if (cyclic_arc_dist(ia, ib) < min_arc_sep) continue;

            const Vec2 pa = P[ia];
            const Vec2 pb = P[ib];
            const float chord_len = len2(pb - pa);
            if (chord_len < 1.0f || chord_len > max_chord_rr) continue;
            if (!dir_in_interior_cone(P, ia, pb - pa)) continue;
            if (!dir_in_interior_cone(P, ib, pa - pb)) continue;

            const Vec2 chord_dir = norm2(pb - pa);
            const float align_a = (std::max)(std::abs(dot2(chord_dir, reflexes[a].d_in_s)),
                                             std::abs(dot2(chord_dir, reflexes[a].d_out_s)));
            const float align_b = (std::max)(std::abs(dot2(chord_dir, reflexes[b].d_in_s)),
                                             std::abs(dot2(chord_dir, reflexes[b].d_out_s)));
            // Reject diagonal bite cuts that are not aligned with either stroke wall
            if ((std::max)(align_a, align_b) < 0.78f) continue;

            if (!chord_is_valid_interior(P, pa, pb,
                                         (ia + n - 1) % n, ia,
                                         (ib + n - 1) % n, ib)) {
                continue;
            }

            const float align_avg = 0.5f * (align_a + align_b);
            const float score = chord_len / (0.65f + 0.35f * align_avg);
            if (score >= best_score) continue;

            std::vector<Vec2> c1, c2;
            make_vertex_split(ia, ib, c1, c2);
            eval_split_polys(std::move(c1), std::move(c2), score);
        }
    }

    // Priority B: Reflex-to-Opposite-Edge perpendicular neck cuts (cuts T-junctions like 丁 / 土 / 工 / 本)
    // Only consider if Priority A didn't already find a tighter reflex-to-reflex neck cut
    if (best_score > est_sw * 1.15f) {
        for (const auto& rc : reflexes) {
            const size_t ir = rc.idx;
            const Vec2 pr   = P[ir];
            const size_t e_prev = (ir + n - 1) % n;
            const size_t e_next = ir;

            // Strictly 2 true stroke-continuation ray directions (NO 45-degree diagonal bisector!)
            const Vec2 dirs[2] = {
                rc.d_in_s,
                Vec2(-rc.d_out_s.x, -rc.d_out_s.y)
            };

            for (const Vec2& dir : dirs) {
                if (len2_sq(dir) < 0.25f) continue;
                if (!dir_in_interior_cone(P, ir, dir)) continue;

                float hit_t = max_chord_re + 1.0f;
                float hit_u = 0.0f;
                size_t hit_edge = n;

                for (size_t k = 0; k < n; ++k) {
                    if (k == e_prev || k == e_next) continue;
                    float t = 0.0f, u = 0.0f;
                    if (ray_segment_hit(pr, dir, P[k], P[(k + 1) % n], t, u)) {
                        if (t < hit_t) {
                            hit_t    = t;
                            hit_u    = u;
                            hit_edge = k;
                        }
                    }
                }

                if (hit_edge >= n || hit_t < 1.0f || hit_t > max_chord_re) continue;
                const size_t ek0 = hit_edge;
                const size_t ek1 = (hit_edge + 1) % n;
                const Vec2 hit_edge_dir = norm2(P[ek1] - P[ek0]);
                // Reject shallow/glancing diagonal cuts against the opposite stroke wall
                if (len2_sq(hit_edge_dir) > 0.25f && std::abs(dot2(dir, hit_edge_dir)) > 0.52f) {
                    continue;
                }
                const Vec2 q = P[ek0] + (P[ek1] - P[ek0]) * hit_u;

                // Slight preference for reflex-to-reflex over reflex-to-edge
                const float score = hit_t * 1.15f;
                if (score >= best_score) continue;

                // Check if Q snaps close to an endpoint vertex of hit_edge
                if (len2(q - P[ek0]) < 0.75f || len2(q - P[ek1]) < 0.75f) {
                    const size_t iv = (len2(q - P[ek0]) < len2(q - P[ek1])) ? ek0 : ek1;
                    const size_t idx_gap = (std::min)((iv + n - ir) % n, (ir + n - iv) % n);
                    if (idx_gap < 2 || cyclic_arc_dist(ir, iv) < min_arc_sep) continue;
                    if (!chord_is_valid_interior(P, pr, P[iv], e_prev, e_next, (iv + n - 1) % n, iv)) continue;
                    std::vector<Vec2> c1, c2;
                    make_vertex_split(ir, iv, c1, c2);
                    eval_split_polys(std::move(c1), std::move(c2), score);
                } else {
                    if (!chord_is_valid_interior(P, pr, q, e_prev, e_next, hit_edge, hit_edge)) continue;
                    // Build two closed polygons by inserting Q on edge (hit_edge -> ek1):
                    // Poly 1: P[ir], P[ir+1], ..., P[hit_edge], Q
                    // Poly 2: Q, P[ek1], ..., P[ir]
                    std::vector<Vec2> c1, c2;
                    c1.reserve(n);
                    for (size_t k = ir; ; k = (k + 1) % n) {
                        c1.push_back(P[k]);
                        if (k == hit_edge) break;
                    }
                    c1.push_back(q);

                    c2.reserve(n);
                    c2.push_back(q);
                    for (size_t k = ek1; ; k = (k + 1) % n) {
                        c2.push_back(P[k]);
                        if (k == ir) break;
                    }
                    eval_split_polys(std::move(c1), std::move(c2), score);
                }
            }
        }
    }

    if (best_p1.empty() || best_p2.empty()) return false;
    out_p1 = std::move(best_p1);
    out_p2 = std::move(best_p2);
    return true;
}

std::vector<std::vector<Vec2>> subsplit_concave_polygon(const std::vector<Vec2>& outer, float font_size, int precision) {
    const double total_area = compute_signed_area(outer);
    const double sz_sq = static_cast<double>(font_size) * static_cast<double>(font_size);
    const double min_split_area = (std::max)(40.0, sz_sq * 0.025);
    if (total_area < min_split_area) {
        return { outer };
    }
    float ox0 = 0.0f, oy0 = 0.0f, ox1 = 0.0f, oy1 = 0.0f;
    compute_bbox(outer, ox0, oy0, ox1, oy1);
    if ((std::max)(ox1 - ox0, oy1 - oy0) < font_size * 0.28f) {
        return { outer };
    }

    const double min_piece_area = (std::max)(
        (std::max)(36.0, sz_sq * 0.010),
        total_area * 0.15);

    std::vector<std::vector<Vec2>> pieces;
    pieces.push_back(outer);

    const int   max_cuts          = (precision == 0) ? 2 : ((precision == 2) ? 5 : 3);
    const float reflex_thresh_deg = (precision == 0) ? 225.0f : ((precision == 2) ? 208.0f : 218.0f);
    for (int cut = 0; cut < max_cuts; ++cut) {
        // Pick the largest piece that can still be cleanly split
        std::vector<size_t> order(pieces.size());
        std::iota(order.begin(), order.end(), 0);
        std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
            return compute_signed_area(pieces[a]) > compute_signed_area(pieces[b]);
        });

        bool did_split = false;
        for (size_t idx : order) {
            std::vector<Vec2> p1, p2;
            if (try_split_concave_once(pieces[idx], font_size, min_piece_area, reflex_thresh_deg, p1, p2)) {
                pieces[idx] = std::move(p1);
                pieces.push_back(std::move(p2));
                did_split = true;
                break;
            }
        }
        if (!did_split) break;
    }

    return pieces;
}

void finalize_unit_bounds(StrokeUnit& u) noexcept {
    bool any = false;
    float min_x =  1e30f, min_y =  1e30f;
    float max_x = -1e30f, max_y = -1e30f;
    for (const auto& ring : u.rings) {
        for (const auto& p : ring) {
            if (!any) {
                min_x = max_x = p.x;
                min_y = max_y = p.y;
                any = true;
            } else {
                min_x = (std::min)(min_x, p.x);
                min_y = (std::min)(min_y, p.y);
                max_x = (std::max)(max_x, p.x);
                max_y = (std::max)(max_y, p.y);
            }
        }
    }
    if (!any) {
        u.min_x = u.min_y = u.max_x = u.max_y = u.cx = u.cy = u.w = u.h = 0.0f;
        return;
    }
    u.min_x = min_x;
    u.min_y = min_y;
    u.max_x = max_x;
    u.max_y = max_y;
    u.w  = u.max_x - u.min_x;
    u.h  = u.max_y - u.min_y;
    u.cx = 0.5f * (u.min_x + u.max_x);
    u.cy = 0.5f * (u.min_y + u.max_y);
}

struct ScanEdge {
    float y_min  = 0.0f;
    float y_max  = 0.0f;
    float x_top  = 0.0f;
    float inv_dy = 0.0f;
    float dx     = 0.0f;
    int   dir    = 1;
};

struct XHit {
    float x   = 0.0f;
    int   dir = 1;
};

inline uint8_t float_to_u8(float v) noexcept {
    if (!std::isfinite(v) || v <= 0.0f) return 0u;
    if (v >= 255.0f) return 255u;
    return static_cast<uint8_t>(std::lround(v));
}

} // anonymous namespace

std::shared_ptr<const StrokeSplitData> StrokeSplitEngine::get_or_split(
    TypographyEngine&   typo,
    const std::wstring& text,
    const std::wstring& font_name,
    float               font_size,
    float               weight,
    bool                italic,
    int                 split_mode)
{
    const float sz   = clamp_f(font_size, 8.0f, 1024.0f);
    const float wght = clamp_f(weight, 100.0f, 950.0f);
    const int   mode = (split_mode == 1) ? 1 : ((split_mode == 2) ? 2 : 0);
    const int   prec = active_stroke_precision();

    CacheKey key{};
    key.text        = text;
    key.font_name   = font_name.empty() ? L"Microsoft YaHei" : font_name;
    key.font_size_q = static_cast<int>(std::llround(sz * 10.0f));
    key.weight_q    = static_cast<int>(std::llround(wght));
    key.italic      = italic;
    key.split_mode  = mode;
    key.precision   = prec;

    {
        std::lock_guard<std::mutex> lk(m_mtx);
        auto it = m_cache.find(key);
        if (it != m_cache.end()) {
            m_lru.splice(m_lru.begin(), m_lru, it->second.lru_it);
            return it->second.data;
        }
    }

    auto result = std::make_shared<StrokeSplitData>();
    if (text.empty()) {
        return result;
    }

    std::vector<ExtractedGlyphContours> glyphs;
    float dw_layout_w = 0.0f, dw_layout_h = 0.0f;
    typo.extract_text_glyph_contours(text, key.font_name, sz, wght, italic, glyphs, dw_layout_w, dw_layout_h);

    const float flat_tol  = (prec == 0) ? clamp_f(sz * 0.0056f, 0.28f, 0.84f)
                          : (prec == 2) ? clamp_f(sz * 0.0012f, 0.06f, 0.18f)
                                        : clamp_f(sz * 0.0028f, 0.14f, 0.42f);
    const int   max_depth = (prec == 0) ? 6 : ((prec == 2) ? 10 : 8);

    // 1. Mode 0: Flatten contours, build containment tree per glyph, group outer + inner holes
    for (const auto& glyph : glyphs) {
        std::vector<RingInfo> rings;
        rings.reserve(glyph.contours.size());
        for (const auto& c : glyph.contours) {
            auto pts = flatten_subcontour(c, flat_tol, max_depth);
            if (pts.size() < 3) continue;
            const double sa = compute_signed_area(pts);
            if (std::abs(sa) < 0.05) continue;
            RingInfo ri{};
            ri.pts         = std::move(pts);
            ri.signed_area = sa;
            ri.abs_area    = std::abs(sa);
            compute_bbox(ri.pts, ri.min_x, ri.min_y, ri.max_x, ri.max_y);
            rings.push_back(std::move(ri));
        }
        if (rings.empty()) continue;

        // Sort largest area first so any enclosing parent precedes its children
        std::sort(rings.begin(), rings.end(), [](const RingInfo& a, const RingInfo& b) {
            return a.abs_area > b.abs_area;
        });

        const size_t nr = rings.size();
        std::vector<int> parent(nr, -1);
        std::vector<int> depth(nr, 0);

        for (size_t i = 0; i < nr; ++i) {
            for (int j = static_cast<int>(i) - 1; j >= 0; --j) {
                if (rings[static_cast<size_t>(j)].abs_area <= rings[i].abs_area) continue;
                if (ring_contained_in(rings[i], rings[static_cast<size_t>(j)])) {
                    parent[i] = j;
                    depth[i]  = depth[static_cast<size_t>(j)] + 1;
                    break;
                }
            }
        }

        // Map outer ring index -> unit index inside glyph_units
        std::vector<int> ring_to_unit(nr, -1);
        std::vector<StrokeUnit> glyph_units;

        for (size_t i = 0; i < nr; ++i) {
            if ((depth[i] & 1) == 0) {
                // Outer filled contour (normalize to positive area in Y-down space)
                if (rings[i].signed_area < 0.0) {
                    std::reverse(rings[i].pts.begin(), rings[i].pts.end());
                    rings[i].signed_area = -rings[i].signed_area;
                }
                StrokeUnit u{};
                u.char_idx = static_cast<int>(glyph.char_index);
                u.rings.push_back(std::move(rings[i].pts));
                ring_to_unit[i] = static_cast<int>(glyph_units.size());
                glyph_units.push_back(std::move(u));
            }
        }

        for (size_t i = 0; i < nr; ++i) {
            if ((depth[i] & 1) == 1 && parent[i] >= 0) {
                const int uid = ring_to_unit[static_cast<size_t>(parent[i])];
                if (uid >= 0 && uid < static_cast<int>(glyph_units.size())) {
                    // Hole contour (normalize to negative area in Y-down space)
                    if (rings[i].signed_area > 0.0) {
                        std::reverse(rings[i].pts.begin(), rings[i].pts.end());
                        rings[i].signed_area = -rings[i].signed_area;
                    }
                    glyph_units[static_cast<size_t>(uid)].rings.push_back(std::move(rings[i].pts));
                }
            }
        }

        // 2. Mode 2: Whole-Character Unit (merge all outer + hole rings of this glyph into 1 StrokeUnit)
        //    Mode 1: Concave Narrow-Neck Stroke Sub-Split on hole-free complex single-component contours
        //    Mode 0: Natural Connected Radicals / Contours (zero cutting)
        if (mode == 2) {
            const int cidx = static_cast<int>(glyph.char_index);
            if (!result->units.empty() && result->units.back().char_idx == cidx) {
                auto& dst_u = result->units.back();
                for (auto& u : glyph_units) {
                    for (auto& ring : u.rings) {
                        dst_u.rings.push_back(std::move(ring));
                    }
                }
                finalize_unit_bounds(dst_u);
            } else {
                StrokeUnit char_unit{};
                char_unit.char_idx = cidx;
                for (auto& u : glyph_units) {
                    for (auto& ring : u.rings) {
                        char_unit.rings.push_back(std::move(ring));
                    }
                }
                finalize_unit_bounds(char_unit);
                if (char_unit.w > 0.01f && char_unit.h > 0.01f) {
                    result->units.push_back(std::move(char_unit));
                }
            }
        } else {
            for (auto& u : glyph_units) {
                if (mode == 1 && u.rings.size() == 1) {
                    auto sub_polys = subsplit_concave_polygon(u.rings[0], sz, prec);
                    for (auto& sp : sub_polys) {
                        StrokeUnit su{};
                        su.char_idx = u.char_idx;
                        su.rings.push_back(std::move(sp));
                        finalize_unit_bounds(su);
                        if (su.w > 0.01f && su.h > 0.01f) {
                            result->units.push_back(std::move(su));
                        }
                    }
                } else {
                    finalize_unit_bounds(u);
                    if (u.w > 0.01f && u.h > 0.01f) {
                        result->units.push_back(std::move(u));
                    }
                }
            }
        }
    }

    // 3. Normalize coordinates so global ink bbox starts at (0, 0) -> [0..text_w] x [0..text_h]
    if (!result->units.empty()) {
        float g_min_x =  1e30f, g_min_y =  1e30f;
        float g_max_x = -1e30f, g_max_y = -1e30f;
        for (const auto& u : result->units) {
            g_min_x = (std::min)(g_min_x, u.min_x);
            g_min_y = (std::min)(g_min_y, u.min_y);
            g_max_x = (std::max)(g_max_x, u.max_x);
            g_max_y = (std::max)(g_max_y, u.max_y);
        }

        for (auto& u : result->units) {
            for (auto& ring : u.rings) {
                for (auto& p : ring) {
                    p.x -= g_min_x;
                    p.y -= g_min_y;
                }
            }
            finalize_unit_bounds(u);
        }

        result->min_x  = 0.0f;
        result->min_y  = 0.0f;
        result->max_x  = g_max_x - g_min_x;
        result->max_y  = g_max_y - g_min_y;
        result->text_w = result->max_x;
        result->text_h = result->max_y;

        // 4. Sort naturally in reading/writing order:
        //    by char_idx ascending, then (min_y * 0.65 + min_x) ascending
        std::stable_sort(result->units.begin(), result->units.end(), [](const StrokeUnit& a, const StrokeUnit& b) {
            if (a.char_idx != b.char_idx) return a.char_idx < b.char_idx;
            const float ka = a.min_y * 0.65f + a.min_x;
            const float kb = b.min_y * 0.65f + b.min_x;
            if (std::abs(ka - kb) > 1e-3f) return ka < kb;
            if (std::abs(a.min_y - b.min_y) > 1e-3f) return a.min_y < b.min_y;
            return a.min_x < b.min_x;
        });

        result->flat_meta.reserve(result->units.size() * 10);
        for (size_t i = 0; i < result->units.size(); ++i) {
            auto& u = result->units[i];
            u.id = static_cast<int>(i + 1);
            result->flat_meta.push_back(static_cast<double>(u.id));
            result->flat_meta.push_back(static_cast<double>(u.char_idx));
            result->flat_meta.push_back(static_cast<double>(u.cx));
            result->flat_meta.push_back(static_cast<double>(u.cy));
            result->flat_meta.push_back(static_cast<double>(u.min_x));
            result->flat_meta.push_back(static_cast<double>(u.min_y));
            result->flat_meta.push_back(static_cast<double>(u.max_x));
            result->flat_meta.push_back(static_cast<double>(u.max_y));
            result->flat_meta.push_back(static_cast<double>(u.w));
            result->flat_meta.push_back(static_cast<double>(u.h));
        }
    } else {
        result->text_w = dw_layout_w;
        result->text_h = dw_layout_h;
    }

    // 5. Insert into bounded LRU cache (max 32 entries)
    {
        std::lock_guard<std::mutex> lk(m_mtx);
        auto it = m_cache.find(key);
        if (it != m_cache.end()) {
            m_lru.splice(m_lru.begin(), m_lru, it->second.lru_it);
            return it->second.data;
        }
        while (m_cache.size() >= kMaxCacheEntries && !m_lru.empty()) {
            m_cache.erase(m_lru.back());
            m_lru.pop_back();
        }
        m_lru.push_front(key);
        m_cache.emplace(std::move(key), CacheEntry{ result, m_lru.begin() });
    }

    return result;
}

bool StrokeSplitEngine::render_units(
    uint8_t*                   dst_rgba,
    int                        w,
    int                        h,
    const StrokeSplitData&     data,
    uint8_t                    base_r,
    uint8_t                    base_g,
    uint8_t                    base_b,
    const StrokeUnitTransform* xforms,
    size_t                     xform_count,
    float                      origin_x,
    float                      origin_y)
{
    if (!dst_rgba || w <= 0 || h <= 0 || w > static_cast<int>(kMaxCanvasDim) || h > static_cast<int>(kMaxCanvasDim)) {
        return false;
    }

    // Always clear destination RGBA8 buffer cleanly to transparent (0, 0, 0, 0)
    const size_t total_bytes = static_cast<size_t>(w) * static_cast<size_t>(h) * 4ULL;
    std::memset(dst_rgba, 0, total_bytes);

    if (data.units.empty()) {
        return true;
    }

    // Center laid-out text in (w, h) + optional (origin_x, origin_y)
    const float safe_ox = safe_finite_f(origin_x, 0.0f);
    const float safe_oy = safe_finite_f(origin_y, 0.0f);
    const float base_ox = 0.5f * static_cast<float>(w) - 0.5f * data.text_w + safe_ox;
    const float base_oy = 0.5f * static_cast<float>(h) - 0.5f * data.text_h + safe_oy;

    constexpr int   kSubY    = 8;
    constexpr float kInvSubY = 1.0f / static_cast<float>(kSubY);

    std::vector<ScanEdge> edges;
    std::vector<XHit>     hits;
    std::vector<float>    row_cov;
    edges.reserve(256);
    hits.reserve(32);

    for (size_t ui = 0; ui < data.units.size(); ++ui) {
        const auto& unit = data.units[ui];
        StrokeUnitTransform xf{};
        if (xforms && ui < xform_count) {
            xf = xforms[ui];
        }

        const float unit_alpha = clamp_f(xf.alpha, 0.0f, 1.0f);
        if (unit_alpha <= 1e-4f) continue;
        const float sx_s = clamp_f(safe_finite_f(xf.sx, 1.0f), -1000.0f, 1000.0f);
        const float sy_s = clamp_f(safe_finite_f(xf.sy, 1.0f), -1000.0f, 1000.0f);
        if (std::abs(sx_s) <= 1e-4f || std::abs(sy_s) <= 1e-4f) continue;

        const float rad = safe_finite_f(xf.rot_deg, 0.0f) * kDegToRad;
        const float cs  = std::cos(rad);
        const float sn  = std::sin(rad);
        const float tx  = unit.cx + safe_finite_f(xf.dx, 0.0f) + base_ox;
        const float ty  = unit.cy + safe_finite_f(xf.dy, 0.0f) + base_oy;

        // Affine matrix mapping (px, py) -> screen (sx, sy) around unit local center (cx, cy):
        // lx = (px - cx) * sx_s,  ly = (py - cy) * sy_s
        // rx = lx * cs - ly * sn + tx
        // ry = lx * sn + ly * cs + ty
        const float m00 = sx_s * cs;
        const float m01 = -sy_s * sn;
        const float m10 = sx_s * sn;
        const float m11 = sy_s * cs;

        auto xform_pt = [&](Vec2 p) noexcept -> Vec2 {
            const float dx0 = p.x - unit.cx;
            const float dy0 = p.y - unit.cy;
            return { m00 * dx0 + m01 * dy0 + tx, m10 * dx0 + m11 * dy0 + ty };
        };

        edges.clear();
        float u_min_x =  1e30f, u_min_y =  1e30f;
        float u_max_x = -1e30f, u_max_y = -1e30f;

        for (const auto& ring : unit.rings) {
            const size_t nr = ring.size();
            if (nr < 3) continue;
            Vec2 prev = xform_pt(ring[nr - 1]);
            for (size_t i = 0; i < nr; ++i) {
                Vec2 cur = xform_pt(ring[i]);
                u_min_x = (std::min)(u_min_x, cur.x);
                u_min_y = (std::min)(u_min_y, cur.y);
                u_max_x = (std::max)(u_max_x, cur.x);
                u_max_y = (std::max)(u_max_y, cur.y);

                const float dy = cur.y - prev.y;
                if (std::abs(dy) > 1e-6f) {
                    ScanEdge e{};
                    if (dy > 0.0f) {
                        e.y_min  = prev.y;
                        e.y_max  = cur.y;
                        e.x_top  = prev.x;
                        e.dx     = cur.x - prev.x;
                        e.inv_dy = 1.0f / dy;
                        e.dir    = 1;
                    } else {
                        e.y_min  = cur.y;
                        e.y_max  = prev.y;
                        e.x_top  = cur.x;
                        e.dx     = prev.x - cur.x;
                        e.inv_dy = 1.0f / (-dy);
                        e.dir    = -1;
                    }
                    edges.push_back(e);
                }
                prev = cur;
            }
        }

        if (edges.empty() || !std::isfinite(u_min_x) || !std::isfinite(u_min_y) ||
            !std::isfinite(u_max_x) || !std::isfinite(u_max_y)) continue;

        const float wf = static_cast<float>(w);
        const float hf = static_cast<float>(h);
        if (u_max_x <= 0.0f || u_min_x >= wf || u_max_y <= 0.0f || u_min_y >= hf) continue;

        const int x0 = static_cast<int>(std::floor(std::clamp(u_min_x, 0.0f, wf)));
        const int x1 = static_cast<int>(std::ceil(std::clamp(u_max_x, 0.0f, wf)));
        const int y0 = static_cast<int>(std::floor(std::clamp(u_min_y, 0.0f, hf)));
        const int y1 = static_cast<int>(std::ceil(std::clamp(u_max_y, 0.0f, hf)));
        if (x0 >= x1 || y0 >= y1) continue;

        const int span_w = x1 - x0;
        if (static_cast<int>(row_cov.size()) < span_w) {
            row_cov.resize(static_cast<size_t>(span_w));
        }

        const uint8_t sr_u8 = xf.has_color_override ? xf.r : base_r;
        const uint8_t sg_u8 = xf.has_color_override ? xf.g : base_g;
        const uint8_t sb_u8 = xf.has_color_override ? xf.b : base_b;
        const float   sr_f  = static_cast<float>(sr_u8);
        const float   sg_f  = static_cast<float>(sg_u8);
        const float   sb_f  = static_cast<float>(sb_u8);
        const float   x0_f  = static_cast<float>(x0);
        const float   x1_f  = static_cast<float>(x1);

        for (int py = y0; py < y1; ++py) {
            std::fill_n(row_cov.data(), span_w, 0.0f);
            bool any_cov = false;

            for (int sub = 0; sub < kSubY; ++sub) {
                const float sy = static_cast<float>(py) + (static_cast<float>(sub) + 0.5f) * kInvSubY;
                hits.clear();

                for (const auto& e : edges) {
                    if (sy >= e.y_min && sy < e.y_max) {
                        const float x_hit = e.x_top + (sy - e.y_min) * e.inv_dy * e.dx;
                        hits.push_back({ x_hit, e.dir });
                    }
                }
                if (hits.size() < 2) continue;

                // Insertion sort (hits.size() is typically 2..8)
                for (size_t i = 1; i < hits.size(); ++i) {
                    const XHit key = hits[i];
                    size_t j = i;
                    while (j > 0 && hits[j - 1].x > key.x) {
                        hits[j] = hits[j - 1];
                        --j;
                    }
                    hits[j] = key;
                }

                // Non-zero winding fill with exact analytical horizontal coverage
                int winding = 0;
                for (size_t i = 0; i + 1 < hits.size(); ++i) {
                    winding += hits[i].dir;
                    if (winding != 0) {
                        float xa = hits[i].x;
                        float xb = hits[i + 1].x;
                        if (xb <= x0_f || xa >= x1_f || xb <= xa) continue;
                        if (xa < x0_f) xa = x0_f;
                        if (xb > x1_f) xb = x1_f;

                        const int ix0 = static_cast<int>(std::floor(xa));
                        const int ix1 = static_cast<int>(std::floor(xb));
                        any_cov = true;

                        if (ix0 == ix1) {
                            if (ix0 >= x0 && ix0 < x1) {
                                row_cov[static_cast<size_t>(ix0 - x0)] += (xb - xa) * kInvSubY;
                            }
                        } else {
                            if (ix0 >= x0 && ix0 < x1) {
                                row_cov[static_cast<size_t>(ix0 - x0)] += (static_cast<float>(ix0 + 1) - xa) * kInvSubY;
                            }
                            const int mid_start = (std::max)(ix0 + 1, x0);
                            const int mid_end   = (std::min)(ix1, x1);
                            for (int mx = mid_start; mx < mid_end; ++mx) {
                                row_cov[static_cast<size_t>(mx - x0)] += kInvSubY;
                            }
                            if (ix1 >= x0 && ix1 < x1) {
                                row_cov[static_cast<size_t>(ix1 - x0)] += (xb - static_cast<float>(ix1)) * kInvSubY;
                            }
                        }
                    }
                }
            }

            if (!any_cov) continue;

            // Composite scanline onto straight-alpha RGBA8 buffer (Porter-Duff Source-Over)
            uint8_t* dst_row = dst_rgba + (static_cast<size_t>(py) * static_cast<size_t>(w) + static_cast<size_t>(x0)) * 4ULL;
            for (int k = 0; k < span_w; ++k) {
                const float cov = row_cov[static_cast<size_t>(k)];
                if (cov <= 1e-5f) continue;

                const float sa = (std::min)(cov, 1.0f) * unit_alpha;
                if (sa <= 1e-5f) continue;

                uint8_t* px = dst_row + static_cast<size_t>(k) * 4ULL;
                const uint8_t da = px[3];

                if (da == 0) {
                    px[0] = sr_u8;
                    px[1] = sg_u8;
                    px[2] = sb_u8;
                    px[3] = float_to_u8(sa * 255.0f);
                } else if (sa >= 0.9999f) {
                    px[0] = sr_u8;
                    px[1] = sg_u8;
                    px[2] = sb_u8;
                    px[3] = 255;
                } else {
                    const float da_f  = static_cast<float>(da) * (1.0f / 255.0f);
                    const float w_dst = da_f * (1.0f - sa);
                    const float out_a = sa + w_dst;
                    if (out_a > 1e-6f) {
                        const float inv_a = 1.0f / out_a;
                        px[0] = float_to_u8((sr_f * sa + static_cast<float>(px[0]) * w_dst) * inv_a);
                        px[1] = float_to_u8((sg_f * sa + static_cast<float>(px[1]) * w_dst) * inv_a);
                        px[2] = float_to_u8((sb_f * sa + static_cast<float>(px[2]) * w_dst) * inv_a);
                        px[3] = float_to_u8(out_a * 255.0f);
                    }
                }
            }
        }
    }

    return true;
}

void StrokeSplitEngine::clear_cache() {
    std::lock_guard<std::mutex> lk(m_mtx);
    m_cache.clear();
    m_lru.clear();
}

void StrokeSplitEngine::shutdown() {
    clear_cache();
}

int StrokeSplitEngine::cached_count() const noexcept {
    std::lock_guard<std::mutex> lk(m_mtx);
    return static_cast<int>(m_cache.size());
}

}
