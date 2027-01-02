#include "vector_tess.hpp"
#include <cmath>
#include <cstdio>
#include <limits>

using namespace textvec;

int main() {
    // 1. Original NonZero / EvenOdd hole winding check
    Polyline2D outer = { { {0,0}, {10,0}, {10,10}, {0,10} }, true };
    Polyline2D inner = { { {2,2}, {8,2},  {8,8},   {2,8}  }, true };
    for (int rev = 0; rev <= 1; ++rev) {
        for (auto rule : { FillRule::NonZero, FillRule::EvenOdd }) {
            std::vector<Vec2> v;
            std::vector<uint32_t> idx;
            triangulate_polygons_earcut({ outer, inner }, rule, v, idx);
            double area = 0;
            for (size_t i = 0; i < idx.size(); i += 3) {
                auto a = v.at(idx[i]), b = v.at(idx[i + 1]), c = v.at(idx[i + 2]);
                area += std::abs((b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x)) * 0.5;
            }
            const double expected = !rev && rule == FillRule::NonZero ? 100 : 64;
            if (std::abs(area - expected) > 1e-5) return 1;
            std::printf("rule=%d reverse=%d sum_area=%.4f triangles=%zu\n", (int)rule, rev, area, idx.size() / 3);
        }
        std::reverse(inner.pts.begin(), inner.pts.end());
    }

    // 2. Multi-hole Earcut with collinear vertices on outer edge (regression for detached outer_node)
    {
        Polyline2D col_outer = {
            { {0,0}, {5,0}, {10,0}, {10,5}, {10,10}, {5,10}, {0,10}, {0,5} }, true
        };
        Polyline2D h1 = { { {1,1}, {4,1}, {4,4}, {1,4} }, true };
        Polyline2D h2 = { { {6,1}, {9,1}, {9,4}, {6,4} }, true };
        Polyline2D h3 = { { {1,6}, {4,6}, {4,9}, {1,9} }, true };
        Polyline2D h4 = { { {6,6}, {9,6}, {9,9}, {6,9} }, true };
        std::vector<Vec2> v;
        std::vector<uint32_t> idx;
        triangulate_polygons_earcut({ col_outer, h1, h2, h3, h4 }, FillRule::EvenOdd, v, idx);
        double area = 0.0;
        for (size_t i = 0; i < idx.size(); i += 3) {
            auto a = v.at(idx[i]), b = v.at(idx[i + 1]), c = v.at(idx[i + 2]);
            area += std::abs((b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x)) * 0.5;
        }
        // 100 - 4 * 9 = 64
        if (std::abs(area - 64.0) > 1e-4) {
            std::printf("FAIL: multi-hole collinear earcut area=%.4f expected=64\n", area);
            return 2;
        }
    }

    // 3. NaN/Inf resilience in Mat2D, flatten_contour, Earcut, trim, dash, wiggle, stroke expansion
    {
        const float qnan = std::numeric_limits<float>::quiet_NaN();
        const float pinf = std::numeric_limits<float>::infinity();

        Mat2D m_skew = Mat2D::skew_x_deg(90.0f) * Mat2D::skew_y_deg(90.0f) * Mat2D::rotate_deg(qnan);
        Vec2 tp = m_skew.apply({ 1.0f, 2.0f });
        if (!std::isfinite(tp.x) || !std::isfinite(tp.y)) {
            std::printf("FAIL: Mat2D skew(90)/rotate(NaN) produced non-finite point\n");
            return 3;
        }

        PathSubContour bad_c;
        bad_c.closed = true;
        bad_c.segs.push_back({ SegKind::Line, {0, 0}, {qnan, pinf}, {}, {} });
        bad_c.segs.push_back({ SegKind::Line, {0, 0}, {10, 0}, {}, {} });
        bad_c.segs.push_back({ SegKind::Line, {10, 0}, {10, 10}, {}, {} });
        Polyline2D flat = flatten_contour(bad_c, Mat2D::identity());
        for (const auto& p : flat.pts) {
            if (!std::isfinite(p.x) || !std::isfinite(p.y)) return 4;
        }

        auto trimmed = apply_trim_paths({ outer }, 10.0f, 80.0f, qnan, false);
        auto dashed  = apply_dash_pattern({ outer }, { 2.0f, 2.0f }, qnan);
        auto wiggled = apply_path_wiggle({ outer }, 1.0f, qnan, pinf);
        std::vector<Vec2> sv;
        std::vector<uint32_t> si;
        expand_stroke_polylines(trimmed, 2.0f, LineCap::Round, LineJoin::Miter, qnan, sv, si);
        for (const auto& p : sv) {
            if (!std::isfinite(p.x) || !std::isfinite(p.y)) return 5;
        }
        if (dashed.empty() || wiggled.empty()) return 6;
    }

    // 4. RenderCommandQueue bounded generational TTL liveness & eviction
    {
        RenderCommandQueue q;
        VectorRequest r0{};
        r0.frame_index = 777;
        int32_t tok0 = q.enqueue(std::move(r0));
        if (tok0 <= 0 || q.pending_count() != 1) return 7;

        // Enqueue kSlotTtlEnqueues + 1 additional requests -> tok0 must expire per aul2_queue::is_alive
        int32_t last_tok = 0;
        for (uint64_t i = 0; i <= RenderCommandQueue::kSlotTtlEnqueues; ++i) {
            VectorRequest ri{};
            ri.frame_index = static_cast<int>(i + 1);
            last_tok = q.enqueue(std::move(ri));
        }
        VectorRequest out{};
        if (q.consume(tok0, out)) {
            std::printf("FAIL: expired token was consumed\n");
            return 8;
        }
        if (!q.consume(last_tok, out) || out.frame_index != static_cast<int>(RenderCommandQueue::kSlotTtlEnqueues + 1)) {
            std::printf("FAIL: latest live token failed to consume\n");
            return 9;
        }
        // Double-consume must fail
        if (q.consume(last_tok, out)) return 10;
        q.clear();
        if (q.pending_count() != 0) return 11;
    }

    std::printf("test_winding: ALL PASS\n");
    return 0;
}
