// ParticleFX.aux2 - GPU SM5.0 2D MLS-MPM Continuum Physics Engine (Dynamic 128^2..256^2 Grid + Live RGB Pixel-Melting)
// Unified 4-Material Continuum Solver:
//   0 = Liquid / Ink      (Weakly-compressible Tait EOS + Newtonian viscosity)
//   1 = Elastic Jelly     (Fixed-Corotated hyperelasticity via 9-FLOP closed-form 2x2 polar decomp)
//   2 = Snow / Clay       (Branchless ~22-op signed 2x2 SVD + singular-value plasticity + exp hardening)
//   3 = Granular Sand     (Klar et al. SIGGRAPH 2016 2D Drucker-Prager log-strain cone + Hencky stress)
// Features:
//   - Per-particle linear HDR RGB color (`float4 color`) sampled directly from input layer texture via active-pixel compaction
//   - Dynamic grid resolution up to 256x256 and continuum splat buffer up to 512x512
//   - Overflow-safe fixed-point InterlockedAdd P2G + alpha-obstacle slip/friction boundary collision
//   - Strict fxc /WX /Ges /O3 compliant

#include "vol_common.hlsli"

static const float MPM_SCALE_M   = 65536.0f;  // UQ16.16 (overflow-safe up to 65k particles/node)
static const float MPM_INV_M     = 1.0f / 65536.0f;
static const float MPM_SCALE_MV  = 16384.0f;  // SQ17.14 (overflow-safe up to 2000 extreme impacts/node)
static const float MPM_INV_MV    = 1.0f / 16384.0f;
static const float MPM_SPLAT_SC  = 4096.0f;
static const float MPM_INV_SPLAT = 1.0f / 4096.0f;
static const uint  MPM_MAX_EMIT  = 262144u;

struct MpmParticle {
    float2 pos;
    float2 vel;
    float4 F;        // row-major 2x2: (F00, F01, F10, F11)
    float4 C;        // row-major 2x2: (C00, C01, C10, C11)
    float4 color;    // rgb = linear color from live input layer, a > 0.5 = use live RGB pixel-melt
    float  Jp;
    float  mass;
    uint   mat_id;
    float  col_seed;
};

cbuffer CBMpm2D : register(b0) {
    uint  particle_count;
    uint  material_id;
    uint  emitter_shape;
    uint  seed;

    uint  step_index;
    uint  width;
    uint  height;
    uint  tonemap_mode;

    float dt_sub;
    float gravity_x;
    float gravity_y;
    float young_e;

    float poisson_nu;
    float viscosity;
    float friction_sin;
    float hardening;

    float theta_c;
    float theta_s;
    float particle_radius;
    float hdr_intensity;

    float4 col_a_comp;   // rgb=col_a (linear), w=composite_src (0/1)
    float4 col_b_obs;    // rgb=col_b (linear), w=use_obstacle (0/1)
    float4 misc_params;  // x=vortex_strength, y=sim_time, z=wall_friction, w=src_has_alpha

    uint  grid_res;      // 128 or 256
    uint  splat_res;     // 256 or 512
    uint  collect_gw;
    uint  collect_gh;
    float source_follow;
    float3 reserved;
};

// Exact closed-form 2x2 Polar Decomposition F = R * S (9 FLOPs + 1 rsqrt)
float2 mpm_polar_decomp_2x2(float2x2 F, out float2x2 S) {
    float x = F[0][0] + F[1][1];
    float y = F[1][0] - F[0][1];
    float d2 = x * x + y * y;
    float inv_d = (d2 > 1e-20f) ? rsqrt(d2) : 0.0f;
    float cr = (d2 > 1e-20f) ? (x * inv_d) : 1.0f;
    float sr = (d2 > 1e-20f) ? (y * inv_d) : 0.0f;
    S = float2x2(
         cr * F[0][0] + sr * F[1][0],  cr * F[0][1] + sr * F[1][1],
        -sr * F[0][0] + cr * F[1][0], -sr * F[0][1] + cr * F[1][1]
    );
    return float2(cr, sr);
}

// Branchless ~22-op signed 2x2 SVD: F = U * diag(sig) * V^T, det(U)=det(V)=+1
void mpm_svd_2x2(float2x2 F, out float2x2 U, out float2 sig, out float2x2 V) {
    float2x2 S;
    float2 Rcs = mpm_polar_decomp_2x2(F, S);

    float m  = 0.5f * (S[0][0] + S[1][1]);
    float h  = 0.5f * (S[0][0] - S[1][1]);
    float g  = S[0][1];
    float t2 = h * h + g * g;
    float t  = sqrt(max(t2, 0.0f));
    sig = float2(m + t, m - t);

    float cv = 1.0f;
    float sv = 0.0f;
    if (t > 1e-10f) {
        float inv_2t = 0.5f / t;
        float pos_c  = sqrt(max((t + abs(h)) * inv_2t, 1e-12f));
        float other  = g * inv_2t / pos_c;
        bool  h_ge0  = (h >= 0.0f);
        float sgn_g  = (g >= 0.0f) ? 1.0f : -1.0f;
        cv = h_ge0 ? pos_c : (other * sgn_g);
        sv = h_ge0 ? other : (pos_c * sgn_g);
    }

    float cu = Rcs.x * cv - Rcs.y * sv;
    float su = Rcs.y * cv + Rcs.x * sv;

    U = float2x2(cu, -su, su, cu);
    V = float2x2(cv, -sv, sv, cv);
}

float2x2 mpm_unpack_m2(float4 v) {
    return float2x2(v.x, v.y, v.z, v.w);
}

float4 mpm_pack_m2(float2x2 m) {
    return float4(m[0][0], m[0][1], m[1][0], m[1][1]);
}

float mpm_det2(float2x2 m) {
    return m[0][0] * m[1][1] - m[0][1] * m[1][0];
}

void mpm_bspline_weights(float2 fx, out float2 w0, out float2 w1, out float2 w2) {
    float2 t0 = 1.5f - fx;
    float2 t1 = fx - 1.0f;
    float2 t2 = fx - 0.5f;
    w0 = 0.5f * t0 * t0;
    w1 = 0.75f - t1 * t1;
    w2 = 0.5f * t2 * t2;
}

// Kernel 1: Deterministic Philox4x32 Initialization + Live Image Pixel-Melt (cs_mpm_init)
Texture2D<float4>                 g_src_tex       : register(t0);
StructuredBuffer<LayerEmitSample> g_emit_samples  : register(t1);
ByteAddressBuffer                 g_emit_counter  : register(t2);
SamplerState                      g_samp_lin      : register(s0);

RWStructuredBuffer<MpmParticle>   g_pt_rw         : register(u0);
RWByteAddressBuffer               g_grid_rw       : register(u1);
RWStructuredBuffer<float2>        g_gvel_rw       : register(u2);
RWByteAddressBuffer               g_splat_rw      : register(u3);

// Keep the same particle-to-mask rank as the initial layer emission.
bool follow_sample(uint idx, out float2 target, out float3 rgb) {
    target=0; rgb=0;
    if (source_follow<=0) return false;
    uint n=min(g_emit_counter.Load(0u),MPM_MAX_EMIT);
    if (n==0u) return false;
    uint key=sv_philox4x32_10(uint4(idx,seed,0x114514u,emitter_shape),uint2(0x9E3779B9u,0x85EBCA6Bu)).x;
    LayerEmitSample s=g_emit_samples[key%n];
    target=s.uv;
    rgb=max(float3(sv_unpack_half2(s.rg_h),sv_unpack_half2(s.ba_h).x),0.0f);
    return true;
}

[numthreads(64, 1, 1)]
void cs_mpm_init(uint3 dtid : SV_DispatchThreadID) {
    uint idx = dtid.x;
    if (idx >= particle_count) return;

    uint4  bits0 = sv_philox4x32_10(uint4(idx, seed, 0x114514u, emitter_shape), uint2(0x9E3779B9u, 0x85EBCA6Bu));
    float4 rnd0  = float4(bits0 >> 8u) * (1.0f / 16777216.0f);
    float4 rnd1  = sv_philox_u01(uint4(idx, seed ^ 0xA5A5A5A5u, 0x1919810u, material_id), uint2(0xC2B2AE35u, 0x27D4EB2Du));

    MpmParticle p;
    p.pos      = float2(0.5f, 0.5f);
    p.vel      = float2(0.0f, 0.0f);
    p.F        = float4(1.0f, 0.0f, 0.0f, 1.0f);
    p.C        = float4(0.0f, 0.0f, 0.0f, 0.0f);
    p.color    = float4(1.0f, 1.0f, 1.0f, 0.0f); // a=0 => procedural Oklab gradient; a=1 => live RGB pixel color
    p.Jp       = 1.0f;
    p.mass     = 1.0f;
    p.mat_id   = min(material_id, 3u);
    p.col_seed = rnd1.x;

    float g_res = max((float)grid_res, 64.0f);
    float pad_u = 3.2f / g_res;

    if (emitter_shape == 0u) {
        p.pos = float2(0.32f + rnd0.x * 0.36f, 0.22f + rnd0.y * 0.34f);
        p.vel = float2((rnd0.z - 0.5f) * 0.12f, 0.08f);
    } else if (emitter_shape == 1u) {
        bool left = (idx & 1u) == 0u;
        float bx = left ? (0.16f + rnd0.x * 0.22f) : (0.62f + rnd0.x * 0.22f);
        float by = 0.30f + rnd0.y * 0.30f;
        p.pos = float2(bx, by);
        p.vel = float2(left ? 0.55f : -0.55f, (rnd0.z - 0.5f) * 0.08f);
        p.col_seed = left ? (0.15f + rnd1.x * 0.30f) : (0.55f + rnd1.x * 0.35f);
    } else if (emitter_shape == 2u) {
        float ang = rnd0.x * SV_TWO_PI;
        float rad = sqrt(rnd0.y) * 0.14f;
        p.pos = float2(0.50f + cos(ang) * rad, 0.62f + sin(ang) * rad);
        p.vel = float2(cos(ang) * (0.25f + 0.35f * rnd0.z), -0.65f - 0.35f * rnd0.w);
    } else {
        // Live Image / Text RGB Pixel-Melting (exact active-pixel sampling + live per-particle RGB!)
        uint active_cnt = min(g_emit_counter.Load(0u), MPM_MAX_EMIT);
        float2 uv = float2(0.10f + rnd0.x * 0.80f, 0.10f + rnd0.y * 0.80f);
        if (active_cnt > 0u) {
            uint pick = bits0.x % active_cnt;
            LayerEmitSample samp = g_emit_samples[pick];
            float gw = max((float)collect_gw, 1.0f);
            float gh = max((float)collect_gh, 1.0f);
            uv = saturate(samp.uv + (float2(rnd1.y, rnd1.z) - 0.5f) / float2(gw, gh));
            float2 rg = sv_unpack_half2(samp.rg_h);
            float2 ba = sv_unpack_half2(samp.ba_h);
            float3 lrgb = max(float3(rg.x, rg.y, ba.x), 0.0f);

            float4 hi = au2_sanitize_hdr_color(g_src_tex.SampleLevel(g_samp_lin, uv, 0.0f));
            if (hi.a > 0.08f) {
                lrgb = clamp(hi.rgb / max(hi.a, 1e-4f), 0.0f, 65000.0f);
            } else {
                uv = samp.uv;
            }
            p.color = float4(lrgb, 1.0f);
        } else if (misc_params.w > 0.5f) {
            bool found_px = false;
            [unroll]
            for (uint t = 0u; t < 4u; ++t) {
                float4 s = au2_sanitize_hdr_color(g_src_tex.SampleLevel(g_samp_lin, uv, 0.0f));
                if (s.a > 0.12f) {
                    p.color = float4(clamp(s.rgb / max(s.a, 1e-4f), 0.0f, 65000.0f), 1.0f);
                    found_px = true;
                    break;
                }
                float4 rt = sv_philox_u01(uint4(idx, seed + t * 13u, t + 7u, 0x33u), uint2(0x45D9F3Bu, 0x119DE1F3u));
                uv = float2(0.10f + rt.x * 0.80f, 0.10f + rt.y * 0.80f);
            }
            if (!found_px) {
                p.mass  = 0.0f;
                p.color = float4(0.0f, 0.0f, 0.0f, -1.0f);
            }
        }
        p.pos = clamp(uv, float2(pad_u, pad_u), float2(1.0f - pad_u, 1.0f - pad_u));
        p.vel = float2((rnd0.z - 0.5f) * 0.06f, (rnd0.w - 0.5f) * 0.06f);
    }

    g_pt_rw[idx] = p;
}

// Kernel 2: Particle-to-Grid (cs_mpm_p2g) — All 4 Continuum Materials (Dynamic 128..256 Grid)
// Wait-free 64-bit fixed-point atomic accumulation prevents 32-bit wraparound even when 131072+ particles stack on one cell.
void mpm_grid_add_i64(uint off_lo, uint off_hi, int val) {
    uint uval = asuint(val);
    uint old_lo = 0u;
    g_grid_rw.InterlockedAdd(off_lo, uval, old_lo);
    uint carry = ((old_lo + uval) < old_lo) ? 1u : 0u;
    uint hi_add = ((val < 0) ? 0xFFFFFFFFu : 0u) + carry;
    if (hi_add != 0u) {
        uint dummy = 0u;
        g_grid_rw.InterlockedAdd(off_hi, hi_add, dummy);
    }
}

void mpm_grid_add_u64(uint off_lo, uint off_hi, uint val) {
    uint old_lo = 0u;
    g_grid_rw.InterlockedAdd(off_lo, val, old_lo);
    if ((old_lo + val) < old_lo) {
        uint dummy = 0u;
        g_grid_rw.InterlockedAdd(off_hi, 1u, dummy);
    }
}

float mpm_i64_to_float(uint lo, uint hi) {
    bool neg = (hi & 0x80000000u) != 0u;
    uint alo = neg ? (~lo + 1u) : lo;
    uint ahi = neg ? (~hi + ((alo == 0u) ? 1u : 0u)) : hi;
    float mag = (float)ahi * 4294967296.0f + (float)alo;
    return neg ? -mag : mag;
}

void mpm_p2g_atomic_add(uint node_idx, float2 mv, float mass) {
    uint base = node_idx * 24u;
    int  ix = (int)round(clamp(mv.x, -64.0f, 64.0f) * MPM_SCALE_MV);
    int  iy = (int)round(clamp(mv.y, -64.0f, 64.0f) * MPM_SCALE_MV);
    uint im = (uint)round(clamp(mass, 0.0f, 16.0f) * MPM_SCALE_M);
    mpm_grid_add_i64(base +  0u, base +  4u, ix);
    mpm_grid_add_i64(base +  8u, base + 12u, iy);
    mpm_grid_add_u64(base + 16u, base + 20u, im);
}

[numthreads(64, 1, 1)]
void cs_mpm_p2g(uint3 dtid : SV_DispatchThreadID) {
    uint idx = dtid.x;
    if (idx >= particle_count) return;

    uint  g_res_u = max(grid_res, 64u);
    float inv_dx  = (float)g_res_u;
    float dx      = 1.0f / inv_dx;

    MpmParticle p = g_pt_rw[idx];
    if (p.mass <= 0.0f || p.color.a < -0.5f) return;

    if (!all(sv_isfinite2(p.pos)) || !all(sv_isfinite2(p.vel)) || !all(sv_isfinite4(p.F)) || !all(sv_isfinite4(p.C)) || !sv_isfinite1(p.Jp)) {
        p.pos = float2(0.5f, 0.5f);
        p.vel = float2(0.0f, 0.0f);
        p.F   = float4(1.0f, 0.0f, 0.0f, 1.0f);
        p.C   = float4(0.0f, 0.0f, 0.0f, 0.0f);
        p.Jp  = 1.0f;
    }

    float2x2 F = mpm_unpack_m2(p.F);
    float2x2 C = mpm_unpack_m2(p.C);
    float    Jp = clamp(p.Jp, 0.1f, 20.0f);
    uint     mat = min(p.mat_id, 3u);

    float E  = max(young_e, 0.5f);
    float nu = clamp(poisson_nu, 0.05f, 0.45f);
    float mu0     = E / (2.0f * (1.0f + nu));
    float lambda0 = (E * nu) / ((1.0f + nu) * (1.0f - 2.0f * nu));

    float2x2 tau = float2x2(0.0f, 0.0f, 0.0f, 0.0f);

    if (mat == 0u) {
        float trC = C[0][0] + C[1][1];
        Jp = clamp((1.0f + dt_sub * trC) * Jp, 0.65f, 1.40f);
        float sJ = sqrt(Jp);
        F = float2x2(sJ, 0.0f, 0.0f, sJ);

        float K_bulk = E * 0.85f;
        float inv_J  = 1.0f / max(Jp, 0.65f);
        float inv_J3 = inv_J * inv_J * inv_J;
        float inv_J7 = inv_J3 * inv_J3 * inv_J;
        float press  = clamp(K_bulk * (1.0f - inv_J7), -K_bulk * 2.5f, K_bulk * 2.5f);

        float eta = clamp(viscosity, 0.0f, 2.0f) * 0.08f;
        float2x2 symC = float2x2(
            2.0f * C[0][0],       C[0][1] + C[1][0],
            C[0][1] + C[1][0],    2.0f * C[1][1]
        );
        tau = float2x2(press, 0.0f, 0.0f, press) + symC * eta;
    } else if (mat == 1u) {
        float2x2 S_unused;
        float2 Rcs = mpm_polar_decomp_2x2(F, S_unused);
        float2x2 R = float2x2(Rcs.x, -Rcs.y, Rcs.y, Rcs.x);
        float J = clamp(mpm_det2(F), 0.25f, 4.0f);
        float2x2 Ft = transpose(F);
        float2x2 term_mu = mul(F - R, Ft) * (2.0f * mu0);
        float term_lam = lambda0 * (J - 1.0f) * J;
        tau = term_mu + float2x2(term_lam, 0.0f, 0.0f, term_lam);
    } else if (mat == 2u) {
        float2x2 U, V;
        float2 sig;
        mpm_svd_2x2(F, U, sig, V);

        float lo_s = max(1.0f - clamp(theta_c, 0.002f, 0.25f), 0.5f);
        float hi_s = 1.0f + clamp(theta_s, 0.002f, 0.35f);
        float2 sig_clamped = clamp(sig, float2(lo_s, lo_s), float2(hi_s, hi_s));

        float old_det = max(abs(sig.x * sig.y), 1e-4f);
        float new_det = max(abs(sig_clamped.x * sig_clamped.y), 1e-4f);
        Jp = clamp(Jp * (old_det / new_det), 0.15f, 12.0f);

        float2x2 Vt = transpose(V);
        F = mul(mul(U, float2x2(sig_clamped.x, 0.0f, 0.0f, sig_clamped.y)), Vt);

        float hard = exp(clamp(hardening * (1.0f - Jp), -2.5f, 2.5f));
        float mu  = mu0 * hard;
        float lam = lambda0 * hard;

        float2x2 R  = mul(U, Vt);
        float2x2 Ft = transpose(F);
        float Je = clamp(sig_clamped.x * sig_clamped.y, 0.25f, 4.0f);
        float2x2 term_mu = mul(F - R, Ft) * (2.0f * mu);
        float term_lam = lam * (Je - 1.0f) * Je;
        tau = term_mu + float2x2(term_lam, 0.0f, 0.0f, term_lam);
    } else {
        float2x2 U, V;
        float2 sig;
        mpm_svd_2x2(F, U, sig, V);

        float2 eps = log(max(abs(sig), float2(1e-3f, 1e-3f)));
        float  ev  = eps.x + eps.y;
        float2 eps_hat = eps - float2(0.5f * ev, 0.5f * ev);
        float  norm_hat = abs(eps.x - eps.y) * 0.70710678f;

        float s_phi = clamp(friction_sin, 0.05f, 0.90f);
        float alpha_dp = 0.81649658f * (2.0f * s_phi / max(3.0f - s_phi, 0.5f));
        float d_gamma  = norm_hat + ((lambda0 + mu0) / max(mu0, 1e-4f)) * ev * alpha_dp;

        float2 H_log = eps;
        if (ev >= 0.0f) {
            H_log = float2(0.0f, 0.0f);
        } else if (d_gamma > 0.0f && norm_hat > 1e-6f) {
            H_log = eps - (d_gamma / norm_hat) * eps_hat;
        }
        H_log = clamp(H_log, float2(-1.5f, -1.5f), float2(0.5f, 0.5f));

        float2 sig_new = exp(H_log);
        float2x2 Vt = transpose(V);
        F = mul(mul(U, float2x2(sig_new.x, 0.0f, 0.0f, sig_new.y)), Vt);

        float trH = H_log.x + H_log.y;
        float t1 = 2.0f * mu0 * H_log.x + lambda0 * trH;
        float t2 = 2.0f * mu0 * H_log.y + lambda0 * trH;
        tau = mul(mul(U, float2x2(t1, 0.0f, 0.0f, t2)), transpose(U));
    }

    p.F  = mpm_pack_m2(F);
    p.Jp = Jp;
    g_pt_rw[idx] = p;

    // Normalize rest volume V0 relative to 128^2 baseline so material pressure stays consistent across 128^2 & 256^2
    float vol_scale = (128.0f / inv_dx) * (128.0f / inv_dx);
    float stress_k  = -4.0f * dt_sub * (inv_dx * inv_dx) * vol_scale;
    float2x2 Q = tau * stress_k + C * p.mass;

    float2 gp   = clamp(p.pos, float2(3.0f * dx, 3.0f * dx), float2(1.0f - 3.0f * dx, 1.0f - 3.0f * dx)) * inv_dx;
    int2   base = int2(floor(gp - 0.5f));
    float2 fx   = gp - float2(base);

    float2 w[3];
    mpm_bspline_weights(fx, w[0], w[1], w[2]);

    [unroll]
    for (int gy = 0; gy < 3; ++gy) {
        int ny = clamp(base.y + gy, 0, (int)g_res_u - 1);
        [unroll]
        for (int gx = 0; gx < 3; ++gx) {
            int nx = clamp(base.x + gx, 0, (int)g_res_u - 1);
            float  weight = w[gx].x * w[gy].y;
            float2 dpos   = (float2((float)gx, (float)gy) - fx) * dx;
            float2 mv     = (p.mass * p.vel + mul(Q, dpos)) * weight;
            uint   nidx   = (uint)ny * g_res_u + (uint)nx;
            mpm_p2g_atomic_add(nidx, mv, weight * p.mass);
        }
    }
}

// Kernel 3: Eulerian Grid Normalization, Forces & Obstacles (cs_mpm_grid)
[numthreads(64, 1, 1)]
void cs_mpm_grid(uint3 dtid : SV_DispatchThreadID) {
    uint g_res_u = max(grid_res, 64u);
    uint nidx = dtid.x;
    if (nidx >= g_res_u * g_res_u) return;

    float dx = 1.0f / (float)g_res_u;

    uint base = nidx * 24u;
    uint4 g0 = g_grid_rw.Load4(base + 0u);
    uint2 g1 = g_grid_rw.Load2(base + 16u);
    float fx_mv = mpm_i64_to_float(g0.x, g0.y);
    float fy_mv = mpm_i64_to_float(g0.z, g0.w);
    float mass  = ((float)g1.y * 4294967296.0f + (float)g1.x) * MPM_INV_M;
    float2 vel  = float2(0.0f, 0.0f);

    if (mass > 1e-6f) {
        vel = float2(fx_mv, fy_mv) * (MPM_INV_MV / mass);

        uint gx = nidx % g_res_u;
        uint gy = nidx / g_res_u;
        float2 uv = (float2((float)gx, (float)gy) + 0.5f) * dx;

        vel += float2(gravity_x, gravity_y) * dt_sub;
        if (abs(misc_params.x) > 1e-4f) {
            float2 rel = uv - float2(0.5f, 0.5f);
            float  r2  = dot(rel, rel) + 0.04f;
            vel += float2(-rel.y, rel.x) * (misc_params.x / r2) * dt_sub;
        }

        // Optional canvas-layer alpha obstacle collision (slip/friction)
        if (col_b_obs.w > 0.5f) {
            float a_obs = au2_sanitize_hdr_color(g_src_tex.SampleLevel(g_samp_lin, uv, 0.0f)).a;
            if (a_obs > 0.5f) {
                float a_l = au2_sanitize_hdr_color(g_src_tex.SampleLevel(g_samp_lin, uv + float2(-dx, 0.0f), 0.0f)).a;
                float a_r = au2_sanitize_hdr_color(g_src_tex.SampleLevel(g_samp_lin, uv + float2( dx, 0.0f), 0.0f)).a;
                float a_u = au2_sanitize_hdr_color(g_src_tex.SampleLevel(g_samp_lin, uv + float2(0.0f, -dx), 0.0f)).a;
                float a_d = au2_sanitize_hdr_color(g_src_tex.SampleLevel(g_samp_lin, uv + float2(0.0f,  dx), 0.0f)).a;
                float2 nrm = float2(a_l - a_r, a_u - a_d);
                float nlen = length(nrm);
                if (nlen > 1e-4f) {
                    nrm /= nlen;
                    float vn = dot(vel, nrm);
                    if (vn < 0.0f) {
                        float2 vt = vel - vn * nrm;
                        float vt_len = length(vt);
                        float mu_f = clamp(misc_params.z, 0.0f, 1.0f);
                        float scale_t = max(0.0f, 1.0f + mu_f * vn / max(vt_len, 1e-5f));
                        vel = vt * scale_t;
                    }
                } else {
                    vel *= 0.2f;
                }
            }
        }

        const uint pad = 3u;
        float wall_fric = clamp(misc_params.z, 0.0f, 1.0f);
        if (gx < pad && vel.x < 0.0f) { vel.x = 0.0f; vel.y *= (1.0f - wall_fric * 0.5f); }
        if (gx > g_res_u - 1u - pad && vel.x > 0.0f) { vel.x = 0.0f; vel.y *= (1.0f - wall_fric * 0.5f); }
        if (gy < pad && vel.y < 0.0f) { vel.y = 0.0f; vel.x *= (1.0f - wall_fric * 0.5f); }
        if (gy > g_res_u - 1u - pad && vel.y > 0.0f) { vel.y = 0.0f; vel.x *= (1.0f - wall_fric * 0.5f); }

        float max_v = 0.45f * dx / max(dt_sub, 1e-5f);
        float spd2  = dot(vel, vel);
        if (spd2 > max_v * max_v) {
            vel *= max_v * rsqrt(spd2);
        }
    }

    g_gvel_rw[nidx] = sv_isfinite2(vel) ? vel : float2(0.0f, 0.0f);
}

// Kernel 4: Grid-to-Particle Advection & Deformation Update (cs_mpm_g2p)
[numthreads(64, 1, 1)]
void cs_mpm_g2p(uint3 dtid : SV_DispatchThreadID) {
    uint idx = dtid.x;
    if (idx >= particle_count) return;

    uint  g_res_u = max(grid_res, 64u);
    float inv_dx  = (float)g_res_u;
    float dx      = 1.0f / inv_dx;

    MpmParticle p = g_pt_rw[idx];
    if (p.mass <= 0.0f || p.color.a < -0.5f) {
        float2 target_r; float3 sample_rgb_r;
        if (follow_sample(idx, target_r, sample_rgb_r)) {
            p.pos   = clamp(target_r, float2(3.01f * dx, 3.01f * dx), float2(1.0f - 3.01f * dx, 1.0f - 3.01f * dx));
            p.vel   = float2(0.0f, 0.0f);
            p.F     = float4(1.0f, 0.0f, 0.0f, 1.0f);
            p.C     = float4(0.0f, 0.0f, 0.0f, 0.0f);
            p.Jp    = 1.0f;
            p.mass  = 1.0f;
            p.color = float4(sample_rgb_r, 1.0f);
            g_pt_rw[idx] = p;
        }
        return;
    }
    float2 gp   = clamp(p.pos, float2(3.0f * dx, 3.0f * dx), float2(1.0f - 3.0f * dx, 1.0f - 3.0f * dx)) * inv_dx;
    int2   base = int2(floor(gp - 0.5f));
    float2 fx   = gp - float2(base);

    float2 w[3];
    mpm_bspline_weights(fx, w[0], w[1], w[2]);

    float2   new_v = float2(0.0f, 0.0f);
    float2x2 new_C = float2x2(0.0f, 0.0f, 0.0f, 0.0f);
    float    inv_d = 4.0f * inv_dx * inv_dx;

    [unroll]
    for (int gy = 0; gy < 3; ++gy) {
        int ny = clamp(base.y + gy, 0, (int)g_res_u - 1);
        [unroll]
        for (int gx = 0; gx < 3; ++gx) {
            int nx = clamp(base.x + gx, 0, (int)g_res_u - 1);
            float  weight = w[gx].x * w[gy].y;
            float2 dpos   = (float2((float)gx, (float)gy) - fx) * dx;
            float2 gv     = g_gvel_rw[(uint)ny * g_res_u + (uint)nx];
            new_v += weight * gv;
            float2 wv = (weight * inv_d) * gv;
            new_C[0][0] += wv.x * dpos.x;
            new_C[0][1] += wv.x * dpos.y;
            new_C[1][0] += wv.y * dpos.x;
            new_C[1][1] += wv.y * dpos.y;
        }
    }

    float2 target; float3 sample_rgb;
    if (follow_sample(idx,target,sample_rgb)) {
        // Implicit critically damped spring with bounded displacement per substep.
        float omega=source_follow*38.0;
        float k=1.0+dt_sub*omega;
        new_v=(new_v+dt_sub*omega*omega*(target-p.pos))/(k*k);
        new_v*=min(1.0,0.45*dx/max(dt_sub*length(new_v),1e-7));
    }
    float2 new_pos = p.pos + dt_sub * new_v;
    new_pos = clamp(new_pos, float2(3.01f * dx, 3.01f * dx), float2(1.0f - 3.01f * dx, 1.0f - 3.01f * dx));

    float2x2 F_old = mpm_unpack_m2(p.F);
    float2x2 I_dtC = float2x2(
        1.0f + dt_sub * new_C[0][0],        dt_sub * new_C[0][1],
               dt_sub * new_C[1][0], 1.0f + dt_sub * new_C[1][1]
    );
    float2x2 F_new = mul(I_dtC, F_old);

    float det_f = mpm_det2(F_new);
    if (!sv_isfinite1(det_f) || det_f < 0.1f || det_f > 10.0f ||
        !all(sv_isfinite4(mpm_pack_m2(F_new))) || !all(sv_isfinite4(mpm_pack_m2(new_C)))) {
        F_new = float2x2(1.0f, 0.0f, 0.0f, 1.0f);
        new_C = float2x2(0.0f, 0.0f, 0.0f, 0.0f);
    }

    p.pos = sv_isfinite2(new_pos) ? new_pos : float2(0.5f, 0.5f);
    p.vel = sv_isfinite2(new_v)   ? new_v   : float2(0.0f, 0.0f);
    p.F   = mpm_pack_m2(F_new);
    p.C   = mpm_pack_m2(new_C);
    g_pt_rw[idx] = p;
}

// Kernel 5: Continuum Particle Splat to Dynamic 256^2..512^2 Density+RGB Field (64-bit wait-free accumulation)
void mpm_splat_add_u64(uint off_lo, uint off_hi, uint val) {
    uint old_lo = 0u;
    g_splat_rw.InterlockedAdd(off_lo, val, old_lo);
    if ((old_lo + val) < old_lo) {
        uint dummy = 0u;
        g_splat_rw.InterlockedAdd(off_hi, 1u, dummy);
    }
}

[numthreads(64, 1, 1)]
void cs_mpm_splat(uint3 dtid : SV_DispatchThreadID) {
    uint idx = dtid.x;
    if (idx >= particle_count) return;

    MpmParticle p = g_pt_rw[idx];
    if (p.mass <= 0.0f || p.color.a < -0.5f || !all(sv_isfinite2(p.pos))) return;

    uint  sp_res_u = max(splat_res, 128u);
    float sp_res_f = (float)sp_res_u;

    float speed = length(p.vel);
    float foam  = saturate(speed * 1.15f);
    float3 pcol;
    if (p.color.a > 0.5f) {
        // Live image pixel-melting RGB color!
        pcol = max(p.color.rgb, 0.0f);
        if (p.mat_id == 0u) {
            pcol = lerp(pcol, pcol * 1.12f + float3(0.08f, 0.10f, 0.12f), foam * 0.20f);
        }
    } else {
        float3 col_a = max(col_a_comp.rgb, 0.0f);
        float3 col_b = max(col_b_obs.rgb,  0.0f);
        float  t_col = saturate(p.col_seed * 0.65f + foam * 0.35f);
        pcol = sv_lerp_oklab(col_a, col_b, t_col);

        if (p.mat_id == 0u) {
            pcol = lerp(pcol, float3(1.15f, 1.22f, 1.30f), foam * 0.38f);
        } else if (p.mat_id == 2u) {
            pcol = lerp(pcol, float3(1.10f, 1.14f, 1.20f), 0.35f + 0.25f * p.col_seed);
        } else if (p.mat_id == 3u) {
            pcol *= (0.78f + 0.44f * p.col_seed);
        }
    }

    float2 target; float3 sample_rgb;
    if (follow_sample(idx,target,sample_rgb)) pcol=lerp(pcol,sample_rgb,source_follow);
    else if (source_follow>=1.0) return;
    float2 sp = saturate(p.pos) * (sp_res_f - 1.0f);
    int2   ic = int2(floor(sp));
    float2 fr = sp - float2(ic);

    float rad_gain = clamp(particle_radius, 0.35f, 3.0f) * (sp_res_f / 256.0f);
    int   krad     = (sp_res_u >= 512u) ? 2 : 1;
    float fall_k   = (sp_res_u >= 512u) ? 0.55f : 0.85f;

    [unroll]
    for (int dy = -2; dy <= 2; ++dy) {
        if (abs(dy) > krad) continue;
        int sy = ic.y + dy;
        if (sy < 0 || sy >= (int)sp_res_u) continue;
        float wy = max(1.0f - abs((float)dy - fr.y) * fall_k, 0.0f);
        [unroll]
        for (int dx = -2; dx <= 2; ++dx) {
            if (abs(dx) > krad) continue;
            int sx = ic.x + dx;
            if (sx < 0 || sx >= (int)sp_res_u) continue;
            float wx = max(1.0f - abs((float)dx - fr.x) * fall_k, 0.0f);
            float w  = wx * wy * rad_gain;
            if (w <= 1e-4f) continue;

            uint off = ((uint)sy * sp_res_u + (uint)sx) * 32u;
            uint ur = (uint)round(clamp(pcol.r * w, 0.0f, 16.0f) * MPM_SPLAT_SC);
            uint ug = (uint)round(clamp(pcol.g * w, 0.0f, 16.0f) * MPM_SPLAT_SC);
            uint ub = (uint)round(clamp(pcol.b * w, 0.0f, 16.0f) * MPM_SPLAT_SC);
            uint ud = (uint)round(clamp(w,          0.0f, 16.0f) * MPM_SPLAT_SC);
            mpm_splat_add_u64(off +  0u, off + 16u, ur);
            mpm_splat_add_u64(off +  4u, off + 20u, ug);
            mpm_splat_add_u64(off +  8u, off + 24u, ub);
            mpm_splat_add_u64(off + 12u, off + 28u, ud);
        }
    }
}

// Kernel 6: Shaded HDR Continuum Surface Resolve (cs_mpm_resolve)
ByteAddressBuffer   g_splat_ro : register(t3);
RWTexture2D<float4> g_dst_tex  : register(u4);

float4 mpm_load_splat(int2 c, uint sp_res_u) {
    c = clamp(c, int2(0, 0), int2((int)sp_res_u - 1, (int)sp_res_u - 1));
    uint off = ((uint)c.y * sp_res_u + (uint)c.x) * 32u;
    uint4 lo = g_splat_ro.Load4(off);
    uint4 hi = g_splat_ro.Load4(off + 16u);
    return (float4(hi) * 4294967296.0f + float4(lo)) * MPM_INV_SPLAT;
}

float4 mpm_sample_splat_bilerp(float2 uv, uint sp_res_u) {
    float  sp_res_f = (float)sp_res_u;
    float2 p  = saturate(uv) * (sp_res_f - 1.0f);
    int2   i0 = int2(floor(p));
    float2 f  = p - float2(i0);
    float4 c00 = mpm_load_splat(i0, sp_res_u);
    float4 c10 = mpm_load_splat(i0 + int2(1, 0), sp_res_u);
    float4 c01 = mpm_load_splat(i0 + int2(0, 1), sp_res_u);
    float4 c11 = mpm_load_splat(i0 + int2(1, 1), sp_res_u);
    return lerp(lerp(c00, c10, f.x), lerp(c01, c11, f.x), f.y);
}

[numthreads(8, 8, 1)]
void cs_mpm_resolve(uint3 dtid : SV_DispatchThreadID) {
    if (dtid.x >= width || dtid.y >= height) return;

    uint  sp_res_u = max(splat_res, 128u);
    float sp_res_f = (float)sp_res_u;

    float2 uv = (float2(dtid.xy) + 0.5f) / max(float2((float)width, (float)height), float2(1.0f, 1.0f));
    float4 field = mpm_sample_splat_bilerp(uv, sp_res_u);
    float  dens  = field.w;

    float  alpha_mpm = saturate(1.0f - exp(-dens * 1.45f));
    float3 base_rgb  = (dens > 1e-4f) ? (field.rgb / dens) : float3(0.0f, 0.0f, 0.0f);

    float du = 1.0f / sp_res_f;
    float dL = mpm_sample_splat_bilerp(uv - float2(du, 0.0f), sp_res_u).w;
    float dR = mpm_sample_splat_bilerp(uv + float2(du, 0.0f), sp_res_u).w;
    float dU = mpm_sample_splat_bilerp(uv - float2(0.0f, du), sp_res_u).w;
    float dD = mpm_sample_splat_bilerp(uv + float2(0.0f, du), sp_res_u).w;
    float3 N = normalize(float3((dL - dR) * 1.35f, (dU - dD) * 1.35f, 1.0f));
    float3 V = float3(0.0f, 0.0f, 1.0f);
    float3 L = normalize(float3(-0.45f, -0.60f, 0.66f));

    uint  mat = min(material_id, 3u);
    float rough = (mat == 0u) ? 0.14f : ((mat == 1u) ? 0.24f : ((mat == 2u) ? 0.62f : 0.78f));
    float3 F0   = (mat == 0u) ? float3(0.04f, 0.04f, 0.04f) : float3(0.03f, 0.03f, 0.03f);
    float NdotV = max(dot(N, V), 1e-4f);

    float3 ibl_spec, ibl_diff, direct_ms;
    au2_multiscatter_ibl(F0, base_rgb, rough, NdotV,
                         float3(0.65f, 0.75f, 0.90f), float3(0.50f, 0.54f, 0.62f),
                         ibl_spec, ibl_diff, direct_ms);
    float3 direct = au2_eval_ms_ggx_direct(N, V, L, base_rgb, F0, rough, direct_ms) * (2.6f * AU2F_PI);
    float3 shaded = (ibl_diff + ibl_spec + direct) * clamp(hdr_intensity, 0.05f, 16.0f);
    float3 mpm_premul = shaded * alpha_mpm;

    float3 out_rgb = mpm_premul;
    float  out_a   = alpha_mpm;
    if (col_a_comp.w > 0.5f) {
        float4 src = au2_sanitize_hdr_color(g_src_tex.Load(int3(dtid.xy, 0)));
        out_rgb = mpm_premul + src.rgb * (1.0f - alpha_mpm);
        out_a   = saturate(alpha_mpm + src.a * (1.0f - alpha_mpm));
    }

    out_rgb = sv_agx_tonemap_premul(out_rgb, out_a, tonemap_mode);
    g_dst_tex[dtid.xy] = au2_sanitize_hdr_color(float4(out_rgb, out_a));
}
