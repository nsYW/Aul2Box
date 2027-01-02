#include "aul2box_common.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <deque>
#include <memory>
#include <vector>

namespace sgfx {

// Branchless closed-form 2x2 Polar Decomposition & Signed SVD (F = U * diag(sig) * V^T, det(U)=det(V)=+1)
static inline void polar_decomp_2x2_f(float f00, float f01, float f10, float f11,
                                      float& cr, float& sr,
                                      float& s00, float& s01, float& s10, float& s11) noexcept {
    if (!std::isfinite(f00) || !std::isfinite(f01) || !std::isfinite(f10) || !std::isfinite(f11)) {
        cr = 1.0f; sr = 0.0f;
        s00 = s01 = s10 = s11 = 0.0f;
        return;
    }
    float x = f00 + f11;
    float y = f10 - f01;
    float d2 = x * x + y * y;
    if (std::isfinite(d2) && d2 > 1e-20f) {
        float inv_d = 1.0f / std::sqrt(d2);
        cr = x * inv_d;
        sr = y * inv_d;
    } else if (std::fabs(x) > 0.0f || std::fabs(y) > 0.0f) {
        float d = std::hypot(x, y);
        if (std::isfinite(d) && d > 1e-20f) {
            cr = x / d;
            sr = y / d;
        } else {
            cr = 1.0f;
            sr = 0.0f;
        }
    } else {
        cr = 1.0f;
        sr = 0.0f;
    }
    s00 =  cr * f00 + sr * f10;
    s01 =  cr * f01 + sr * f11;
    s10 = -sr * f00 + cr * f10;
    s11 = -sr * f01 + cr * f11;
}

void svd_2x2_signed(float f00, float f01, float f10, float f11,
                    float U[4], float sig[2], float V[4]) noexcept {
    float cr = 1.0f, sr = 0.0f, s00 = 0.0f, s01 = 0.0f, s10 = 0.0f, s11 = 0.0f;
    polar_decomp_2x2_f(f00, f01, f10, f11, cr, sr, s00, s01, s10, s11);

    float m = 0.5f * (s00 + s11);
    float h = 0.5f * (s00 - s11);
    float g = 0.5f * (s01 + s10);
    float t = std::sqrt(std::max(0.0f, h * h + g * g));
    sig[0] = m + t;
    sig[1] = m - t;

    float cv = 1.0f, sv = 0.0f;
    if (t > 1e-10f) {
        float inv_2t = 0.5f / t;
        float pos_c = std::sqrt(std::max((t + std::fabs(h)) * inv_2t, 1e-12f));
        float other = g * inv_2t / pos_c;
        float sgn_g = (g >= 0.0f) ? 1.0f : -1.0f;
        if (h >= 0.0f) {
            cv = pos_c;
            sv = other;
        } else {
            cv = other * sgn_g;
            sv = pos_c * sgn_g;
        }
    }

    float cu = cr * cv - sr * sv;
    float su = sr * cv + cr * sv;
    U[0] = cu; U[1] = -su; U[2] = su; U[3] = cu;
    V[0] = cv; V[1] = -sv; V[2] = sv; V[3] = cv;
}

namespace {

// Intra-block 8x8 Morton Z-order index (0..63)
static inline uint32_t morton_8x8(uint32_t lx, uint32_t ly) noexcept {
    uint32_t mx = (lx & 1u) | ((lx & 2u) << 1) | ((lx & 4u) << 2);
    uint32_t my = ((ly & 1u) << 1) | ((ly & 2u) << 2) | ((ly & 4u) << 3);
    return mx | my;
}

// 8x8 Morton Z-Order Bitmasked Block-Sparse Grid (2D MLS-MPM)
struct alignas(64) MpmBlock {
    float vx[64];
    float vy[64];
    float m[64];
};

struct SparseGrid2D {
    static constexpr int MAX_BLOCKS_DIM = 32;
    static constexpr int MAX_BLOCKS = MAX_BLOCKS_DIM * MAX_BLOCKS_DIM;

    int res = 64;
    int blocks_dim = 8;
    uint64_t active_mask[16] = {};
    int32_t block_slot[MAX_BLOCKS] = {};
    std::vector<uint32_t> active_blocks;
    std::vector<MpmBlock> pool;

    void init(int grid_res) {
        res = std::clamp(grid_res, 16, 256);
        blocks_dim = (res + 7) / 8;
        std::memset(active_mask, 0, sizeof(active_mask));
        for (int i = 0; i < MAX_BLOCKS; ++i) block_slot[i] = -1;
        active_blocks.clear();
        active_blocks.reserve(static_cast<size_t>(blocks_dim * blocks_dim));
        pool.clear();
        pool.reserve(static_cast<size_t>(blocks_dim * blocks_dim));
    }

    void clear_active() noexcept {
        for (uint32_t bid : active_blocks) {
            int32_t sl = block_slot[bid];
            if (sl >= 0) {
                std::memset(&pool[static_cast<size_t>(sl)], 0, sizeof(MpmBlock));
            }
            block_slot[bid] = -1;
            active_mask[bid >> 6] &= ~(1ULL << (bid & 63u));
        }
        active_blocks.clear();
    }

    inline MpmBlock& touch_block(int bx, int by) {
        uint32_t bid = static_cast<uint32_t>(by * blocks_dim + bx);
        int32_t sl = block_slot[bid];
        if (sl >= 0) return pool[static_cast<size_t>(sl)];
        sl = static_cast<int32_t>(active_blocks.size());
        if (static_cast<size_t>(sl) >= pool.size()) {
            pool.emplace_back();
            std::memset(&pool.back(), 0, sizeof(MpmBlock));
        }
        block_slot[bid] = sl;
        active_mask[bid >> 6] |= (1ULL << (bid & 63u));
        active_blocks.push_back(bid);
        return pool[static_cast<size_t>(sl)];
    }

    inline const MpmBlock* get_block_const(int bx, int by) const noexcept {
        uint32_t bid = static_cast<uint32_t>(by * blocks_dim + bx);
        int32_t sl = block_slot[bid];
        return (sl >= 0) ? &pool[static_cast<size_t>(sl)] : nullptr;
    }

    inline void scatter_add(int gx, int gy, float mvx, float mvy, float mass) {
        MpmBlock& blk = touch_block(gx >> 3, gy >> 3);
        uint32_t idx = morton_8x8(static_cast<uint32_t>(gx & 7), static_cast<uint32_t>(gy & 7));
        blk.vx[idx] += mvx;
        blk.vy[idx] += mvy;
        blk.m[idx]  += mass;
    }

    inline void gather_vel(int gx, int gy, float& out_vx, float& out_vy) const noexcept {
        const MpmBlock* blk = get_block_const(gx >> 3, gy >> 3);
        if (!blk) { out_vx = 0.0f; out_vy = 0.0f; return; }
        uint32_t idx = morton_8x8(static_cast<uint32_t>(gx & 7), static_cast<uint32_t>(gy & 7));
        out_vx = blk->vx[idx];
        out_vy = blk->vy[idx];
    }
};

struct MpmSnapshot {
    int frame = 0;
    int count = 0;
    std::vector<float> x, y, vx, vy;
    std::vector<float> F00, F01, F10, F11;
    std::vector<float> C00, C01, C10, C11;
    std::vector<float> Jp, mass, vol0;
    std::vector<uint8_t> mat, r, g, b, a;
};

struct MpmSimResource : IManagedResource {
    int grid_res = 64;
    int max_particles = 32768;
    int count = 0;
    int cur_frame = 0;
    int last_active_tiles = 0;

    // 64-byte aligned SoA particle arrays
    std::vector<float> x, y, vx, vy;
    std::vector<float> F00, F01, F10, F11;
    std::vector<float> C00, C01, C10, C11;
    std::vector<float> Jp, mass, vol0;
    std::vector<uint8_t> mat, r, g, b, a;

    // Precomputed stress + affine Q_p scratch
    std::vector<float> Q00, Q01, Q10, Q11;

    // Double-buffered 8x8 Morton sparse grids for G2P2G fused substeps
    SparseGrid2D grid_a, grid_b;

    // Deterministic scrub-safe snapshot ring
    static constexpr size_t MAX_SNAPS = 32;
    static constexpr int SNAP_STRIDE = 10;
    bool has_frame0_snap = false;
    MpmSnapshot snap0;
    std::deque<MpmSnapshot> snaps;

    size_t approx_bytes() const noexcept override {
        return sizeof(*this)
             + static_cast<size_t>(max_particles) * (15 * sizeof(float) + 5 * sizeof(uint8_t))
             + 2ULL * static_cast<size_t>((grid_res + 7) / 8) * static_cast<size_t>((grid_res + 7) / 8) * sizeof(MpmBlock);
    }

    void init(int res, int max_p) {
        grid_res = std::clamp(res, 16, 256);
        max_particles = std::clamp(max_p, 1, 200000);
        count = 0;
        cur_frame = 0;
        last_active_tiles = 0;
        x.reserve(max_particles); y.reserve(max_particles);
        vx.reserve(max_particles); vy.reserve(max_particles);
        F00.reserve(max_particles); F01.reserve(max_particles);
        F10.reserve(max_particles); F11.reserve(max_particles);
        C00.reserve(max_particles); C01.reserve(max_particles);
        C10.reserve(max_particles); C11.reserve(max_particles);
        Jp.reserve(max_particles); mass.reserve(max_particles); vol0.reserve(max_particles);
        mat.reserve(max_particles);
        r.reserve(max_particles); g.reserve(max_particles);
        b.reserve(max_particles); a.reserve(max_particles);
        Q00.resize(max_particles, 0.0f); Q01.resize(max_particles, 0.0f);
        Q10.resize(max_particles, 0.0f); Q11.resize(max_particles, 0.0f);
        grid_a.init(grid_res);
        grid_b.init(grid_res);
        clear();
    }

    void clear() {
        count = 0;
        cur_frame = 0;
        last_active_tiles = 0;
        x.clear(); y.clear(); vx.clear(); vy.clear();
        F00.clear(); F01.clear(); F10.clear(); F11.clear();
        C00.clear(); C01.clear(); C10.clear(); C11.clear();
        Jp.clear(); mass.clear(); vol0.clear();
        mat.clear(); r.clear(); g.clear(); b.clear(); a.clear();
        grid_a.clear_active();
        grid_b.clear_active();
        has_frame0_snap = false;
        snaps.clear();
    }

    bool add_particle(float px, float py, float pvx, float pvy,
                      uint8_t material, uint8_t cr, uint8_t cg, uint8_t cb, uint8_t ca) {
        if (count >= max_particles) return false;
        float dx = 1.0f / static_cast<float>(grid_res);
        float margin = 3.05f * dx;
        px = safe_clamp_f(px, margin, 1.0f - margin, 0.5f);
        py = safe_clamp_f(py, margin, 1.0f - margin, 0.5f);
        pvx = safe_clamp_f(pvx, -20.0f, 20.0f, 0.0f);
        pvy = safe_clamp_f(pvy, -20.0f, 20.0f, 0.0f);

        float p_vol = (dx * 0.5f) * (dx * 0.5f);
        float p_mass = p_vol * 1.0f;

        x.push_back(px); y.push_back(py);
        vx.push_back(pvx); vy.push_back(pvy);
        F00.push_back(1.0f); F01.push_back(0.0f);
        F10.push_back(0.0f); F11.push_back(1.0f);
        C00.push_back(0.0f); C01.push_back(0.0f);
        C10.push_back(0.0f); C11.push_back(0.0f);
        Jp.push_back(1.0f);
        mass.push_back(p_mass);
        vol0.push_back(p_vol);
        mat.push_back(material);
        r.push_back(cr); g.push_back(cg); b.push_back(cb); a.push_back(ca);
        ++count;
        return true;
    }

    MpmSnapshot capture_snapshot() const {
        MpmSnapshot s;
        s.frame = cur_frame;
        s.count = count;
        s.x = x; s.y = y; s.vx = vx; s.vy = vy;
        s.F00 = F00; s.F01 = F01; s.F10 = F10; s.F11 = F11;
        s.C00 = C00; s.C01 = C01; s.C10 = C10; s.C11 = C11;
        s.Jp = Jp; s.mass = mass; s.vol0 = vol0;
        s.mat = mat; s.r = r; s.g = g; s.b = b; s.a = a;
        return s;
    }

    void restore_snapshot(const MpmSnapshot& s) {
        cur_frame = s.frame;
        count = s.count;
        x = s.x; y = s.y; vx = s.vx; vy = s.vy;
        F00 = s.F00; F01 = s.F01; F10 = s.F10; F11 = s.F11;
        C00 = s.C00; C01 = s.C01; C10 = s.C10; C11 = s.C11;
        Jp = s.Jp; mass = s.mass; vol0 = s.vol0;
        mat = s.mat; r = s.r; g = s.g; b = s.b; a = s.a;
    }

    void record_snapshot() {
        if (cur_frame == 0) {
            snap0 = capture_snapshot();
            has_frame0_snap = true;
            return;
        }
        if ((cur_frame % SNAP_STRIDE) != 0) return;
        for (auto& s : snaps) {
            if (s.frame == cur_frame) { s = capture_snapshot(); return; }
        }
        if (snaps.size() >= MAX_SNAPS) snaps.pop_front();
        snaps.push_back(capture_snapshot());
    }

    inline void compute_particle_Q(int i, float dt, float inv_dx, float mu0, float lam0,
                                   float theta_c, float theta_s, float dp_alpha) noexcept {
        float f00 = F00[i], f01 = F01[i], f10 = F10[i], f11 = F11[i];
        float c00 = C00[i], c01 = C01[i], c10 = C10[i], c11 = C11[i];
        if (!std::isfinite(f00) || !std::isfinite(f01) || !std::isfinite(f10) || !std::isfinite(f11)) {
            f00 = 1.0f; f01 = 0.0f; f10 = 0.0f; f11 = 1.0f;
            F00[i] = 1.0f; F01[i] = 0.0f; F10[i] = 0.0f; F11[i] = 1.0f;
            Jp[i] = 1.0f;
        }
        if (!std::isfinite(c00) || !std::isfinite(c01) || !std::isfinite(c10) || !std::isfinite(c11)) {
            c00 = c01 = c10 = c11 = 0.0f;
            C00[i] = C01[i] = C10[i] = C11[i] = 0.0f;
        }

        const float stress_scale = -4.0f * dt * inv_dx * inv_dx * vol0[i];
        float t00 = 0.0f, t01 = 0.0f, t10 = 0.0f, t11 = 0.0f;
        const uint8_t m_id = mat[i];

        if (m_id == 0) {
            // Material 0: Liquid / Ink (Tait EOS + Newtonian viscosity, reset shear F = sqrt(Jp)*I)
            float j_new = safe_clamp_f((1.0f + dt * (c00 + c11)) * Jp[i], 0.65f, 1.4f, 1.0f);
            Jp[i] = j_new;
            float sj = std::sqrt(j_new);
            F00[i] = sj; F01[i] = 0.0f; F10[i] = 0.0f; F11[i] = sj;
            float K = std::min(mu0 * 0.2f + lam0 * 0.1f, 800.0f);
            float p = K * (j_new - 1.0f) * j_new;
            float eta = 0.05f;
            t00 = p + eta * (c00 + c00);
            t01 = eta * (c01 + c10);
            t10 = t01;
            t11 = p + eta * (c11 + c11);
        } else if (m_id == 1) {
            // Material 1: Fixed-Corotated Jelly (9-FLOP Polar Decomposition)
            float cr, sr, s00, s01, s10, s11;
            polar_decomp_2x2_f(f00, f01, f10, f11, cr, sr, s00, s01, s10, s11);
            float J = safe_clamp_f(f00 * f11 - f01 * f10, 0.1f, 10.0f, 1.0f);
            float d00 = f00 - cr, d01 = f01 + sr, d10 = f10 - sr, d11 = f11 - cr;
            float pres = lam0 * (J - 1.0f) * J;
            t00 = 2.0f * mu0 * (d00 * f00 + d01 * f01) + pres;
            t01 = 2.0f * mu0 * (d00 * f10 + d01 * f11);
            t10 = 2.0f * mu0 * (d10 * f00 + d11 * f01);
            t11 = 2.0f * mu0 * (d10 * f10 + d11 * f11) + pres;
        } else if (m_id == 2) {
            // Material 2: Snow / Clay Plasticity (Closed-form 2x2 SVD + exponential hardening)
            float U[4], sig[2], V[4];
            svd_2x2_signed(f00, f01, f10, f11, U, sig, V);
            float old_j = sig[0] * sig[1];
            float s0 = safe_clamp_f(sig[0], 1.0f - theta_c, 1.0f + theta_s, 1.0f);
            float s1 = safe_clamp_f(sig[1], 1.0f - theta_c, 1.0f + theta_s, 1.0f);
            float new_j = s0 * s1;
            if (new_j > 1e-6f && std::isfinite(old_j)) {
                Jp[i] = safe_clamp_f(Jp[i] * (old_j / new_j), 0.1f, 20.0f, 1.0f);
            }
            // Reconstruct F = U * diag(s0, s1) * V^T
            float nf00 = U[0] * s0 * V[0] + U[1] * s1 * V[1];
            float nf01 = U[0] * s0 * V[2] + U[1] * s1 * V[3];
            float nf10 = U[2] * s0 * V[0] + U[3] * s1 * V[1];
            float nf11 = U[2] * s0 * V[2] + U[3] * s1 * V[3];
            F00[i] = nf00; F01[i] = nf01; F10[i] = nf10; F11[i] = nf11;

            float hard = std::exp(safe_clamp_f(10.0f * (1.0f - Jp[i]), -4.0f, 4.0f, 0.0f));
            float mu = mu0 * hard, lam = lam0 * hard;
            // R = U * V^T
            float r00 = U[0] * V[0] + U[1] * V[1];
            float r01 = U[0] * V[2] + U[1] * V[3];
            float r10 = U[2] * V[0] + U[3] * V[1];
            float r11 = U[2] * V[2] + U[3] * V[3];
            float d00 = nf00 - r00, d01 = nf01 - r01, d10 = nf10 - r10, d11 = nf11 - r11;
            float pres = lam * (new_j - 1.0f) * new_j;
            t00 = 2.0f * mu * (d00 * nf00 + d01 * nf01) + pres;
            t01 = 2.0f * mu * (d00 * nf10 + d01 * nf11);
            t10 = 2.0f * mu * (d10 * nf00 + d11 * nf01);
            t11 = 2.0f * mu * (d10 * nf10 + d11 * nf11) + pres;
        } else {
            // Material 3: 2D Drucker-Prager Sand (Klar et al. SIGGRAPH 2016)
            float U[4], sig[2], V[4];
            svd_2x2_signed(f00, f01, f10, f11, U, sig, V);
            float e0 = std::log(std::max(sig[0], 1e-4f));
            float e1 = std::log(std::max(sig[1], 1e-4f));
            float ev = e0 + e1;
            float h0 = e0, h1 = e1;
            if (ev >= 0.0f) {
                // Apex projection (tensionless granular collapse)
                h0 = 0.0f; h1 = 0.0f;
            } else {
                float eh0 = e0 - 0.5f * ev;
                float eh1 = e1 - 0.5f * ev;
                float norm_eh = std::fabs(e0 - e1) * 0.707106781f;
                float dg = norm_eh + ((lam0 + mu0) / std::max(mu0, 1e-4f)) * ev * dp_alpha;
                if (dg > 0.0f && norm_eh > 1e-8f) {
                    float scale = dg / norm_eh;
                    h0 = e0 - scale * eh0;
                    h1 = e1 - scale * eh1;
                }
            }
            float es0 = std::exp(safe_clamp_f(h0, -3.0f, 3.0f, 0.0f));
            float es1 = std::exp(safe_clamp_f(h1, -3.0f, 3.0f, 0.0f));
            F00[i] = U[0] * es0 * V[0] + U[1] * es1 * V[1];
            F01[i] = U[0] * es0 * V[2] + U[1] * es1 * V[3];
            F10[i] = U[2] * es0 * V[0] + U[3] * es1 * V[1];
            F11[i] = U[2] * es0 * V[2] + U[3] * es1 * V[3];

            // Exact Hencky Kirchhoff stress tau = U * diag(2*mu*H + lam*tr(H)) * U^T
            float trH = h0 + h1;
            float k0 = 2.0f * mu0 * h0 + lam0 * trH;
            float k1 = 2.0f * mu0 * h1 + lam0 * trH;
            t00 = U[0] * k0 * U[0] + U[1] * k1 * U[1];
            t01 = U[0] * k0 * U[2] + U[1] * k1 * U[3];
            t10 = t01;
            t11 = U[2] * k0 * U[2] + U[3] * k1 * U[3];
        }

        float mp = mass[i];
        Q00[i] = stress_scale * t00 + mp * c00;
        Q01[i] = stress_scale * t01 + mp * c01;
        Q10[i] = stress_scale * t10 + mp * c10;
        Q11[i] = stress_scale * t11 + mp * c11;
    }

    void scatter_p2g_all(SparseGrid2D& dst_grid) {
        const float dx = 1.0f / static_cast<float>(grid_res);
        const float inv_dx = static_cast<float>(grid_res);
        const int max_b = grid_res - 3;
        for (int i = 0; i < count; ++i) {
            float xp = x[i] * inv_dx;
            float yp = y[i] * inv_dx;
            int bx = std::clamp(static_cast<int>(std::floor(xp - 0.5f)), 0, max_b);
            int by = std::clamp(static_cast<int>(std::floor(yp - 0.5f)), 0, max_b);
            float fx = xp - static_cast<float>(bx);
            float fy = yp - static_cast<float>(by);
            float wx[3] = { 0.5f * (1.5f - fx) * (1.5f - fx), 0.75f - (fx - 1.0f) * (fx - 1.0f), 0.5f * (fx - 0.5f) * (fx - 0.5f) };
            float wy[3] = { 0.5f * (1.5f - fy) * (1.5f - fy), 0.75f - (fy - 1.0f) * (fy - 1.0f), 0.5f * (fy - 0.5f) * (fy - 0.5f) };

            float mp = mass[i];
            float mvx = mp * vx[i], mvy = mp * vy[i];
            float q00 = Q00[i], q01 = Q01[i], q10 = Q10[i], q11 = Q11[i];
            for (int oy = 0; oy < 3; ++oy) {
                float dy_p = (static_cast<float>(oy) - fy) * dx;
                float w_y = wy[oy];
                for (int ox = 0; ox < 3; ++ox) {
                    float dx_p = (static_cast<float>(ox) - fx) * dx;
                    float w = wx[ox] * w_y;
                    dst_grid.scatter_add(bx + ox, by + oy,
                                         w * (mvx + q00 * dx_p + q01 * dy_p),
                                         w * (mvy + q10 * dx_p + q11 * dy_p),
                                         w * mp);
                }
            }
        }
    }

    void grid_op_active(SparseGrid2D& grid, float dt, float gx, float gy) {
        const int N = grid_res;
        const float dx = 1.0f / static_cast<float>(N);
        const float vmax = 0.45f * dx / std::max(dt, 1e-6f);
        const float vmax2 = vmax * vmax;
        const int nb = static_cast<int>(grid.active_blocks.size());
        const int bdim = grid.blocks_dim;

        g_pool.parallel_for(nb, 8, [&](int b0, int b1) {
            for (int bi = b0; bi < b1; ++bi) {
                uint32_t bid = grid.active_blocks[static_cast<size_t>(bi)];
                int bx0 = static_cast<int>(bid % static_cast<uint32_t>(bdim)) * 8;
                int by0 = static_cast<int>(bid / static_cast<uint32_t>(bdim)) * 8;
                MpmBlock& blk = grid.pool[static_cast<size_t>(grid.block_slot[bid])];
                for (int ly = 0; ly < 8; ++ly) {
                    int gy_i = by0 + ly;
                    for (int lx = 0; lx < 8; ++lx) {
                        int gx_i = bx0 + lx;
                        uint32_t idx = morton_8x8(static_cast<uint32_t>(lx), static_cast<uint32_t>(ly));
                        float m = blk.m[idx];
                        if (m <= 1e-12f) {
                            blk.vx[idx] = 0.0f; blk.vy[idx] = 0.0f;
                            continue;
                        }
                        float inv_m = 1.0f / m;
                        float nvx = blk.vx[idx] * inv_m + dt * gx;
                        float nvy = blk.vy[idx] * inv_m + dt * gy;

                        // CFL velocity clamp (no particle jumps > 0.45 cells/substep)
                        float v2 = nvx * nvx + nvy * nvy;
                        if (v2 > vmax2) {
                            float s = vmax / std::sqrt(v2);
                            nvx *= s; nvy *= s;
                        }

                        // 3-cell boundary wall conditions
                        if (gx_i < 3 && nvx < 0.0f) nvx = 0.0f;
                        if (gx_i > N - 4 && nvx > 0.0f) nvx = 0.0f;
                        if (gy_i < 3 && nvy < 0.0f) nvy = 0.0f;
                        if (gy_i > N - 4 && nvy > 0.0f) nvy = 0.0f;
                        blk.vx[idx] = nvx;
                        blk.vy[idx] = nvy;
                    }
                }
            }
        });
        last_active_tiles = nb;
    }

    void g2p_update_particles(const SparseGrid2D& src_grid, float dt, bool also_compute_Q,
                              float mu0, float lam0, float theta_c, float theta_s, float dp_alpha) {
        const float dx = 1.0f / static_cast<float>(grid_res);
        const float inv_dx = static_cast<float>(grid_res);
        const float inv_D = 4.0f * inv_dx * inv_dx;
        const float margin = 3.02f * dx;
        const int max_b = grid_res - 3;

        g_pool.parallel_for(count, 256, [&](int i0, int i1) {
            for (int i = i0; i < i1; ++i) {
                float xp = x[i] * inv_dx;
                float yp = y[i] * inv_dx;
                int bx = std::clamp(static_cast<int>(std::floor(xp - 0.5f)), 0, max_b);
                int by = std::clamp(static_cast<int>(std::floor(yp - 0.5f)), 0, max_b);
                float fx = xp - static_cast<float>(bx);
                float fy = yp - static_cast<float>(by);
                float wx[3] = { 0.5f * (1.5f - fx) * (1.5f - fx), 0.75f - (fx - 1.0f) * (fx - 1.0f), 0.5f * (fx - 0.5f) * (fx - 0.5f) };
                float wy[3] = { 0.5f * (1.5f - fy) * (1.5f - fy), 0.75f - (fy - 1.0f) * (fy - 1.0f), 0.5f * (fy - 0.5f) * (fy - 0.5f) };

                float nvx = 0.0f, nvy = 0.0f;
                float c00 = 0.0f, c01 = 0.0f, c10 = 0.0f, c11 = 0.0f;
                for (int oy = 0; oy < 3; ++oy) {
                    float dy_p = (static_cast<float>(oy) - fy) * dx;
                    float w_y = wy[oy];
                    for (int ox = 0; ox < 3; ++ox) {
                        float dx_p = (static_cast<float>(ox) - fx) * dx;
                        float w = wx[ox] * w_y;
                        float gvx, gvy;
                        src_grid.gather_vel(bx + ox, by + oy, gvx, gvy);
                        nvx += w * gvx;
                        nvy += w * gvy;
                        c00 += w * gvx * dx_p;
                        c01 += w * gvx * dy_p;
                        c10 += w * gvy * dx_p;
                        c11 += w * gvy * dy_p;
                    }
                }
                c00 *= inv_D; c01 *= inv_D; c10 *= inv_D; c11 *= inv_D;
                nvx = safe_finite_f(nvx, 0.0f);
                nvy = safe_finite_f(nvy, 0.0f);
                vx[i] = nvx; vy[i] = nvy;
                C00[i] = safe_finite_f(c00, 0.0f); C01[i] = safe_finite_f(c01, 0.0f);
                C10[i] = safe_finite_f(c10, 0.0f); C11[i] = safe_finite_f(c11, 0.0f);
                x[i] = safe_clamp_f(x[i] + dt * nvx, margin, 1.0f - margin, 0.5f);
                y[i] = safe_clamp_f(y[i] + dt * nvy, margin, 1.0f - margin, 0.5f);

                // F^{n+1} = (I + dt * C) * F^n
                float a00 = 1.0f + dt * c00, a01 = dt * c01;
                float a10 = dt * c10,        a11 = 1.0f + dt * c11;
                float of00 = F00[i], of01 = F01[i], of10 = F10[i], of11 = F11[i];
                float nf00 = a00 * of00 + a01 * of10;
                float nf01 = a00 * of01 + a01 * of11;
                float nf10 = a10 * of00 + a11 * of10;
                float nf11 = a10 * of01 + a11 * of11;
                float det = nf00 * nf11 - nf01 * nf10;
                if (!std::isfinite(det) || det < 0.05f || det > 20.0f) {
                    nf00 = 1.0f; nf01 = 0.0f; nf10 = 0.0f; nf11 = 1.0f;
                    C00[i] = C01[i] = C10[i] = C11[i] = 0.0f;
                }
                F00[i] = nf00; F01[i] = nf01; F10[i] = nf10; F11[i] = nf11;

                if (also_compute_Q) {
                    compute_particle_Q(i, dt, inv_dx, mu0, lam0, theta_c, theta_s, dp_alpha);
                }
            }
        });
    }

    void step_one_frame(int substeps, float gx, float gy, float young, float nu,
                        float theta_c, float theta_s, float friction_deg) {
        if (count <= 0) { ++cur_frame; return; }
        substeps = std::clamp(substeps, 1, 32);
        const float dt_frame = 1.0f / 60.0f;
        const float dx = 1.0f / static_cast<float>(grid_res);
        const float inv_dx = static_cast<float>(grid_res);

        young = safe_clamp_f(young, 10.0f, 2e5f, 1.4e4f);
        nu = safe_clamp_f(nu, 0.01f, 0.45f, 0.25f);
        const float mu0 = young / (2.0f * (1.0f + nu));
        const float lam0 = young * nu / ((1.0f + nu) * (1.0f - 2.0f * nu));

        // CFL + elastic wave stability guard
        float c_wave = std::sqrt(std::max((lam0 + 2.0f * mu0), 1.0f));
        float dt_wave = 0.35f * dx / std::max(c_wave, 1.0f);
        int eff_sub = std::clamp(std::max(substeps, static_cast<int>(std::ceil(dt_frame / std::max(dt_wave, 1e-4f)))), 1, 32);
        const float dt = dt_frame / static_cast<float>(eff_sub);

        const float sin_phi = std::sin(safe_clamp_f(friction_deg, 1.0f, 85.0f, 35.0f) * (PI_F / 180.0f));
        const float dp_alpha = std::sqrt(2.0f / 3.0f) * (2.0f * sin_phi) / (3.0f - sin_phi);

        // Check homogeneous Jelly AVX2 fast path
        bool all_jelly = true;
        for (int i = 0; i < count; ++i) { if (mat[i] != 1) { all_jelly = false; break; } }

        auto compute_all_Q = [&]() {
            if (all_jelly && active_simd().mpm_polar_jelly_batch) {
                const float sc = -4.0f * dt * inv_dx * inv_dx * vol0[0];
                const float mp = mass[0];
                active_simd().mpm_polar_jelly_batch(
                    F00.data(), F01.data(), F10.data(), F11.data(),
                    count, mu0, lam0, sc,
                    Q00.data(), Q01.data(), Q10.data(), Q11.data());
                for (int i = 0; i < count; ++i) {
                    Q00[i] += mp * C00[i]; Q01[i] += mp * C01[i];
                    Q10[i] += mp * C10[i]; Q11[i] += mp * C11[i];
                }
            } else {
                g_pool.parallel_for(count, 256, [&](int i0, int i1) {
                    for (int i = i0; i < i1; ++i) {
                        compute_particle_Q(i, dt, inv_dx, mu0, lam0, theta_c, theta_s, dp_alpha);
                    }
                });
            }
        };

        // Initial P2G into grid_a
        SparseGrid2D* g_cur = &grid_a;
        SparseGrid2D* g_nxt = &grid_b;
        g_cur->clear_active();
        compute_all_Q();
        scatter_p2g_all(*g_cur);
        grid_op_active(*g_cur, dt, gx, gy);

        // G2P2G fused inner substeps (ping-pong sparse grids)
        for (int s = 1; s < eff_sub; ++s) {
            g_nxt->clear_active();
            g2p_update_particles(*g_cur, dt, true, mu0, lam0, theta_c, theta_s, dp_alpha);
            scatter_p2g_all(*g_nxt);
            grid_op_active(*g_nxt, dt, gx, gy);
            std::swap(g_cur, g_nxt);
        }

        // Final G2P to synchronize particle positions/velocities at end of frame
        g2p_update_particles(*g_cur, dt, false, mu0, lam0, theta_c, theta_s, dp_alpha);
        ++cur_frame;
    }
};

}

void mod_svd2x2(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    float a = static_cast<float>(safe_clamp(param_dbl(p, 0, 1.0), -1e18, 1e18, 1.0));
    float b = static_cast<float>(safe_clamp(param_dbl(p, 1, 0.0), -1e18, 1e18, 0.0));
    float c = static_cast<float>(safe_clamp(param_dbl(p, 2, 0.0), -1e18, 1e18, 0.0));
    float d = static_cast<float>(safe_clamp(param_dbl(p, 3, 1.0), -1e18, 1e18, 1.0));
    float U[4], sig[2], V[4];
    svd_2x2_signed(a, b, c, d, U, sig, V);
    double out[10] = { U[0], U[1], U[2], U[3], sig[0], sig[1], V[0], V[1], V[2], V[3] };
    p->push_result_array_double(out, 10);
    AU2_ABI_END(p)
}

void mod_mpm_create(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    int grid_res = std::clamp(param_int(p, 0, 64), 16, 256);
    int max_p    = std::clamp(param_int(p, 1, 32768), 1, 200000);
    auto sim = std::make_shared<MpmSimResource>();
    sim->init(grid_res, max_p);
    auto hnd = g_handles.insert(HandleKind::MpmSim, sim);
    p->push_result_double(hnd.to_double());
    AU2_ABI_END(p)
}

void mod_mpm_clear(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto sim = g_handles.get<MpmSimResource>(param_dbl(p, 0, -1.0), HandleKind::MpmSim);
    if (!sim) { p->set_error("aul2box_core: invalid MPM handle"); return; }
    std::lock_guard<std::mutex> lk(sim->mtx);
    sim->clear();
    p->push_result_boolean(true);
    AU2_ABI_END(p)
}

void mod_mpm_add_rect(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto sim = g_handles.get<MpmSimResource>(param_dbl(p, 0, -1.0), HandleKind::MpmSim);
    if (!sim) { p->set_error("aul2box_core: invalid MPM handle"); return; }
    std::lock_guard<std::mutex> lk(sim->mtx);

    float x0 = static_cast<float>(safe_clamp(param_dbl(p, 1, 0.2), 0.0, 1.0, 0.2));
    float y0 = static_cast<float>(safe_clamp(param_dbl(p, 2, 0.2), 0.0, 1.0, 0.2));
    float x1 = static_cast<float>(safe_clamp(param_dbl(p, 3, 0.5), 0.0, 1.0, 0.5));
    float y1 = static_cast<float>(safe_clamp(param_dbl(p, 4, 0.5), 0.0, 1.0, 0.5));
    if (x1 < x0) std::swap(x0, x1);
    if (y1 < y0) std::swap(y0, y1);
    uint8_t material = static_cast<uint8_t>(std::clamp(param_int(p, 5, 0), 0, 3));
    double dr = safe_clamp(param_dbl(p, 6, 255.0), 0.0, 255.0, 255.0);
    double dg = safe_clamp(param_dbl(p, 7, 255.0), 0.0, 255.0, 255.0);
    double db = safe_clamp(param_dbl(p, 8, 255.0), 0.0, 255.0, 255.0);
    bool is_norm_rgb = (dr <= 1.0 && dg <= 1.0 && db <= 1.0);
    if (p && p->get_param_num && p->get_param_num() > 12 && host_has_param_type(p) &&
        p->get_param_type(12) == PARAM_TYPE::BOOLEAN) {
        is_norm_rgb = param_bool(p, 12, is_norm_rgb);
    }
    uint8_t cr = is_norm_rgb ? float_to_u8(static_cast<float>(dr)) : static_cast<uint8_t>(std::clamp(std::lround(dr), 0L, 255L));
    uint8_t cg = is_norm_rgb ? float_to_u8(static_cast<float>(dg)) : static_cast<uint8_t>(std::clamp(std::lround(dg), 0L, 255L));
    uint8_t cb = is_norm_rgb ? float_to_u8(static_cast<float>(db)) : static_cast<uint8_t>(std::clamp(std::lround(db), 0L, 255L));
    float ivx = static_cast<float>(safe_clamp(param_dbl(p, 9, 0.0), -20.0, 20.0, 0.0));
    float ivy = static_cast<float>(safe_clamp(param_dbl(p, 10, 0.0), -20.0, 20.0, 0.0));
    float def_sp = 0.5f / static_cast<float>(sim->grid_res);
    float spacing = static_cast<float>(safe_clamp(param_dbl(p, 11, def_sp), 0.002, 0.25, def_sp));

    int added = 0;
    for (float py = y0; py <= y1 + 1e-6f && sim->count < sim->max_particles; py += spacing) {
        for (float px = x0; px <= x1 + 1e-6f && sim->count < sim->max_particles; px += spacing) {
            if (sim->add_particle(px, py, ivx, ivy, material, cr, cg, cb, 255)) ++added;
        }
    }
    if (sim->cur_frame == 0) {
        sim->has_frame0_snap = false;
        sim->snaps.clear();
    }
    p->push_result_int(added);
    AU2_ABI_END(p)
}

void mod_mpm_add_image(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto sim = g_handles.get<MpmSimResource>(param_dbl(p, 0, -1.0), HandleKind::MpmSim);
    if (!sim) { p->set_error("aul2box_core: invalid MPM handle"); return; }
    auto* data = static_cast<const PIXEL_RGBA*>(p->get_param_data(1));
    int w = param_int(p, 2, 0);
    int h = param_int(p, 3, 0);
    if (!validate_image_ptr_dims(data, w, h)) { p->set_error("aul2box_core: invalid image for mpm_add_image"); return; }
    uint8_t material = static_cast<uint8_t>(std::clamp(param_int(p, 4, 1), 0, 3));
    int stride = std::clamp(param_int(p, 5, 2), 1, 64);
    float ivx = static_cast<float>(safe_clamp(param_dbl(p, 6, 0.0), -20.0, 20.0, 0.0));
    float ivy = static_cast<float>(safe_clamp(param_dbl(p, 7, 0.0), -20.0, 20.0, 0.0));

    std::lock_guard<std::mutex> lk(sim->mtx);
    const float dx = 1.0f / static_cast<float>(sim->grid_res);
    const float lo = 3.2f * dx;
    const float span = 1.0f - 2.0f * lo;
    const float inv_w = span / static_cast<float>(std::max(1, w));
    const float inv_h = span / static_cast<float>(std::max(1, h));

    int added = 0;
    for (int y = 0; y < h && sim->count < sim->max_particles; y += stride) {
        const PIXEL_RGBA* row = data + static_cast<size_t>(y) * w;
        float py = lo + (static_cast<float>(y) + 0.5f) * inv_h;
        for (int x = 0; x < w && sim->count < sim->max_particles; x += stride) {
            const PIXEL_RGBA& px = row[x];
            if (px.a <= 16) continue;
            float px_n = lo + (static_cast<float>(x) + 0.5f) * inv_w;
            if (sim->add_particle(px_n, py, ivx, ivy, material, px.r, px.g, px.b, px.a)) ++added;
        }
    }
    if (sim->cur_frame == 0) {
        sim->has_frame0_snap = false;
        sim->snaps.clear();
    }
    p->push_result_int(added);
    AU2_ABI_END(p)
}

void mod_mpm_step(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto sim = g_handles.get<MpmSimResource>(param_dbl(p, 0, -1.0), HandleKind::MpmSim);
    if (!sim) { p->set_error("aul2box_core: invalid MPM handle"); return; }
    std::lock_guard<std::mutex> lk(sim->mtx);

    int target_frame = std::max(0, param_int(p, 1, sim->cur_frame + 1));
    int substeps     = std::clamp(param_int(p, 2, 8), 1, 32);
    float gx         = static_cast<float>(safe_clamp(param_dbl(p, 3, 0.0), -200.0, 200.0, 0.0));
    float gy         = static_cast<float>(safe_clamp(param_dbl(p, 4, 9.8), -200.0, 200.0, 9.8));
    float young      = static_cast<float>(safe_clamp(param_dbl(p, 5, 1.4e4), 10.0, 2e5, 1.4e4));
    float nu         = static_cast<float>(safe_clamp(param_dbl(p, 6, 0.25), 0.01, 0.45, 0.25));
    float theta_c    = static_cast<float>(safe_clamp(param_dbl(p, 7, 0.025), 0.001, 0.5, 0.025));
    float theta_s    = static_cast<float>(safe_clamp(param_dbl(p, 8, 0.0075), 0.001, 0.5, 0.0075));
    float fric_deg   = static_cast<float>(safe_clamp(param_dbl(p, 9, 35.0), 1.0, 85.0, 35.0));

    if (!sim->has_frame0_snap && sim->cur_frame == 0) {
        sim->record_snapshot();
    }

    if (target_frame < sim->cur_frame) {
        const MpmSnapshot* best = sim->has_frame0_snap ? &sim->snap0 : nullptr;
        for (const auto& s : sim->snaps) {
            if (s.frame <= target_frame && (!best || s.frame > best->frame)) {
                best = &s;
            }
        }
        if (best) {
            sim->restore_snapshot(*best);
        }
    }

    constexpr int kMaxCatchUp = 600;
    int steps = 0;
    while (sim->cur_frame < target_frame && steps < kMaxCatchUp) {
        sim->step_one_frame(substeps, gx, gy, young, nu, theta_c, theta_s, fric_deg);
        sim->record_snapshot();
        ++steps;
    }

    p->push_result_int(sim->cur_frame);
    AU2_ABI_END(p)
}

void mod_mpm_render(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto sim = g_handles.get<MpmSimResource>(param_dbl(p, 0, -1.0), HandleKind::MpmSim);
    if (!sim) { p->set_error("aul2box_core: invalid MPM handle"); return; }
    auto* dst = static_cast<PIXEL_RGBA*>(p->get_param_data(1));
    int w = param_int(p, 2, 0);
    int h = param_int(p, 3, 0);
    if (!validate_image_ptr_dims(dst, w, h)) { p->set_error("aul2box_core: invalid buffer for mpm_render"); return; }
    float radius = static_cast<float>(safe_clamp(param_dbl(p, 4, 2.5), 0.5, 32.0, 2.5));

    std::lock_guard<std::mutex> lk(sim->mtx);
    const size_t total = static_cast<size_t>(w) * static_cast<size_t>(h);
    std::vector<float> acc_r(total, 0.0f), acc_g(total, 0.0f), acc_b(total, 0.0f), acc_a(total, 0.0f);

    const int ir = static_cast<int>(std::ceil(radius));
    const float inv_r2 = 1.0f / std::max(radius * radius, 0.25f);
    for (int i = 0; i < sim->count; ++i) {
        float px = sim->x[i] * static_cast<float>(w);
        float py = sim->y[i] * static_cast<float>(h);
        if (!std::isfinite(px) || !std::isfinite(py)) continue;
        int cx = static_cast<int>(std::floor(px));
        int cy = static_cast<int>(std::floor(py));
        int x0 = std::max(0, cx - ir), x1 = std::min(w - 1, cx + ir);
        int y0 = std::max(0, cy - ir), y1 = std::min(h - 1, cy + ir);
        float pr = sim->r[i] * (1.0f / 255.0f);
        float pg = sim->g[i] * (1.0f / 255.0f);
        float pb = sim->b[i] * (1.0f / 255.0f);
        float pa = sim->a[i] * (1.0f / 255.0f);
        for (int yy = y0; yy <= y1; ++yy) {
            float dy = (static_cast<float>(yy) + 0.5f) - py;
            size_t row = static_cast<size_t>(yy) * static_cast<size_t>(w);
            for (int xx = x0; xx <= x1; ++xx) {
                float dx = (static_cast<float>(xx) + 0.5f) - px;
                float d2 = (dx * dx + dy * dy) * inv_r2;
                if (d2 >= 1.0f) continue;
                float u = 1.0f - d2;
                float wgt = u * u * pa;
                size_t idx = row + static_cast<size_t>(xx);
                acc_r[idx] += pr * wgt;
                acc_g[idx] += pg * wgt;
                acc_b[idx] += pb * wgt;
                acc_a[idx] += wgt;
            }
        }
    }

    g_pool.parallel_for(h, 16, [&](int y0, int y1) {
        for (int yy = y0; yy < y1; ++yy) {
            size_t row = static_cast<size_t>(yy) * static_cast<size_t>(w);
            for (int xx = 0; xx < w; ++xx) {
                size_t idx = row + static_cast<size_t>(xx);
                float wa = acc_a[idx];
                if (wa <= 1e-4f) {
                    dst[idx] = {0, 0, 0, 0};
                } else {
                    float inv_w = 1.0f / wa;
                    float out_a = std::min(1.0f, wa);
                    dst[idx].r = float_to_u8(acc_r[idx] * inv_w);
                    dst[idx].g = float_to_u8(acc_g[idx] * inv_w);
                    dst[idx].b = float_to_u8(acc_b[idx] * inv_w);
                    dst[idx].a = float_to_u8(out_a);
                }
            }
        }
    });

    p->push_result_boolean(true);
    AU2_ABI_END(p)
}

void mod_mpm_info(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto sim = g_handles.get<MpmSimResource>(param_dbl(p, 0, -1.0), HandleKind::MpmSim);
    if (!sim) { p->set_error("aul2box_core: invalid MPM handle"); return; }
    std::lock_guard<std::mutex> lk(sim->mtx);
    LPCSTR keys[4] = { "count", "active_tiles", "frame", "grid_res" };
    double vals[4] = {
        static_cast<double>(sim->count),
        static_cast<double>(sim->last_active_tiles),
        static_cast<double>(sim->cur_frame),
        static_cast<double>(sim->grid_res)
    };
    p->push_result_table_double(keys, vals, 4);
    AU2_ABI_END(p)
}

}
