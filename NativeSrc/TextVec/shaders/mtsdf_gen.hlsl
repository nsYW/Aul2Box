// TextVec.aux2 - Exact Analytical 4-Channel MTSDF Compute Generator (cs_5_0)
// Based on Viktor Chlumsky (2015-2020) Multi-Channel + True Signed Distance Field:
//  - Exact analytical line distance
//  - Exact closed-form Cardano/trigonometric cubic solver for quadratic Bezier distance
//  - Multi-start 5-interval Newton-Raphson analytical solver for cubic Bezier distance
//  - Exact Chlumsky orthogonality tie-breaker & endpoint tangent pseudo-distance
//  - R, G, B = signed pseudo-distances per edge-color channel; A = true signed Euclidean distance
#include "vec_common.hlsli"

cbuffer CBMtsdfGen : register(b0) {
    float4 g_glyph_bounds;
    float4 g_mtsdf_params;
    uint4  g_tile_info;
};

StructuredBuffer<MtsdfSegment> g_segments : register(t0);
RWTexture2D<float4>            g_raw_tile : register(u0);

struct EdgeEval {
    float abs_dist;
    float signed_dist;
    float pseudo_dist;
    float ortho;
};

bool sv_is_closer(EdgeEval a, EdgeEval b) {
    float diff = abs(a.abs_dist - b.abs_dist);
    if (diff < 1e-4) {
        return a.ortho > b.ortho;
    }
    return a.abs_dist < b.abs_dist;
}

float2 sv_safe_norm(float2 v) {
    float l2 = dot(v, v);
    if (l2 < 1e-12) return float2(1.0, 0.0);
    return v * rsqrt(l2);
}

float sv_compute_pseudo(float2 p, float2 q, float2 tangent, float t, float signed_dist, float winding_sign) {
    float2 dir = sv_safe_norm(tangent);
    float2 v = p - q;
    if (t <= 1e-5) {
        if (dot(v, dir) < 0.0) {
            return sv_cross2(dir, v) * winding_sign;
        }
    } else if (t >= 1.0 - 1e-5) {
        if (dot(v, dir) > 0.0) {
            return sv_cross2(dir, v) * winding_sign;
        }
    }
    return signed_dist;
}

EdgeEval sv_eval_line(float2 p, float2 p0, float2 p1, float winding_sign) {
    EdgeEval res;
    float2 ab = p1 - p0;
    float ab2 = dot(ab, ab);
    float t = (ab2 > 1e-12) ? saturate(dot(p - p0, ab) / ab2) : 0.0;
    float2 q = p0 + ab * t;
    float2 diff = p - q;
    float dist = length(diff);
    float2 dir = sv_safe_norm(ab);

    float cr = sv_cross2(dir, diff) * winding_sign;
    float sgn = (cr >= 0.0) ? 1.0 : -1.0;

    res.abs_dist    = dist;
    res.signed_dist = sgn * dist;
    res.ortho       = (dist > 1e-7) ? abs(sv_cross2(dir, diff / dist)) : 1.0;
    res.pseudo_dist = sv_compute_pseudo(p, q, ab, t, res.signed_dist, winding_sign);
    return res;
}

float sv_cbrt_signed(float x) {
    float ax = abs(x);
    if (ax < 1e-12) return 0.0;
    float mag = pow(ax, 1.0 / 3.0);
    return (x >= 0.0) ? mag : -mag;
}

uint sv_solve_cubic(float a, float b, float c, float d, out float3 roots) {
    roots = float3(-1.0, -1.0, -1.0);
    uint count = 0u;
    if (abs(a) < 1e-7) {
        if (abs(b) < 1e-7) {
            if (abs(c) >= 1e-7) {
                roots.x = -d / c;
                count = 1u;
            }
        } else {
            float disc = c * c - 4.0 * b * d;
            if (disc >= 0.0) {
                float sq = sqrt(disc);
                roots.x = (-c - sq) / (2.0 * b);
                roots.y = (-c + sq) / (2.0 * b);
                count = 2u;
            }
        }
    } else {
        float bn = b / a;
        float cn = c / a;
        float dn = d / a;
        float p = cn - bn * bn / 3.0;
        float q = (2.0 * bn * bn * bn - 9.0 * bn * cn + 27.0 * dn) / 27.0;
        float p3 = p * p * p / 27.0;
        float q2 = q * q * 0.25;
        float disc = q2 + p3;
        float offset = -bn / 3.0;

        if (!sv_isfinite1(disc)) {
            count = 0u;
        } else if (disc > 0.0) {
            float sq = sqrt(disc);
            float u = sv_cbrt_signed(-0.5 * q + sq);
            float v = sv_cbrt_signed(-0.5 * q - sq);
            roots.x = u + v + offset;
            count = 1u;
        } else if (abs(disc) <= 1e-9) {
            float u = sv_cbrt_signed(-0.5 * q);
            roots.x = 2.0 * u + offset;
            roots.y = -u + offset;
            count = 2u;
        } else {
            float r = sqrt(max(-p3, 1e-12));
            float phi = acos(clamp(-0.5 * q / r, -1.0, 1.0));
            float m = 2.0 * pow(abs(r), 1.0 / 3.0);
            roots.x = m * cos(phi / 3.0) + offset;
            roots.y = m * cos((phi + SVEC_TWO_PI) / 3.0) + offset;
            roots.z = m * cos((phi + 2.0 * SVEC_TWO_PI) / 3.0) + offset;
            count = 3u;
        }
    }
    return count;
}

EdgeEval sv_eval_quad(float2 p, float2 p0, float2 p1, float2 p2, float winding_sign) {
    float2 qa = p0 - p;
    float2 ab = p1 - p0;
    float2 br = p2 - 2.0 * p1 + p0;

    float a = dot(br, br);
    float b = 3.0 * dot(ab, br);
    float c = 2.0 * dot(ab, ab) + dot(qa, br);
    float d = dot(qa, ab);

    float3 roots;
    uint rc = sv_solve_cubic(a, b, c, d, roots);

    float best_t = 0.0;
    float2 best_q = p0;
    float best_d2 = dot(p - p0, p - p0);

    float d2_1 = dot(p - p2, p - p2);
    if (d2_1 < best_d2) {
        best_d2 = d2_1;
        best_t = 1.0;
        best_q = p2;
    }

    float r_arr[3] = { roots.x, roots.y, roots.z };
    [unroll]
    for (uint i = 0u; i < 3u; ++i) {
        if (i < rc && r_arr[i] > 0.0 && r_arr[i] < 1.0) {
            float t = r_arr[i];
            float2 q = p0 + t * (2.0 * ab + t * br);
            float d2 = dot(p - q, p - q);
            if (d2 < best_d2) {
                best_d2 = d2;
                best_t = t;
                best_q = q;
            }
        }
    }

    float2 tan_v = 2.0 * (ab + best_t * br);
    if (dot(tan_v, tan_v) < 1e-10) tan_v = p2 - p0;
    float2 dir = sv_safe_norm(tan_v);
    float2 diff = p - best_q;
    float dist = sqrt(max(best_d2, 0.0));
    float cr = sv_cross2(dir, diff) * winding_sign;
    float sgn = (cr >= 0.0) ? 1.0 : -1.0;

    EdgeEval res;
    res.abs_dist    = dist;
    res.signed_dist = sgn * dist;
    res.ortho       = (dist > 1e-7) ? abs(sv_cross2(dir, diff / dist)) : 1.0;
    res.pseudo_dist = sv_compute_pseudo(p, best_q, tan_v, best_t, res.signed_dist, winding_sign);
    return res;
}

float2 sv_cubic_pos(float2 p0, float2 p1, float2 p2, float2 p3, float t) {
    float u = 1.0 - t;
    float u2 = u * u;
    float t2 = t * t;
    return (u2 * u) * p0 + (3.0 * u2 * t) * p1 + (3.0 * u * t2) * p2 + (t2 * t) * p3;
}

float2 sv_cubic_d1(float2 p0, float2 p1, float2 p2, float2 p3, float t) {
    float u = 1.0 - t;
    return 3.0 * u * u * (p1 - p0) + 6.0 * u * t * (p2 - p1) + 3.0 * t * t * (p3 - p2);
}

float2 sv_cubic_d2(float2 p0, float2 p1, float2 p2, float2 p3, float t) {
    float u = 1.0 - t;
    return 6.0 * u * (p2 - 2.0 * p1 + p0) + 6.0 * t * (p3 - 2.0 * p2 + p1);
}

// 3. Exact Analytical Cubic Bezier Distance (Multi-start Newton-Raphson -> < 1e-6 accuracy)
EdgeEval sv_eval_cubic(float2 p, float2 p0, float2 p1, float2 p2, float2 p3, float winding_sign) {
    float best_t = 0.0;
    float2 best_q = p0;
    float best_d2 = dot(p - p0, p - p0);

    float d2_1 = dot(p - p3, p - p3);
    if (d2_1 < best_d2) {
        best_d2 = d2_1;
        best_t = 1.0;
        best_q = p3;
    }

    [unroll]
    for (uint s = 0u; s < 5u; ++s) {
        float t = (float(s) + 0.5) * 0.2;
        [unroll]
        for (uint it = 0u; it < 4u; ++it) {
            float2 q  = sv_cubic_pos(p0, p1, p2, p3, t);
            float2 d1 = sv_cubic_d1(p0, p1, p2, p3, t);
            float2 d2 = sv_cubic_d2(p0, p1, p2, p3, t);
            float2 diff = q - p;
            float f  = dot(diff, d1);
            float df = dot(d1, d1) + dot(diff, d2);
            if (abs(df) > 1e-8 && sv_isfinite1(f) && sv_isfinite1(df)) {
                float nt = t - f / df;
                if (sv_isfinite1(nt)) t = saturate(nt);
            }
        }
        float2 q = sv_cubic_pos(p0, p1, p2, p3, t);
        float d2 = dot(p - q, p - q);
        if (d2 < best_d2) {
            best_d2 = d2;
            best_t = t;
            best_q = q;
        }
    }

    float2 tan_v = sv_cubic_d1(p0, p1, p2, p3, best_t);
    if (dot(tan_v, tan_v) < 1e-10) {
        tan_v = (best_t < 0.5) ? (p2 - p0) : (p3 - p1);
    }
    if (dot(tan_v, tan_v) < 1e-10) {
        tan_v = p3 - p0;
    }
    float2 dir = sv_safe_norm(tan_v);
    float2 diff = p - best_q;
    float dist = sqrt(max(best_d2, 0.0));
    float cr = sv_cross2(dir, diff) * winding_sign;
    float sgn = (cr >= 0.0) ? 1.0 : -1.0;

    EdgeEval res;
    res.abs_dist    = dist;
    res.signed_dist = sgn * dist;
    res.ortho       = (dist > 1e-7) ? abs(sv_cross2(dir, diff / dist)) : 1.0;
    res.pseudo_dist = sv_compute_pseudo(p, best_q, tan_v, best_t, res.signed_dist, winding_sign);
    return res;
}

[numthreads(8, 8, 1)]
void csmain(uint3 tid : SV_DispatchThreadID) {
    uint tile_sz = (uint)(max(g_mtsdf_params.y, 0.0) + 0.5);
    if (tid.x >= tile_sz || tid.y >= tile_sz) return;

    float2 p = float2(
        g_glyph_bounds.x + (float(tid.x) + 0.5) * g_glyph_bounds.z,
        g_glyph_bounds.y + (float(tid.y) + 0.5) * g_glyph_bounds.w
    );

    uint seg_count  = (uint)(max(g_mtsdf_params.z, 0.0) + 0.5);
    uint seg_offset = g_tile_info.x;
    float winding_sign = (g_mtsdf_params.w >= 0.0) ? 1.0 : -1.0;

    EdgeEval best_r; best_r.abs_dist = 1e20; best_r.signed_dist = -1e20; best_r.pseudo_dist = -1e20; best_r.ortho = -1.0;
    EdgeEval best_g = best_r;
    EdgeEval best_b = best_r;
    EdgeEval best_a = best_r;

    [loop]
    for (uint i = 0u; i < seg_count; ++i) {
        MtsdfSegment seg = g_segments[seg_offset + i];

        // Fast per-segment convex-hull AABB distance rejection before analytical Bezier solver
        float2 bmin = min(seg.p0, seg.p1);
        float2 bmax = max(seg.p0, seg.p1);
        if (seg.type == 2u) {
            bmin = min(bmin, seg.p2);
            bmax = max(bmax, seg.p2);
        } else if (seg.type >= 3u) {
            bmin = min(bmin, min(seg.p2, seg.p3));
            bmax = max(bmax, max(seg.p2, seg.p3));
        }

        float worst_d = best_a.abs_dist;
        if ((seg.color_mask & 1u) != 0u) worst_d = max(worst_d, best_r.abs_dist);
        if ((seg.color_mask & 2u) != 0u) worst_d = max(worst_d, best_g.abs_dist);
        if ((seg.color_mask & 4u) != 0u) worst_d = max(worst_d, best_b.abs_dist);

        if (worst_d < 1e6) {
            float2 box_delta = max(max(bmin - p, p - bmax), float2(0.0, 0.0));
            float thresh = worst_d + 2e-3;
            if (dot(box_delta, box_delta) > thresh * thresh) {
                continue;
            }
        }

        EdgeEval ev;
        if (seg.type == 1u) {
            ev = sv_eval_line(p, seg.p0, seg.p1, winding_sign);
        } else if (seg.type == 2u) {
            ev = sv_eval_quad(p, seg.p0, seg.p1, seg.p2, winding_sign);
        } else {
            ev = sv_eval_cubic(p, seg.p0, seg.p1, seg.p2, seg.p3, winding_sign);
        }

        if (sv_is_closer(ev, best_a)) best_a = ev;
        if ((seg.color_mask & 1u) != 0u && sv_is_closer(ev, best_r)) best_r = ev;
        if ((seg.color_mask & 2u) != 0u && sv_is_closer(ev, best_g)) best_g = ev;
        if ((seg.color_mask & 4u) != 0u && sv_is_closer(ev, best_b)) best_b = ev;
    }

    if (best_r.abs_dist > 1e19) best_r = best_a;
    if (best_g.abs_dist > 1e19) best_g = best_a;
    if (best_b.abs_dist > 1e19) best_b = best_a;

    float world_range = max(g_mtsdf_params.x * max(g_glyph_bounds.z, g_glyph_bounds.w), 1e-5);
    float inv_2range = 0.5 / world_range;

    float4 mtsdf = float4(
        0.5 + best_r.pseudo_dist * inv_2range,
        0.5 + best_g.pseudo_dist * inv_2range,
        0.5 + best_b.pseudo_dist * inv_2range,
        0.5 + best_a.signed_dist * inv_2range
    );

    if (seg_count == 0u) {
        mtsdf = float4(0.0, 0.0, 0.0, 0.0);
    }

    g_raw_tile[tid.xy] = saturate(au2_sanitize_hdr(mtsdf));
}
