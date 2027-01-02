#include "aul2box_common.hpp"
#include <deque>

namespace sgfx {
namespace {

struct ParticleField {
    int kind = 0;
    float p0 = 0, p1 = 0, p2 = 0, p3 = 0, p4 = 0;
};

struct ParticleSnapshot {
    int frame = 0;
    uint32_t alive = 0;
    std::vector<float> px, py, pz, vx, vy, vz, age, inv_life, size, r, g, b, a;
    std::vector<uint32_t> seed;
    std::vector<Vec3> trail_ring;
    int trail_head = 0;
    int trail_filled = 0;
};

struct ParticleSimResource : IManagedResource {
    uint32_t capacity = 0;
    uint32_t alive = 0;
    uint32_t base_seed = 1337;
    int current_frame = 0;
    float drag = 0.05f;
    float gx = 0.0f, gy = 0.0f, gz = 0.0f;
    float curl_freq = 0.0f, curl_amp = 0.0f;

    AlignedBuffer64<float> pos_x, pos_y, pos_z;
    AlignedBuffer64<float> vel_x, vel_y, vel_z;
    AlignedBuffer64<float> age, inv_life, size;
    AlignedBuffer64<float> col_r, col_g, col_b, col_a;
    AlignedBuffer64<uint32_t> seed;
    AlignedBuffer64<uint32_t> sort_keys, sort_keys_tmp;
    AlignedBuffer64<uint32_t> sort_idx, sort_idx_tmp;
    AlignedBuffer64<uint32_t> morton;

    std::vector<ParticleField> fields;
    std::shared_ptr<EDTFieldResource> sdf_collider;
    float sdf_restitution = 0.5f;
    float sdf_friction = 0.2f;

    static constexpr int MAX_TRAIL_PARTICLES = 512;
    static constexpr int TRAIL_LEN = 16;
    std::vector<Vec3> trail_ring;
    int trail_head = 0;
    int trail_filled = 0;

    std::deque<ParticleSnapshot> snapshots;
    static constexpr size_t MAX_SNAPSHOTS = 16;
    int snap_interval = 10;

    size_t approx_bytes() const noexcept override {
        return sizeof(*this) + trail_ring.size() * sizeof(Vec3);
    }

    bool init(uint32_t cap, uint32_t sd) {
        capacity = (std::clamp(cap, 16u, MAX_PARTICLES) + 15u) & ~15u;
        base_seed = sd;
        alive = 0;
        current_frame = 0;
        bool ok = pos_x.allocate(capacity) && pos_y.allocate(capacity) && pos_z.allocate(capacity)
               && vel_x.allocate(capacity) && vel_y.allocate(capacity) && vel_z.allocate(capacity)
               && age.allocate(capacity)   && inv_life.allocate(capacity) && size.allocate(capacity)
               && col_r.allocate(capacity) && col_g.allocate(capacity) && col_b.allocate(capacity) && col_a.allocate(capacity)
               && seed.allocate(capacity)
               && sort_keys.allocate(capacity) && sort_keys_tmp.allocate(capacity)
               && sort_idx.allocate(capacity)  && sort_idx_tmp.allocate(capacity)
               && morton.allocate(capacity);
        if (!ok) return false;
        for (uint32_t i = 0; i < capacity; ++i) sort_idx.ptr[i] = i;
        trail_ring.assign(static_cast<size_t>(MAX_TRAIL_PARTICLES) * TRAIL_LEN, Vec3{0, 0, 0});
        trail_head = 0;
        trail_filled = 0;
        snapshots.clear();
        return true;
    }

    void save_snapshot(bool replace_same = false) {
        while (!snapshots.empty() && snapshots.back().frame >= current_frame) {
            if (snapshots.back().frame == current_frame) {
                if (!replace_same) return;
                snapshots.pop_back();
                break;
            }
            snapshots.pop_back();
        }
        ParticleSnapshot s;
        s.frame = current_frame;
        s.alive = alive;
        auto cp = [&](const AlignedBuffer64<float>& b, std::vector<float>& d) {
            d.assign(b.ptr, b.ptr + alive);
        };
        cp(pos_x, s.px); cp(pos_y, s.py); cp(pos_z, s.pz);
        cp(vel_x, s.vx); cp(vel_y, s.vy); cp(vel_z, s.vz);
        cp(age, s.age);  cp(inv_life, s.inv_life); cp(size, s.size);
        cp(col_r, s.r);  cp(col_g, s.g);  cp(col_b, s.b); cp(col_a, s.a);
        s.seed.assign(seed.ptr, seed.ptr + alive);
        s.trail_ring = trail_ring;
        s.trail_head = trail_head;
        s.trail_filled = trail_filled;
        // Retain frame zero even on very long timelines.
        if (snapshots.size() >= MAX_SNAPSHOTS) snapshots.erase(snapshots.begin() + 1);
        snapshots.push_back(std::move(s));
    }

    bool restore_nearest(int target_frame) {
        const ParticleSnapshot* best = nullptr;
        for (const auto& s : snapshots) {
            if (s.frame <= target_frame && (!best || s.frame > best->frame)) best = &s;
        }
        if (!best) return false;
        current_frame = best->frame;
        alive = best->alive;
        auto cp = [&](const std::vector<float>& src, AlignedBuffer64<float>& dst) {
            if (!src.empty()) std::memcpy(dst.ptr, src.data(), src.size() * sizeof(float));
        };
        cp(best->px, pos_x); cp(best->py, pos_y); cp(best->pz, pos_z);
        cp(best->vx, vel_x); cp(best->vy, vel_y); cp(best->vz, vel_z);
        cp(best->age, age);  cp(best->inv_life, inv_life); cp(best->size, size);
        cp(best->r, col_r);  cp(best->g, col_g);  cp(best->b, col_b); cp(best->a, col_a);
        if (!best->seed.empty()) std::memcpy(seed.ptr, best->seed.data(), best->seed.size() * sizeof(uint32_t));
        if (best->trail_ring.size() == trail_ring.size()) {
            trail_ring = best->trail_ring;
            trail_head = best->trail_head;
            trail_filled = best->trail_filled;
        } else {
            std::fill(trail_ring.begin(), trail_ring.end(), Vec3{0, 0, 0});
            trail_head = 0;
            trail_filled = 0;
        }
        for (uint32_t i = 0; i < alive; ++i) sort_idx.ptr[i] = i;
        return true;
    }

    static inline Vec3 attractor_deriv(int kind, const Vec3& p, float scale) noexcept {
        float x = p.x * scale, y = p.y * scale, z = p.z * scale;
        Vec3 d{0, 0, 0};
        if (kind == 2) {
            d = {10.0f * (y - x), x * (28.0f - z) - y, x * y - (8.0f / 3.0f) * z};
        } else if (kind == 3) {
            float a = 0.95f, b = 0.7f, c = 0.6f, dd = 3.5f, e = 0.25f, f = 0.1f;
            d = {(z - b) * x - dd * y, dd * x + (z - b) * y,
                 c + a * z - (z * z * z) / 3.0f - (x * x + y * y) * (1.0f + e * z) + f * z * x * x * x};
        } else if (kind == 4) {
            float b = 0.208186f;
            d = {std::sin(y) - b * x, std::sin(z) - b * y, std::sin(x) - b * z};
        } else if (kind == 5) {
            float a = 1.89f;
            d = {-a * x - 4.0f * y - 4.0f * z - y * y,
                 -a * y - 4.0f * z - 4.0f * x - z * z,
                 -a * z - 4.0f * x - 4.0f * y - x * x};
        }
        return d;
    }

    void integrate_substep(float h, const float* ext_ax = nullptr,
                           const float* ext_ay = nullptr, const float* ext_az = nullptr) {
        if (alive == 0) return;
        uint32_t n = alive;

        float f_gx = gx, f_gy = gy, f_gz = gz;
        float f_cf = curl_freq, f_ca = curl_amp;
        for (const auto& f : fields) {
            if (f.kind == 0) { f_gx += f.p0; f_gy += f.p1; f_gz += f.p2; }
            else if (f.kind == 1) { f_cf = f.p0; f_ca += f.p1; }
        }

        int n_int = static_cast<int>(n);
        g_pool.parallel_for(n_int, 4096, [&](int s, int e) {
            if (ext_ax && ext_ay && ext_az) {
                for (int i = s; i < e; ++i) {
                    vel_x.ptr[i] += ext_ax[i] * h;
                    vel_y.ptr[i] += ext_ay[i] * h;
                    vel_z.ptr[i] += ext_az[i] * h;
                }
            }
            int count = e - s;
            active_simd().particle_step_soa(count, h, f_gx, f_gy, f_gz, drag,
                                            f_cf, f_ca, base_seed ^ 0x12345678u,
                                            pos_x.ptr + s, pos_y.ptr + s, pos_z.ptr + s,
                                            vel_x.ptr + s, vel_y.ptr + s, vel_z.ptr + s,
                                            age.ptr + s, inv_life.ptr + s);

            for (const auto& fl : fields) {
                if (fl.kind >= 2 && fl.kind <= 5) {
                    float scale = std::max(fl.p0, 1e-4f);
                    float str = fl.p1;
                    float rk_dt = h * fl.p2;
                    for (int i = s; i < e; ++i) {
                        Vec3 p{pos_x.ptr[i], pos_y.ptr[i], pos_z.ptr[i]};
                        Vec3 k1 = attractor_deriv(fl.kind, p, scale);
                        Vec3 k2 = attractor_deriv(fl.kind, p + k1 * (0.5f * rk_dt), scale);
                        Vec3 k3 = attractor_deriv(fl.kind, p + k2 * (0.5f * rk_dt), scale);
                        Vec3 k4 = attractor_deriv(fl.kind, p + k3 * rk_dt, scale);
                        Vec3 dp = (k1 + k2 * 2.0f + k3 * 2.0f + k4) * (rk_dt / 6.0f);
                        vel_x.ptr[i] += dp.x * str;
                        vel_y.ptr[i] += dp.y * str;
                        vel_z.ptr[i] += dp.z * str;
                    }
                } else if (fl.kind == 6) {
                    Vec3 c{fl.p0, fl.p1, fl.p2};
                    float gamma = fl.p3, core2 = fl.p4 * fl.p4 + 1e-3f;
                    for (int i = s; i < e; ++i) {
                        Vec3 r{pos_x.ptr[i] - c.x, pos_y.ptr[i] - c.y, pos_z.ptr[i] - c.z};
                        float d2 = dot(r, r) + core2;
                        float fac = gamma / (4.0f * PI_F * d2 * std::sqrt(d2));
                        vel_x.ptr[i] += (-r.y) * fac * h;
                        vel_y.ptr[i] += ( r.x) * fac * h;
                    }
                } else if (fl.kind == 7) {
                    Vec3 c{fl.p0, fl.p1, fl.p2};
                    float str = fl.p3, soft2 = fl.p4 * fl.p4 + 1.0f;
                    for (int i = s; i < e; ++i) {
                        Vec3 d{c.x - pos_x.ptr[i], c.y - pos_y.ptr[i], c.z - pos_z.ptr[i]};
                        float fac = str / (dot(d, d) + soft2);
                        vel_x.ptr[i] += d.x * fac * h;
                        vel_y.ptr[i] += d.y * fac * h;
                        vel_z.ptr[i] += d.z * fac * h;
                    }
                }
            }

            // O(1) JFA / FH-EDT SDF Collision Response
            if (sdf_collider) {
                const auto& sdf = *sdf_collider;
                float e_rest = sdf_restitution;
                float mu = sdf_friction;
                for (int i = s; i < e; ++i) {
                    float d, nx, ny;
                    sdf.sample(pos_x.ptr[i], pos_y.ptr[i], d, nx, ny);
                    float rad = std::max(0.5f, size.ptr[i] * 0.5f);
                    if (d < rad) {
                        float pen = rad - d;
                        pos_x.ptr[i] += nx * pen;
                        pos_y.ptr[i] += ny * pen;
                        float vn = vel_x.ptr[i] * nx + vel_y.ptr[i] * ny;
                        if (vn < 0.0f) {
                            float vtx = vel_x.ptr[i] - vn * nx;
                            float vty = vel_y.ptr[i] - vn * ny;
                            float vt_len = std::sqrt(vtx * vtx + vty * vty);
                            float fric = (vt_len > 1e-6f) ? std::max(0.0f, 1.0f - mu * (1.0f + e_rest) * (-vn) / vt_len) : 0.0f;
                            vel_x.ptr[i] = (-e_rest * vn) * nx + vtx * fric;
                            vel_y.ptr[i] = (-e_rest * vn) * ny + vty * fric;
                        }
                    }
                }
            }
        });
    }

    void commit_frame_tail() {
        int n_tr = std::min<int>(static_cast<int>(alive), MAX_TRAIL_PARTICLES);
        for (int i = 0; i < n_tr; ++i) {
            trail_ring[static_cast<size_t>(i) * TRAIL_LEN + trail_head] = {pos_x.ptr[i], pos_y.ptr[i], pos_z.ptr[i]};
        }
        trail_head = (trail_head + 1) % TRAIL_LEN;
        if (trail_filled < TRAIL_LEN) ++trail_filled;

        ++current_frame;
        if (current_frame % snap_interval == 0) save_snapshot();
    }

    void step_once(float dt, int substeps) {
        if (alive == 0) { ++current_frame; return; }
        float h = dt / std::max(1, substeps);
        for (int sub = 0; sub < substeps; ++sub) {
            integrate_substep(h);
        }
        commit_frame_tail();
    }

    void radix_sort_depth(const Vec3& cam_pos, const Vec3& cam_fwd, bool back_to_front) {
        if (alive <= 1) return;
        uint32_t n = alive;
        for (uint32_t i = 0; i < n; ++i) {
            float d = (pos_x.ptr[i] - cam_pos.x) * cam_fwd.x
                    + (pos_y.ptr[i] - cam_pos.y) * cam_fwd.y
                    + (pos_z.ptr[i] - cam_pos.z) * cam_fwd.z;
            uint32_t u = 0;
            std::memcpy(&u, &d, 4);
            uint32_t mask = (u & 0x80000000u) ? 0xFFFFFFFFu : 0x80000000u;
            uint32_t key = u ^ mask;
            if (back_to_front) key = ~key;
            sort_keys.ptr[i] = key;
            sort_idx.ptr[i] = i;
        }

        uint32_t* k_in  = sort_keys.ptr;
        uint32_t* k_out = sort_keys_tmp.ptr;
        uint32_t* i_in  = sort_idx.ptr;
        uint32_t* i_out = sort_idx_tmp.ptr;

        for (int pass = 0; pass < 4; ++pass) {
            uint32_t shift = static_cast<uint32_t>(pass * 8);
            uint32_t hist[256] = {};
            for (uint32_t i = 0; i < n; ++i) hist[(k_in[i] >> shift) & 0xFFu]++;
            uint32_t sum = 0;
            for (int b = 0; b < 256; ++b) { uint32_t c = hist[b]; hist[b] = sum; sum += c; }
            for (uint32_t i = 0; i < n; ++i) {
                uint32_t k = k_in[i];
                uint32_t dst = hist[(k >> shift) & 0xFFu]++;
                k_out[dst] = k;
                i_out[dst] = i_in[i];
            }
            std::swap(k_in, k_out);
            std::swap(i_in, i_out);
        }
    }

    // Morton Spatial Hash Grid Sort (returns sorted cell ranges)
    void build_morton_grid(float cell_size, Vec3& out_bmin, std::vector<uint32_t>& cell_ids,
                           std::vector<uint32_t>& perm) {
        uint32_t n = alive;
        if (n == 0) return;
        out_bmin = {1e20f, 1e20f, 1e20f};
        for (uint32_t i = 0; i < n; ++i) {
            out_bmin.x = std::min(out_bmin.x, pos_x.ptr[i]);
            out_bmin.y = std::min(out_bmin.y, pos_y.ptr[i]);
            out_bmin.z = std::min(out_bmin.z, pos_z.ptr[i]);
        }
        float inv_c = 1.0f / std::max(cell_size, 1e-4f);
        for (uint32_t i = 0; i < n; ++i) {
            uint32_t cx = static_cast<uint32_t>(std::clamp((pos_x.ptr[i] - out_bmin.x) * inv_c, 0.0f, 1023.0f));
            uint32_t cy = static_cast<uint32_t>(std::clamp((pos_y.ptr[i] - out_bmin.y) * inv_c, 0.0f, 1023.0f));
            uint32_t cz = static_cast<uint32_t>(std::clamp((pos_z.ptr[i] - out_bmin.z) * inv_c, 0.0f, 1023.0f));
            morton.ptr[i] = morton3d_encode(cx, cy, cz);
            sort_idx.ptr[i] = i;
        }
        // 4-pass LSD Radix Sort on 30-bit Morton codes
        uint32_t* k_in = morton.ptr, *k_out = sort_keys_tmp.ptr;
        uint32_t* i_in = sort_idx.ptr, *i_out = sort_idx_tmp.ptr;
        for (int pass = 0; pass < 4; ++pass) {
            uint32_t shift = static_cast<uint32_t>(pass * 8);
            uint32_t hist[256] = {};
            for (uint32_t i = 0; i < n; ++i) hist[(k_in[i] >> shift) & 0xFFu]++;
            uint32_t sum = 0;
            for (int b = 0; b < 256; ++b) { uint32_t c = hist[b]; hist[b] = sum; sum += c; }
            for (uint32_t i = 0; i < n; ++i) {
                uint32_t k = k_in[i];
                uint32_t dst = hist[(k >> shift) & 0xFFu]++;
                k_out[dst] = k;
                i_out[dst] = i_in[i];
            }
            std::swap(k_in, k_out);
            std::swap(i_in, i_out);
        }
        cell_ids.assign(morton.ptr, morton.ptr + n);
        perm.assign(sort_idx.ptr, sort_idx.ptr + n);
    }

    uint64_t compute_state_hash() const noexcept {
        uint64_t h = 14695981039346656037ULL;
        h = fnv1a_64(&alive, sizeof(alive), h);
        h = fnv1a_64(&current_frame, sizeof(current_frame), h);
        if (alive > 0) {
            h = fnv1a_64(pos_x.ptr, alive * sizeof(float), h);
            h = fnv1a_64(pos_y.ptr, alive * sizeof(float), h);
            h = fnv1a_64(pos_z.ptr, alive * sizeof(float), h);
            h = fnv1a_64(vel_x.ptr, alive * sizeof(float), h);
            h = fnv1a_64(vel_y.ptr, alive * sizeof(float), h);
            h = fnv1a_64(vel_z.ptr, alive * sizeof(float), h);
        }
        return h;
    }
};

struct FluidSnapshot {
    int frame = 0;
    std::vector<float> u, v, r, g, b, p;
};

struct FluidSimResource : IManagedResource {
    int gw = 128, gh = 128;
    int current_frame = 0;
    float viscosity = 0.0002f;
    float vorticity = 12.0f;
    float dissipation = 0.998f;
    int sor_iters = 64;

    std::vector<float> u, v, u_tmp, v_tmp, u_hat, v_hat;
    std::vector<float> dye_r, dye_g, dye_b, d_tmp, d_hat;
    std::vector<float> div, p, curl;
    std::vector<uint8_t> obstacle;

    std::deque<FluidSnapshot> snapshots;
    static constexpr size_t MAX_SNAPSHOTS = 16;
    int snap_interval = 10;

    size_t approx_bytes() const noexcept override {
        size_t cells = static_cast<size_t>(gw) * gh;
        return sizeof(*this) + cells * (14 * sizeof(float) + 1) + snapshots.size() * cells * 6 * sizeof(float);
    }

    void init(int w, int h) {
        gw = std::clamp(w, 16, 1024);
        gh = std::clamp(h, 16, 1024);
        size_t n = static_cast<size_t>(gw) * gh;
        u.assign(n, 0.0f); v.assign(n, 0.0f);
        u_tmp.assign(n, 0.0f); v_tmp.assign(n, 0.0f);
        u_hat.assign(n, 0.0f); v_hat.assign(n, 0.0f);
        dye_r.assign(n, 0.0f); dye_g.assign(n, 0.0f); dye_b.assign(n, 0.0f);
        d_tmp.assign(n, 0.0f); d_hat.assign(n, 0.0f);
        div.assign(n, 0.0f); p.assign(n, 0.0f); curl.assign(n, 0.0f);
        obstacle.assign(n, 0);
        current_frame = 0;
        snapshots.clear();
        save_snapshot();
    }

    void save_snapshot() {
        while (!snapshots.empty() && snapshots.back().frame >= current_frame) {
            if (snapshots.back().frame == current_frame) return;
            snapshots.pop_back();
        }
        FluidSnapshot s{current_frame, u, v, dye_r, dye_g, dye_b, p};
        // Retain frame zero even on very long timelines.
        if (snapshots.size() >= MAX_SNAPSHOTS) snapshots.erase(snapshots.begin() + 1);
        snapshots.push_back(std::move(s));
    }

    bool restore_nearest(int target_frame) {
        const FluidSnapshot* best = nullptr;
        for (const auto& s : snapshots) {
            if (s.frame <= target_frame && (!best || s.frame > best->frame)) best = &s;
        }
        if (!best) return false;
        current_frame = best->frame;
        u = best->u; v = best->v;
        dye_r = best->r; dye_g = best->g; dye_b = best->b; p = best->p;
        return true;
    }

    inline float sample_bilerp(const std::vector<float>& f, float x, float y,
                               float* out_min = nullptr, float* out_max = nullptr) const noexcept {
        if (gw < 2 || gh < 2 || f.empty() || !std::isfinite(x) || !std::isfinite(y)) {
            if (out_min) *out_min = 0.0f;
            if (out_max) *out_max = 0.0f;
            return 0.0f;
        }
        x = std::clamp(x, 0.5f, static_cast<float>(gw) - 1.5f);
        y = std::clamp(y, 0.5f, static_cast<float>(gh) - 1.5f);
        int x0 = static_cast<int>(x), y0 = static_cast<int>(y);
        int x1 = x0 + 1, y1 = y0 + 1;
        float fx = x - x0, fy = y - y0;
        float f00 = f[static_cast<size_t>(y0) * gw + x0];
        float f10 = f[static_cast<size_t>(y0) * gw + x1];
        float f01 = f[static_cast<size_t>(y1) * gw + x0];
        float f11 = f[static_cast<size_t>(y1) * gw + x1];
        if (out_min) *out_min = std::min({f00, f10, f01, f11});
        if (out_max) *out_max = std::max({f00, f10, f01, f11});
        return (f00 * (1.0f - fx) + f10 * fx) * (1.0f - fy) + (f01 * (1.0f - fx) + f11 * fx) * fy;
    }

    // 2nd-Order Modified MacCormack (BFECC) Advection with Selle et al. (2008) Min/Max Limiter
    void advect_maccormack(std::vector<float>& field, std::vector<float>& fwd, std::vector<float>& bwd,
                           float dt, float decay) {
        for (int y = 0; y < gh; ++y) {
            for (int x = 0; x < gw; ++x) {
                size_t id = static_cast<size_t>(y) * gw + x;
                if (obstacle[id]) { fwd[id] = 0.0f; continue; }
                fwd[id] = sample_bilerp(field, x - dt * u[id], y - dt * v[id]);
            }
        }
        for (int y = 0; y < gh; ++y) {
            for (int x = 0; x < gw; ++x) {
                size_t id = static_cast<size_t>(y) * gw + x;
                if (obstacle[id]) { bwd[id] = 0.0f; continue; }
                bwd[id] = sample_bilerp(fwd, x + dt * u[id], y + dt * v[id]);
            }
        }
        for (int y = 0; y < gh; ++y) {
            for (int x = 0; x < gw; ++x) {
                size_t id = static_cast<size_t>(y) * gw + x;
                if (obstacle[id]) { field[id] = 0.0f; continue; }
                float fmin = 0.0f, fmax = 0.0f;
                sample_bilerp(field, x - dt * u[id], y - dt * v[id], &fmin, &fmax);
                float phi = fwd[id] + 0.5f * (field[id] - bwd[id]);
                phi = std::clamp(phi, fmin, fmax);
                field[id] = safe_finite_f(phi * decay, 0.0f);
            }
        }
    }

    void enforce_boundary() noexcept {
        for (int x = 0; x < gw; ++x) {
            u[x] = 0.0f; v[x] = 0.0f;
            size_t bot = static_cast<size_t>(gh - 1) * gw + x;
            u[bot] = 0.0f; v[bot] = 0.0f;
        }
        for (int y = 0; y < gh; ++y) {
            size_t l = static_cast<size_t>(y) * gw;
            u[l] = 0.0f; v[l] = 0.0f;
            u[l + gw - 1] = 0.0f; v[l + gw - 1] = 0.0f;
        }
        for (size_t i = 0; i < obstacle.size(); ++i) {
            if (obstacle[i]) { u[i] = 0.0f; v[i] = 0.0f; }
        }
    }

    void step_once(float dt) {
        if (vorticity > 1e-5f) {
            for (int y = 1; y < gh - 1; ++y) {
                for (int x = 1; x < gw - 1; ++x) {
                    size_t id = static_cast<size_t>(y) * gw + x;
                    curl[id] = 0.5f * ((v[id + 1] - v[id - 1]) - (u[id + gw] - u[id - gw]));
                }
            }
            for (int y = 2; y < gh - 2; ++y) {
                for (int x = 2; x < gw - 2; ++x) {
                    size_t id = static_cast<size_t>(y) * gw + x;
                    if (obstacle[id]) continue;
                    float dx = std::fabs(curl[id + 1]) - std::fabs(curl[id - 1]);
                    float dy = std::fabs(curl[id + gw]) - std::fabs(curl[id - gw]);
                    float len = std::sqrt(dx * dx + dy * dy) + 1e-5f;
                    float nx = dx / len, ny = dy / len;
                    float w = curl[id];
                    u[id] += dt * vorticity * (ny * w);
                    v[id] += dt * vorticity * (-nx * w);
                }
            }
        }

        // 2. MacCormack velocity self-advection
        std::vector<float> u_orig = u, v_orig = v;
        advect_maccormack(u_orig, u_tmp, u_hat, dt, 1.0f - std::clamp(viscosity * dt * 10.0f, 0.0f, 0.1f));
        advect_maccormack(v_orig, v_tmp, v_hat, dt, 1.0f - std::clamp(viscosity * dt * 10.0f, 0.0f, 0.1f));
        u = std::move(u_orig);
        v = std::move(v_orig);
        enforce_boundary();

        std::fill(div.begin(), div.end(), 0.0f);
        for (int y = 1; y < gh - 1; ++y) {
            for (int x = 1; x < gw - 1; ++x) {
                size_t id = static_cast<size_t>(y) * gw + x;
                div[id] = obstacle[id] ? 0.0f : ((u[id + 1] - u[id]) + (v[id + gw] - v[id]));
            }
        }
        const float omega = 1.85f;
        for (int it = 0; it < sor_iters; ++it) {
            for (int rb = 0; rb < 2; ++rb) {
                for (int y = 1; y < gh - 1; ++y) {
                    int x_start = 1 + ((y + rb) & 1);
                    for (int x = x_start; x < gw - 1; x += 2) {
                        size_t id = static_cast<size_t>(y) * gw + x;
                        if (obstacle[id]) { p[id] = 0.0f; continue; }
                        float pL = obstacle[id - 1]  ? p[id] : p[id - 1];
                        float pR = obstacle[id + 1]  ? p[id] : p[id + 1];
                        float pD = obstacle[id - gw] ? p[id] : p[id - gw];
                        float pU = obstacle[id + gw] ? p[id] : p[id + gw];
                        float target = 0.25f * (pL + pR + pD + pU - div[id]);
                        p[id] = p[id] + omega * (target - p[id]);
                    }
                }
            }
            for (int x = 0; x < gw; ++x) {
                p[x] = p[gw + x];
                p[static_cast<size_t>(gh - 1) * gw + x] = p[static_cast<size_t>(gh - 2) * gw + x];
            }
            for (int y = 0; y < gh; ++y) {
                size_t r = static_cast<size_t>(y) * gw;
                p[r] = p[r + 1];
                p[r + gw - 1] = p[r + gw - 2];
            }
        }
        for (int y = 1; y < gh - 1; ++y) {
            for (int x = 1; x < gw - 1; ++x) {
                size_t id = static_cast<size_t>(y) * gw + x;
                if (obstacle[id]) continue;
                float pL = obstacle[id - 1]  ? p[id] : p[id - 1];
                float pD = obstacle[id - gw] ? p[id] : p[id - gw];
                u[id] -= (p[id] - pL);
                v[id] -= (p[id] - pD);
            }
        }
        enforce_boundary();

        // 4. MacCormack Dye Advection
        advect_maccormack(dye_r, d_tmp, d_hat, dt, dissipation);
        advect_maccormack(dye_g, d_tmp, d_hat, dt, dissipation);
        advect_maccormack(dye_b, d_tmp, d_hat, dt, dissipation);

        ++current_frame;
        if (current_frame % snap_interval == 0) save_snapshot();
    }

    uint64_t compute_state_hash() const noexcept {
        uint64_t h = 14695981039346656037ULL;
        h = fnv1a_64(&current_frame, sizeof(current_frame), h);
        h = fnv1a_64(u.data(), u.size() * sizeof(float), h);
        h = fnv1a_64(v.data(), v.size() * sizeof(float), h);
        h = fnv1a_64(dye_r.data(), dye_r.size() * sizeof(float), h);
        return h;
    }
};

struct XPBDRigid {
    Vec3 pos{0, 0, 0}, prev_pos{0, 0, 0}, vel{0, 0, 0};
    Quat rot{0, 0, 0, 1}, prev_rot{0, 0, 0, 1};
    Vec3 omega{0, 0, 0};
    float inv_mass = 1.0f;
    float inv_inertia = 1.0f;
    float radius = 10.0f;
    float restitution = 0.4f;
    float friction = 0.3f;
    std::vector<Vec2> poly_local;
    Vec2 uv_center{0.5f, 0.5f};
};

struct XPBDDistConstraint {
    int a = 0, b = 0;
    float rest_len = 1.0f;
    float compliance = 0.0f;
    float lambda = 0.0f;
};

struct XPBDBendConstraint {
    int a = 0, b = 0, c = 0, d = 0;
    float rest_dist = 1.0f;
    float compliance = 0.01f;
    float lambda = 0.0f;
};

struct XPBDAreaConstraint {
    int a = 0, b = 0, c = 0;
    float rest_area = 1.0f;
    float compliance = 0.001f;
    float lambda = 0.0f;
};

struct XPBDClothVert {
    Vec3 pos, prev_pos, vel;
    float inv_mass = 1.0f;
};

struct XPBDSnapshot {
    int frame = 0;
    std::vector<XPBDRigid> rigids;
    std::vector<XPBDClothVert> verts;
    std::vector<XPBDDistConstraint> dist_c;
    std::vector<XPBDBendConstraint> bend_c;
    std::vector<XPBDAreaConstraint> area_c;
};

struct XPBDWorldResource : IManagedResource {
    Vec3 gravity{0.0f, 980.0f, 0.0f};
    float floor_y = 500.0f;
    bool has_floor = true;
    int current_frame = 0;

    std::vector<XPBDRigid> rigids;
    std::vector<XPBDClothVert> verts;
    std::vector<XPBDDistConstraint> dist_c;
    std::vector<XPBDBendConstraint> bend_c;
    std::vector<XPBDAreaConstraint> area_c;

    std::deque<XPBDSnapshot> snapshots;
    static constexpr size_t MAX_SNAPSHOTS = 16;
    int snap_interval = 10;

    size_t approx_bytes() const noexcept override {
        return sizeof(*this)
             + rigids.size() * sizeof(XPBDRigid)
             + verts.size() * sizeof(XPBDClothVert)
             + dist_c.size() * sizeof(XPBDDistConstraint)
             + bend_c.size() * sizeof(XPBDBendConstraint)
             + area_c.size() * sizeof(XPBDAreaConstraint)
             + snapshots.size() * (rigids.size() * sizeof(XPBDRigid) + verts.size() * sizeof(XPBDClothVert));
    }

    void save_snapshot() {
        while (!snapshots.empty() && snapshots.back().frame >= current_frame) {
            if (snapshots.back().frame == current_frame) return;
            snapshots.pop_back();
        }
        XPBDSnapshot s{current_frame, rigids, verts, dist_c, bend_c, area_c};
        // Retain frame zero even on very long timelines.
        if (snapshots.size() >= MAX_SNAPSHOTS) snapshots.erase(snapshots.begin() + 1);
        snapshots.push_back(std::move(s));
    }

    bool restore_nearest(int target_frame) {
        const XPBDSnapshot* best = nullptr;
        for (const auto& s : snapshots) {
            if (s.frame <= target_frame && (!best || s.frame > best->frame)) best = &s;
        }
        if (!best) return false;
        current_frame = best->frame;
        rigids = best->rigids;
        verts  = best->verts;
        dist_c = best->dist_c;
        bend_c = best->bend_c;
        area_c = best->area_c;
        return true;
    }

    void step_once(float dt, int substeps) {
        float h = dt / std::max(1, substeps);
        float inv_h2 = 1.0f / std::max(h * h, 1e-8f);

        for (int sub = 0; sub < substeps; ++sub) {
            for (auto& rb : rigids) {
                if (rb.inv_mass <= 0.0f) continue;
                rb.prev_pos = rb.pos;
                rb.prev_rot = rb.rot;
                rb.vel += gravity * h;
                rb.pos += rb.vel * h;
                Quat dq{rb.omega.x * 0.5f * h, rb.omega.y * 0.5f * h, rb.omega.z * 0.5f * h, 0.0f};
                Quat dr = dq * rb.rot;
                rb.rot = Quat{rb.rot.x + dr.x, rb.rot.y + dr.y, rb.rot.z + dr.z, rb.rot.w + dr.w}.normalized();
            }

            if (has_floor) {
                for (auto& rb : rigids) {
                    if (rb.inv_mass <= 0.0f) continue;
                    float pen = (rb.pos.y + rb.radius) - floor_y;
                    if (pen > 0.0f) {
                        Vec3 n{0.0f, -1.0f, 0.0f};
                        Vec3 r{0.0f, rb.radius, 0.0f};
                        Vec3 rn = cross(r, n);
                        float w_gen = rb.inv_mass + dot(rn, rn) * rb.inv_inertia;
                        float p_imp = pen / std::max(w_gen, 1e-8f);
                        rb.pos += n * (p_imp * rb.inv_mass);
                        Vec3 d_ang = cross(r, n * p_imp) * rb.inv_inertia;
                        Quat dq{d_ang.x * 0.5f, d_ang.y * 0.5f, d_ang.z * 0.5f, 0.0f};
                        Quat dr = dq * rb.rot;
                        rb.rot = Quat{rb.rot.x + dr.x, rb.rot.y + dr.y, rb.rot.z + dr.z, rb.rot.w + dr.w}.normalized();
                    }
                }
            }
            for (size_t i = 0; i < rigids.size(); ++i) {
                for (size_t j = i + 1; j < rigids.size(); ++j) {
                    auto& a = rigids[i]; auto& b = rigids[j];
                    if (a.inv_mass <= 0.0f && b.inv_mass <= 0.0f) continue;
                    Vec3 d = b.pos - a.pos;
                    float dist2 = dot(d, d);
                    float rsum = a.radius + b.radius;
                    if (dist2 < rsum * rsum && dist2 > 1e-8f) {
                        float dist = std::sqrt(dist2);
                        Vec3 n = d * (1.0f / dist);
                        float pen = rsum - dist;
                        float wsum = a.inv_mass + b.inv_mass;
                        if (wsum > 1e-8f) {
                            float p_imp = pen / wsum;
                            a.pos -= n * (p_imp * a.inv_mass);
                            b.pos += n * (p_imp * b.inv_mass);
                        }
                    }
                }
            }

            for (auto& rb : rigids) {
                if (rb.inv_mass <= 0.0f) continue;
                Vec3 old_v = rb.vel;
                rb.vel = (rb.pos - rb.prev_pos) * (1.0f / h);
                Quat dq = rb.rot * rb.prev_rot.conj();
                float sgn = (dq.w < 0.0f) ? -1.0f : 1.0f;
                rb.omega = {2.0f * sgn * dq.x / h, 2.0f * sgn * dq.y / h, 2.0f * sgn * dq.z / h};
                if (has_floor && (rb.pos.y + rb.radius) >= floor_y - 1e-3f && old_v.y > 0.0f) {
                    rb.vel.y = -old_v.y * rb.restitution;
                    rb.vel.x *= (1.0f - std::clamp(rb.friction * h * 10.0f, 0.0f, 0.9f));
                    rb.vel.z *= (1.0f - std::clamp(rb.friction * h * 10.0f, 0.0f, 0.9f));
                }
            }

            for (auto& v : verts) {
                if (v.inv_mass <= 0.0f) continue;
                v.prev_pos = v.pos;
                v.vel += gravity * h;
                v.pos += v.vel * h;
            }
            for (auto& c : dist_c) c.lambda = 0.0f;
            for (auto& c : bend_c) c.lambda = 0.0f;
            for (auto& c : area_c) c.lambda = 0.0f;

            // 5. Solve XPBD Distance Constraints
            const size_t nv = verts.size();
            for (auto& c : dist_c) {
                if (c.a < 0 || c.b < 0 || static_cast<size_t>(c.a) >= nv || static_cast<size_t>(c.b) >= nv) continue;
                auto& va = verts[c.a]; auto& vb = verts[c.b];
                float wsum = va.inv_mass + vb.inv_mass;
                if (wsum <= 0.0f) continue;
                Vec3 d = va.pos - vb.pos;
                float len = length(d);
                if (len < 1e-7f) continue;
                float C = len - c.rest_len;
                float alpha_t = c.compliance * inv_h2;
                float dlam = (-C - alpha_t * c.lambda) / (wsum + alpha_t);
                c.lambda += dlam;
                Vec3 corr = d * (dlam / len);
                va.pos += corr * va.inv_mass;
                vb.pos -= corr * vb.inv_mass;
            }

            // 6. Solve XPBD Bending Constraints (cross-flap distance approximation for rock-solid cloth!)
            for (auto& c : bend_c) {
                if (c.c < 0 || c.d < 0 || static_cast<size_t>(c.c) >= nv || static_cast<size_t>(c.d) >= nv) continue;
                auto& vc = verts[c.c]; auto& vd = verts[c.d];
                float wsum = vc.inv_mass + vd.inv_mass;
                if (wsum <= 0.0f) continue;
                Vec3 d = vc.pos - vd.pos;
                float len = length(d);
                if (len < 1e-7f) continue;
                float C = len - c.rest_dist;
                float alpha_t = c.compliance * inv_h2;
                float dlam = (-C - alpha_t * c.lambda) / (wsum + alpha_t);
                c.lambda += dlam;
                Vec3 corr = d * (dlam / len);
                vc.pos += corr * vc.inv_mass;
                vd.pos -= corr * vd.inv_mass;
            }

            // 7. Solve XPBD 2D Area Preservation Constraints (Soft Body)
            for (auto& c : area_c) {
                if (c.a < 0 || c.b < 0 || c.c < 0 ||
                    static_cast<size_t>(c.a) >= nv || static_cast<size_t>(c.b) >= nv || static_cast<size_t>(c.c) >= nv) continue;
                auto& v0 = verts[c.a]; auto& v1 = verts[c.b]; auto& v2 = verts[c.c];
                Vec3 e1 = v1.pos - v0.pos, e2 = v2.pos - v0.pos;
                float area = 0.5f * (e1.x * e2.y - e1.y * e2.x);
                float C = area - c.rest_area;
                Vec3 g0{0.5f * (v1.pos.y - v2.pos.y), 0.5f * (v2.pos.x - v1.pos.x), 0.0f};
                Vec3 g1{0.5f * (v2.pos.y - v0.pos.y), 0.5f * (v0.pos.x - v2.pos.x), 0.0f};
                Vec3 g2{0.5f * (v0.pos.y - v1.pos.y), 0.5f * (v1.pos.x - v0.pos.x), 0.0f};
                float denom = v0.inv_mass * dot(g0, g0) + v1.inv_mass * dot(g1, g1) + v2.inv_mass * dot(g2, g2);
                float alpha_t = c.compliance * inv_h2;
                if (denom + alpha_t < 1e-9f) continue;
                float dlam = (-C - alpha_t * c.lambda) / (denom + alpha_t);
                c.lambda += dlam;
                v0.pos += g0 * (v0.inv_mass * dlam);
                v1.pos += g1 * (v1.inv_mass * dlam);
                v2.pos += g2 * (v2.inv_mass * dlam);
            }

            for (auto& v : verts) {
                if (v.inv_mass <= 0.0f) continue;
                if (has_floor && v.pos.y > floor_y) {
                    v.pos.y = floor_y;
                    if (v.prev_pos.y > floor_y) v.prev_pos.y = floor_y;
                }
                v.vel = (v.pos - v.prev_pos) * (1.0f / h) * 0.999f;
            }
        }

        ++current_frame;
        if (current_frame % snap_interval == 0) save_snapshot();
    }

    uint64_t compute_state_hash() const noexcept {
        uint64_t h = 14695981039346656037ULL;
        h = fnv1a_64(&current_frame, sizeof(current_frame), h);
        for (const auto& rb : rigids) {
            h = fnv1a_64(&rb.pos, sizeof(Vec3), h);
            h = fnv1a_64(&rb.vel, sizeof(Vec3), h);
            h = fnv1a_64(&rb.rot, sizeof(Quat), h);
        }
        for (const auto& v : verts) {
            h = fnv1a_64(&v.pos, sizeof(Vec3), h);
            h = fnv1a_64(&v.vel, sizeof(Vec3), h);
        }
        return h;
    }
};

static std::vector<Vec2> clip_poly_halfplane(const std::vector<Vec2>& poly,
                                             const Vec2& p0, const Vec2& n) {
    std::vector<Vec2> out;
    if (poly.size() < 3) return out;
    for (size_t i = 0; i < poly.size(); ++i) {
        const Vec2& a = poly[i];
        const Vec2& b = poly[(i + 1) % poly.size()];
        float da = dot(a - p0, n);
        float db = dot(b - p0, n);
        bool ina = da <= 1e-5f, inb = db <= 1e-5f;
        if (ina && inb) {
            out.push_back(b);
        } else if (ina && !inb) {
            float denom = da - db;
            float t = (std::fabs(denom) > 1e-12f) ? std::clamp(da / denom, 0.0f, 1.0f) : 0.0f;
            out.push_back(a + (b - a) * t);
        } else if (!ina && inb) {
            float denom = da - db;
            float t = (std::fabs(denom) > 1e-12f) ? std::clamp(da / denom, 0.0f, 1.0f) : 1.0f;
            out.push_back(a + (b - a) * t);
            out.push_back(b);
        }
    }
    return out;
}

}

void mod_particle_create(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    uint32_t cap = static_cast<uint32_t>(std::clamp(param_int(p, 0, 100000), 16, static_cast<int>(MAX_PARTICLES)));
    uint32_t sd  = static_cast<uint32_t>(param_int(p, 1, 1337));
    auto ps = std::make_shared<ParticleSimResource>();
    if (!ps->init(cap, sd)) throw std::bad_alloc();
    auto hnd = g_handles.insert(HandleKind::ParticleSim, ps);
    p->push_result_double(hnd.to_double());
    AU2_ABI_END(p)
}

void mod_particle_emit(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto ps = g_handles.get<ParticleSimResource>(param_dbl(p, 0, -1.0), HandleKind::ParticleSim);
    if (!ps) { p->set_error("gfxlib: invalid ParticleSim handle"); return; }
    std::lock_guard<std::mutex> lk(ps->mtx);
    uint32_t cnt = static_cast<uint32_t>(std::clamp(param_int(p, 1, 1000), 0, static_cast<int>(ps->capacity)));
    std::string shape = param_str(p, 2, "sphere");
    float cx = static_cast<float>(param_dbl(p, 3, 0.0));
    float cy = static_cast<float>(param_dbl(p, 4, 0.0));
    float cz = static_cast<float>(param_dbl(p, 5, 0.0));
    float radius = static_cast<float>(safe_clamp(param_dbl(p, 6, 50.0), 0.0, 1e5, 50.0));
    float speed  = static_cast<float>(safe_clamp(param_dbl(p, 7, 20.0), 0.0, 1e5, 20.0));
    float life   = static_cast<float>(safe_clamp(param_dbl(p, 8, 5.0), 0.01, 1e4, 5.0));

    uint32_t emitted = 0;
    for (uint32_t k = 0; k < cnt && ps->alive < ps->capacity; ++k) {
        uint32_t i = ps->alive++;
        uint32_t r4[4];
        philox4x32_10(i, static_cast<uint32_t>(ps->current_frame), k, 0u, ps->base_seed, 0x9E3779B9u, r4);
        auto u01 = [](uint32_t u) noexcept { return (u >> 8) * (1.0f / 16777216.0f); };
        float u0 = u01(r4[0]), u1 = u01(r4[1]), u2 = u01(r4[2]), u3 = u01(r4[3]);

        Vec3 off{0, 0, 0};
        if (shape == "box") {
            off = {(u0 - 0.5f) * 2.0f * radius, (u1 - 0.5f) * 2.0f * radius, (u2 - 0.5f) * 2.0f * radius};
        } else if (shape == "ring") {
            float ang = u0 * TAU_F;
            off = {std::cos(ang) * radius, std::sin(ang) * radius, (u1 - 0.5f) * radius * 0.1f};
        } else if (shape == "point") {
            off = {0, 0, 0};
        } else {
            float z = 2.0f * u0 - 1.0f;
            float rr = std::sqrt(std::max(0.0f, 1.0f - z * z));
            float ang = u1 * TAU_F;
            float rad = radius * std::cbrt(u2);
            off = {rr * std::cos(ang) * rad, rr * std::sin(ang) * rad, z * rad};
        }
        ps->pos_x.ptr[i] = cx + off.x;
        ps->pos_y.ptr[i] = cy + off.y;
        ps->pos_z.ptr[i] = cz + off.z;
        Vec3 dir = normalize({u0 - 0.5f, u1 - 0.5f, u2 - 0.5f});
        ps->vel_x.ptr[i] = dir.x * speed * (0.5f + u3);
        ps->vel_y.ptr[i] = dir.y * speed * (0.5f + u3);
        ps->vel_z.ptr[i] = dir.z * speed * (0.5f + u3);
        ps->age.ptr[i] = 0.0f;
        ps->inv_life.ptr[i] = 1.0f / life;
        ps->size.ptr[i] = 2.0f + u3 * 3.0f;
        ps->col_r.ptr[i] = 0.7f + 0.3f * u0;
        ps->col_g.ptr[i] = 0.5f + 0.5f * u1;
        ps->col_b.ptr[i] = 0.8f + 0.2f * u2;
        ps->col_a.ptr[i] = 1.0f;
        ps->seed.ptr[i]  = r4[0];
        ++emitted;
    }
    if (emitted > 0) {
        while (!ps->snapshots.empty() && ps->snapshots.back().frame > ps->current_frame) {
            ps->snapshots.pop_back();
        }
        if (ps->current_frame == 0) ps->save_snapshot(true);
    } else if (ps->current_frame == 0 && ps->snapshots.empty()) {
        ps->save_snapshot(false);
    }
    p->push_result_int(static_cast<int>(emitted));
    AU2_ABI_END(p)
}

void mod_particle_add_field(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto ps = g_handles.get<ParticleSimResource>(param_dbl(p, 0, -1.0), HandleKind::ParticleSim);
    if (!ps) { p->set_error("gfxlib: invalid ParticleSim handle"); return; }
    std::lock_guard<std::mutex> lk(ps->mtx);
    std::string kind = param_str(p, 1, "curl");
    ParticleField f{};
    if (kind == "gravity") f.kind = 0;
    else if (kind == "curl") f.kind = 1;
    else if (kind == "lorenz") f.kind = 2;
    else if (kind == "aizawa") f.kind = 3;
    else if (kind == "thomas") f.kind = 4;
    else if (kind == "halvorsen") f.kind = 5;
    else if (kind == "vortex") f.kind = 6;
    else f.kind = 7;
    f.p0 = static_cast<float>(param_dbl(p, 2, 0.02));
    f.p1 = static_cast<float>(param_dbl(p, 3, 50.0));
    f.p2 = static_cast<float>(param_dbl(p, 4, 1.0));
    f.p3 = static_cast<float>(param_dbl(p, 5, 100.0));
    f.p4 = static_cast<float>(param_dbl(p, 6, 5.0));
    ps->fields.push_back(f);
    p->push_result_int(static_cast<int>(ps->fields.size()));
    AU2_ABI_END(p)
}

void mod_particle_clear_fields(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto ps = g_handles.get<ParticleSimResource>(param_dbl(p, 0, -1.0), HandleKind::ParticleSim);
    if (!ps) { p->set_error("gfxlib: invalid ParticleSim handle"); return; }
    std::lock_guard<std::mutex> lk(ps->mtx);
    ps->fields.clear();
    p->push_result_boolean(true);
    AU2_ABI_END(p)
}

void mod_particle_set_sdf_collider(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto ps = g_handles.get<ParticleSimResource>(param_dbl(p, 0, -1.0), HandleKind::ParticleSim);
    if (!ps) { p->set_error("gfxlib: invalid ParticleSim handle"); return; }
    auto sdf = g_handles.get<EDTFieldResource>(param_dbl(p, 1, -1.0), HandleKind::EDTField);
    if (!sdf) { p->set_error("gfxlib: invalid EDTField handle"); return; }
    std::scoped_lock lk(ps->mtx, sdf->mtx);
    ps->sdf_collider = sdf;
    ps->sdf_restitution = static_cast<float>(safe_clamp(param_dbl(p, 2, 0.5), 0.0, 1.0, 0.5));
    ps->sdf_friction    = static_cast<float>(safe_clamp(param_dbl(p, 3, 0.2), 0.0, 1.0, 0.2));
    p->push_result_boolean(true);
    AU2_ABI_END(p)
}

void mod_particle_step_frame(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto ps = g_handles.get<ParticleSimResource>(param_dbl(p, 0, -1.0), HandleKind::ParticleSim);
    if (!ps) { p->set_error("gfxlib: invalid ParticleSim handle"); return; }
    std::lock_guard<std::mutex> lk(ps->mtx);
    int target_frame = std::max(0, param_int(p, 1, ps->current_frame + 1));
    float fps = static_cast<float>(safe_clamp(param_dbl(p, 2, 60.0), 1.0, 1000.0, 60.0));
    int substeps = std::clamp(param_int(p, 3, 1), 1, 8);
    float dt = 1.0f / fps;

    if (ps->snapshots.empty()) ps->save_snapshot();
    if (target_frame < ps->current_frame) {
        if (!ps->restore_nearest(target_frame)) { p->set_error("Particle history unavailable"); return; }
    }
    const int max_catchup = std::max(0, param_int(p, 4, 0)); // zero means exact
    int steps = 0;
    while (ps->current_frame < target_frame && (!max_catchup || steps < max_catchup)) {
        ps->step_once(dt, substeps);
        ++steps;
    }
    p->push_result_int(ps->current_frame);
    AU2_ABI_END(p)
}

struct SpatialHash3D {
    uint32_t table_mask = 0;
    float inv_cell = 1.0f;
    std::vector<uint32_t> cell_start;
    std::vector<uint32_t> sorted_idx;
    std::vector<int32_t>  cx, cy, cz;

    static inline uint32_t hash_cell(int32_t x, int32_t y, int32_t z) noexcept {
        return (static_cast<uint32_t>(x) * 73856093u) ^
               (static_cast<uint32_t>(y) * 19349663u) ^
               (static_cast<uint32_t>(z) * 83492791u);
    }

    void build(const float* px, const float* py, const float* pz, uint32_t n, float cell_size) {
        inv_cell = 1.0f / std::max(cell_size, 1e-4f);
        uint32_t m = 1024u;
        while (m < n * 2u && m < (1u << 21)) m <<= 1u;
        table_mask = m - 1u;

        cx.resize(n); cy.resize(n); cz.resize(n);
        cell_start.assign(static_cast<size_t>(m) + 1u, 0u);
        sorted_idx.resize(n);

        for (uint32_t i = 0; i < n; ++i) {
            int32_t ix = static_cast<int32_t>(std::floor(px[i] * inv_cell));
            int32_t iy = static_cast<int32_t>(std::floor(py[i] * inv_cell));
            int32_t iz = static_cast<int32_t>(std::floor(pz[i] * inv_cell));
            cx[i] = ix; cy[i] = iy; cz[i] = iz;
            uint32_t b = hash_cell(ix, iy, iz) & table_mask;
            cell_start[b]++;
        }
        uint32_t sum = 0;
        for (uint32_t b = 0; b < m; ++b) {
            uint32_t c = cell_start[b];
            cell_start[b] = sum;
            sum += c;
        }
        cell_start[m] = sum;

        std::vector<uint32_t> cursor(cell_start.begin(), cell_start.begin() + m);
        for (uint32_t i = 0; i < n; ++i) {
            uint32_t b = hash_cell(cx[i], cy[i], cz[i]) & table_mask;
            sorted_idx[cursor[b]++] = i;
        }
    }

    template <typename Fn>
    inline void query_27(uint32_t i, Fn&& fn) const noexcept {
        const int32_t x0 = cx[i], y0 = cy[i], z0 = cz[i];
        for (int32_t dz = -1; dz <= 1; ++dz) {
            for (int32_t dy = -1; dy <= 1; ++dy) {
                for (int32_t dx = -1; dx <= 1; ++dx) {
                    uint32_t b = hash_cell(x0 + dx, y0 + dy, z0 + dz) & table_mask;
                    uint32_t s = cell_start[b];
                    uint32_t e = cell_start[b + 1u];
                    for (uint32_t k = s; k < e; ++k) {
                        fn(sorted_idx[k]);
                    }
                }
            }
        }
    }
};

static inline Vec3 lerp_oklab_linear(const Vec3& lin_a, const Vec3& lin_b, float t) noexcept {
    auto to_ok = [](const Vec3& c, float& L, float& a, float& b) noexcept {
        float l = std::cbrtf(std::max(0.0f, 0.4122214708f * c.x + 0.5363325363f * c.y + 0.0514459929f * c.z));
        float m = std::cbrtf(std::max(0.0f, 0.2119034982f * c.x + 0.6806995451f * c.y + 0.1073969566f * c.z));
        float s = std::cbrtf(std::max(0.0f, 0.0883024619f * c.x + 0.2817188376f * c.y + 0.6299787005f * c.z));
        L = 0.2104542553f * l + 0.7936177850f * m - 0.0040720468f * s;
        a = 1.9779984951f * l - 2.4285922050f * m + 0.4505937099f * s;
        b = 0.0259040371f * l + 0.7827717662f * m - 0.8086757660f * s;
    };
    float La, aa, ba, Lb, ab, bb;
    to_ok(lin_a, La, aa, ba);
    to_ok(lin_b, Lb, ab, bb);
    float L = La + (Lb - La) * t;
    float a = aa + (ab - aa) * t;
    float b = ba + (bb - ba) * t;
    float l_ = L + 0.3963377774f * a + 0.2158037573f * b;
    float m_ = L - 0.1055613458f * a - 0.0638541728f * b;
    float s_ = L - 0.0894841775f * a - 1.2914855480f * b;
    float l = l_ * l_ * l_, m = m_ * m_ * m_, s = s_ * s_ * s_;
    return {
        std::max(0.0f,  4.0767416621f * l - 3.3077115913f * m + 0.2309699292f * s),
        std::max(0.0f, -1.2684380046f * l + 2.6097574011f * m - 0.3413193965f * s),
        std::max(0.0f, -0.0041960863f * l - 0.7034186147f * m + 1.7076147010f * s)
    };
}

void mod_particle_boids_step(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto ps = g_handles.get<ParticleSimResource>(param_dbl(p, 0, -1.0), HandleKind::ParticleSim);
    if (!ps) { p->set_error("gfxlib: invalid ParticleSim handle"); return; }
    std::lock_guard<std::mutex> lk(ps->mtx);
    float r_sep = static_cast<float>(safe_clamp(param_dbl(p, 1, 15.0), 1.0, 500.0, 15.0));
    float r_nbr = static_cast<float>(safe_clamp(param_dbl(p, 2, 35.0), r_sep, 500.0, 35.0));
    float dt    = static_cast<float>(safe_clamp(param_dbl(p, 3, 1.0 / 60.0), 1e-4, 0.2, 1.0 / 60.0));
    int substeps = std::clamp(param_int(p, 4, 1), 1, 8);
    if (ps->snapshots.empty()) ps->save_snapshot();
    if (ps->alive == 0) { ++ps->current_frame; p->push_result_boolean(true); return; }

    uint32_t n = ps->alive;
    float sub_dt = dt / static_cast<float>(substeps);
    float r_sep2 = r_sep * r_sep, r_nbr2 = r_nbr * r_nbr;
    std::vector<float> ax(n, 0.0f), ay(n, 0.0f), az(n, 0.0f);
    SpatialHash3D grid;

    for (int sub = 0; sub < substeps; ++sub) {
        if (n >= 2) {
            std::fill(ax.begin(), ax.end(), 0.0f);
            std::fill(ay.begin(), ay.end(), 0.0f);
            std::fill(az.begin(), az.end(), 0.0f);
            grid.build(ps->pos_x.ptr, ps->pos_y.ptr, ps->pos_z.ptr, n, r_nbr);
            g_pool.parallel_for(static_cast<int>(n), 256, [&](int s, int e) {
                for (int ii = s; ii < e; ++ii) {
                    uint32_t i = static_cast<uint32_t>(ii);
                    Vec3 pi{ps->pos_x.ptr[i], ps->pos_y.ptr[i], ps->pos_z.ptr[i]};
                    Vec3 sep{0, 0, 0}, ali{0, 0, 0}, coh{0, 0, 0};
                    int cnt = 0;
                    grid.query_27(i, [&](uint32_t j) noexcept {
                        if (j == i) return;
                        Vec3 d{pi.x - ps->pos_x.ptr[j], pi.y - ps->pos_y.ptr[j], pi.z - ps->pos_z.ptr[j]};
                        float d2 = dot(d, d);
                        if (d2 < r_nbr2 && d2 > 1e-6f) {
                            if (d2 < r_sep2) sep += d * (1.0f / d2);
                            ali += {ps->vel_x.ptr[j], ps->vel_y.ptr[j], ps->vel_z.ptr[j]};
                            coh += {ps->pos_x.ptr[j], ps->pos_y.ptr[j], ps->pos_z.ptr[j]};
                            ++cnt;
                        }
                    });
                    if (cnt > 0) {
                        float ic = 1.0f / cnt;
                        ali = ali * ic - Vec3{ps->vel_x.ptr[i], ps->vel_y.ptr[i], ps->vel_z.ptr[i]};
                        coh = coh * ic - pi;
                        ax[i] = sep.x * 120.0f + ali.x * 1.5f + coh.x * 0.8f;
                        ay[i] = sep.y * 120.0f + ali.y * 1.5f + coh.y * 0.8f;
                        az[i] = sep.z * 120.0f + ali.z * 1.5f + coh.z * 0.8f;
                    }
                }
            });
            ps->integrate_substep(sub_dt, ax.data(), ay.data(), az.data());
        } else {
            ps->integrate_substep(sub_dt);
        }
    }
    ps->commit_frame_tail();
    p->push_result_boolean(true);
    AU2_ABI_END(p)
}

void mod_particle_sph_step(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto ps = g_handles.get<ParticleSimResource>(param_dbl(p, 0, -1.0), HandleKind::ParticleSim);
    if (!ps) { p->set_error("gfxlib: invalid ParticleSim handle"); return; }
    std::lock_guard<std::mutex> lk(ps->mtx);
    float h = static_cast<float>(safe_clamp(param_dbl(p, 1, 16.0), 1.0, 200.0, 16.0));
    float rho0 = static_cast<float>(safe_clamp(param_dbl(p, 2, 1.0), 0.01, 1e4, 1.0));
    float stiff = static_cast<float>(safe_clamp(param_dbl(p, 3, 50.0), 0.1, 1e5, 50.0));
    float dt = static_cast<float>(safe_clamp(param_dbl(p, 4, 1.0 / 60.0), 1e-4, 0.2, 1.0 / 60.0));
    int substeps = std::clamp(param_int(p, 5, 1), 1, 8);
    if (ps->snapshots.empty()) ps->save_snapshot();
    if (ps->alive == 0) { ++ps->current_frame; p->push_result_boolean(true); return; }

    uint32_t n = ps->alive;
    float sub_dt = std::min(dt / static_cast<float>(substeps), 0.05f);
    float h2 = h * h;
    float poly6 = 315.0f / (64.0f * PI_F * std::pow(h, 9.0f));
    float spiky = -45.0f / (PI_F * std::pow(h, 6.0f));
    SpatialHash3D grid;
    std::vector<float> rho(n, rho0), pres(n, 0.0f);
    std::vector<float> fx(n, 0.0f), fy(n, 0.0f), fz(n, 0.0f);

    for (int sub = 0; sub < substeps; ++sub) {
        if (n >= 2) {
            grid.build(ps->pos_x.ptr, ps->pos_y.ptr, ps->pos_z.ptr, n, h);
            g_pool.parallel_for(static_cast<int>(n), 256, [&](int s, int e) {
                for (int ii = s; ii < e; ++ii) {
                    uint32_t i = static_cast<uint32_t>(ii);
                    float dsum = 0.0f;
                    const float px = ps->pos_x.ptr[i], py = ps->pos_y.ptr[i], pz = ps->pos_z.ptr[i];
                    grid.query_27(i, [&](uint32_t j) noexcept {
                        float dx = px - ps->pos_x.ptr[j];
                        float dy = py - ps->pos_y.ptr[j];
                        float dz = pz - ps->pos_z.ptr[j];
                        float r2 = dx * dx + dy * dy + dz * dz;
                        if (r2 < h2) {
                            float q = h2 - r2;
                            dsum += poly6 * q * q * q;
                        }
                    });
                    rho[i] = std::max(dsum, rho0 * 0.25f);
                    pres[i] = stiff * std::max(0.0f, rho[i] - rho0);
                }
            });

            g_pool.parallel_for(static_cast<int>(n), 256, [&](int s, int e) {
                for (int ii = s; ii < e; ++ii) {
                    uint32_t i = static_cast<uint32_t>(ii);
                    Vec3 f{0, 0, 0};
                    const float px = ps->pos_x.ptr[i], py = ps->pos_y.ptr[i], pz = ps->pos_z.ptr[i];
                    grid.query_27(i, [&](uint32_t j) noexcept {
                        if (j == i) return;
                        Vec3 d{px - ps->pos_x.ptr[j], py - ps->pos_y.ptr[j], pz - ps->pos_z.ptr[j]};
                        float r = length(d);
                        if (r > 1e-5f && r < h) {
                            float pterm = -0.5f * (pres[i] + pres[j]) / std::max(rho[j], 1e-4f) * spiky * (h - r) * (h - r);
                            f += d * (pterm / r);
                        }
                    });
                    fx[i] = f.x; fy[i] = f.y; fz[i] = f.z;
                }
            });
            ps->integrate_substep(sub_dt, fx.data(), fy.data(), fz.data());
        } else {
            ps->integrate_substep(sub_dt);
        }
    }
    ps->commit_frame_tail();
    p->push_result_boolean(true);
    AU2_ABI_END(p)
}

void mod_particle_sort_depth(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto ps = g_handles.get<ParticleSimResource>(param_dbl(p, 0, -1.0), HandleKind::ParticleSim);
    if (!ps) { p->set_error("gfxlib: invalid ParticleSim handle"); return; }
    std::lock_guard<std::mutex> lk(ps->mtx);
    Vec3 cpos{static_cast<float>(param_dbl(p, 1, 0.0)), static_cast<float>(param_dbl(p, 2, 0.0)), static_cast<float>(param_dbl(p, 3, -500.0))};
    Vec3 cfwd = normalize({static_cast<float>(param_dbl(p, 4, 0.0)), static_cast<float>(param_dbl(p, 5, 0.0)), static_cast<float>(param_dbl(p, 6, 1.0))});
    bool b2f = param_bool(p, 7, true);
    ps->radix_sort_depth(cpos, cfwd, b2f);
    p->push_result_int(static_cast<int>(ps->alive));
    AU2_ABI_END(p)
}

void mod_particle_build_ribbons(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto ps = g_handles.get<ParticleSimResource>(param_dbl(p, 0, -1.0), HandleKind::ParticleSim);
    if (!ps) { p->set_error("gfxlib: invalid ParticleSim handle"); return; }
    std::lock_guard<std::mutex> lk(ps->mtx);
    int max_ribbons = std::clamp(param_int(p, 1, 32), 1, ParticleSimResource::MAX_TRAIL_PARTICLES);
    float width = static_cast<float>(safe_clamp(param_dbl(p, 2, 4.0), 0.1, 500.0, 4.0));
    int n_r = std::min<int>(max_ribbons, static_cast<int>(ps->alive));
    int len = ps->trail_filled;
    std::vector<double> verts;
    if (len >= 2) {
        std::vector<Vec3> pts(static_cast<size_t>(len));
        std::vector<Vec3> T, N, B;
        for (int r = 0; r < n_r; ++r) {
            for (int k = 0; k < len; ++k) {
                int slot = (ps->trail_head - len + k + ParticleSimResource::TRAIL_LEN) % ParticleSimResource::TRAIL_LEN;
                pts[k] = ps->trail_ring[static_cast<size_t>(r) * ParticleSimResource::TRAIL_LEN + slot];
            }
            compute_bishop_rmf(pts, {0, 1, 0}, T, N, B);
            for (int k = 0; k + 1 < len; ++k) {
                float w0 = width * (static_cast<float>(k) / (len - 1));
                float w1 = width * (static_cast<float>(k + 1) / (len - 1));
                Vec3 p0a = pts[k] - N[k] * w0, p0b = pts[k] + N[k] * w0;
                Vec3 p1a = pts[k + 1] - N[k + 1] * w1, p1b = pts[k + 1] + N[k + 1] * w1;
                auto emit_v = [&](const Vec3& v) { verts.push_back(v.x); verts.push_back(v.y); verts.push_back(v.z); };
                emit_v(p0a); emit_v(p0b); emit_v(p1a);
                emit_v(p0b); emit_v(p1b); emit_v(p1a);
            }
        }
    }
    p->push_result_array_double(verts.data(), static_cast<int>(verts.size()));
    AU2_ABI_END(p)
}

void mod_particle_get_stats(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto ps = g_handles.get<ParticleSimResource>(param_dbl(p, 0, -1.0), HandleKind::ParticleSim);
    if (!ps) { p->set_error("gfxlib: invalid ParticleSim handle"); return; }
    std::lock_guard<std::mutex> lk(ps->mtx);
    double mean_x = 0, mean_y = 0, mean_z = 0;
    for (uint32_t i = 0; i < ps->alive; ++i) {
        mean_x += ps->pos_x.ptr[i]; mean_y += ps->pos_y.ptr[i]; mean_z += ps->pos_z.ptr[i];
    }
    if (ps->alive > 0) { mean_x /= ps->alive; mean_y /= ps->alive; mean_z /= ps->alive; }
    bool mono = true;
    for (uint32_t i = 1; i < ps->alive; ++i) {
        if (ps->sort_keys.ptr[i] < ps->sort_keys.ptr[i - 1]) { mono = false; break; }
    }
    LPCSTR keys[7] = {"alive", "capacity", "frame", "mean_x", "mean_y", "mean_z", "sort_monotonic"};
    double vals[7] = {double(ps->alive), double(ps->capacity), double(ps->current_frame),
                      mean_x, mean_y, mean_z, mono ? 1.0 : 0.0};
    p->push_result_table_double(keys, vals, 7);
    AU2_ABI_END(p)
}

void mod_particle_state_hash(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto ps = g_handles.get<ParticleSimResource>(param_dbl(p, 0, -1.0), HandleKind::ParticleSim);
    if (!ps) { p->set_error("gfxlib: invalid ParticleSim handle"); return; }
    std::lock_guard<std::mutex> lk(ps->mtx);
    uint64_t h = ps->compute_state_hash();
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(h));
    p->push_result_string(buf);
    AU2_ABI_END(p)
}

void mod_particle_render_rgba(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto ps = g_handles.get<ParticleSimResource>(param_dbl(p, 0, -1.0), HandleKind::ParticleSim);
    if (!ps) { p->set_error("gfxlib: invalid ParticleSim handle"); return; }
    std::lock_guard<std::mutex> lk(ps->mtx);
    auto* dst = static_cast<PIXEL_RGBA*>(p->get_param_data(1));
    int w = param_int(p, 2, 0), h = param_int(p, 3, 0);
    if (!validate_image_ptr_dims(dst, w, h)) { p->set_error("gfxlib: invalid particle render buffer"); return; }

    // Optional perspective camera, sizing, blending, and Oklab lifetime palette arguments:
    // (handle, dst, w, h, [cam_x=0, cam_y=0, cam_z=-600, tgt_x=0, tgt_y=0, tgt_z=0,
    //                      fov_deg=45, size_scale=1.0, blend_mode=0, col_a_hex=-1, col_b_hex=-1])
    Vec3 cam_pos{static_cast<float>(param_dbl(p, 4, 0.0)),
                 static_cast<float>(param_dbl(p, 5, 0.0)),
                 static_cast<float>(param_dbl(p, 6, -600.0))};
    Vec3 cam_tgt{static_cast<float>(param_dbl(p, 7, 0.0)),
                 static_cast<float>(param_dbl(p, 8, 0.0)),
                 static_cast<float>(param_dbl(p, 9, 0.0))};
    float fov_deg    = static_cast<float>(safe_clamp(param_dbl(p, 10, 45.0), 5.0, 150.0, 45.0));
    float size_scale = static_cast<float>(safe_clamp(param_dbl(p, 11, 1.0), 0.1, 64.0, 1.0));
    int   blend_mode = std::clamp(param_int(p, 12, 0), 0, 1);
    int   col_a_hex  = param_int(p, 13, -1);
    int   col_b_hex  = param_int(p, 14, -1);

    const bool use_palette = (col_a_hex >= 0);
    auto unpack_lin = [](int hex) noexcept -> Vec3 {
        int c = hex & 0xFFFFFF;
        float r = ((c >> 16) & 0xFF) / 255.0f;
        float g = ((c >> 8) & 0xFF) / 255.0f;
        float b = (c & 0xFF) / 255.0f;
        return { srgb_to_linear_f(r), srgb_to_linear_f(g), srgb_to_linear_f(b) };
    };
    Vec3 pal_a = use_palette ? unpack_lin(col_a_hex) : Vec3{1, 1, 1};
    Vec3 pal_b = use_palette ? unpack_lin(col_b_hex >= 0 ? col_b_hex : col_a_hex) : Vec3{1, 1, 1};

    Vec3 fwd = cam_tgt - cam_pos;
    if (length(fwd) < 1e-5f) fwd = {0.0f, 0.0f, 1.0f};
    else fwd = normalize(fwd);
    Vec3 up_ref = (std::fabs(fwd.y) < 0.98f) ? Vec3{0.0f, 1.0f, 0.0f} : Vec3{0.0f, 0.0f, 1.0f};
    Vec3 right  = normalize(cross(up_ref, fwd));
    Vec3 down   = normalize(cross(fwd, right));

    const float focal = (0.5f * static_cast<float>(h)) / std::tan(fov_deg * 0.5f * (PI_F / 180.0f));
    const float cx = w * 0.5f;
    const float cy = h * 0.5f;
    const float z_near = 1.0f;

    const size_t npix = static_cast<size_t>(w) * h;
    std::vector<float> acc_r(npix, 0.0f), acc_g(npix, 0.0f), acc_b(npix, 0.0f), acc_a(npix, 0.0f);
    std::vector<float> zbuf(npix, 1e30f);

    if (blend_mode == 1 && ps->alive > 1) {
        ps->radix_sort_depth(cam_pos, fwd, true);
    }

    const uint32_t n = ps->alive;
    for (uint32_t k = 0; k < n; ++k) {
        uint32_t i = ps->sort_idx.ptr[k];
        if (i >= n) i = k;

        Vec3 rel{ps->pos_x.ptr[i] - cam_pos.x, ps->pos_y.ptr[i] - cam_pos.y, ps->pos_z.ptr[i] - cam_pos.z};
        float vz = dot(rel, fwd);
        if (!(vz > z_near) || !std::isfinite(vz)) continue;
        float vx = dot(rel, right);
        float vy = dot(rel, down);

        float persp = focal / vz;
        float sx = cx + vx * persp;
        float sy = cy + vy * persp;
        if (!std::isfinite(sx) || !std::isfinite(sy)) continue;
        float rad = safe_clamp_f(std::max(0.5f, safe_finite_f(ps->size.ptr[i], 1.0f)) * size_scale * persp, 0.75f, 48.0f, 1.0f);

        int x0 = std::max(0, static_cast<int>(std::floor(sx - rad - 0.5f)));
        int x1 = std::min(w - 1, static_cast<int>(std::ceil(sx + rad + 0.5f)));
        int y0 = std::max(0, static_cast<int>(std::floor(sy - rad - 0.5f)));
        int y1 = std::min(h - 1, static_cast<int>(std::ceil(sy + rad + 0.5f)));
        if (x0 > x1 || y0 > y1) continue;

        float life_t = std::clamp(ps->age.ptr[i] * ps->inv_life.ptr[i], 0.0f, 1.0f);
        float life_fade = (life_t > 0.85f) ? std::clamp((1.0f - life_t) / 0.15f, 0.0f, 1.0f) : 1.0f;
        float base_alpha = std::clamp(ps->col_a.ptr[i], 0.0f, 1.0f) * life_fade;
        if (base_alpha <= 1e-4f) continue;

        Vec3 col_lin;
        if (use_palette) {
            // Mix per-seed variation lightly with lifetime progress for rich Oklab color gradient
            float seed_u = (ps->seed.ptr[i] & 0xFFFFu) * (1.0f / 65535.0f);
            float t_col = std::clamp(life_t * 0.75f + seed_u * 0.25f, 0.0f, 1.0f);
            col_lin = lerp_oklab_linear(pal_a, pal_b, t_col);
        } else {
            col_lin = {
                srgb_to_linear_f(std::clamp(ps->col_r.ptr[i], 0.0f, 1.0f)),
                srgb_to_linear_f(std::clamp(ps->col_g.ptr[i], 0.0f, 1.0f)),
                srgb_to_linear_f(std::clamp(ps->col_b.ptr[i], 0.0f, 1.0f))
            };
        }

        const float inv_r = 1.0f / rad;
        for (int py = y0; py <= y1; ++py) {
            float dy = (py + 0.5f) - sy;
            size_t row = static_cast<size_t>(py) * w;
            for (int px = x0; px <= x1; ++px) {
                float dx = (px + 0.5f) - sx;
                float r2 = (dx * dx + dy * dy) * (inv_r * inv_r);
                if (r2 >= 1.0f) continue;

                float falloff = 1.0f - r2;
                float cov = (blend_mode == 1)
                    ? std::clamp((1.0f - std::sqrt(r2)) * std::min(rad, 3.0f), 0.0f, 1.0f)
                    : (falloff * falloff);
                float a_src = cov * base_alpha;
                if (a_src <= 1e-4f) continue;

                size_t pidx = row + px;
                if (blend_mode == 1) {
                    if (vz > zbuf[pidx]) continue;
                    if (cov >= 0.45f) zbuf[pidx] = vz;
                    float inv_a = 1.0f - a_src;
                    acc_r[pidx] = col_lin.x * a_src + acc_r[pidx] * inv_a;
                    acc_g[pidx] = col_lin.y * a_src + acc_g[pidx] * inv_a;
                    acc_b[pidx] = col_lin.z * a_src + acc_b[pidx] * inv_a;
                    acc_a[pidx] = a_src + acc_a[pidx] * inv_a;
                } else {
                    if (vz < zbuf[pidx]) zbuf[pidx] = vz;
                    float energy = a_src * 0.65f;
                    acc_r[pidx] += col_lin.x * energy;
                    acc_g[pidx] += col_lin.y * energy;
                    acc_b[pidx] += col_lin.z * energy;
                    acc_a[pidx] = std::min(1.0f, acc_a[pidx] + a_src * 0.85f);
                }
            }
        }
    }

    for (size_t i = 0; i < npix; ++i) {
        float a = std::clamp(acc_a[i], 0.0f, 1.0f);
        if (a <= 1e-5f) {
            dst[i] = { 0, 0, 0, 0 };
            continue;
        }
        float r = acc_r[i], g = acc_g[i], b = acc_b[i];
        if (blend_mode == 1) {
            float inv_a = 1.0f / a;
            r *= inv_a; g *= inv_a; b *= inv_a;
        } else {
            r = r / (1.0f + 0.35f * r);
            g = g / (1.0f + 0.35f * g);
            b = b / (1.0f + 0.35f * b);
            a = std::max(a, std::min(1.0f, std::max({r, g, b}) * 1.25f));
        }
        dst[i].r = float_to_u8(linear_to_srgb_f(std::clamp(r, 0.0f, 1.0f)));
        dst[i].g = float_to_u8(linear_to_srgb_f(std::clamp(g, 0.0f, 1.0f)));
        dst[i].b = float_to_u8(linear_to_srgb_f(std::clamp(b, 0.0f, 1.0f)));
        dst[i].a = float_to_u8(a);
    }
    p->push_result_boolean(true);
    AU2_ABI_END(p)
}

void mod_fluid_create(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    int gw = std::clamp(param_int(p, 0, 128), 16, 1024);
    int gh = std::clamp(param_int(p, 1, 128), 16, 1024);
    auto fl = std::make_shared<FluidSimResource>();
    fl->init(gw, gh);
    fl->viscosity   = static_cast<float>(safe_clamp(param_dbl(p, 2, 0.0002), 0.0, 1.0, 0.0002));
    fl->vorticity   = static_cast<float>(safe_clamp(param_dbl(p, 3, 12.0), 0.0, 200.0, 12.0));
    fl->dissipation = static_cast<float>(safe_clamp(param_dbl(p, 4, 0.998), 0.5, 1.0, 0.998));
    auto hnd = g_handles.insert(HandleKind::FluidSim, fl);
    p->push_result_double(hnd.to_double());
    AU2_ABI_END(p)
}

void mod_fluid_inject(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto fl = g_handles.get<FluidSimResource>(param_dbl(p, 0, -1.0), HandleKind::FluidSim);
    if (!fl) { p->set_error("gfxlib: invalid FluidSim handle"); return; }
    std::lock_guard<std::mutex> lk(fl->mtx);
    float x = static_cast<float>(param_dbl(p, 1, fl->gw * 0.5));
    float y = static_cast<float>(param_dbl(p, 2, fl->gh * 0.5));
    float vx = static_cast<float>(safe_clamp(param_dbl(p, 3, 0.0), -500.0, 500.0, 0.0));
    float vy = static_cast<float>(safe_clamp(param_dbl(p, 4, 0.0), -500.0, 500.0, 0.0));
    float dr = static_cast<float>(safe_clamp(param_dbl(p, 5, 1.0), 0.0, 100.0, 1.0));
    float dg = static_cast<float>(safe_clamp(param_dbl(p, 6, 0.5), 0.0, 100.0, 0.5));
    float db = static_cast<float>(safe_clamp(param_dbl(p, 7, 0.2), 0.0, 100.0, 0.2));
    float rad = static_cast<float>(safe_clamp(param_dbl(p, 8, 8.0), 1.0, 256.0, 8.0));

    int x0 = std::max(1, static_cast<int>(x - rad * 2.5f));
    int x1 = std::min(fl->gw - 2, static_cast<int>(x + rad * 2.5f));
    int y0 = std::max(1, static_cast<int>(y - rad * 2.5f));
    int y1 = std::min(fl->gh - 2, static_cast<int>(y + rad * 2.5f));
    float inv2r2 = 1.0f / (2.0f * rad * rad);
    for (int j = y0; j <= y1; ++j) {
        for (int i = x0; i <= x1; ++i) {
            size_t id = static_cast<size_t>(j) * fl->gw + i;
            if (fl->obstacle[id]) continue;
            float d2 = (i - x) * (i - x) + (j - y) * (j - y);
            float w = std::exp(-d2 * inv2r2);
            fl->u[id] += vx * w; fl->v[id] += vy * w;
            fl->dye_r[id] += dr * w; fl->dye_g[id] += dg * w; fl->dye_b[id] += db * w;
        }
    }
    if (fl->current_frame == 0) {
        fl->snapshots.clear();
        fl->save_snapshot();
    }
    p->push_result_boolean(true);
    AU2_ABI_END(p)
}

void mod_fluid_set_obstacle(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto fl = g_handles.get<FluidSimResource>(param_dbl(p, 0, -1.0), HandleKind::FluidSim);
    if (!fl) { p->set_error("gfxlib: invalid FluidSim handle"); return; }
    std::lock_guard<std::mutex> lk(fl->mtx);
    float cx = static_cast<float>(param_dbl(p, 1, fl->gw * 0.5));
    float cy = static_cast<float>(param_dbl(p, 2, fl->gh * 0.5));
    float r  = static_cast<float>(safe_clamp(param_dbl(p, 3, 10.0), 0.0, 512.0, 10.0));
    float r2 = r * r;
    for (int y = 0; y < fl->gh; ++y) {
        for (int x = 0; x < fl->gw; ++x) {
            float d2 = (x - cx) * (x - cx) + (y - cy) * (y - cy);
            if (d2 <= r2) fl->obstacle[static_cast<size_t>(y) * fl->gw + x] = 1;
        }
    }
    p->push_result_boolean(true);
    AU2_ABI_END(p)
}

void mod_fluid_step_frame(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto fl = g_handles.get<FluidSimResource>(param_dbl(p, 0, -1.0), HandleKind::FluidSim);
    if (!fl) { p->set_error("gfxlib: invalid FluidSim handle"); return; }
    std::lock_guard<std::mutex> lk(fl->mtx);
    int target = std::max(0, param_int(p, 1, fl->current_frame + 1));
    float fps = static_cast<float>(safe_clamp(param_dbl(p, 2, 60.0), 1.0, 1000.0, 60.0));
    float dt = 1.0f / fps;
    if (target < fl->current_frame && !fl->restore_nearest(target)) {
        p->set_error("Simulation history unavailable");
        return;
    }
    const int budget = std::max(0, param_int(p, 3, 0));
    int steps = 0;
    while (fl->current_frame < target && (!budget || steps < budget)) {
        fl->step_once(dt);
        ++steps;
    }
    p->push_result_int(fl->current_frame);
    AU2_ABI_END(p)
}

void mod_fluid_export_rgba(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto fl = g_handles.get<FluidSimResource>(param_dbl(p, 0, -1.0), HandleKind::FluidSim);
    if (!fl) { p->set_error("gfxlib: invalid FluidSim handle"); return; }
    std::lock_guard<std::mutex> lk(fl->mtx);
    auto* dst = static_cast<PIXEL_RGBA*>(p->get_param_data(1));
    int w = param_int(p, 2, fl->gw), h = param_int(p, 3, fl->gh);
    int mode = param_int(p, 4, 0);
    if (!validate_image_ptr_dims(dst, w, h)) { p->set_error("gfxlib: invalid fluid export buffer"); return; }
    for (int y = 0; y < h; ++y) {
        float gy = (y + 0.5f) * fl->gh / h - 0.5f;
        for (int x = 0; x < w; ++x) {
            float gx = (x + 0.5f) * fl->gw / w - 0.5f;
            PIXEL_RGBA& px = dst[static_cast<size_t>(y) * w + x];
            if (mode == 1) {
                float ux = fl->sample_bilerp(fl->u, gx, gy);
                float vy = fl->sample_bilerp(fl->v, gx, gy);
                px.r = float_to_u8(0.5f + ux * 0.05f);
                px.g = float_to_u8(0.5f + vy * 0.05f);
                px.b = float_to_u8(std::sqrt(ux * ux + vy * vy) * 0.05f);
                px.a = 255;
            } else if (mode == 2) {
                float c = fl->sample_bilerp(fl->curl, gx, gy);
                px.r = float_to_u8(std::max(0.0f, c * 0.2f));
                px.g = float_to_u8(std::fabs(c) * 0.1f);
                px.b = float_to_u8(std::max(0.0f, -c * 0.2f));
                px.a = 255;
            } else {
                px.r = float_to_u8(fl->sample_bilerp(fl->dye_r, gx, gy));
                px.g = float_to_u8(fl->sample_bilerp(fl->dye_g, gx, gy));
                px.b = float_to_u8(fl->sample_bilerp(fl->dye_b, gx, gy));
                px.a = 255;
            }
        }
    }
    p->push_result_boolean(true);
    AU2_ABI_END(p)
}

void mod_fluid_get_stats(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto fl = g_handles.get<FluidSimResource>(param_dbl(p, 0, -1.0), HandleKind::FluidSim);
    if (!fl) { p->set_error("gfxlib: invalid FluidSim handle"); return; }
    std::lock_guard<std::mutex> lk(fl->mtx);
    double dye_mass = 0.0, max_div = 0.0, max_vort = 0.0;
    for (int y = 1; y < fl->gh - 1; ++y) {
        for (int x = 1; x < fl->gw - 1; ++x) {
            size_t id = static_cast<size_t>(y) * fl->gw + x;
            dye_mass += fl->dye_r[id] + fl->dye_g[id] + fl->dye_b[id];
            if (x >= 2 && x < fl->gw - 2 && y >= 2 && y < fl->gh - 2) {
                double d = std::fabs((fl->u[id + 1] - fl->u[id]) + (fl->v[id + fl->gw] - fl->v[id]));
                if (d > max_div) max_div = d;
            }
            double c = std::fabs(0.5 * ((fl->v[id + 1] - fl->v[id - 1]) - (fl->u[id + fl->gw] - fl->u[id - fl->gw])));
            if (c > max_vort) max_vort = c;
        }
    }
    uint64_t h = fl->compute_state_hash();
    char hbuf[32];
    std::snprintf(hbuf, sizeof(hbuf), "%016llx", static_cast<unsigned long long>(h));
    LPCSTR keys[4] = {"frame", "dye_mass", "max_div", "max_vorticity"};
    double vals[4] = {double(fl->current_frame), dye_mass, max_div, max_vort};
    p->push_result_table_double(keys, vals, 4);
    p->push_result_string(hbuf);
    AU2_ABI_END(p)
}

void mod_xpbd_create(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto w = std::make_shared<XPBDWorldResource>();
    w->gravity = {static_cast<float>(param_dbl(p, 0, 0.0)),
                  static_cast<float>(param_dbl(p, 1, 980.0)),
                  static_cast<float>(param_dbl(p, 2, 0.0))};
    w->floor_y = static_cast<float>(param_dbl(p, 3, 500.0));
    w->has_floor = param_bool(p, 4, true);
    w->save_snapshot();
    auto hnd = g_handles.insert(HandleKind::XPBDWorld, w);
    p->push_result_double(hnd.to_double());
    AU2_ABI_END(p)
}

void mod_xpbd_add_rigid(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto w = g_handles.get<XPBDWorldResource>(param_dbl(p, 0, -1.0), HandleKind::XPBDWorld);
    if (!w) { p->set_error("gfxlib: invalid XPBDWorld handle"); return; }
    std::lock_guard<std::mutex> lk(w->mtx);
    XPBDRigid rb;
    rb.pos = {static_cast<float>(param_dbl(p, 1, 0.0)), static_cast<float>(param_dbl(p, 2, 0.0)), static_cast<float>(param_dbl(p, 3, 0.0))};
    rb.prev_pos = rb.pos;
    rb.vel = {static_cast<float>(param_dbl(p, 4, 0.0)), static_cast<float>(param_dbl(p, 5, 0.0)), static_cast<float>(param_dbl(p, 6, 0.0))};
    float mass = static_cast<float>(safe_clamp(param_dbl(p, 7, 1.0), 0.0, 1e6, 1.0));
    rb.radius  = static_cast<float>(safe_clamp(param_dbl(p, 8, 10.0), 0.1, 1e4, 10.0));
    rb.restitution = static_cast<float>(safe_clamp(param_dbl(p, 9, 0.4), 0.0, 1.0, 0.4));
    rb.inv_mass = (mass > 1e-6f) ? (1.0f / mass) : 0.0f;
    rb.inv_inertia = (mass > 1e-6f) ? (1.0f / (0.4f * mass * rb.radius * rb.radius)) : 0.0f;
    w->rigids.push_back(std::move(rb));
    if (w->current_frame == 0) { w->snapshots.clear(); w->save_snapshot(); }
    p->push_result_int(static_cast<int>(w->rigids.size()) - 1);
    AU2_ABI_END(p)
}

void mod_xpbd_add_cloth(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto w = g_handles.get<XPBDWorldResource>(param_dbl(p, 0, -1.0), HandleKind::XPBDWorld);
    if (!w) { p->set_error("gfxlib: invalid XPBDWorld handle"); return; }
    std::lock_guard<std::mutex> lk(w->mtx);
    int nx = std::clamp(param_int(p, 1, 10), 2, 128);
    int ny = std::clamp(param_int(p, 2, 10), 2, 128);
    float width  = static_cast<float>(safe_clamp(param_dbl(p, 3, 200.0), 1.0, 8192.0, 200.0));
    float height = static_cast<float>(safe_clamp(param_dbl(p, 4, 200.0), 1.0, 8192.0, 200.0));
    float comp   = static_cast<float>(safe_clamp(param_dbl(p, 5, 1e-6), 0.0, 1.0, 1e-6));
    float bend_c = static_cast<float>(safe_clamp(param_dbl(p, 6, 1e-3), 0.0, 10.0, 1e-3));

    int base = static_cast<int>(w->verts.size());
    float dx = width / (nx - 1), dy = height / (ny - 1);
    for (int y = 0; y < ny; ++y) {
        for (int x = 0; x < nx; ++x) {
            XPBDClothVert v;
            v.pos = {x * dx - width * 0.5f, y * dy, 0.0f};
            v.prev_pos = v.pos;
            v.vel = {0, 0, 0};
            v.inv_mass = (y == 0 && (x == 0 || x == nx - 1)) ? 0.0f : 1.0f;
            w->verts.push_back(v);
        }
    }
    auto vid = [&](int x, int y) { return base + y * nx + x; };
    for (int y = 0; y < ny; ++y) {
        for (int x = 0; x < nx; ++x) {
            if (x + 1 < nx) w->dist_c.push_back({vid(x, y), vid(x + 1, y), dx, comp, 0.0f});
            if (y + 1 < ny) w->dist_c.push_back({vid(x, y), vid(x, y + 1), dy, comp, 0.0f});
            if (x + 1 < nx && y + 1 < ny) {
                float diag = std::sqrt(dx * dx + dy * dy);
                w->dist_c.push_back({vid(x, y), vid(x + 1, y + 1), diag, comp * 2.0f, 0.0f});
            }
            if (x + 2 < nx) w->bend_c.push_back({vid(x + 1, y), vid(x + 1, y), vid(x, y), vid(x + 2, y), 2.0f * dx, bend_c, 0.0f});
            if (y + 2 < ny) w->bend_c.push_back({vid(x, y + 1), vid(x, y + 1), vid(x, y), vid(x, y + 2), 2.0f * dy, bend_c, 0.0f});
        }
    }
    if (w->current_frame == 0) { w->snapshots.clear(); w->save_snapshot(); }
    p->push_result_int(base);
    p->push_result_int(nx * ny);
    AU2_ABI_END(p)
}

void mod_xpbd_add_softbody(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto w = g_handles.get<XPBDWorldResource>(param_dbl(p, 0, -1.0), HandleKind::XPBDWorld);
    if (!w) { p->set_error("gfxlib: invalid XPBDWorld handle"); return; }
    std::lock_guard<std::mutex> lk(w->mtx);
    auto v_arr = param_array_doubles(p, 1, 20000);
    auto t_arr = param_array_ints(p, 2, 60000);
    float comp = static_cast<float>(safe_clamp(param_dbl(p, 3, 1e-4), 0.0, 1.0, 1e-4));
    if (v_arr.size() < 6 || v_arr.size() % 2 != 0 || t_arr.size() < 3 || t_arr.size() % 3 != 0) {
        p->set_error("gfxlib: invalid softbody mesh"); return;
    }
    int base = static_cast<int>(w->verts.size());
    size_t nv = v_arr.size() / 2;
    for (size_t i = 0; i < nv; ++i) {
        XPBDClothVert v;
        v.pos = {static_cast<float>(v_arr[2 * i]), static_cast<float>(v_arr[2 * i + 1]), 0.0f};
        v.prev_pos = v.pos; v.vel = {0, 0, 0}; v.inv_mass = 1.0f;
        w->verts.push_back(v);
    }
    for (size_t i = 0; i + 2 < t_arr.size(); i += 3) {
        int ia = t_arr[i], ib = t_arr[i + 1], ic = t_arr[i + 2];
        if (ia < 0 || ib < 0 || ic < 0 ||
            static_cast<size_t>(ia) >= nv || static_cast<size_t>(ib) >= nv || static_cast<size_t>(ic) >= nv) continue;
        int a = base + ia, b = base + ib, c = base + ic;
        Vec3 e1 = w->verts[b].pos - w->verts[a].pos;
        Vec3 e2 = w->verts[c].pos - w->verts[a].pos;
        float area = 0.5f * (e1.x * e2.y - e1.y * e2.x);
        w->area_c.push_back({a, b, c, area, comp, 0.0f});
        w->dist_c.push_back({a, b, length(e1), comp, 0.0f});
        w->dist_c.push_back({b, c, length(w->verts[c].pos - w->verts[b].pos), comp, 0.0f});
        w->dist_c.push_back({c, a, length(e2), comp, 0.0f});
    }
    if (w->current_frame == 0) { w->snapshots.clear(); w->save_snapshot(); }
    p->push_result_int(base);
    AU2_ABI_END(p)
}

void mod_xpbd_fracture_voronoi(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto w = g_handles.get<XPBDWorldResource>(param_dbl(p, 0, -1.0), HandleKind::XPBDWorld);
    if (!w) { p->set_error("gfxlib: invalid XPBDWorld handle"); return; }
    std::lock_guard<std::mutex> lk(w->mtx);
    float width  = static_cast<float>(safe_clamp(param_dbl(p, 1, 400.0), 4.0, 8192.0, 400.0));
    float height = static_cast<float>(safe_clamp(param_dbl(p, 2, 400.0), 4.0, 8192.0, 400.0));
    int num_sites = std::clamp(param_int(p, 3, 24), 2, 256);
    float imp_x = static_cast<float>(param_dbl(p, 4, 0.0));
    float imp_y = static_cast<float>(param_dbl(p, 5, 0.0));
    float force = static_cast<float>(safe_clamp(param_dbl(p, 6, 300.0), 0.0, 1e5, 300.0));
    uint64_t rng = splitmix64(static_cast<uint64_t>(param_int(p, 7, 101)) + 1ULL);

    float hw = width * 0.5f, hh = height * 0.5f;
    std::vector<Vec2> sites(static_cast<size_t>(num_sites));
    for (int i = 0; i < num_sites; ++i) {
        float ux = (pcg32_next(rng) >> 8) * (1.0f / 16777216.0f);
        float uy = (pcg32_next(rng) >> 8) * (1.0f / 16777216.0f);
        sites[i] = {(ux - 0.5f) * width, (uy - 0.5f) * height};
    }

    int spawned = 0;
    for (int i = 0; i < num_sites; ++i) {
        std::vector<Vec2> poly = {{-hw, -hh}, {hw, -hh}, {hw, hh}, {-hw, hh}};
        for (int j = 0; j < num_sites; ++j) {
            if (i == j) continue;
            Vec2 mid = (sites[i] + sites[j]) * 0.5f;
            Vec2 n = sites[j] - sites[i];
            poly = clip_poly_halfplane(poly, mid, n);
            if (poly.size() < 3) break;
        }
        if (poly.size() < 3) continue;
        double area2 = 0.0, cx = 0.0, cy = 0.0, Iz = 0.0;
        for (size_t k = 0; k < poly.size(); ++k) {
            const Vec2& a = poly[k];
            const Vec2& b = poly[(k + 1) % poly.size()];
            double cr = double(a.x) * b.y - double(b.x) * a.y;
            area2 += cr;
            cx += (a.x + b.x) * cr;
            cy += (a.y + b.y) * cr;
            Iz += std::fabs(cr) * (a.x * a.x + a.x * b.x + b.x * b.x + a.y * a.y + a.y * b.y + b.y * b.y);
        }
        double area = 0.5 * std::fabs(area2);
        if (area < 1.0) continue;
        cx /= (3.0 * area2);
        cy /= (3.0 * area2);
        Iz = std::max(1.0, Iz / 12.0 - area * (cx * cx + cy * cy));

        XPBDRigid rb;
        rb.pos = {static_cast<float>(cx), static_cast<float>(cy), 0.0f};
        rb.prev_pos = rb.pos;
        float max_r2 = 1.0f;
        for (const auto& pt : poly) {
            Vec2 lp{pt.x - rb.pos.x, pt.y - rb.pos.y};
            rb.poly_local.push_back(lp);
            max_r2 = std::max(max_r2, dot(lp, lp));
        }
        rb.radius = std::sqrt(max_r2) * 0.65f;
        rb.inv_mass = static_cast<float>(100.0 / area);
        rb.inv_inertia = static_cast<float>(100.0 / Iz);
        rb.uv_center = {(rb.pos.x + hw) / width, (rb.pos.y + hh) / height};

        Vec2 diff{rb.pos.x - imp_x, rb.pos.y - imp_y};
        float dist = std::sqrt(dot(diff, diff) + 25.0f);
        float imp = force / (1.0f + dist * 0.01f);
        rb.vel = {diff.x / dist * imp, diff.y / dist * imp - 0.3f * imp, 0.0f};
        rb.omega = {0.0f, 0.0f, (diff.x > 0 ? 1.0f : -1.0f) * imp * 0.02f};
        w->rigids.push_back(std::move(rb));
        ++spawned;
    }
    if (w->current_frame == 0) { w->snapshots.clear(); w->save_snapshot(); }
    p->push_result_int(spawned);
    AU2_ABI_END(p)
}

void mod_xpbd_step_frame(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto w = g_handles.get<XPBDWorldResource>(param_dbl(p, 0, -1.0), HandleKind::XPBDWorld);
    if (!w) { p->set_error("gfxlib: invalid XPBDWorld handle"); return; }
    std::lock_guard<std::mutex> lk(w->mtx);
    int target = std::max(0, param_int(p, 1, w->current_frame + 1));
    float fps = static_cast<float>(safe_clamp(param_dbl(p, 2, 60.0), 1.0, 1000.0, 60.0));
    int substeps = std::clamp(param_int(p, 3, 6), 1, 16);
    float dt = 1.0f / fps;
    if (target < w->current_frame && !w->restore_nearest(target)) {
        p->set_error("Simulation history unavailable");
        return;
    }
    const int budget = std::max(0, param_int(p, 4, 0));
    int steps = 0;
    while (w->current_frame < target && (!budget || steps < budget)) {
        w->step_once(dt, substeps);
        ++steps;
    }
    p->push_result_int(w->current_frame);
    AU2_ABI_END(p)
}

void mod_xpbd_get_rigid(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto w = g_handles.get<XPBDWorldResource>(param_dbl(p, 0, -1.0), HandleKind::XPBDWorld);
    if (!w) { p->set_error("gfxlib: invalid XPBDWorld handle"); return; }
    std::lock_guard<std::mutex> lk(w->mtx);
    int id = param_int(p, 1, 0);
    if (id < 0 || static_cast<size_t>(id) >= w->rigids.size()) { p->set_error("gfxlib: rigid index OOB"); return; }
    const auto& rb = w->rigids[id];
    double out[10] = {rb.pos.x, rb.pos.y, rb.pos.z, rb.vel.x, rb.vel.y, rb.vel.z,
                      rb.rot.x, rb.rot.y, rb.rot.z, rb.rot.w};
    p->push_result_array_double(out, 10);
    AU2_ABI_END(p)
}

void mod_xpbd_get_rigid_poly(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto w = g_handles.get<XPBDWorldResource>(param_dbl(p, 0, -1.0), HandleKind::XPBDWorld);
    if (!w) { p->set_error("gfxlib: invalid XPBDWorld handle"); return; }
    std::lock_guard<std::mutex> lk(w->mtx);
    int id = param_int(p, 1, 0);
    if (id < 0 || static_cast<size_t>(id) >= w->rigids.size()) { p->set_error("gfxlib: rigid index OOB"); return; }
    const auto& rb = w->rigids[id];
    std::vector<double> out(rb.poly_local.size() * 2);
    for (size_t i = 0; i < rb.poly_local.size(); ++i) {
        out[2 * i + 0] = rb.poly_local[i].x;
        out[2 * i + 1] = rb.poly_local[i].y;
    }
    p->push_result_array_double(out.data(), static_cast<int>(out.size()));
    AU2_ABI_END(p)
}

void mod_xpbd_get_cloth_verts(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto w = g_handles.get<XPBDWorldResource>(param_dbl(p, 0, -1.0), HandleKind::XPBDWorld);
    if (!w) { p->set_error("gfxlib: invalid XPBDWorld handle"); return; }
    std::lock_guard<std::mutex> lk(w->mtx);
    std::vector<double> out(w->verts.size() * 3);
    for (size_t i = 0; i < w->verts.size(); ++i) {
        out[3 * i + 0] = w->verts[i].pos.x;
        out[3 * i + 1] = w->verts[i].pos.y;
        out[3 * i + 2] = w->verts[i].pos.z;
    }
    p->push_result_array_double(out.data(), static_cast<int>(out.size()));
    AU2_ABI_END(p)
}

void mod_xpbd_state_hash(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto w = g_handles.get<XPBDWorldResource>(param_dbl(p, 0, -1.0), HandleKind::XPBDWorld);
    if (!w) { p->set_error("gfxlib: invalid XPBDWorld handle"); return; }
    std::lock_guard<std::mutex> lk(w->mtx);
    uint64_t h = w->compute_state_hash();
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(h));
    p->push_result_string(buf);
    AU2_ABI_END(p)
}

}
