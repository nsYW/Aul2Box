#pragma once

#include "one_euro_filter.hpp"

namespace scomp {

// Row-major 8x8 correspondences from cs_planar_track_sample. To avoid a
// second flow pyramid, the current image is the grid and p1 is the previous
// image. The inverse warp therefore adds (p0 - p1) at the output pixel.
struct MotionGrid {
    bool enabled = false;
    bool automatic = false;
    float coverage = 0.f;
    float crop = 1.f;
    uint32_t lost_frames = 0u;
    bool scene_cut = false;
    float row_offset[8][2]{};
    float local_offset[64][2]{};
    float offset[64][2]{};

    // Smoothly decay accumulated mesh & rolling-shutter offsets toward identity
    // on transient blur/occlusion, or hard-reset on an abrupt scene cut.
    void decay_toward_identity(double dt, bool hard_cut = false) noexcept {
        if (hard_cut) {
            scene_cut = true;
            lost_frames = 0u;
            coverage = 0.f;
            for (int r = 0; r < 8; ++r) {
                row_offset[r][0] = row_offset[r][1] = 0.f;
            }
            for (int i = 0; i < 64; ++i) {
                local_offset[i][0] = local_offset[i][1] = 0.f;
                offset[i][0] = offset[i][1] = 0.f;
            }
            return;
        }

        scene_cut = false;
        ++lost_frames;
        const double safe_dt = std::clamp(dt, 1e-4, 1.0);
        const float keep = static_cast<float>(std::exp(-safe_dt / 0.18));
        coverage *= keep;
        if (coverage < 1e-4f) coverage = 0.f;

        auto damp = [keep](float& v) noexcept {
            v *= keep;
            if (std::abs(v) < 1e-4f) v = 0.f;
        };
        for (int r = 0; r < 8; ++r) {
            damp(row_offset[r][0]);
            damp(row_offset[r][1]);
        }
        for (int i = 0; i < 64; ++i) {
            damp(local_offset[i][0]);
            damp(local_offset[i][1]);
            offset[i][0] = row_offset[i / 8][0] + local_offset[i][0];
            offset[i][1] = row_offset[i / 8][1] + local_offset[i][1];
            if (std::abs(offset[i][0]) < 1e-4f) offset[i][0] = 0.f;
            if (std::abs(offset[i][1]) < 1e-4f) offset[i][1] = 0.f;
        }
    }

    // Cover the transformed rectangle plus the maximum mesh residual. A
    // bilinear grid value is bounded by its four nodes. Zoom in immediately
    // to protect the edges, then release slowly even on alternating jitter.
    // On extreme whip-pans that exceed max_zoom, saturate the residual center
    // shift to the safe margin instead of clipping or collapsing borders.
    void frame_crop(float (&h)[9], float w, float height, const float (&margin)[2],
                    float maximum, double dt, bool repeat) noexcept {
        const float cx = w * .5f, cy = height * .5f;
        const float max_z = std::clamp(maximum, 1.f, 2.f);
        float need = 1.f;
        float raw_shifts[2]{};
        float reaches[2]{};
        for (int ax = 0; ax < 2; ++ax) {
            const int k = ax * 3;
            const float c = ax == 0 ? cx : cy;
            raw_shifts[ax] = h[k] * cx + h[k + 1] * cy + h[k + 2] - c;
            const float shift = std::abs(raw_shifts[ax]) + margin[ax];
            const float reach = std::abs(h[k]) * (cx - .5f) + std::abs(h[k + 1]) * (cy - .5f);
            reaches[ax] = reach;
            need = (std::max)(need, reach / (std::max)(.5f, c - .5f - shift));
        }
        const double safe_dt = std::clamp(dt, 1e-4, 1.0);
        const float release = repeat ? 1.f : static_cast<float>(std::exp(-safe_dt / .55));
        crop = std::clamp((std::max)(need, 1.f + (crop - 1.f) * release), 1.f, max_z);
        for (int ax = 0; ax < 2; ++ax) {
            const int k = ax * 3;
            const float c = ax == 0 ? cx : cy;
            h[k] /= crop;
            h[k + 1] /= crop;
            float eff_shift = raw_shifts[ax];
            if (max_z > 1.001f && need > max_z) {
                const float max_allow = (std::max)(0.f, (c - .5f) - (reaches[ax] / crop) - margin[ax]);
                eff_shift = std::clamp(eff_shift, -max_allow, max_allow);
            }
            h[k + 2] = (c + eff_shift) - (h[k] * cx + h[k + 1] * cy);
        }
    }

    Affine6DofDelta advance(const PlanarCorrSample (&samples)[64], uint32_t w, uint32_t h,
                            double dt, double cutoff, double beta, bool rot, bool scale,
                            bool shear, double luma_diff = -1.0) noexcept {
        const double safe_dt = std::clamp(dt, 1e-4, 1.0);
        const double rad = (std::max)(w, h) * 0.5;
        const double cell_w = (std::max)(static_cast<double>(w) / 8.0, 1.0);
        const double cell_h = (std::max)(static_cast<double>(h) / 8.0, 1.0);
        const double local_limit_x = (std::min)(cell_w * 0.14, (std::min)(w, h) / 48.0);
        const double local_limit_y = (std::min)(cell_h * 0.14, (std::min)(w, h) / 48.0);
        // Row-coherent rolling-shutter scanline shear: horizontal row shift dx(y)
        // cannot fold horizontal cells, allowing stronger jello correction; vertical
        // row shift dy(y) is bounded well below cell_h to prevent vertical foldover.
        const double row_limit_x = 0.45 * cell_w;
        const double row_limit_y = 0.28 * cell_h;
        const double max_tx = (std::max)(32.0, 0.35 * static_cast<double>(w));
        const double max_ty = (std::max)(32.0, 0.35 * static_cast<double>(h));
        const double sigma = std::clamp(rad * 0.006, 2.0, 10.0);

        struct Node { double p[3], d[2], confidence, weight; };
        Node data[64]{};
        int valid = 0;
        for (int i = 0; i != 64; ++i) {
            const auto& s = samples[i];
            if (!(s.valid > 0.5f && s.conf > 0.15f && s.conf <= 1.f &&
                  s.x0 >= 0 && s.x0 < w && s.y0 >= 0 && s.y0 < h &&
                  s.x1 >= 0 && s.x1 < w && s.y1 >= 0 && s.y1 < h)) continue;
            data[i] = {{1., (s.x0 - w * 0.5) / rad, (s.y0 - h * 0.5) / rad},
                       {s.x0 - s.x1, s.y0 - s.y1}, s.conf * s.conf, s.conf * s.conf};
            ++valid;
        }

        auto handle_tracking_loss = [&](bool hard_cut) noexcept -> Affine6DofDelta {
            const bool cut = hard_cut || (luma_diff > 0.30);
            decay_toward_identity(safe_dt, cut);
            return {};
        };

        // Fit the full affine component, even when individual global
        // corrections are disabled. Do not put their motion back in the mesh.
        double x[3]{}, y[3]{};
        auto residual = [](const Node& n, int axis, const double* fit) noexcept {
            return n.d[axis] - fit[0] - n.p[1] * fit[1] - n.p[2] * fit[2];
        };
        if (valid < 10) return handle_tracking_loss(false);

        for (int iter = 0; iter != 4; ++iter) {
            double gram[3][3]{}, bx[3]{}, by[3]{};
            for (auto& n : data) {
                if (n.confidence == 0.) continue;
                if (iter != 0) {
                    const double dx = residual(n, 0, x), dy = residual(n, 1, y);
                    n.weight = n.confidence / (1. + (dx * dx + dy * dy) / (sigma * sigma));
                }
                for (int j = 0; j != 3; ++j) {
                    const double z = n.weight * n.p[j];
                    bx[j] += z * n.d[0];
                    by[j] += z * n.d[1];
                    for (int k = 0; k != 3; ++k) gram[j][k] += z * n.p[k];
                }
            }
            if (!solve_linear_system_3x3(gram, bx, x) || !solve_linear_system_3x3(gram, by, y))
                return handle_tracking_loss(false);
        }

        // Compute post-affine residuals before row decomposition.
        double raw_res[64][2]{};
        for (int i = 0; i != 64; ++i) {
            if (data[i].confidence == 0.) continue;
            raw_res[i][0] = residual(data[i], 0, x);
            raw_res[i][1] = residual(data[i], 1, y);
        }

        // Separate row-coherent vertical scanline shear/skew (dx(y), dy(y))
        // across the 8 correspondence rows using robust per-row median + IRLS.
        double row_d[8][2]{};
        int row_agree[8]{};
        const double rs_thresh2 = 9.0 * sigma * sigma;
        for (int r = 0; r != 8; ++r) {
            double rx[8]{}, ry[8]{};
            int cnt = 0;
            for (int c = 0; c != 8; ++c) {
                const int i = r * 8 + c;
                if (data[i].confidence == 0.) continue;
                rx[cnt] = raw_res[i][0];
                ry[cnt] = raw_res[i][1];
                ++cnt;
            }
            if (cnt < 3) continue;
            std::sort(rx, rx + cnt);
            std::sort(ry, ry + cnt);
            double mx = rx[cnt / 2];
            double my = ry[cnt / 2];

            // 2-step Cauchy IRLS around the row median to reject moving foreground outliers
            for (int it = 0; it < 2; ++it) {
                double wsum = 0., sx = 0., sy = 0.;
                for (int c = 0; c != 8; ++c) {
                    const int i = r * 8 + c;
                    if (data[i].confidence == 0.) continue;
                    const double ex = raw_res[i][0] - mx;
                    const double ey = raw_res[i][1] - my;
                    const double wt = data[i].confidence / (1. + (ex * ex + ey * ey) / (sigma * sigma));
                    wsum += wt;
                    sx += wt * raw_res[i][0];
                    sy += wt * raw_res[i][1];
                }
                if (wsum > 1e-6) {
                    mx = sx / wsum;
                    my = sy / wsum;
                }
            }

            if (std::abs(mx) > row_limit_x || std::abs(my) > row_limit_y) continue;

            int agree = 0;
            double var_sum = 0., wsum = 0.;
            for (int c = 0; c != 8; ++c) {
                const int i = r * 8 + c;
                if (data[i].confidence == 0.) continue;
                const double ex = raw_res[i][0] - mx;
                const double ey = raw_res[i][1] - my;
                const double e2 = ex * ex + ey * ey;
                if (e2 <= rs_thresh2) {
                    ++agree;
                    var_sum += data[i].confidence * e2;
                    wsum += data[i].confidence;
                }
            }
            row_agree[r] = agree;
            if (agree >= 3 && wsum > 1e-6) {
                const double col_var = var_sum / wsum;
                const double coherence = 1.0 / (1.0 + col_var / (std::max)(sigma * sigma, 1.0));
                row_d[r][0] = mx * coherence;
                row_d[r][1] = my * coherence;
            }
        }

        // Classify inliers: accept points consistent with global affine OR
        // with global affine + verified row-coherent rolling-shutter scanline shear.
        int inliers = 0;
        int extreme_outliers = 0;
        for (int i = 0; i != 64; ++i) {
            auto& n = data[i];
            if (n.confidence == 0.) continue;
            const int r = i / 8;
            const double gx = raw_res[i][0];
            const double gy = raw_res[i][1];
            const double err_g = gx * gx + gy * gy;

            const double lx = gx - row_d[r][0];
            const double ly = gy - row_d[r][1];
            const double err_r = lx * lx + ly * ly;

            const bool use_row = (row_agree[r] >= 3) && (err_r < err_g);
            const double best_err = use_row ? err_r : err_g;

            if (best_err > rs_thresh2) {
                n.weight = 0.;
                n.d[0] = 0.;
                n.d[1] = 0.;
                if (best_err > 64.0 * sigma * sigma) ++extreme_outliers;
            } else {
                ++inliers;
                // Store non-row-coherent residual for the 3x3 local mesh pass
                n.d[0] = lx;
                n.d[1] = ly;
                n.weight = n.confidence / (1. + best_err / (sigma * sigma));
            }
        }

        if (inliers < (std::max)(10, valid / 2)) {
            // Distinguish abrupt scene cut (many sharp points with contradictory
            // high-magnitude vectors) from transient motion blur / partial occlusion.
            const bool hard_cut = (valid >= 24 && inliers < 4 && extreme_outliers >= 20);
            return handle_tracking_loss(hard_cut);
        }

        lost_frames = 0u;
        scene_cut = false;
        coverage = std::clamp((inliers - 10.f) / 38.f, 0.f, 1.f);

        // 1) Accumulate high-pass row-coherent rolling shutter compensation per scanline row.
        for (int r = 0; r != 8; ++r) {
            const double speed = std::hypot(row_d[r][0], row_d[r][1]) / safe_dt;
            const double keep = 1. / (1. + 6.283185307179586 * safe_dt * (cutoff + beta * speed));
            row_offset[r][0] = static_cast<float>(std::clamp(
                (static_cast<double>(row_offset[r][0]) + row_d[r][0]) * keep, -row_limit_x, row_limit_x));
            row_offset[r][1] = static_cast<float>(std::clamp(
                (static_cast<double>(row_offset[r][1]) + row_d[r][1]) * keep, -row_limit_y, row_limit_y));
        }

        // 2) Smooth chaotic / non-row-coherent local residuals in a 3x3 tent, then
        //    accumulate high-pass local trajectories strictly bounded against noise.
        for (int i = 0; i != 64; ++i) {
            double mass = 0., d[2]{};
            for (int v = -1; v <= 1; ++v) for (int u = -1; u <= 1; ++u) {
                const int j = i + v * 8 + u;
                if (j < 0 || j >= 64 || i % 8 + u < 0 || i % 8 + u >= 8) continue;
                const auto& n = data[j];
                const double wt = n.weight * (u ? 1. : 3.) * (v ? 1. : 3.);
                mass += wt;
                d[0] += wt * n.d[0];
                d[1] += wt * n.d[1];
            }
            mass = (std::max)(mass, 1.);
            const double speed = std::hypot(d[0], d[1]) / (mass * safe_dt);
            const double keep = 1. / (1. + 6.283185307179586 * safe_dt * (cutoff + beta * speed));
            local_offset[i][0] = static_cast<float>(std::clamp(
                (static_cast<double>(local_offset[i][0]) + d[0] / mass) * keep, -local_limit_x, local_limit_x));
            local_offset[i][1] = static_cast<float>(std::clamp(
                (static_cast<double>(local_offset[i][1]) + d[1] / mass) * keep, -local_limit_y, local_limit_y));
        }

        // 3) Combine row-coherent rolling shutter + local residual and strictly enforce
        //    grid cell monotonicity so adjacent nodes NEVER cross / fold over.
        const float max_ox = static_cast<float>(0.48 * cell_w);
        const float max_oy = static_cast<float>(0.35 * cell_h);
        for (int i = 0; i != 64; ++i) {
            const int r = i / 8;
            offset[i][0] = std::clamp(row_offset[r][0] + local_offset[i][0], -max_ox, max_ox);
            offset[i][1] = std::clamp(row_offset[r][1] + local_offset[i][1], -max_oy, max_oy);
        }

        const float min_dx = -static_cast<float>(0.70 * cell_w);
        const float min_dy = -static_cast<float>(0.70 * cell_h);
        for (int pass = 0; pass < 3; ++pass) {
            for (int r = 0; r < 8; ++r) {
                for (int c = 0; c < 7; ++c) {
                    const int i0 = r * 8 + c;
                    const int i1 = i0 + 1;
                    const float diff = offset[i1][0] - offset[i0][0];
                    if (diff < min_dx) {
                        const float mid = 0.5f * (offset[i0][0] + offset[i1][0]);
                        offset[i0][0] = std::clamp(mid - 0.5f * min_dx, -max_ox, max_ox);
                        offset[i1][0] = std::clamp(mid + 0.5f * min_dx, -max_ox, max_ox);
                    }
                }
            }
            for (int r = 0; r < 7; ++r) {
                for (int c = 0; c < 8; ++c) {
                    const int i0 = r * 8 + c;
                    const int i1 = i0 + 8;
                    const float diff = offset[i1][1] - offset[i0][1];
                    if (diff < min_dy) {
                        const float mid = 0.5f * (offset[i0][1] + offset[i1][1]);
                        offset[i0][1] = std::clamp(mid - 0.5f * min_dy, -max_oy, max_oy);
                        offset[i1][1] = std::clamp(mid + 0.5f * min_dy, -max_oy, max_oy);
                    }
                }
            }
        }

        Affine6DofDelta global{};
        global.valid_pixels = inliers;
        global.tx = std::clamp(x[0], -max_tx, max_tx);
        global.ty = std::clamp(y[0], -max_ty, max_ty);
        global.a0 = x[1]; global.a1 = x[2];
        global.b0 = y[1]; global.b1 = y[2];
        return decompose_affine(global, rad, rot, scale, shear);
    }
};

} // namespace scomp
