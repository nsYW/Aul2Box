#include "aul2box_common.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <limits>
#include <map>
#include <memory>
#include <queue>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace sgfx {
namespace {

struct Pt2 {
    double x = 0.0;
    double y = 0.0;
};

struct IPt {
    int64_t x = 0;
    int64_t y = 0;
    bool operator==(const IPt& o) const noexcept { return x == o.x && y == o.y; }
    bool operator!=(const IPt& o) const noexcept { return x != o.x || y != o.y; }
    bool operator<(const IPt& o) const noexcept { return (x != o.x) ? (x < o.x) : (y < o.y); }
};

struct IPtHash {
    size_t operator()(const IPt& p) const noexcept {
        uint64_t h1 = splitmix64(static_cast<uint64_t>(p.x));
        uint64_t h2 = splitmix64(static_cast<uint64_t>(p.y) ^ 0x9E3779B97F4A7C15ULL);
        return static_cast<size_t>(h1 ^ (h2 + 0x9E3779B97F4A7C15ULL + (h1 << 6) + (h1 >> 2)));
    }
};

struct EdgeKey {
    IPt a, b;
    bool operator==(const EdgeKey& o) const noexcept { return a == o.a && b == o.b; }
};

struct EdgeKeyHash {
    size_t operator()(const EdgeKey& e) const noexcept {
        IPtHash ph;
        size_t h1 = ph(e.a);
        size_t h2 = ph(e.b);
        return h1 ^ (h2 + 0x9E3779B97F4A7C15ULL + (h1 << 6) + (h1 >> 2));
    }
};

using ContourD = std::vector<Pt2>;

static double signed_area(const ContourD& c) noexcept {
    const size_t n = c.size();
    if (n < 3) return 0.0;
    double a = 0.0;
    for (size_t i = 0, j = n - 1; i < n; j = i++) {
        a += c[j].x * c[i].y - c[i].x * c[j].y;
    }
    return 0.5 * a;
}

static std::vector<double> contour_to_flat(const ContourD& c) {
    std::vector<double> out;
    out.reserve(c.size() * 2);
    for (const auto& p : c) {
        out.push_back(p.x);
        out.push_back(p.y);
    }
    return out;
}

static ContourD flat_to_contour(const std::vector<double>& flat) {
    ContourD c;
    const size_t n = flat.size() / 2;
    c.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        c.push_back({flat[2 * i], flat[2 * i + 1]});
    }
    return c;
}

// ============================================================================
// Shared ContourList & SvgPathList Meta-Tables (Lua 1-based #res & res[i])
// ============================================================================

struct ContourListData {
    std::vector<std::vector<double>> contours;
    std::vector<int> contour_sizes;
    std::vector<double> flat_points;
    std::vector<double> extra_sites; // optional relaxed Voronoi sites

    void rebuild_flat() {
        contour_sizes.clear();
        flat_points.clear();
        contour_sizes.reserve(contours.size());
        for (const auto& c : contours) {
            contour_sizes.push_back(static_cast<int>(c.size() / 2));
            flat_points.insert(flat_points.end(), c.begin(), c.end());
        }
    }
};

struct ContourListHolder {
    std::shared_ptr<ContourListData> data;
};

static void contour_list_gc(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    delete static_cast<ContourListHolder*>(p ? p->userdata : nullptr);
    AU2_ABI_END(p)
}

static void contour_list_len(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto* h = static_cast<ContourListHolder*>(p ? p->userdata : nullptr);
    p->push_result_int((h && h->data) ? static_cast<int>(h->data->contours.size()) : 0);
    AU2_ABI_END(p)
}

static void contour_list_index(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto* h = static_cast<ContourListHolder*>(p ? p->userdata : nullptr);
    if (!h || !h->data || p->get_param_num() < 2) return;
    auto& d = *h->data;

    bool is_num = false;
    if (host_has_param_type(p)) {
        is_num = (p->get_param_type(1) == PARAM_TYPE::NUMBER);
    } else {
        const char* ks = p->get_param_string ? p->get_param_string(1) : nullptr;
        is_num = (ks == nullptr);
    }

    if (is_num) {
        int idx = p->get_param_int(1) - 1;
        if (idx >= 0 && idx < static_cast<int>(d.contours.size())) {
            auto& c = d.contours[static_cast<size_t>(idx)];
            p->push_result_array_double(c.empty() ? nullptr : c.data(), static_cast<int>(c.size()));
        }
        return;
    }

    const char* key = p->get_param_string ? p->get_param_string(1) : nullptr;
    if (!key) return;
    if (std::strcmp(key, "count") == 0 || std::strcmp(key, "num_contours") == 0) {
        p->push_result_int(static_cast<int>(d.contours.size()));
    } else if (std::strcmp(key, "contour_sizes") == 0) {
        p->push_result_array_int(d.contour_sizes.empty() ? nullptr : d.contour_sizes.data(),
                                 static_cast<int>(d.contour_sizes.size()));
    } else if (std::strcmp(key, "flat_points") == 0) {
        p->push_result_array_double(d.flat_points.empty() ? nullptr : d.flat_points.data(),
                                    static_cast<int>(d.flat_points.size()));
    } else if (std::strcmp(key, "sites") == 0) {
        p->push_result_array_double(d.extra_sites.empty() ? nullptr : d.extra_sites.data(),
                                    static_cast<int>(d.extra_sites.size()));
    } else if (std::strcmp(key, "outer") == 0 && !d.contours.empty()) {
        auto& c = d.contours[0];
        p->push_result_array_double(c.empty() ? nullptr : c.data(), static_cast<int>(c.size()));
    }
    AU2_ABI_END(p)
}

static META_METHOD_FUNCTION g_contour_list_meta[] = {
    { "__index", contour_list_index },
    { "__len",   contour_list_len },
    { "__gc",    contour_list_gc },
    { nullptr,   nullptr }
};

static void push_contour_list(SCRIPT_MODULE_PARAM* p, std::shared_ptr<ContourListData> data) {
    data->rebuild_flat();
    if (host_has_meta_table(p)) {
        p->push_result_meta_table(g_contour_list_meta, new ContourListHolder{ std::move(data) });
    } else {
        p->push_result_array_double(data->flat_points.empty() ? nullptr : data->flat_points.data(),
                                    static_cast<int>(data->flat_points.size()));
        p->push_result_array_int(data->contour_sizes.empty() ? nullptr : data->contour_sizes.data(),
                                 static_cast<int>(data->contour_sizes.size()));
    }
}

// Parse whitespace/comma-separated doubles from a string into a contour
static ContourD parse_contour_string(const char* s) {
    ContourD out;
    if (!s || !*s) return out;
    std::vector<double> vals;
    const char* cur = s;
    while (*cur) {
        while (*cur && (std::isspace(static_cast<unsigned char>(*cur)) || *cur == ',')) ++cur;
        if (!*cur) break;
        char* end = nullptr;
        double v = std::strtod(cur, &end);
        if (end == cur) { ++cur; continue; }
        if (std::isfinite(v)) vals.push_back(v);
        cur = end;
    }
    out.reserve(vals.size() / 2);
    for (size_t i = 0; i + 1 < vals.size(); i += 2) {
        out.push_back({vals[i], vals[i + 1]});
    }
    return out;
}

// Flexible multi-contour parameter reader supporting:
// 1. ContourList meta-table
// 2. String with ';'/'|' contour separators
// 3. Array of strings (one contour per string)
// 4. Flat double array with NaN separators
// 5. Flat double array + optional sizes/offsets int array
// 6. Single flat double array
static std::vector<ContourD> read_contours_param(SCRIPT_MODULE_PARAM* p, int idx, int sizes_idx = -1) {
    std::vector<ContourD> res;
    if (!p || !p->get_param_num || idx < 0 || idx >= p->get_param_num()) return res;

    if (p->get_param_meta_table) {
        if (auto* h = static_cast<ContourListHolder*>(p->get_param_meta_table(idx, g_contour_list_meta)); h && h->data) {
            for (const auto& c : h->data->contours) {
                auto cd = flat_to_contour(c);
                if (cd.size() >= 3) res.push_back(std::move(cd));
            }
            return res;
        }
    }

    if (host_has_param_type(p)) {
        PARAM_TYPE pt = p->get_param_type(idx);
        if (pt == PARAM_TYPE::NIL || pt == PARAM_TYPE::NONE) return res;
        if (pt == PARAM_TYPE::STRING) {
            const char* s = p->get_param_string ? p->get_param_string(idx) : nullptr;
            if (!s || !*s) return res;
            const char* cur = s;
            while (*cur) {
                const char* sep = cur;
                while (*sep && *sep != ';' && *sep != '|') ++sep;
                std::string chunk(cur, static_cast<size_t>(sep - cur));
                auto cd = parse_contour_string(chunk.c_str());
                if (cd.size() >= 3) res.push_back(std::move(cd));
                cur = (*sep) ? (sep + 1) : sep;
            }
            return res;
        }
    }

    if (!p->get_param_array_num) return res;
    int n = p->get_param_array_num(idx);
    if (n <= 0) return res;
    if (n > 4000000) throw std::runtime_error("aul2box_core: contour array exceeds safety limit");

    if (p->get_param_array_string) {
        const char* s0 = p->get_param_array_string(idx, 0);
        if (s0 != nullptr) {
            for (int i = 0; i < n; ++i) {
                const char* si = p->get_param_array_string(idx, i);
                if (si) {
                    auto cd = parse_contour_string(si);
                    if (cd.size() >= 3) res.push_back(std::move(cd));
                }
            }
            return res;
        }
    }

    if (!p->get_param_array_double) return res;
    bool has_nan = false;
    std::vector<double> raw(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) {
        raw[static_cast<size_t>(i)] = p->get_param_array_double(idx, i);
        if (!std::isfinite(raw[static_cast<size_t>(i)])) has_nan = true;
    }

    if (has_nan) {
        std::vector<double> cur;
        for (double v : raw) {
            if (!std::isfinite(v)) {
                if (cur.size() >= 6) {
                    auto cd = flat_to_contour(cur);
                    if (cd.size() >= 3) res.push_back(std::move(cd));
                }
                cur.clear();
            } else {
                cur.push_back(v);
            }
        }
        if (cur.size() >= 6) {
            auto cd = flat_to_contour(cur);
            if (cd.size() >= 3) res.push_back(std::move(cd));
        }
        return res;
    }

    int total_pts = n / 2;
    if (sizes_idx >= 0 && sizes_idx < p->get_param_num()) {
        auto sz = param_array_ints(p, sizes_idx, 65536);
        if (!sz.empty()) {
            int sum = 0;
            bool all_ge3 = true, all_even_ge6 = true;
            for (int v : sz) {
                sum += v;
                if (v < 3) all_ge3 = false;
                if (v < 6 || (v & 1) != 0) all_even_ge6 = false;
            }
            if (all_ge3 && sum == total_pts) {
                int off = 0;
                for (int cnt : sz) {
                    ContourD cd;
                    cd.reserve(static_cast<size_t>(cnt));
                    for (int k = 0; k < cnt; ++k) {
                        cd.push_back({raw[static_cast<size_t>((off + k) * 2)],
                                      raw[static_cast<size_t>((off + k) * 2 + 1)]});
                    }
                    off += cnt;
                    if (cd.size() >= 3) res.push_back(std::move(cd));
                }
                return res;
            }
            if (all_even_ge6 && sum == n) {
                int off = 0;
                for (int cnt : sz) {
                    ContourD cd;
                    cd.reserve(static_cast<size_t>(cnt / 2));
                    for (int k = 0; k + 1 < cnt; k += 2) {
                        cd.push_back({raw[static_cast<size_t>(off + k)],
                                      raw[static_cast<size_t>(off + k + 1)]});
                    }
                    off += cnt;
                    if (cd.size() >= 3) res.push_back(std::move(cd));
                }
                return res;
            }
            // Otherwise interpret as earcut-style hole starting vertex indices
            std::vector<int> cuts;
            for (int v : sz) if (v > 0 && v < total_pts) cuts.push_back(v);
            std::sort(cuts.begin(), cuts.end());
            cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
            if (!cuts.empty()) {
                int prev = 0;
                for (size_t ci = 0; ci <= cuts.size(); ++ci) {
                    int end = (ci < cuts.size()) ? cuts[ci] : total_pts;
                    if (end - prev >= 3) {
                        ContourD cd;
                        cd.reserve(static_cast<size_t>(end - prev));
                        for (int k = prev; k < end; ++k) {
                            cd.push_back({raw[static_cast<size_t>(k * 2)],
                                          raw[static_cast<size_t>(k * 2 + 1)]});
                        }
                        res.push_back(std::move(cd));
                    }
                    prev = end;
                }
                return res;
            }
        }
    }

    auto cd = flat_to_contour(raw);
    if (cd.size() >= 3) res.push_back(std::move(cd));
    return res;
}

// ============================================================================
// 1. Robust Exact-Integer Planar Arrangement 2D Polygon Boolean Engine
//    Supports Union / Intersect / Diff / XOR + EvenOdd / NonZero / Pos / Neg
//    and arbitrary multi-contours, holes, islands, collinear overlaps & touches
// ============================================================================

struct RawSeg {
    IPt a, b;
    int poly = 0; // 0 = subj, 1 = clip
};

static inline int64_t icross(const IPt& o, const IPt& a, const IPt& b) noexcept {
    return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x);
}

static inline bool point_on_seg_strict_or_end(const IPt& p, const IPt& a, const IPt& b) noexcept {
    if (icross(a, b, p) != 0) return false;
    return p.x >= std::min(a.x, b.x) && p.x <= std::max(a.x, b.x) &&
           p.y >= std::min(a.y, b.y) && p.y <= std::max(a.y, b.y);
}

static inline bool is_filled_rule(int w, int fill_rule) noexcept {
    switch (fill_rule) {
        case 0:  return (w & 1) != 0; // EvenOdd
        case 2:  return w > 0;        // Positive
        case 3:  return w < 0;        // Negative
        default: return w != 0;       // NonZero (1)
    }
}

static inline bool eval_bool_op(bool in_s, bool in_c, int op) noexcept {
    switch (op) {
        case 1:  return in_s && in_c;  // Intersect
        case 2:  return in_s && !in_c; // Diff
        case 3:  return in_s != in_c;  // XOR
        default: return in_s || in_c;  // Union (0)
    }
}

static std::vector<ContourD> poly2d_boolean_impl(
    const std::vector<ContourD>& subj,
    const std::vector<ContourD>& clip,
    int op,
    int fill_rule)
{
    std::vector<ContourD> result;
    if (subj.empty() && clip.empty()) return result;

    // 1. Compute bounding box & integer grid scale (coords kept in [-4e7, +4e7] -> zero int64 overflow!)
    double min_x = 1e300, min_y = 1e300, max_x = -1e300, max_y = -1e300;
    auto grow_bb = [&](const std::vector<ContourD>& list) {
        for (const auto& c : list) {
            for (const auto& pt : c) {
                if (!std::isfinite(pt.x) || !std::isfinite(pt.y)) continue;
                min_x = std::min(min_x, pt.x);
                min_y = std::min(min_y, pt.y);
                max_x = std::max(max_x, pt.x);
                max_y = std::max(max_y, pt.y);
            }
        }
    };
    grow_bb(subj);
    grow_bb(clip);
    if (min_x > max_x || min_y > max_y) return result;

    double cx = 0.5 * (min_x + max_x);
    double cy = 0.5 * (min_y + max_y);
    double half_ext = std::max({1e-6, max_x - cx, max_y - cy});
    double scale = 2.0e7 / half_ext;
    double inv_scale = 1.0 / scale;

    auto to_ipt = [&](const Pt2& p) noexcept -> IPt {
        return {
            static_cast<int64_t>(std::llround((p.x - cx) * scale)),
            static_cast<int64_t>(std::llround((p.y - cy) * scale))
        };
    };
    auto to_pt2 = [&](const IPt& p) noexcept -> Pt2 {
        return { cx + static_cast<double>(p.x) * inv_scale,
                 cy + static_cast<double>(p.y) * inv_scale };
    };

    // 2. Collect raw directed edges
    std::vector<RawSeg> segs;
    auto collect_segs = [&](const std::vector<ContourD>& list, int poly_id) {
        for (const auto& c : list) {
            const size_t n = c.size();
            if (n < 3) continue;
            std::vector<IPt> ring;
            ring.reserve(n);
            for (size_t i = 0; i < n; ++i) {
                IPt q = to_ipt(c[i]);
                if (ring.empty() || ring.back() != q) ring.push_back(q);
            }
            while (ring.size() > 1 && ring.back() == ring.front()) ring.pop_back();
            if (ring.size() < 3) continue;
            for (size_t i = 0; i < ring.size(); ++i) {
                IPt u = ring[i];
                IPt v = ring[(i + 1) % ring.size()];
                if (u != v) segs.push_back({u, v, poly_id});
            }
        }
    };
    collect_segs(subj, 0);
    collect_segs(clip, 1);
    if (segs.empty()) return result;

    // 3. Sweep-line intersection detection + iterative snap-rounding subdivision
    for (int pass = 0; pass < 4; ++pass) {
        const size_t ns = segs.size();
        if (ns > 250000) break;

        struct SegBox {
            int64_t minx, maxx, miny, maxy;
            size_t idx;
        };
        std::vector<SegBox> boxes(ns);
        for (size_t i = 0; i < ns; ++i) {
            boxes[i] = {
                std::min(segs[i].a.x, segs[i].b.x),
                std::max(segs[i].a.x, segs[i].b.x),
                std::min(segs[i].a.y, segs[i].b.y),
                std::max(segs[i].a.y, segs[i].b.y),
                i
            };
        }
        std::sort(boxes.begin(), boxes.end(), [](const SegBox& x, const SegBox& y) {
            return x.minx < y.minx;
        });

        std::vector<std::vector<IPt>> splits(ns);
        bool any_split = false;

        for (size_t bi = 0; bi < ns; ++bi) {
            const auto& bx = boxes[bi];
            const auto& s1 = segs[bx.idx];
            for (size_t bj = bi + 1; bj < ns; ++bj) {
                const auto& by = boxes[bj];
                if (by.minx > bx.maxx) break;
                if (by.miny > bx.maxy || by.maxy < bx.miny) continue;

                const auto& s2 = segs[by.idx];
                // Skip identical endpoints-only shared edges if non-overlapping
                if ((s1.a == s2.a && s1.b == s2.b) || (s1.a == s2.b && s1.b == s2.a)) continue;

                int64_t d1 = icross(s1.a, s1.b, s2.a);
                int64_t d2 = icross(s1.a, s1.b, s2.b);
                int64_t d3 = icross(s2.a, s2.b, s1.a);
                int64_t d4 = icross(s2.a, s2.b, s1.b);

                if (d1 == 0 && d2 == 0) {
                    // Collinear: insert interior endpoints onto opposite segment
                    if (point_on_seg_strict_or_end(s2.a, s1.a, s1.b) && s2.a != s1.a && s2.a != s1.b) {
                        splits[bx.idx].push_back(s2.a); any_split = true;
                    }
                    if (point_on_seg_strict_or_end(s2.b, s1.a, s1.b) && s2.b != s1.a && s2.b != s1.b) {
                        splits[bx.idx].push_back(s2.b); any_split = true;
                    }
                    if (point_on_seg_strict_or_end(s1.a, s2.a, s2.b) && s1.a != s2.a && s1.a != s2.b) {
                        splits[by.idx].push_back(s1.a); any_split = true;
                    }
                    if (point_on_seg_strict_or_end(s1.b, s2.a, s2.b) && s1.b != s2.a && s1.b != s2.b) {
                        splits[by.idx].push_back(s1.b); any_split = true;
                    }
                    continue;
                }

                // Proper or touching intersection check
                bool straddle1 = ((d1 > 0 && d2 < 0) || (d1 < 0 && d2 > 0) || d1 == 0 || d2 == 0);
                bool straddle2 = ((d3 > 0 && d4 < 0) || (d3 < 0 && d4 > 0) || d3 == 0 || d4 == 0);
                if (!straddle1 || !straddle2) continue;

                // Shared endpoint only -> not a split
                if (s1.a == s2.a || s1.a == s2.b || s1.b == s2.a || s1.b == s2.b) continue;

                IPt ip{};
                if (d1 == 0 && point_on_seg_strict_or_end(s2.a, s1.a, s1.b)) ip = s2.a;
                else if (d2 == 0 && point_on_seg_strict_or_end(s2.b, s1.a, s1.b)) ip = s2.b;
                else if (d3 == 0 && point_on_seg_strict_or_end(s1.a, s2.a, s2.b)) ip = s1.a;
                else if (d4 == 0 && point_on_seg_strict_or_end(s1.b, s2.a, s2.b)) ip = s1.b;
                else {
                    int64_t rdx = s1.b.x - s1.a.x, rdy = s1.b.y - s1.a.y;
                    int64_t sdx = s2.b.x - s2.a.x, sdy = s2.b.y - s2.a.y;
                    int64_t den = rdx * sdy - rdy * sdx;
                    if (den == 0) continue;
                    int64_t num = (s2.a.x - s1.a.x) * sdy - (s2.a.y - s1.a.y) * sdx;
                    double t = static_cast<double>(num) / static_cast<double>(den);
                    t = std::clamp(t, 0.0, 1.0);
                    ip = {
                        s1.a.x + static_cast<int64_t>(std::llround(t * static_cast<double>(rdx))),
                        s1.a.y + static_cast<int64_t>(std::llround(t * static_cast<double>(rdy)))
                    };
                }

                if (ip != s1.a && ip != s1.b) { splits[bx.idx].push_back(ip); any_split = true; }
                if (ip != s2.a && ip != s2.b) { splits[by.idx].push_back(ip); any_split = true; }
            }
        }

        if (!any_split) break;

        std::vector<RawSeg> next_segs;
        next_segs.reserve(segs.size() + 64);
        for (size_t i = 0; i < ns; ++i) {
            if (splits[i].empty()) {
                next_segs.push_back(segs[i]);
                continue;
            }
            const IPt a = segs[i].a;
            const IPt b = segs[i].b;
            const int64_t dx = b.x - a.x;
            const int64_t dy = b.y - a.y;
            auto& sp = splits[i];
            std::sort(sp.begin(), sp.end(), [&](const IPt& p1, const IPt& p2) {
                int64_t t1 = (p1.x - a.x) * dx + (p1.y - a.y) * dy;
                int64_t t2 = (p2.x - a.x) * dx + (p2.y - a.y) * dy;
                if (t1 != t2) return t1 < t2;
                return p1 < p2;
            });
            sp.erase(std::unique(sp.begin(), sp.end()), sp.end());

            IPt prev = a;
            for (const IPt& cur : sp) {
                if (cur != prev && cur != b) {
                    next_segs.push_back({prev, cur, segs[i].poly});
                    prev = cur;
                }
            }
            if (prev != b) next_segs.push_back({prev, b, segs[i].poly});
        }
        segs.swap(next_segs);
    }

    // 4. Merge split sub-segments into canonical undirected edges with exact (dw_subj, dw_clip)
    //    Canonical orientation: non-horizontal ALWAYS upward (a.y < b.y);
    //    horizontal ALWAYS rightward (a.y == b.y && a.x < b.x).
    struct CanonEdge {
        IPt a, b;
        int dw_subj = 0;
        int dw_clip = 0;
    };
    std::unordered_map<EdgeKey, size_t, EdgeKeyHash> emap;
    std::vector<CanonEdge> edges;
    edges.reserve(segs.size());

    for (const auto& s : segs) {
        if (s.a == s.b) continue;
        IPt ca = s.a, cb = s.b;
        int sign = 1;
        if (ca.y != cb.y) {
            if (ca.y > cb.y) { std::swap(ca, cb); sign = -1; }
        } else {
            if (ca.x > cb.x) { std::swap(ca, cb); sign = -1; }
        }
        EdgeKey k{ca, cb};
        auto it = emap.find(k);
        if (it == emap.end()) {
            size_t idx = edges.size();
            emap.emplace(k, idx);
            CanonEdge ce{ca, cb, 0, 0};
            if (s.poly == 0) ce.dw_subj += sign; else ce.dw_clip += sign;
            edges.push_back(ce);
        } else {
            if (s.poly == 0) edges[it->second].dw_subj += sign;
            else             edges[it->second].dw_clip += sign;
        }
    }

    // Compact to edges with non-zero winding delta
    std::vector<CanonEdge> active_edges;
    active_edges.reserve(edges.size());
    for (const auto& e : edges) {
        if (e.dw_subj != 0 || e.dw_clip != 0) active_edges.push_back(e);
    }
    if (active_edges.empty()) return result;

    // 5. Classify Left & Right winding numbers via exact integer symbolic-perturbation raycast
    struct DirEdge {
        IPt u, v;
    };
    std::vector<DirEdge> boundary;
    boundary.reserve(active_edges.size());

    // Pre-extract non-horizontal and non-vertical index lists for fast ray tests
    std::vector<size_t> non_horiz, non_vert;
    non_horiz.reserve(active_edges.size());
    non_vert.reserve(active_edges.size());
    for (size_t i = 0; i < active_edges.size(); ++i) {
        if (active_edges[i].a.y != active_edges[i].b.y) non_horiz.push_back(i);
        if (active_edges[i].a.x != active_edges[i].b.x) non_vert.push_back(i);
    }

    const size_t ne = active_edges.size();
    std::vector<int8_t> keep_dir(ne, 0); // +1 = a->b, -1 = b->a, 0 = discard

    auto classify_range = [&](int i0, int i1) {
        for (int ei = i0; ei < i1; ++ei) {
            const auto& e = active_edges[static_cast<size_t>(ei)];
            const int64_t mx2 = e.a.x + e.b.x;
            const int64_t my2 = e.a.y + e.b.y;
            int ws_L = 0, ws_R = 0, wc_L = 0, wc_R = 0;

            if (e.a.y < e.b.y) {
                // Non-horizontal upward edge: +x ray gives RIGHT side winding
                for (size_t fi : non_horiz) {
                    if (fi == static_cast<size_t>(ei)) continue;
                    const auto& f = active_edges[fi];
                    // f.a.y < f.b.y guaranteed
                    if (2 * f.a.y <= my2 && my2 < 2 * f.b.y) {
                        int64_t cr = (f.b.x - f.a.x) * (my2 - 2 * f.a.y)
                                   - (f.b.y - f.a.y) * (mx2 - 2 * f.a.x);
                        if (cr > 0) {
                            ws_R += f.dw_subj;
                            wc_R += f.dw_clip;
                        }
                    }
                }
                ws_L = ws_R + e.dw_subj;
                wc_L = wc_R + e.dw_clip;
            } else {
                // Horizontal rightward edge (a.x < b.x): +y ray gives LEFT side winding
                for (size_t fi : non_vert) {
                    if (fi == static_cast<size_t>(ei)) continue;
                    const auto& f = active_edges[fi];
                    IPt L = f.a, R = f.b;
                    int xsign = -1; // f goes L->R: contributes -dw
                    if (L.x > R.x) { std::swap(L, R); xsign = +1; }
                    if (2 * L.x <= mx2 && mx2 < 2 * R.x) {
                        int64_t cr = (R.x - L.x) * (my2 - 2 * L.y)
                                   - (R.y - L.y) * (mx2 - 2 * L.x);
                        if (cr < 0) {
                            ws_L += xsign * f.dw_subj;
                            wc_L += xsign * f.dw_clip;
                        }
                    }
                }
                ws_R = ws_L - e.dw_subj;
                wc_R = wc_L - e.dw_clip;
            }

            bool in_L = eval_bool_op(is_filled_rule(ws_L, fill_rule), is_filled_rule(wc_L, fill_rule), op);
            bool in_R = eval_bool_op(is_filled_rule(ws_R, fill_rule), is_filled_rule(wc_R, fill_rule), op);
            if (in_L && !in_R)      keep_dir[static_cast<size_t>(ei)] = +1;
            else if (!in_L && in_R) keep_dir[static_cast<size_t>(ei)] = -1;
        }
    };

    if (ne >= 256) {
        g_pool.parallel_for(static_cast<int>(ne), 64, classify_range);
    } else {
        classify_range(0, static_cast<int>(ne));
    }

    for (size_t i = 0; i < ne; ++i) {
        if (keep_dir[i] > 0)      boundary.push_back({active_edges[i].a, active_edges[i].b});
        else if (keep_dir[i] < 0) boundary.push_back({active_edges[i].b, active_edges[i].a});
    }
    if (boundary.empty()) return result;

    // 6. Trace closed contours with sharpest-left (minimum CW sweep from back-edge) turn rule
    std::unordered_map<IPt, std::vector<size_t>, IPtHash> outgoing;
    outgoing.reserve(boundary.size());
    for (size_t i = 0; i < boundary.size(); ++i) {
        outgoing[boundary[i].u].push_back(i);
    }

    std::vector<uint8_t> used(boundary.size(), 0);
    for (size_t start = 0; start < boundary.size(); ++start) {
        if (used[start]) continue;
        std::vector<IPt> loop;
        size_t cur_e = start;
        const IPt start_v = boundary[start].u;

        size_t guard = 0;
        while (guard <= boundary.size()) {
            ++guard;
            used[cur_e] = 1;
            IPt u = boundary[cur_e].u;
            IPt v = boundary[cur_e].v;
            loop.push_back(u);
            if (v == start_v) break;

            auto it = outgoing.find(v);
            if (it == outgoing.end()) break;
            const auto& cand = it->second;

            double ang_back = std::atan2(static_cast<double>(u.y - v.y), static_cast<double>(u.x - v.x));
            size_t best_next = static_cast<size_t>(-1);
            double best_sweep = 1e30;
            for (size_t ne_idx : cand) {
                if (used[ne_idx]) continue;
                IPt w = boundary[ne_idx].v;
                double ang_out = std::atan2(static_cast<double>(w.y - v.y), static_cast<double>(w.x - v.x));
                double sweep = std::fmod(ang_back - ang_out + 2.0 * TAU_D, TAU_D);
                if (sweep < 1e-12) sweep = TAU_D;
                if (sweep < best_sweep) {
                    best_sweep = sweep;
                    best_next = ne_idx;
                }
            }
            if (best_next == static_cast<size_t>(-1)) break;
            cur_e = best_next;
        }

        // Remove collinear intermediate vertices
        if (loop.size() >= 3) {
            std::vector<IPt> cleaned;
            cleaned.reserve(loop.size());
            const size_t m = loop.size();
            for (size_t i = 0; i < m; ++i) {
                const IPt& prev = loop[(i + m - 1) % m];
                const IPt& cur  = loop[i];
                const IPt& next = loop[(i + 1) % m];
                if (cur == prev) continue;
                if (icross(prev, cur, next) == 0) {
                    int64_t dp = (cur.x - prev.x) * (next.x - cur.x) + (cur.y - prev.y) * (next.y - cur.y);
                    if (dp > 0) continue; // redundant collinear vertex
                }
                cleaned.push_back(cur);
            }
            if (cleaned.size() >= 3) {
                ContourD cd;
                cd.reserve(cleaned.size());
                for (const auto& ip : cleaned) cd.push_back(to_pt2(ip));
                if (std::fabs(signed_area(cd)) > 1e-12) {
                    result.push_back(std::move(cd));
                }
            }
        }
    }

    return result;
}

// ============================================================================
// 2. Self-Intersection-Free Polygon Offset (Miter / Round / Bevel)
//    Outset(P, d) = P U OutwardMargin(dP, d, join)
//    Inset(P, r)  = P \ InwardMargin(dP, r, join)
// ============================================================================

static void append_join_wedge(std::vector<ContourD>& shapes, Pt2 v, Pt2 n1, Pt2 n2,
                              double r, int join_type, double miter_limit, double arc_tol,
                              bool ccw_fan) {
    Pt2 p1{ v.x + n1.x * r, v.y + n1.y * r };
    Pt2 p2{ v.x + n2.x * r, v.y + n2.y * r };
    double dp = std::clamp(n1.x * n2.x + n1.y * n2.y, -1.0, 1.0);
    double ang = std::acos(dp);
    if (ang < 1e-5) return;

    auto make_ccw = [](ContourD poly) -> ContourD {
        if (signed_area(poly) < 0.0) std::reverse(poly.begin(), poly.end());
        return poly;
    };

    if (join_type == 0) {
        // Miter join with miter_limit bevel fallback
        double cos_half = std::cos(0.5 * ang);
        double miter_dist = (cos_half > 1e-6) ? (r / cos_half) : (r * 1e6);
        if (miter_dist <= miter_limit * r) {
            Pt2 bis{ n1.x + n2.x, n1.y + n2.y };
            double bl = std::hypot(bis.x, bis.y);
            if (bl > 1e-9) {
                Pt2 mpt{ v.x + bis.x * (miter_dist / bl), v.y + bis.y * (miter_dist / bl) };
                shapes.push_back(make_ccw({v, p1, mpt, p2}));
                return;
            }
        }
        // Exceeded miter_limit -> bevel fallback
        shapes.push_back(make_ccw({v, p1, p2}));
    } else if (join_type == 1) {
        // Round arc fan
        double max_step = (arc_tol > 1e-6 && r > arc_tol)
            ? (2.0 * std::acos(std::clamp(1.0 - arc_tol / r, -1.0, 1.0)))
            : (PI_D / 8.0);
        max_step = std::clamp(max_step, PI_D / 64.0, PI_D / 3.0);
        int steps = std::clamp(static_cast<int>(std::ceil(ang / max_step)), 2, 64);
        double a1 = std::atan2(n1.y, n1.x);
        double dir = ccw_fan ? +1.0 : -1.0;
        ContourD fan;
        fan.reserve(static_cast<size_t>(steps) + 2);
        fan.push_back(v);
        for (int i = 0; i <= steps; ++i) {
            double a = a1 + dir * ang * (static_cast<double>(i) / steps);
            fan.push_back({v.x + std::cos(a) * r, v.y + std::sin(a) * r});
        }
        shapes.push_back(make_ccw(std::move(fan)));
    } else {
        // Bevel join
        shapes.push_back(make_ccw({v, p1, p2}));
    }
}

static std::vector<ContourD> poly2d_offset_impl(
    const std::vector<ContourD>& input,
    double delta,
    int join_type,
    double miter_limit,
    double arc_tol)
{
    if (input.empty()) return {};
    // Normalize orientation first (outer CCW, holes CW, non-overlapping)
    auto norm = poly2d_boolean_impl(input, {}, 0, 1);
    if (norm.empty() || std::fabs(delta) < 1e-9) return norm;

    const bool is_outset = (delta > 0.0);
    const double r = std::fabs(delta);
    std::vector<ContourD> margin;
    margin.reserve(norm.size() * 8);

    for (const auto& ring : norm) {
        const size_t n = ring.size();
        if (n < 3) continue;

        std::vector<Pt2> dirs(n), norms(n);
        for (size_t i = 0; i < n; ++i) {
            Pt2 a = ring[i];
            Pt2 b = ring[(i + 1) % n];
            double dx = b.x - a.x, dy = b.y - a.y;
            double len = std::hypot(dx, dy);
            if (len < 1e-12) { dirs[i] = {1.0, 0.0}; norms[i] = {0.0, 1.0}; }
            else {
                dirs[i] = {dx / len, dy / len};
                // Solid is on LEFT of directed edge a->b:
                // Outward normal = right normal (dy, -dx); Inward normal = left normal (-dy, dx)
                norms[i] = is_outset ? Pt2{ dirs[i].y, -dirs[i].x }
                                     : Pt2{ -dirs[i].y, dirs[i].x };
            }
        }

        for (size_t i = 0; i < n; ++i) {
            Pt2 a = ring[i];
            Pt2 b = ring[(i + 1) % n];
            Pt2 nm = norms[i];
            Pt2 a2{ a.x + nm.x * r, a.y + nm.y * r };
            Pt2 b2{ b.x + nm.x * r, b.y + nm.y * r };
            ContourD quad = {a, b, b2, a2};
            if (signed_area(quad) < 0.0) std::reverse(quad.begin(), quad.end());
            margin.push_back(std::move(quad));
        }

        for (size_t i = 0; i < n; ++i) {
            size_t prev = (i + n - 1) % n;
            double turn = dirs[prev].x * dirs[i].y - dirs[prev].y * dirs[i].x;
            // Outset fills convex corners (turn > 0, CCW fan from norms[prev] to norms[i])
            // Inset fills reflex corners (turn < 0, CW fan from norms[prev] to norms[i])
            if (is_outset && turn > 1e-7) {
                append_join_wedge(margin, ring[i], norms[prev], norms[i], r, join_type, miter_limit, arc_tol, true);
            } else if (!is_outset && turn < -1e-7) {
                append_join_wedge(margin, ring[i], norms[prev], norms[i], r, join_type, miter_limit, arc_tol, false);
            }
        }
    }

    if (is_outset) {
        return poly2d_boolean_impl(norm, margin, 0 /* Union */, 1 /* NonZero */);
    } else {
        return poly2d_boolean_impl(norm, margin, 2 /* Diff  */, 1 /* NonZero */);
    }
}

// ============================================================================
// 3. Iterative RDP Simplification
// ============================================================================

static double pt_seg_dist2(Pt2 p, Pt2 a, Pt2 b) noexcept {
    double abx = b.x - a.x, aby = b.y - a.y;
    double apx = p.x - a.x, apy = p.y - a.y;
    double ab2 = abx * abx + aby * aby;
    if (ab2 <= 1e-24) return apx * apx + apy * apy;
    double t = std::clamp((apx * abx + apy * aby) / ab2, 0.0, 1.0);
    double dx = apx - t * abx, dy = apy - t * aby;
    return dx * dx + dy * dy;
}

static ContourD rdp_open(const ContourD& pts, double eps) {
    const size_t n = pts.size();
    if (n <= 2 || eps <= 0.0) return pts;
    const double eps2 = eps * eps;
    std::vector<uint8_t> keep(n, 0);
    keep.front() = 1;
    keep.back() = 1;
    std::vector<std::pair<size_t, size_t>> stk;
    stk.reserve(64);
    stk.emplace_back(0, n - 1);
    while (!stk.empty()) {
        auto [f, l] = stk.back();
        stk.pop_back();
        if (l <= f + 1) continue;
        double max_d2 = -1.0;
        size_t split = f;
        for (size_t i = f + 1; i < l; ++i) {
            double d2 = pt_seg_dist2(pts[i], pts[f], pts[l]);
            if (d2 > max_d2) { max_d2 = d2; split = i; }
        }
        if (max_d2 > eps2) {
            keep[split] = 1;
            if (l > split + 1) stk.emplace_back(split, l);
            if (split > f + 1) stk.emplace_back(f, split);
        }
    }
    ContourD out;
    out.reserve(n);
    for (size_t i = 0; i < n; ++i) if (keep[i]) out.push_back(pts[i]);
    return out;
}

// ============================================================================
// 4. Exact Half-Plane Clipped Voronoi + Lloyd's Relaxation
// ============================================================================

static ContourD clip_poly_halfplane(const ContourD& poly, Pt2 p0, Pt2 normal_in) {
    // Keep points where dot(p - p0, normal_in) >= 0
    const size_t n = poly.size();
    if (n < 3) return {};
    ContourD out;
    out.reserve(n + 2);
    auto eval = [&](Pt2 p) noexcept {
        return (p.x - p0.x) * normal_in.x + (p.y - p0.y) * normal_in.y;
    };
    Pt2 prev = poly[n - 1];
    double d_prev = eval(prev);
    for (size_t i = 0; i < n; ++i) {
        Pt2 cur = poly[i];
        double d_cur = eval(cur);
        bool in_prev = (d_prev >= -1e-12);
        bool in_cur  = (d_cur  >= -1e-12);
        if (in_cur) {
            if (!in_prev) {
                double denom = d_prev - d_cur;
                double t = (std::fabs(denom) > 1e-18) ? std::clamp(d_prev / denom, 0.0, 1.0) : 0.5;
                out.push_back({prev.x + (cur.x - prev.x) * t, prev.y + (cur.y - prev.y) * t});
            }
            out.push_back(cur);
        } else if (in_prev) {
            double denom = d_prev - d_cur;
            double t = (std::fabs(denom) > 1e-18) ? std::clamp(d_prev / denom, 0.0, 1.0) : 0.5;
            out.push_back({prev.x + (cur.x - prev.x) * t, prev.y + (cur.y - prev.y) * t});
        }
        prev = cur;
        d_prev = d_cur;
    }
    return out;
}

static Pt2 polygon_centroid(const ContourD& c, Pt2 fallback) noexcept {
    const size_t n = c.size();
    if (n < 3) return fallback;
    double a2 = 0.0, cx = 0.0, cy = 0.0;
    for (size_t i = 0, j = n - 1; i < n; j = i++) {
        double cr = c[j].x * c[i].y - c[i].x * c[j].y;
        a2 += cr;
        cx += (c[j].x + c[i].x) * cr;
        cy += (c[j].y + c[i].y) * cr;
    }
    if (std::fabs(a2) < 1e-12) return fallback;
    return { cx / (3.0 * a2), cy / (3.0 * a2) };
}

// ============================================================================
// 5. Kinetic Straight Skeleton Inset (Edge Collapse + Split Event Wavefront)
// ============================================================================

struct WaveNode {
    Pt2 p;
    Pt2 vel;
};

static Pt2 compute_bisector_vel(Pt2 prev_p, Pt2 cur_p, Pt2 next_p) noexcept {
    double dx1 = cur_p.x - prev_p.x, dy1 = cur_p.y - prev_p.y;
    double dx2 = next_p.x - cur_p.x, dy2 = next_p.y - cur_p.y;
    double l1 = std::hypot(dx1, dy1), l2 = std::hypot(dx2, dy2);
    if (l1 < 1e-12 || l2 < 1e-12) return {0.0, 0.0};
    dx1 /= l1; dy1 /= l1;
    dx2 /= l2; dy2 /= l2;
    // Left (inward) normals for CCW polygon
    Pt2 n1{ -dy1, dx1 };
    Pt2 n2{ -dy2, dx2 };
    // Solve dot(v, n1) = 1 and dot(v, n2) = 1
    double det = n1.x * n2.y - n1.y * n2.x;
    if (std::fabs(det) < 1e-7) {
        // Parallel or 180-deg spike
        return { 0.5 * (n1.x + n2.x), 0.5 * (n1.y + n2.y) };
    }
    return { (n2.y - n1.y) / det, (n1.x - n2.x) / det };
}

static void recompute_wave_vels(std::vector<WaveNode>& loop) noexcept {
    const size_t n = loop.size();
    for (size_t i = 0; i < n; ++i) {
        loop[i].vel = compute_bisector_vel(loop[(i + n - 1) % n].p, loop[i].p, loop[(i + 1) % n].p);
    }
}

static std::vector<ContourD> straight_skeleton_inset_impl(const ContourD& input_poly, double dist) {
    if (input_poly.size() < 3) return {};
    ContourD poly = input_poly;
    if (signed_area(poly) < 0.0) std::reverse(poly.begin(), poly.end());
    if (dist <= 1e-12) return {poly};

    // Clean near-duplicate & collinear vertices
    std::vector<WaveNode> init_loop;
    for (size_t i = 0; i < poly.size(); ++i) {
        Pt2 p = poly[i];
        if (!init_loop.empty() && std::hypot(p.x - init_loop.back().p.x, p.y - init_loop.back().p.y) < 1e-8) continue;
        init_loop.push_back({p, {}});
    }
    while (init_loop.size() > 1 &&
           std::hypot(init_loop.front().p.x - init_loop.back().p.x, init_loop.front().p.y - init_loop.back().p.y) < 1e-8) {
        init_loop.pop_back();
    }
    if (init_loop.size() < 3) return {};
    recompute_wave_vels(init_loop);

    std::vector<std::vector<WaveNode>> active_loops;
    active_loops.push_back(std::move(init_loop));

    double elapsed = 0.0;
    const int max_events = static_cast<int>(poly.size()) * 8 + 256;

    for (int ev = 0; ev < max_events && elapsed < dist - 1e-9 && !active_loops.empty(); ++ev) {
        double rem = dist - elapsed;
        double best_dt = rem;
        int ev_kind = 0; // 0=done, 1=edge collapse, 2=split event
        size_t ev_loop = 0, ev_i = 0, ev_e = 0;

        for (size_t li = 0; li < active_loops.size(); ++li) {
            const auto& L = active_loops[li];
            const size_t n = L.size();
            if (n < 3) continue;

            // 1. Edge collapse events
            for (size_t i = 0; i < n; ++i) {
                size_t j = (i + 1) % n;
                double ex = L[j].p.x - L[i].p.x;
                double ey = L[j].p.y - L[i].p.y;
                double elen = std::hypot(ex, ey);
                if (elen < 1e-9) {
                    best_dt = 0.0; ev_kind = 1; ev_loop = li; ev_i = i;
                    break;
                }
                double ux = ex / elen, uy = ey / elen;
                double dvx = L[j].vel.x - L[i].vel.x;
                double dvy = L[j].vel.y - L[i].vel.y;
                double rate = -(dvx * ux + dvy * uy); // shrinking speed along edge
                if (rate > 1e-9) {
                    double t_col = elen / rate;
                    if (t_col >= 0.0 && t_col < best_dt) {
                        best_dt = t_col; ev_kind = 1; ev_loop = li; ev_i = i;
                    }
                }
            }
            if (ev_kind == 1 && best_dt == 0.0) break;

            // 2. Reflex vertex split events against non-adjacent edges of the same loop
            for (size_t i = 0; i < n; ++i) {
                const Pt2& prev = L[(i + n - 1) % n].p;
                const Pt2& cur  = L[i].p;
                const Pt2& next = L[(i + 1) % n].p;
                double turn = (cur.x - prev.x) * (next.y - cur.y) - (cur.y - prev.y) * (next.x - cur.x);
                if (turn >= -1e-9) continue; // only reflex vertices split

                for (size_t e = 0; e < n; ++e) {
                    size_t e2 = (e + 1) % n;
                    if (e == i || e2 == i || e == (i + n - 1) % n || e2 == (i + n - 1) % n) continue;
                    double edx = L[e2].p.x - L[e].p.x, edy = L[e2].p.y - L[e].p.y;
                    double el = std::hypot(edx, edy);
                    if (el < 1e-9) continue;
                    // Edge inward normal n_e = (-edy/el, edx/el); edge moves inward at speed 1
                    double nx = -edy / el, ny = edx / el;
                    double d0 = (cur.x - L[e].p.x) * nx + (cur.y - L[e].p.y) * ny;
                    if (d0 <= 1e-9) continue;
                    double approach = 1.0 - (L[i].vel.x * nx + L[i].vel.y * ny);
                    if (approach <= 1e-9) continue;
                    double t_hit = d0 / approach;
                    if (t_hit <= 1e-9 || t_hit >= best_dt) continue;
                    // Check hit point falls inside moving edge segment [A(t), B(t)]
                    Pt2 vh{ cur.x + L[i].vel.x * t_hit, cur.y + L[i].vel.y * t_hit };
                    Pt2 ea{ L[e].p.x + L[e].vel.x * t_hit, L[e].p.y + L[e].vel.y * t_hit };
                    Pt2 eb{ L[e2].p.x + L[e2].vel.x * t_hit, L[e2].p.y + L[e2].vel.y * t_hit };
                    double tx = eb.x - ea.x, ty = eb.y - ea.y;
                    double t2 = tx * tx + ty * ty;
                    if (t2 > 1e-12) {
                        double proj = ((vh.x - ea.x) * tx + (vh.y - ea.y) * ty) / t2;
                        if (proj > 1e-4 && proj < 1.0 - 1e-4) {
                            best_dt = t_hit; ev_kind = 2; ev_loop = li; ev_i = i; ev_e = e;
                        }
                    }
                }
            }
        }

        // Advance all active wavefronts by best_dt
        for (auto& L : active_loops) {
            for (auto& nd : L) {
                nd.p.x += nd.vel.x * best_dt;
                nd.p.y += nd.vel.y * best_dt;
            }
        }
        elapsed += best_dt;

        if (ev_kind == 0) break;

        if (ev_kind == 1) {
            auto& L = active_loops[ev_loop];
            const size_t n = L.size();
            size_t j = (ev_i + 1) % n;
            L[ev_i].p = { 0.5 * (L[ev_i].p.x + L[j].p.x), 0.5 * (L[ev_i].p.y + L[j].p.y) };
            L.erase(L.begin() + static_cast<ptrdiff_t>(j));
            if (L.size() < 3) {
                active_loops.erase(active_loops.begin() + static_cast<ptrdiff_t>(ev_loop));
            } else {
                recompute_wave_vels(L);
            }
        } else if (ev_kind == 2) {
            // Split loop at reflex vertex ev_i colliding with edge (ev_e -> ev_e+1)
            auto L = active_loops[ev_loop];
            const size_t n = L.size();
            Pt2 hit_p = L[ev_i].p;
            std::vector<WaveNode> loop1, loop2;
            // Loop 1: hit_p -> (ev_e+1) -> ... -> (ev_i-1)
            loop1.push_back({hit_p, {}});
            for (size_t k = (ev_e + 1) % n; k != ev_i; k = (k + 1) % n) {
                loop1.push_back(L[k]);
            }
            // Loop 2: hit_p -> (ev_i+1) -> ... -> ev_e
            loop2.push_back({hit_p, {}});
            for (size_t k = (ev_i + 1) % n; k != (ev_e + 1) % n; k = (k + 1) % n) {
                loop2.push_back(L[k]);
            }
            active_loops.erase(active_loops.begin() + static_cast<ptrdiff_t>(ev_loop));
            if (loop1.size() >= 3) { recompute_wave_vels(loop1); active_loops.push_back(std::move(loop1)); }
            if (loop2.size() >= 3) { recompute_wave_vels(loop2); active_loops.push_back(std::move(loop2)); }
        }
    }

    std::vector<ContourD> raw_out;
    for (const auto& L : active_loops) {
        if (L.size() < 3) continue;
        ContourD c;
        c.reserve(L.size());
        for (const auto& nd : L) c.push_back(nd.p);
        if (signed_area(c) > 1e-9) raw_out.push_back(std::move(c));
    }
    if (raw_out.empty()) return {};
    // Final positive-winding self-intersection safeguard
    return poly2d_boolean_impl(raw_out, {}, 0, 2);
}

// ============================================================================
// 6. Full W3C SVG Path d="..." Parser + Adaptive De Casteljau Flattening
// ============================================================================

struct SvgSubpath {
    bool closed = false;
    std::vector<double> pts; // flat {x0, y0, ...}
};

struct SvgPathListData {
    std::vector<SvgSubpath> subpaths;
    std::vector<double> flat_points;
    std::vector<int> contour_sizes;
    std::vector<bool> closed_flags;

    void rebuild_flat() {
        flat_points.clear();
        contour_sizes.clear();
        closed_flags.clear();
        for (const auto& sp : subpaths) {
            flat_points.insert(flat_points.end(), sp.pts.begin(), sp.pts.end());
            contour_sizes.push_back(static_cast<int>(sp.pts.size() / 2));
            closed_flags.push_back(sp.closed);
        }
    }
};

struct SvgSubpathRef {
    std::shared_ptr<SvgPathListData> data;
    size_t idx = 0;
};

static void svg_subpath_gc(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    delete static_cast<SvgSubpathRef*>(p ? p->userdata : nullptr);
    AU2_ABI_END(p)
}

static void svg_subpath_len(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto* r = static_cast<SvgSubpathRef*>(p ? p->userdata : nullptr);
    if (!r || !r->data || r->idx >= r->data->subpaths.size()) { p->push_result_int(0); return; }
    p->push_result_int(static_cast<int>(r->data->subpaths[r->idx].pts.size()));
    AU2_ABI_END(p)
}

static void svg_subpath_index(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto* r = static_cast<SvgSubpathRef*>(p ? p->userdata : nullptr);
    if (!r || !r->data || r->idx >= r->data->subpaths.size() || p->get_param_num() < 2) return;
    auto& sp = r->data->subpaths[r->idx];
    bool is_num = host_has_param_type(p) ? (p->get_param_type(1) == PARAM_TYPE::NUMBER)
                                         : (p->get_param_string(1) == nullptr);
    if (is_num) {
        int k = p->get_param_int(1) - 1;
        if (k >= 0 && k < static_cast<int>(sp.pts.size())) p->push_result_double(sp.pts[static_cast<size_t>(k)]);
        return;
    }
    const char* key = p->get_param_string ? p->get_param_string(1) : nullptr;
    if (!key) return;
    if (std::strcmp(key, "closed") == 0) {
        p->push_result_boolean(sp.closed);
    } else if (std::strcmp(key, "pts") == 0) {
        p->push_result_array_double(sp.pts.empty() ? nullptr : sp.pts.data(), static_cast<int>(sp.pts.size()));
    }
    AU2_ABI_END(p)
}

static META_METHOD_FUNCTION g_svg_subpath_meta[] = {
    { "__index", svg_subpath_index },
    { "__len",   svg_subpath_len },
    { "__gc",    svg_subpath_gc },
    { nullptr,   nullptr }
};

struct SvgPathListHolder {
    std::shared_ptr<SvgPathListData> data;
};

static void svg_list_gc(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    delete static_cast<SvgPathListHolder*>(p ? p->userdata : nullptr);
    AU2_ABI_END(p)
}

static void svg_list_len(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto* h = static_cast<SvgPathListHolder*>(p ? p->userdata : nullptr);
    p->push_result_int((h && h->data) ? static_cast<int>(h->data->subpaths.size()) : 0);
    AU2_ABI_END(p)
}

static void svg_list_index(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto* h = static_cast<SvgPathListHolder*>(p ? p->userdata : nullptr);
    if (!h || !h->data || p->get_param_num() < 2) return;
    auto& d = *h->data;
    bool is_num = host_has_param_type(p) ? (p->get_param_type(1) == PARAM_TYPE::NUMBER)
                                         : (p->get_param_string(1) == nullptr);
    if (is_num) {
        int idx = p->get_param_int(1) - 1;
        if (idx >= 0 && idx < static_cast<int>(d.subpaths.size())) {
            p->push_result_meta_table(g_svg_subpath_meta, new SvgSubpathRef{ h->data, static_cast<size_t>(idx) });
        }
        return;
    }
    const char* key = p->get_param_string ? p->get_param_string(1) : nullptr;
    if (!key) return;
    if (std::strcmp(key, "count") == 0 || std::strcmp(key, "num_subpaths") == 0) {
        p->push_result_int(static_cast<int>(d.subpaths.size()));
    } else if (std::strcmp(key, "flat_points") == 0) {
        p->push_result_array_double(d.flat_points.empty() ? nullptr : d.flat_points.data(),
                                    static_cast<int>(d.flat_points.size()));
    } else if (std::strcmp(key, "contour_sizes") == 0) {
        p->push_result_array_int(d.contour_sizes.empty() ? nullptr : d.contour_sizes.data(),
                                 static_cast<int>(d.contour_sizes.size()));
    }
    AU2_ABI_END(p)
}

static META_METHOD_FUNCTION g_svg_list_meta[] = {
    { "__index", svg_list_index },
    { "__len",   svg_list_len },
    { "__gc",    svg_list_gc },
    { nullptr,   nullptr }
};

static void svg_push_pt(std::vector<double>& pts, double x, double y) {
    if (pts.size() >= 2) {
        double dx = x - pts[pts.size() - 2];
        double dy = y - pts[pts.size() - 1];
        if (dx * dx + dy * dy < 1e-12) return;
    }
    pts.push_back(x);
    pts.push_back(y);
}

static void flatten_cubic_decasteljau(Pt2 p0, Pt2 p1, Pt2 p2, Pt2 p3, double tol2,
                                      std::vector<double>& out, int depth = 0) {
    // Measure max control point distance from chord p0->p3
    double dx = p3.x - p0.x, dy = p3.y - p0.y;
    double l2 = dx * dx + dy * dy;
    double d1 = 0.0, d2 = 0.0;
    if (l2 > 1e-18) {
        double c1 = (p1.x - p0.x) * dy - (p1.y - p0.y) * dx;
        double c2 = (p2.x - p0.x) * dy - (p2.y - p0.y) * dx;
        d1 = (c1 * c1) / l2;
        d2 = (c2 * c2) / l2;
    } else {
        d1 = (p1.x - p0.x) * (p1.x - p0.x) + (p1.y - p0.y) * (p1.y - p0.y);
        d2 = (p2.x - p0.x) * (p2.x - p0.x) + (p2.y - p0.y) * (p2.y - p0.y);
    }
    if (depth >= 12 || std::max(d1, d2) <= tol2 * (16.0 / 9.0)) {
        svg_push_pt(out, p3.x, p3.y);
        return;
    }
    Pt2 p01{0.5 * (p0.x + p1.x), 0.5 * (p0.y + p1.y)};
    Pt2 p12{0.5 * (p1.x + p2.x), 0.5 * (p1.y + p2.y)};
    Pt2 p23{0.5 * (p2.x + p3.x), 0.5 * (p2.y + p3.y)};
    Pt2 p012{0.5 * (p01.x + p12.x), 0.5 * (p01.y + p12.y)};
    Pt2 p123{0.5 * (p12.x + p23.x), 0.5 * (p12.y + p23.y)};
    Pt2 mid{0.5 * (p012.x + p123.x), 0.5 * (p012.y + p123.y)};
    flatten_cubic_decasteljau(p0, p01, p012, mid, tol2, out, depth + 1);
    flatten_cubic_decasteljau(mid, p123, p23, p3, tol2, out, depth + 1);
}

static void flatten_quad_decasteljau(Pt2 p0, Pt2 p1, Pt2 p2, double tol2,
                                     std::vector<double>& out, int depth = 0) {
    Pt2 c1{ p0.x + (2.0 / 3.0) * (p1.x - p0.x), p0.y + (2.0 / 3.0) * (p1.y - p0.y) };
    Pt2 c2{ p2.x + (2.0 / 3.0) * (p1.x - p2.x), p2.y + (2.0 / 3.0) * (p1.y - p2.y) };
    flatten_cubic_decasteljau(p0, c1, c2, p2, tol2, out, depth);
}

static void flatten_svg_arc(Pt2 p0, double rx, double ry, double x_rot_deg,
                            int large_arc, int sweep, Pt2 p1, double tol,
                            std::vector<double>& out) {
    if (std::hypot(p1.x - p0.x, p1.y - p0.y) < 1e-9) return;
    rx = std::fabs(rx);
    ry = std::fabs(ry);
    if (rx < 1e-9 || ry < 1e-9) {
        svg_push_pt(out, p1.x, p1.y);
        return;
    }
    // W3C SVG Appendix F.6.5 Endpoint-to-Center Parameterization
    double phi = x_rot_deg * (PI_D / 180.0);
    double cphi = std::cos(phi), sphi = std::sin(phi);
    double dx2 = 0.5 * (p0.x - p1.x), dy2 = 0.5 * (p0.y - p1.y);
    double x1p =  cphi * dx2 + sphi * dy2;
    double y1p = -sphi * dx2 + cphi * dy2;

    double lam = (x1p * x1p) / (rx * rx) + (y1p * y1p) / (ry * ry);
    if (lam > 1.0) {
        double s = std::sqrt(lam);
        rx *= s; ry *= s;
    }

    double rx2 = rx * rx, ry2 = ry * ry;
    double x1p2 = x1p * x1p, y1p2 = y1p * y1p;
    double num = std::max(0.0, rx2 * ry2 - rx2 * y1p2 - ry2 * x1p2);
    double den = rx2 * y1p2 + ry2 * x1p2;
    double factor = (den > 1e-18) ? std::sqrt(num / den) : 0.0;
    if (large_arc == sweep) factor = -factor;

    double cxp =  factor * (rx * y1p / ry);
    double cyp = -factor * (ry * x1p / rx);
    double cx = cphi * cxp - sphi * cyp + 0.5 * (p0.x + p1.x);
    double cy = sphi * cxp + cphi * cyp + 0.5 * (p0.y + p1.y);

    auto vec_ang = [](double ux, double uy, double vx, double vy) noexcept {
        double dp = ux * vx + uy * vy;
        double cr = ux * vy - uy * vx;
        return std::atan2(cr, dp);
    };
    double vx0 = (x1p - cxp) / rx, vy0 = (y1p - cyp) / ry;
    double vx1 = (-x1p - cxp) / rx, vy1 = (-y1p - cyp) / ry;
    double theta1 = vec_ang(1.0, 0.0, vx0, vy0);
    double dtheta = vec_ang(vx0, vy0, vx1, vy1);
    if (!sweep && dtheta > 0.0) dtheta -= TAU_D;
    if (sweep && dtheta < 0.0)  dtheta += TAU_D;

    double rmax = std::max(rx, ry);
    double max_step = (tol > 1e-6 && rmax > tol)
        ? (2.0 * std::acos(std::clamp(1.0 - tol / rmax, -1.0, 1.0)))
        : (PI_D / 16.0);
    max_step = std::clamp(max_step, PI_D / 128.0, PI_D / 4.0);
    int segs = std::clamp(static_cast<int>(std::ceil(std::fabs(dtheta) / max_step)), 2, 256);

    for (int i = 1; i <= segs; ++i) {
        double t = theta1 + dtheta * (static_cast<double>(i) / segs);
        double ct = std::cos(t), st = std::sin(t);
        double x = cphi * (rx * ct) - sphi * (ry * st) + cx;
        double y = sphi * (rx * ct) + cphi * (ry * st) + cy;
        svg_push_pt(out, x, y);
    }
}

struct SvgScanner {
    const char* s = nullptr;
    size_t pos = 0;

    void skip_wsp_comma() noexcept {
        while (s[pos] && (std::isspace(static_cast<unsigned char>(s[pos])) || s[pos] == ',')) ++pos;
    }

    bool has_number() noexcept {
        skip_wsp_comma();
        char c = s[pos];
        return (c >= '0' && c <= '9') || c == '+' || c == '-' || c == '.';
    }

    bool read_number(double& out) noexcept {
        skip_wsp_comma();
        if (!has_number()) return false;
        // Strict SVG number grammar: optional sign, digits, optional dot+digits, optional exponent
        size_t start = pos;
        if (s[pos] == '+' || s[pos] == '-') ++pos;
        bool has_dig = false;
        while (s[pos] >= '0' && s[pos] <= '9') { ++pos; has_dig = true; }
        if (s[pos] == '.') {
            ++pos;
            while (s[pos] >= '0' && s[pos] <= '9') { ++pos; has_dig = true; }
        }
        if (!has_dig) { pos = start; return false; }
        if (s[pos] == 'e' || s[pos] == 'E') {
            size_t epos = pos++;
            if (s[pos] == '+' || s[pos] == '-') ++pos;
            bool edig = false;
            while (s[pos] >= '0' && s[pos] <= '9') { ++pos; edig = true; }
            if (!edig) pos = epos;
        }
        std::string tok(s + start, pos - start);
        out = std::strtod(tok.c_str(), nullptr);
        if (!std::isfinite(out)) out = 0.0;
        return true;
    }

    bool read_flag(int& out) noexcept {
        skip_wsp_comma();
        if (s[pos] == '0' || s[pos] == '1') {
            out = (s[pos] == '1') ? 1 : 0;
            ++pos;
            return true;
        }
        return false;
    }
};

// ============================================================================
// 7. Variable-Width Stroke Expansion (Calligraphy / Tapered, Self-Intersection Free)
// ============================================================================

static void append_disk(std::vector<ContourD>& shapes, Pt2 c, double r, int segs = 16) {
    if (r < 1e-7) return;
    ContourD d;
    d.reserve(static_cast<size_t>(segs));
    for (int i = 0; i < segs; ++i) {
        double a = TAU_D * static_cast<double>(i) / segs;
        d.push_back({c.x + r * std::cos(a), c.y + r * std::sin(a)});
    }
    shapes.push_back(std::move(d));
}

static std::vector<ContourD> stroke_expand_impl(
    const ContourD& pts,
    const std::vector<double>& widths,
    bool closed,
    int cap_type,
    int join_type,
    double miter_limit)
{
    const size_t n = pts.size();
    if (n < 2) return {};

    // Deduplicate adjacent identical points
    ContourD clean_p;
    std::vector<double> clean_r;
    for (size_t i = 0; i < n; ++i) {
        double r = 0.5 * std::max(0.0, (i < widths.size()) ? widths[i] : widths.back());
        if (!clean_p.empty() && std::hypot(pts[i].x - clean_p.back().x, pts[i].y - clean_p.back().y) < 1e-8) {
            clean_r.back() = std::max(clean_r.back(), r);
            continue;
        }
        clean_p.push_back(pts[i]);
        clean_r.push_back(r);
    }
    if (closed && clean_p.size() > 2 &&
        std::hypot(clean_p.front().x - clean_p.back().x, clean_p.front().y - clean_p.back().y) < 1e-8) {
        clean_p.pop_back();
        clean_r.pop_back();
    }
    const size_t m = clean_p.size();
    if (m < 2) return {};

    const size_t nseg = closed ? m : (m - 1);
    std::vector<ContourD> pieces;
    pieces.reserve(nseg * 3 + 4);

    std::vector<Pt2> seg_dir(nseg), seg_nL(nseg);
    for (size_t i = 0; i < nseg; ++i) {
        Pt2 a = clean_p[i], b = clean_p[(i + 1) % m];
        double dx = b.x - a.x, dy = b.y - a.y;
        double d = std::hypot(dx, dy);
        if (d < 1e-12) { seg_dir[i] = {1, 0}; seg_nL[i] = {0, 1}; continue; }
        double ux = dx / d, uy = dy / d;
        seg_dir[i] = {ux, uy};
        seg_nL[i]  = {-uy, ux};

        double ra = clean_r[i], rb = clean_r[(i + 1) % m];
        if (ra < 1e-7 && rb < 1e-7) continue;

        // Exact tapered quad (uses external bitangents if |rb - ra| < d for smooth round tapers)
        double dr = rb - ra;
        if (join_type == 1 && std::fabs(dr) > 1e-6 && std::fabs(dr) < d * 0.999) {
            double sin_a = -dr / d;
            double cos_a = std::sqrt(std::max(0.0, 1.0 - sin_a * sin_a));
            Pt2 n1{ ux * sin_a - uy * cos_a, uy * sin_a + ux * cos_a };
            Pt2 n2{ ux * sin_a + uy * cos_a, uy * sin_a - ux * cos_a };
            ContourD quad = {
                {a.x + n2.x * ra, a.y + n2.y * ra},
                {b.x + n2.x * rb, b.y + n2.y * rb},
                {b.x + n1.x * rb, b.y + n1.y * rb},
                {a.x + n1.x * ra, a.y + n1.y * ra}
            };
            if (signed_area(quad) < 0.0) std::reverse(quad.begin(), quad.end());
            pieces.push_back(std::move(quad));
        } else {
            Pt2 nL = seg_nL[i];
            ContourD quad = {
                {a.x - nL.x * ra, a.y - nL.y * ra},
                {b.x - nL.x * rb, b.y - nL.y * rb},
                {b.x + nL.x * rb, b.y + nL.y * rb},
                {a.x + nL.x * ra, a.y + nL.y * ra}
            };
            if (signed_area(quad) < 0.0) std::reverse(quad.begin(), quad.end());
            pieces.push_back(std::move(quad));
        }
    }

    // Joins at interior vertices (and start/end if closed)
    for (size_t i = 0; i < m; ++i) {
        if (!closed && (i == 0 || i == m - 1)) continue;
        size_t s_prev = (i + nseg - 1) % nseg;
        size_t s_next = i % nseg;
        double r = clean_r[i];
        if (r < 1e-7) continue;

        if (join_type == 1) {
            append_disk(pieces, clean_p[i], r, 16);
        } else {
            double turn = seg_dir[s_prev].x * seg_dir[s_next].y - seg_dir[s_prev].y * seg_dir[s_next].x;
            if (turn > 1e-6) {
                // Left turn -> outer side is RIGHT (-nL)
                Pt2 n1{-seg_nL[s_prev].x, -seg_nL[s_prev].y};
                Pt2 n2{-seg_nL[s_next].x, -seg_nL[s_next].y};
                append_join_wedge(pieces, clean_p[i], n1, n2, r, join_type, miter_limit, 0.25, true);
            } else if (turn < -1e-6) {
                // Right turn -> outer side is LEFT (+nL)
                append_join_wedge(pieces, clean_p[i], seg_nL[s_prev], seg_nL[s_next], r, join_type, miter_limit, 0.25, false);
            }
        }
    }

    // Caps at open endpoints
    if (!closed) {
        auto add_cap = [&](Pt2 p, Pt2 out_dir, double r) {
            if (r < 1e-7) return;
            if (cap_type == 1) {
                append_disk(pieces, p, r, 16);
            } else if (cap_type == 2) {
                Pt2 nL{ -out_dir.y, out_dir.x };
                Pt2 ext{ p.x + out_dir.x * r, p.y + out_dir.y * r };
                ContourD q = {
                    {p.x   - nL.x * r, p.y   - nL.y * r},
                    {ext.x - nL.x * r, ext.y - nL.y * r},
                    {ext.x + nL.x * r, ext.y + nL.y * r},
                    {p.x   + nL.x * r, p.y   + nL.y * r}
                };
                if (signed_area(q) < 0.0) std::reverse(q.begin(), q.end());
                pieces.push_back(std::move(q));
            }
        };
        add_cap(clean_p.front(), {-seg_dir.front().x, -seg_dir.front().y}, clean_r.front());
        add_cap(clean_p.back(),  seg_dir.back(), clean_r.back());
    }

    if (pieces.empty()) return {};
    return poly2d_boolean_impl(pieces, {}, 0 /* Union */, 2 /* Positive */);
}

// ============================================================================
// 8. Optimal 2D Shape Morph Matching (Arc-Length Resample + Min-L2 Cyclic Shift)
// ============================================================================

struct ShapeMorphData {
    std::vector<double> a;
    std::vector<double> b;
    int shift = 0;
    int sample_n = 0;
    double cost = 0.0;
};

static void shape_morph_gc(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    delete static_cast<ShapeMorphData*>(p ? p->userdata : nullptr);
    AU2_ABI_END(p)
}

static void shape_morph_index(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto* d = static_cast<ShapeMorphData*>(p ? p->userdata : nullptr);
    if (!d || p->get_param_num() < 2) return;
    bool is_num = host_has_param_type(p) ? (p->get_param_type(1) == PARAM_TYPE::NUMBER)
                                         : (p->get_param_string(1) == nullptr);
    if (is_num) {
        int idx = p->get_param_int(1);
        if (idx == 1) p->push_result_array_double(d->a.data(), static_cast<int>(d->a.size()));
        else if (idx == 2) p->push_result_array_double(d->b.data(), static_cast<int>(d->b.size()));
        return;
    }
    const char* k = p->get_param_string ? p->get_param_string(1) : nullptr;
    if (!k) return;
    if (std::strcmp(k, "a") == 0)             p->push_result_array_double(d->a.data(), static_cast<int>(d->a.size()));
    else if (std::strcmp(k, "b") == 0)        p->push_result_array_double(d->b.data(), static_cast<int>(d->b.size()));
    else if (std::strcmp(k, "shift") == 0)    p->push_result_int(d->shift);
    else if (std::strcmp(k, "sample_n") == 0) p->push_result_int(d->sample_n);
    else if (std::strcmp(k, "cost") == 0)     p->push_result_double(d->cost);
    AU2_ABI_END(p)
}

static META_METHOD_FUNCTION g_shape_morph_meta[] = {
    { "__index", shape_morph_index },
    { "__gc",    shape_morph_gc },
    { nullptr,   nullptr }
};

static ContourD resample_closed_arclen(ContourD poly, int sample_n) {
    if (poly.size() < 2 || sample_n < 3) return poly;
    if (signed_area(poly) < 0.0) std::reverse(poly.begin(), poly.end());
    const size_t n = poly.size();
    std::vector<double> cum(n + 1, 0.0);
    for (size_t i = 0; i < n; ++i) {
        const Pt2& a = poly[i];
        const Pt2& b = poly[(i + 1) % n];
        cum[i + 1] = cum[i] + std::hypot(b.x - a.x, b.y - a.y);
    }
    double perim = cum[n];
    ContourD out;
    out.reserve(static_cast<size_t>(sample_n));
    if (perim < 1e-12) {
        out.assign(static_cast<size_t>(sample_n), poly[0]);
        return out;
    }
    size_t seg = 0;
    for (int k = 0; k < sample_n; ++k) {
        double target = perim * (static_cast<double>(k) / sample_n);
        while (seg + 1 < n && cum[seg + 1] < target) ++seg;
        double slen = cum[seg + 1] - cum[seg];
        double t = (slen > 1e-12) ? std::clamp((target - cum[seg]) / slen, 0.0, 1.0) : 0.0;
        const Pt2& a = poly[seg];
        const Pt2& b = poly[(seg + 1) % n];
        out.push_back({ a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t });
    }
    return out;
}

// ============================================================================
// 9. Constrained Delaunay Triangulation (Earcut + Steiner + Lawson Edge Flips)
// ============================================================================

struct UndirEdge {
    int a, b;
    UndirEdge(int u, int v) noexcept : a(u < v ? u : v), b(u < v ? v : u) {}
    bool operator==(const UndirEdge& o) const noexcept { return a == o.a && b == o.b; }
};

struct UndirEdgeHash {
    size_t operator()(const UndirEdge& e) const noexcept {
        return static_cast<size_t>(splitmix64((static_cast<uint64_t>(static_cast<uint32_t>(e.a)) << 32) |
                                                static_cast<uint32_t>(e.b)));
    }
};

struct Tri {
    int v[3] = {0, 0, 0};
    int adj[3] = {-1, -1, -1}; // adj[k] = neighbor opposite v[k] (across edge v[(k+1)%3] -> v[(k+2)%3])
    bool alive = true;
};

static int find_tri_edge_slot(const Tri& t, int u, int v) noexcept {
    for (int k = 0; k < 3; ++k) {
        int a = t.v[(k + 1) % 3], b = t.v[(k + 2) % 3];
        if ((a == u && b == v) || (a == v && b == u)) return k;
    }
    return -1;
}

static void set_tri_adj(std::vector<Tri>& tris, int t1, int t2, int u, int v) noexcept {
    if (t1 >= 0) {
        int s1 = find_tri_edge_slot(tris[static_cast<size_t>(t1)], u, v);
        if (s1 >= 0) tris[static_cast<size_t>(t1)].adj[s1] = t2;
    }
    if (t2 >= 0) {
        int s2 = find_tri_edge_slot(tris[static_cast<size_t>(t2)], u, v);
        if (s2 >= 0) tris[static_cast<size_t>(t2)].adj[s2] = t1;
    }
}

static void cdt_triangulate_impl(
    const ContourD& outer_in,
    const std::vector<ContourD>& holes_in,
    const ContourD& steiner_in,
    std::vector<double>& out_verts,
    std::vector<int>& out_indices)
{
    out_verts.clear();
    out_indices.clear();
    if (outer_in.size() < 3) return;

    // 1. Prepare vertices & constrained boundary edge set
    std::vector<Pt2> verts;
    std::unordered_set<UndirEdge, UndirEdgeHash> constrained;

    ContourD outer = outer_in;
    if (signed_area(outer) < 0.0) std::reverse(outer.begin(), outer.end());
    std::vector<double> outer_xy = contour_to_flat(outer);
    const int n_outer = static_cast<int>(outer.size());
    for (int i = 0; i < n_outer; ++i) {
        verts.push_back(outer[static_cast<size_t>(i)]);
        constrained.insert(UndirEdge(i, (i + 1) % n_outer));
    }

    std::vector<std::vector<double>> holes_xy;
    for (auto h : holes_in) {
        if (h.size() < 3) continue;
        if (signed_area(h) > 0.0) std::reverse(h.begin(), h.end());
        int base = static_cast<int>(verts.size());
        int nh = static_cast<int>(h.size());
        for (int i = 0; i < nh; ++i) {
            verts.push_back(h[static_cast<size_t>(i)]);
            constrained.insert(UndirEdge(base + i, base + ((i + 1) % nh)));
        }
        holes_xy.push_back(contour_to_flat(h));
    }

    // 2. Initial valid constrained triangulation via Mapbox Earcut
    auto init_idx = earcut_triangulate_2d(outer_xy, holes_xy);
    if (init_idx.size() < 3) return;

    std::vector<Tri> tris;
    tris.reserve(init_idx.size() / 3 + steiner_in.size() * 3);
    for (size_t i = 0; i + 2 < init_idx.size(); i += 3) {
        int a = init_idx[i], b = init_idx[i + 1], c = init_idx[i + 2];
        if (a < 0 || b < 0 || c < 0 ||
            a >= static_cast<int>(verts.size()) || b >= static_cast<int>(verts.size()) || c >= static_cast<int>(verts.size())) {
            continue;
        }
        double o = shewchuk_orient2d(verts[a].x, verts[a].y, verts[b].x, verts[b].y, verts[c].x, verts[c].y);
        if (o < 0.0) std::swap(b, c);
        if (std::fabs(o) == 0.0) continue;
        Tri t;
        t.v[0] = a; t.v[1] = b; t.v[2] = c;
        tris.push_back(t);
    }
    if (tris.empty()) return;

    // Build initial adjacency map
    {
        std::unordered_map<UndirEdge, std::pair<int, int>, UndirEdgeHash> em;
        em.reserve(tris.size() * 3);
        for (int ti = 0; ti < static_cast<int>(tris.size()); ++ti) {
            const auto& t = tris[static_cast<size_t>(ti)];
            for (int k = 0; k < 3; ++k) {
                UndirEdge ek(t.v[(k + 1) % 3], t.v[(k + 2) % 3]);
                auto it = em.find(ek);
                if (it == em.end()) {
                    em.emplace(ek, std::make_pair(ti, k));
                } else {
                    int tj = it->second.first;
                    int kj = it->second.second;
                    tris[static_cast<size_t>(ti)].adj[k] = tj;
                    tris[static_cast<size_t>(tj)].adj[kj] = ti;
                }
            }
        }
    }

    // 3. Insert interior Steiner points (triangle 1->3 or shared-edge 2->4 split)
    for (const Pt2& sp : steiner_in) {
        // Reject near-duplicate of any existing vertex
        bool dup = false;
        for (const auto& vp : verts) {
            if ((vp.x - sp.x) * (vp.x - sp.x) + (vp.y - sp.y) * (vp.y - sp.y) < 1e-12) { dup = true; break; }
        }
        if (dup) continue;

        int host_t = -1;
        int on_edge_slot = -1;
        for (int ti = 0; ti < static_cast<int>(tris.size()); ++ti) {
            if (!tris[static_cast<size_t>(ti)].alive) continue;
            const auto& t = tris[static_cast<size_t>(ti)];
            const Pt2& pa = verts[t.v[0]];
            const Pt2& pb = verts[t.v[1]];
            const Pt2& pc = verts[t.v[2]];
            double o0 = shewchuk_orient2d(pb.x, pb.y, pc.x, pc.y, sp.x, sp.y);
            double o1 = shewchuk_orient2d(pc.x, pc.y, pa.x, pa.y, sp.x, sp.y);
            double o2 = shewchuk_orient2d(pa.x, pa.y, pb.x, pb.y, sp.x, sp.y);
            if (o0 >= 0.0 && o1 >= 0.0 && o2 >= 0.0) {
                host_t = ti;
                if (o0 == 0.0) on_edge_slot = 0;
                else if (o1 == 0.0) on_edge_slot = 1;
                else if (o2 == 0.0) on_edge_slot = 2;
                break;
            }
        }
        if (host_t < 0) continue;

        int vid = static_cast<int>(verts.size());
        verts.push_back(sp);

        if (on_edge_slot < 0) {
            // Strictly inside triangle host_t: split into 3 triangles
            Tri orig = tris[static_cast<size_t>(host_t)];
            int a = orig.v[0], b = orig.v[1], c = orig.v[2];
            int n_bc = orig.adj[0], n_ca = orig.adj[1], n_ab = orig.adj[2];
            int t0 = host_t;
            int t1 = static_cast<int>(tris.size());
            int t2 = t1 + 1;
            tris.resize(static_cast<size_t>(t2 + 1));

            tris[t0] = { {a, b, vid}, {t1, t2, n_ab}, true };
            tris[t1] = { {b, c, vid}, {t2, t0, n_bc}, true };
            tris[t2] = { {c, a, vid}, {t0, t1, n_ca}, true };

            set_tri_adj(tris, t0, n_ab, a, b);
            set_tri_adj(tris, t1, n_bc, b, c);
            set_tri_adj(tris, t2, n_ca, c, a);
        } else {
            // On edge opposite v[on_edge_slot]
            Tri orig = tris[static_cast<size_t>(host_t)];
            int k = on_edge_slot;
            int opp = orig.v[k];
            int u = orig.v[(k + 1) % 3];
            int v = orig.v[(k + 2) % 3];
            int nb_opp = orig.adj[k];
            int nb_ou = orig.adj[(k + 2) % 3]; // across opp-u
            int nb_vo = orig.adj[(k + 1) % 3]; // across v-opp

            UndirEdge ek(u, v);
            bool was_constrained = (constrained.count(ek) > 0);
            if (was_constrained) {
                constrained.erase(ek);
                constrained.insert(UndirEdge(u, vid));
                constrained.insert(UndirEdge(vid, v));
            }

            if (nb_opp < 0 || !tris[static_cast<size_t>(nb_opp)].alive) {
                int t0 = host_t;
                int t1 = static_cast<int>(tris.size());
                tris.push_back(Tri{});
                tris[t0] = { {opp, u, vid}, {-1, t1, nb_ou}, true };
                tris[t1] = { {opp, vid, v}, {-1, nb_vo, t0}, true };
                set_tri_adj(tris, t0, nb_ou, opp, u);
                set_tri_adj(tris, t1, nb_vo, v, opp);
            } else {
                Tri orig2 = tris[static_cast<size_t>(nb_opp)];
                int k2 = find_tri_edge_slot(orig2, u, v);
                if (k2 < 0) continue;
                int opp2 = orig2.v[k2];
                // In orig2 (CCW), edge is v -> u so (k2+1)%3 == v, (k2+2)%3 == u
                int nb_v_o2 = orig2.adj[(k2 + 2) % 3]; // across opp2-v
                int nb_o2_u = orig2.adj[(k2 + 1) % 3]; // across u-opp2
                int t0 = host_t;
                int t1 = nb_opp;
                int t2 = static_cast<int>(tris.size());
                int t3 = t2 + 1;
                tris.resize(static_cast<size_t>(t3 + 1));

                tris[t0] = { {opp,  u, vid}, {t3, t2, nb_ou}, true };
                tris[t2] = { {opp, vid, v }, {t1, nb_vo, t0}, true };
                tris[t1] = { {opp2, v, vid}, {t2, t3, nb_v_o2}, true };
                tris[t3] = { {opp2, vid, u}, {t0, nb_o2_u, t1}, true };

                set_tri_adj(tris, t0, nb_ou, opp, u);
                set_tri_adj(tris, t2, nb_vo, v, opp);
                set_tri_adj(tris, t1, nb_v_o2, opp2, v);
                set_tri_adj(tris, t3, nb_o2_u, u, opp2);
            }
        }
    }

    // 4. Lawson Delaunay Edge-Flipping with exact Shewchuk incircle & orient2d
    std::queue<std::pair<int, int>> flip_q;
    for (int ti = 0; ti < static_cast<int>(tris.size()); ++ti) {
        if (!tris[static_cast<size_t>(ti)].alive) continue;
        for (int k = 0; k < 3; ++k) {
            int nb = tris[static_cast<size_t>(ti)].adj[k];
            if (nb > ti) flip_q.emplace(ti, nb);
        }
    }

    const size_t max_flips = tris.size() * 64 + 1024;
    size_t flips = 0;
    while (!flip_q.empty() && flips < max_flips) {
        auto [t1, t2] = flip_q.front();
        flip_q.pop();
        if (t1 < 0 || t2 < 0 || !tris[t1].alive || !tris[t2].alive) continue;

        int s1 = -1, s2 = -1;
        for (int k = 0; k < 3; ++k) if (tris[t1].adj[k] == t2) { s1 = k; break; }
        for (int k = 0; k < 3; ++k) if (tris[t2].adj[k] == t1) { s2 = k; break; }
        if (s1 < 0 || s2 < 0) continue;

        int c = tris[t1].v[s1];
        int a = tris[t1].v[(s1 + 1) % 3];
        int b = tris[t1].v[(s1 + 2) % 3];
        int d = tris[t2].v[s2];

        // Lock constrained boundary & hole edges
        if (constrained.count(UndirEdge(a, b)) > 0) continue;

        const Pt2& pa = verts[a];
        const Pt2& pb = verts[b];
        const Pt2& pc = verts[c];
        const Pt2& pd = verts[d];

        // Check strict quad convexity & Shewchuk Delaunay incircle criterion
        if (shewchuk_orient2d(pa.x, pa.y, pd.x, pd.y, pc.x, pc.y) <= 0.0) continue;
        if (shewchuk_orient2d(pb.x, pb.y, pc.x, pc.y, pd.x, pd.y) <= 0.0) continue;
        if (shewchuk_incircle(pa.x, pa.y, pb.x, pb.y, pc.x, pc.y, pd.x, pd.y) <= 0.0) continue;

        // Gather external neighbors before flip
        // t1 is (c, a, b): adj[(s1+1)%3] across b-c, adj[(s1+2)%3] across c-a
        int n_bc = tris[t1].adj[(s1 + 1) % 3];
        int n_ca = tris[t1].adj[(s1 + 2) % 3];
        // t2 is (d, b, a): adj[(s2+1)%3] across a-d, adj[(s2+2)%3] across d-b
        int n_ad = tris[t2].adj[(s2 + 1) % 3];
        int n_db = tris[t2].adj[(s2 + 2) % 3];

        // Flip diagonal a-b -> c-d:
        // new t1 = (a, d, c), new t2 = (b, c, d)
        tris[t1] = { {a, d, c}, {t2, n_ca, n_ad}, true };
        tris[t2] = { {b, c, d}, {t1, n_db, n_bc}, true };

        set_tri_adj(tris, t1, n_ca, c, a);
        set_tri_adj(tris, t1, n_ad, a, d);
        set_tri_adj(tris, t2, n_db, d, b);
        set_tri_adj(tris, t2, n_bc, b, c);

        if (n_ca >= 0) flip_q.emplace(t1, n_ca);
        if (n_ad >= 0) flip_q.emplace(t1, n_ad);
        if (n_db >= 0) flip_q.emplace(t2, n_db);
        if (n_bc >= 0) flip_q.emplace(t2, n_bc);
        ++flips;
    }

    out_verts.reserve(verts.size() * 2);
    for (const auto& vp : verts) { out_verts.push_back(vp.x); out_verts.push_back(vp.y); }
    out_indices.reserve(tris.size() * 3);
    for (const auto& t : tris) {
        if (!t.alive) continue;
        out_indices.push_back(t.v[0]);
        out_indices.push_back(t.v[1]);
        out_indices.push_back(t.v[2]);
    }
}

} // anonymous namespace

// ============================================================================
// Exported SCRIPT_MODULE_FUNCTION Entry Points (Group M: 10 Exports)
// ============================================================================

void mod_poly2d_boolean(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto subj = read_contours_param(p, 0, 4);
    auto clip = read_contours_param(p, 1, 5);
    int op = std::clamp(param_int(p, 2, 0), 0, 3);
    int fill_rule = std::clamp(param_int(p, 3, 1), 0, 3);

    auto out_c = poly2d_boolean_impl(subj, clip, op, fill_rule);
    auto res = std::make_shared<ContourListData>();
    res->contours.reserve(out_c.size());
    for (const auto& c : out_c) res->contours.push_back(contour_to_flat(c));
    push_contour_list(p, std::move(res));
    AU2_ABI_END(p)
}

void mod_poly2d_offset(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto contours = read_contours_param(p, 0, 5);
    double delta = safe_clamp(param_dbl(p, 1, 0.0), -1e6, 1e6, 0.0);
    int join_type = 0;
    if (host_has_param_type(p) && p->get_param_type(2) == PARAM_TYPE::STRING) {
        const char* js = param_str(p, 2, "miter");
        if (std::strcmp(js, "round") == 0) join_type = 1;
        else if (std::strcmp(js, "bevel") == 0) join_type = 2;
        else join_type = 0;
    } else {
        join_type = std::clamp(param_int(p, 2, 0), 0, 2);
    }
    double miter_limit = safe_clamp(param_dbl(p, 3, 2.0), 1.0, 100.0, 2.0);
    double arc_tol = safe_clamp(param_dbl(p, 4, 0.25), 1e-4, 100.0, 0.25);

    auto out_c = poly2d_offset_impl(contours, delta, join_type, miter_limit, arc_tol);
    auto res = std::make_shared<ContourListData>();
    res->contours.reserve(out_c.size());
    for (const auto& c : out_c) res->contours.push_back(contour_to_flat(c));
    push_contour_list(p, std::move(res));
    AU2_ABI_END(p)
}

void mod_poly2d_simplify_rdp(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto arr = param_array_doubles(p, 0, 2000000);
    double eps = safe_clamp(param_dbl(p, 1, 1.0), 0.0, 1e9, 1.0);
    bool closed = param_bool(p, 2, false);
    ContourD pts = flat_to_contour(arr);
    if (pts.size() <= 2 || eps <= 0.0) {
        p->push_result_array_double(arr.empty() ? nullptr : arr.data(), static_cast<int>(arr.size()));
        return;
    }
    ContourD simplified;
    if (closed && pts.size() >= 4) {
        // Diameter-pair closed RDP
        const size_t n = pts.size();
        size_t ia = 0, ib = n / 2;
        double best = -1.0;
        for (size_t i = 1; i < n; ++i) {
            double d2 = (pts[i].x - pts[0].x) * (pts[i].x - pts[0].x) + (pts[i].y - pts[0].y) * (pts[i].y - pts[0].y);
            if (d2 > best) { best = d2; ia = i; }
        }
        best = -1.0;
        for (size_t i = 0; i < n; ++i) {
            double d2 = (pts[i].x - pts[ia].x) * (pts[i].x - pts[ia].x) + (pts[i].y - pts[ia].y) * (pts[i].y - pts[ia].y);
            if (d2 > best) { best = d2; ib = i; }
        }
        ContourD arc1, arc2;
        for (size_t i = ia;; i = (i + 1) % n) { arc1.push_back(pts[i]); if (i == ib) break; }
        for (size_t i = ib;; i = (i + 1) % n) { arc2.push_back(pts[i]); if (i == ia) break; }
        auto r1 = rdp_open(arc1, eps);
        auto r2 = rdp_open(arc2, eps);
        for (size_t i = 0; i + 1 < r1.size(); ++i) simplified.push_back(r1[i]);
        for (size_t i = 0; i + 1 < r2.size(); ++i) simplified.push_back(r2[i]);
        if (simplified.size() < 3) simplified = pts;
    } else {
        simplified = rdp_open(pts, eps);
    }
    auto out = contour_to_flat(simplified);
    p->push_result_array_double(out.empty() ? nullptr : out.data(), static_cast<int>(out.size()));
    AU2_ABI_END(p)
}

void mod_poly2d_convex_hull(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto arr = param_array_doubles(p, 0, 2000000);
    ContourD pts = flat_to_contour(arr);
    if (pts.size() <= 2) {
        p->push_result_array_double(arr.empty() ? nullptr : arr.data(), static_cast<int>(arr.size()));
        return;
    }
    std::sort(pts.begin(), pts.end(), [](const Pt2& a, const Pt2& b) {
        return (a.x != b.x) ? (a.x < b.x) : (a.y < b.y);
    });
    pts.erase(std::unique(pts.begin(), pts.end(), [](const Pt2& a, const Pt2& b) {
        return a.x == b.x && a.y == b.y;
    }), pts.end());

    const size_t n = pts.size();
    if (n <= 2) {
        auto out = contour_to_flat(pts);
        p->push_result_array_double(out.empty() ? nullptr : out.data(), static_cast<int>(out.size()));
        return;
    }

    ContourD hull(2 * n);
    size_t k = 0;
    for (size_t i = 0; i < n; ++i) {
        while (k >= 2 && shewchuk_orient2d(hull[k - 2].x, hull[k - 2].y,
                                           hull[k - 1].x, hull[k - 1].y,
                                           pts[i].x, pts[i].y) <= 0.0) {
            --k;
        }
        hull[k++] = pts[i];
    }
    for (size_t i = n - 1, t = k + 1; i > 0; --i) {
        const Pt2& q = pts[i - 1];
        while (k >= t && shewchuk_orient2d(hull[k - 2].x, hull[k - 2].y,
                                           hull[k - 1].x, hull[k - 1].y,
                                           q.x, q.y) <= 0.0) {
            --k;
        }
        hull[k++] = q;
    }
    if (k > 1) --k;
    hull.resize(k);
    auto out = contour_to_flat(hull);
    p->push_result_array_double(out.empty() ? nullptr : out.data(), static_cast<int>(out.size()));
    AU2_ABI_END(p)
}

void mod_poly2d_clipped_voronoi(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto s_arr = param_array_doubles(p, 0, 200000);
    auto b_arr = param_array_doubles(p, 1, 16);
    int lloyd_iters = std::clamp(param_int(p, 2, 0), 0, 64);

    ContourD sites = flat_to_contour(s_arr);
    if (sites.empty()) {
        push_contour_list(p, std::make_shared<ContourListData>());
        return;
    }

    double x0 = 0.0, y0 = 0.0, x1 = 1.0, y1 = 1.0;
    if (b_arr.size() >= 4) {
        x0 = std::min(b_arr[0], b_arr[2]);
        y0 = std::min(b_arr[1], b_arr[3]);
        x1 = std::max(b_arr[0], b_arr[2]);
        y1 = std::max(b_arr[1], b_arr[3]);
    } else {
        x0 = 1e300; y0 = 1e300; x1 = -1e300; y1 = -1e300;
        for (const auto& s : sites) {
            x0 = std::min(x0, s.x); y0 = std::min(y0, s.y);
            x1 = std::max(x1, s.x); y1 = std::max(y1, s.y);
        }
        double pad = std::max(1.0, 0.1 * std::max(x1 - x0, y1 - y0));
        x0 -= pad; y0 -= pad; x1 += pad; y1 += pad;
    }

    const ContourD bounds = { {x0, y0}, {x1, y0}, {x1, y1}, {x0, y1} };
    const size_t ns = sites.size();
    std::vector<ContourD> cells(ns);

    auto compute_cells = [&]() {
        auto worker = [&](int i0, int i1) {
            std::vector<std::pair<double, size_t>> order;
            order.reserve(ns);
            for (int ii = i0; ii < i1; ++ii) {
                const size_t i = static_cast<size_t>(ii);
                const Pt2 si = sites[i];
                order.clear();
                for (size_t j = 0; j < ns; ++j) {
                    if (j == i) continue;
                    double dx = sites[j].x - si.x, dy = sites[j].y - si.y;
                    order.emplace_back(dx * dx + dy * dy, j);
                }
                std::sort(order.begin(), order.end(), [](const auto& a, const auto& b) {
                    return a.first < b.first;
                });

                ContourD cell = bounds;
                for (const auto& [d2, j] : order) {
                    if (cell.size() < 3) break;
                    // Radius pruning: if neighbor distance > 2 * max vertex distance from si, done!
                    double max_v2 = 0.0;
                    for (const auto& vp : cell) {
                        double vx = vp.x - si.x, vy = vp.y - si.y;
                        max_v2 = std::max(max_v2, vx * vx + vy * vy);
                    }
                    if (d2 > 4.0 * max_v2 + 1e-9) break;

                    Pt2 mid{ 0.5 * (si.x + sites[j].x), 0.5 * (si.y + sites[j].y) };
                    Pt2 nin{ si.x - sites[j].x, si.y - sites[j].y };
                    if (nin.x * nin.x + nin.y * nin.y < 1e-18) continue;
                    cell = clip_poly_halfplane(cell, mid, nin);
                }
                cells[i] = std::move(cell);
            }
        };
        if (ns >= 32) g_pool.parallel_for(static_cast<int>(ns), 8, worker);
        else worker(0, static_cast<int>(ns));
    };

    compute_cells();
    for (int it = 0; it < lloyd_iters; ++it) {
        for (size_t i = 0; i < ns; ++i) {
            Pt2 c = polygon_centroid(cells[i], sites[i]);
            sites[i] = { std::clamp(c.x, x0, x1), std::clamp(c.y, y0, y1) };
        }
        compute_cells();
    }

    auto res = std::make_shared<ContourListData>();
    res->contours.reserve(ns);
    for (const auto& cell : cells) res->contours.push_back(contour_to_flat(cell));
    res->extra_sites = contour_to_flat(sites);
    push_contour_list(p, std::move(res));
    AU2_ABI_END(p)
}

void mod_poly2d_straight_skeleton_inset(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto contours = read_contours_param(p, 0);
    double dist = std::fabs(safe_clamp(param_dbl(p, 1, 1.0), -1e6, 1e6, 1.0));
    auto res = std::make_shared<ContourListData>();
    for (const auto& c : contours) {
        auto inset = straight_skeleton_inset_impl(c, dist);
        for (const auto& ic : inset) res->contours.push_back(contour_to_flat(ic));
    }
    push_contour_list(p, std::move(res));
    AU2_ABI_END(p)
}

void mod_svg_path_parse(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    const char* d_str = param_str(p, 0, "");
    double flat_tol = safe_clamp(param_dbl(p, 1, 0.5), 1e-4, 100.0, 0.5);
    const double tol2 = flat_tol * flat_tol;

    auto res = std::make_shared<SvgPathListData>();
    if (!d_str || !*d_str) {
        if (host_has_meta_table(p)) {
            p->push_result_meta_table(g_svg_list_meta, new SvgPathListHolder{ std::move(res) });
        } else {
            p->push_result_array_double(nullptr, 0);
            p->push_result_array_int(nullptr, 0);
        }
        return;
    }

    SvgScanner sc{ d_str, 0 };
    Pt2 cur{0.0, 0.0}, sub_start{0.0, 0.0};
    Pt2 last_c2{0.0, 0.0}, last_q1{0.0, 0.0};
    char prev_cmd = 0;
    char cmd = 0;

    SvgSubpath cur_sp;
    bool has_sp = false;
    auto flush_sp = [&]() {
        if (has_sp && cur_sp.pts.size() >= 2) {
            res->subpaths.push_back(std::move(cur_sp));
        }
        cur_sp = SvgSubpath{};
        has_sp = false;
    };

    while (d_str[sc.pos]) {
        sc.skip_wsp_comma();
        if (!d_str[sc.pos]) break;
        char c = d_str[sc.pos];
        if (std::isalpha(static_cast<unsigned char>(c))) {
            cmd = c;
            ++sc.pos;
        } else if (cmd == 0) {
            break;
        } else {
            // Implicit repeated command (M -> L, m -> l)
            if (cmd == 'M') cmd = 'L';
            else if (cmd == 'm') cmd = 'l';
        }

        const bool rel = (cmd >= 'a' && cmd <= 'z');
        const char up = static_cast<char>(std::toupper(static_cast<unsigned char>(cmd)));

        if (up == 'Z') {
            if (has_sp) {
                cur_sp.closed = true;
                cur = sub_start;
                flush_sp();
            }
            prev_cmd = up;
            cmd = 0;
            continue;
        }

        if (up == 'M') {
            double x = 0.0, y = 0.0;
            if (!sc.read_number(x) || !sc.read_number(y)) break;
            flush_sp();
            cur = rel ? Pt2{cur.x + x, cur.y + y} : Pt2{x, y};
            sub_start = cur;
            has_sp = true;
            svg_push_pt(cur_sp.pts, cur.x, cur.y);
            prev_cmd = 'M';
            cmd = rel ? 'l' : 'L';
            continue;
        }

        if (!has_sp) {
            has_sp = true;
            sub_start = cur;
            svg_push_pt(cur_sp.pts, cur.x, cur.y);
        }

        if (up == 'L') {
            double x = 0.0, y = 0.0;
            if (!sc.read_number(x) || !sc.read_number(y)) break;
            cur = rel ? Pt2{cur.x + x, cur.y + y} : Pt2{x, y};
            svg_push_pt(cur_sp.pts, cur.x, cur.y);
            prev_cmd = 'L';
        } else if (up == 'H') {
            double x = 0.0;
            if (!sc.read_number(x)) break;
            cur.x = rel ? (cur.x + x) : x;
            svg_push_pt(cur_sp.pts, cur.x, cur.y);
            prev_cmd = 'H';
        } else if (up == 'V') {
            double y = 0.0;
            if (!sc.read_number(y)) break;
            cur.y = rel ? (cur.y + y) : y;
            svg_push_pt(cur_sp.pts, cur.x, cur.y);
            prev_cmd = 'V';
        } else if (up == 'C') {
            double x1 = 0, y1 = 0, x2 = 0, y2 = 0, x = 0, y = 0;
            if (!sc.read_number(x1) || !sc.read_number(y1) ||
                !sc.read_number(x2) || !sc.read_number(y2) ||
                !sc.read_number(x)  || !sc.read_number(y)) break;
            Pt2 c1 = rel ? Pt2{cur.x + x1, cur.y + y1} : Pt2{x1, y1};
            Pt2 c2 = rel ? Pt2{cur.x + x2, cur.y + y2} : Pt2{x2, y2};
            Pt2 p3 = rel ? Pt2{cur.x + x,  cur.y + y } : Pt2{x,  y };
            flatten_cubic_decasteljau(cur, c1, c2, p3, tol2, cur_sp.pts);
            last_c2 = c2;
            cur = p3;
            prev_cmd = 'C';
        } else if (up == 'S') {
            double x2 = 0, y2 = 0, x = 0, y = 0;
            if (!sc.read_number(x2) || !sc.read_number(y2) ||
                !sc.read_number(x)  || !sc.read_number(y)) break;
            Pt2 c1 = (prev_cmd == 'C' || prev_cmd == 'S')
                ? Pt2{2.0 * cur.x - last_c2.x, 2.0 * cur.y - last_c2.y}
                : cur;
            Pt2 c2 = rel ? Pt2{cur.x + x2, cur.y + y2} : Pt2{x2, y2};
            Pt2 p3 = rel ? Pt2{cur.x + x,  cur.y + y } : Pt2{x,  y };
            flatten_cubic_decasteljau(cur, c1, c2, p3, tol2, cur_sp.pts);
            last_c2 = c2;
            cur = p3;
            prev_cmd = 'S';
        } else if (up == 'Q') {
            double x1 = 0, y1 = 0, x = 0, y = 0;
            if (!sc.read_number(x1) || !sc.read_number(y1) ||
                !sc.read_number(x)  || !sc.read_number(y)) break;
            Pt2 q1 = rel ? Pt2{cur.x + x1, cur.y + y1} : Pt2{x1, y1};
            Pt2 p2 = rel ? Pt2{cur.x + x,  cur.y + y } : Pt2{x,  y };
            flatten_quad_decasteljau(cur, q1, p2, tol2, cur_sp.pts);
            last_q1 = q1;
            cur = p2;
            prev_cmd = 'Q';
        } else if (up == 'T') {
            double x = 0, y = 0;
            if (!sc.read_number(x) || !sc.read_number(y)) break;
            Pt2 q1 = (prev_cmd == 'Q' || prev_cmd == 'T')
                ? Pt2{2.0 * cur.x - last_q1.x, 2.0 * cur.y - last_q1.y}
                : cur;
            Pt2 p2 = rel ? Pt2{cur.x + x, cur.y + y} : Pt2{x, y};
            flatten_quad_decasteljau(cur, q1, p2, tol2, cur_sp.pts);
            last_q1 = q1;
            cur = p2;
            prev_cmd = 'T';
        } else if (up == 'A') {
            double rx = 0, ry = 0, xrot = 0, x = 0, y = 0;
            int large_arc = 0, sweep = 0;
            if (!sc.read_number(rx) || !sc.read_number(ry) || !sc.read_number(xrot) ||
                !sc.read_flag(large_arc) || !sc.read_flag(sweep) ||
                !sc.read_number(x) || !sc.read_number(y)) break;
            Pt2 p1 = rel ? Pt2{cur.x + x, cur.y + y} : Pt2{x, y};
            flatten_svg_arc(cur, rx, ry, xrot, large_arc, sweep, p1, flat_tol, cur_sp.pts);
            cur = p1;
            prev_cmd = 'A';
        } else {
            break;
        }
    }
    flush_sp();
    res->rebuild_flat();

    if (host_has_meta_table(p)) {
        p->push_result_meta_table(g_svg_list_meta, new SvgPathListHolder{ std::move(res) });
    } else {
        p->push_result_array_double(res->flat_points.empty() ? nullptr : res->flat_points.data(),
                                    static_cast<int>(res->flat_points.size()));
        p->push_result_array_int(res->contour_sizes.empty() ? nullptr : res->contour_sizes.data(),
                                 static_cast<int>(res->contour_sizes.size()));
    }
    AU2_ABI_END(p)
}

void mod_stroke_expand_2d(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto pts_arr = param_array_doubles(p, 0, 1000000);
    ContourD pts = flat_to_contour(pts_arr);

    std::vector<double> widths;
    bool width_is_arr = false;
    if (host_has_param_type(p)) {
        width_is_arr = (p->get_param_type(1) == PARAM_TYPE::TABLE);
    } else if (p && p->get_param_array_num && p->get_param_array_num(1) > 0) {
        width_is_arr = true;
    }
    if (width_is_arr) {
        widths = param_array_doubles(p, 1, 1000000);
    } else {
        double w = safe_clamp(param_dbl(p, 1, 2.0), 0.0, 1e6, 2.0);
        widths.assign(std::max<size_t>(1, pts.size()), w);
    }
    if (widths.empty()) widths.push_back(2.0);

    bool closed = param_bool(p, 2, false);
    int cap_type = std::clamp(param_int(p, 3, 0), 0, 2);
    int join_type = std::clamp(param_int(p, 4, 1), 0, 2);
    double miter_limit = safe_clamp(param_dbl(p, 5, 4.0), 1.0, 100.0, 4.0);

    auto out_c = stroke_expand_impl(pts, widths, closed, cap_type, join_type, miter_limit);
    auto res = std::make_shared<ContourListData>();
    res->contours.reserve(out_c.size());
    for (const auto& c : out_c) res->contours.push_back(contour_to_flat(c));
    push_contour_list(p, std::move(res));
    AU2_ABI_END(p)
}

void mod_shape_morph_match_2d(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto a_arr = param_array_doubles(p, 0, 500000);
    auto b_arr = param_array_doubles(p, 1, 500000);
    int sample_n = std::clamp(param_int(p, 2, 64), 3, 4096);

    ContourD pa = flat_to_contour(a_arr);
    ContourD pb = flat_to_contour(b_arr);
    if (pa.size() < 2 || pb.size() < 2) {
        p->set_error("aul2box_core: shape_morph_match_2d requires >=2 vertices per polygon");
        return;
    }

    ContourD ra = resample_closed_arclen(std::move(pa), sample_n);
    ContourD rb = resample_closed_arclen(std::move(pb), sample_n);

    // Find cyclic shift k minimizing sum_i ||ra[i] - rb[(i+k)%N]||^2
    int best_k = 0;
    double best_d2 = 1e300;
    for (int k = 0; k < sample_n; ++k) {
        double d2 = 0.0;
        for (int i = 0; i < sample_n; ++i) {
            const Pt2& u = ra[static_cast<size_t>(i)];
            const Pt2& v = rb[static_cast<size_t>((i + k) % sample_n)];
            double dx = u.x - v.x, dy = u.y - v.y;
            d2 += dx * dx + dy * dy;
            if (d2 >= best_d2) break;
        }
        if (d2 < best_d2) {
            best_d2 = d2;
            best_k = k;
        }
    }

    ContourD rb_aligned(static_cast<size_t>(sample_n));
    for (int i = 0; i < sample_n; ++i) {
        rb_aligned[static_cast<size_t>(i)] = rb[static_cast<size_t>((i + best_k) % sample_n)];
    }

    auto out = std::make_unique<ShapeMorphData>();
    out->a = contour_to_flat(ra);
    out->b = contour_to_flat(rb_aligned);
    out->shift = best_k;
    out->sample_n = sample_n;
    out->cost = std::sqrt(best_d2 / static_cast<double>(sample_n));

    if (host_has_meta_table(p)) {
        p->push_result_meta_table(g_shape_morph_meta, out.release());
    } else {
        p->push_result_array_double(out->a.data(), static_cast<int>(out->a.size()));
        p->push_result_array_double(out->b.data(), static_cast<int>(out->b.size()));
        p->push_result_int(out->shift);
        p->push_result_double(out->cost);
    }
    AU2_ABI_END(p)
}

void mod_cdt_triangulate_2d(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto outer_arr = param_array_doubles(p, 0, 1000000);
    ContourD outer = flat_to_contour(outer_arr);
    auto holes = read_contours_param(p, 1);
    auto steiner_arr = param_array_doubles(p, 2, 1000000);
    ContourD steiner = flat_to_contour(steiner_arr);

    std::vector<double> out_verts;
    std::vector<int> out_indices;
    cdt_triangulate_impl(outer, holes, steiner, out_verts, out_indices);

    p->push_result_array_int(out_indices.empty() ? nullptr : out_indices.data(), static_cast<int>(out_indices.size()));
    p->push_result_array_double(out_verts.empty() ? nullptr : out_verts.data(), static_cast<int>(out_verts.size()));
    AU2_ABI_END(p)
}

} // namespace sgfx
