// GfxCore.aux2 - 2D Navier-Stokes Vorticity Confinement, Divergence, Jacobi Poisson & Projection
#include "gfxcore_common.hlsli"

cbuffer CBFluidProj : register(b0) {
    uint  g_width;
    uint  g_height;
    uint  g_pass_mode;
    uint  g_use_obstacle;

    float g_dt;
    float g_vorticity;
    float g_viscosity;
    uint g_paired;
};

Texture2D<float4>   g_tex0       : register(t0);
Texture2D<float4>   g_tex1       : register(t1);
Texture2D<float>    g_sdf_obs    : register(t2); // Optional JFA SDF obstacle
SamplerState        g_samp_clamp : register(s0);
RWTexture2D<float4> g_out        : register(u0);

float4 load_c(Texture2D<float4> tex, int2 p, int2 max_xy) {
    return au2_sanitize_hdr(tex.Load(int3(clamp(p, int2(0, 0), max_xy), 0)));
}

bool fluid_cell(int2 q, int2 hi) {
    if (any(q < 0) || any(q > hi)) return false;
    if (!g_use_obstacle) return true;
    return g_sdf_obs.SampleLevel(g_samp_clamp, (float2(q)+0.5)/float2(hi+1), 0.0) >= -0.5;
}

[numthreads(8, 8, 1)]
void csmain(uint3 tid : SV_DispatchThreadID) {
    if (tid.x >= g_width || tid.y >= g_height) {
        return;
    }

    int2 p = int2(tid.xy);
    int2 max_xy = int2((int)g_width - 1, (int)g_height - 1);
    float2 uv = (float2(tid.xy) + 0.5) / float2(float(max(g_width, 1u)), float(max(g_height, 1u)));

    bool is_solid = false;
    if (g_use_obstacle != 0u) {
        is_solid = (g_sdf_obs.SampleLevel(g_samp_clamp, uv, 0.0) < -0.5);
    }

    if (g_pass_mode == 0u) {
        float vl = load_c(g_tex0, p + int2(-1,  0), max_xy).y;
        float vr = load_c(g_tex0, p + int2( 1,  0), max_xy).y;
        float vb = load_c(g_tex0, p + int2( 0, -1), max_xy).x;
        float vt = load_c(g_tex0, p + int2( 0,  1), max_xy).x;
        float curl = 0.5 * ((vr - vl) - (vt - vb));
        g_out[tid.xy] = au2_sanitize_hdr(float4(curl, 0.0, 0.0, 0.0));
        return;
    }

    if (g_pass_mode == 1u) {
        float2 vel = load_c(g_tex0, p, max_xy).xy;
        if (is_solid) {
            g_out[tid.xy] = float4(0.0, 0.0, 0.0, 0.0);
            return;
        }
        float cl = abs(load_c(g_tex1, p + int2(-1,  0), max_xy).x);
        float cr = abs(load_c(g_tex1, p + int2( 1,  0), max_xy).x);
        float cb = abs(load_c(g_tex1, p + int2( 0, -1), max_xy).x);
        float ct = abs(load_c(g_tex1, p + int2( 0,  1), max_xy).x);
        float cc = load_c(g_tex1, p, max_xy).x;

        float2 grad = 0.5 * float2(cr - cl, ct - cb);
        float gl = length(grad) + 1e-5;
        float2 N = grad / gl;
        float2 f_vort = float2(N.y, -N.x) * (cc * g_vorticity);

        float2 v_avg = 0.25 * (
            load_c(g_tex0, p + int2(-1,  0), max_xy).xy +
            load_c(g_tex0, p + int2( 1,  0), max_xy).xy +
            load_c(g_tex0, p + int2( 0, -1), max_xy).xy +
            load_c(g_tex0, p + int2( 0,  1), max_xy).xy
        );
        float visc_blend = saturate(g_viscosity * g_dt * 10.0);
        vel = lerp(vel, v_avg, visc_blend) + f_vort * g_dt;
        vel = clamp(vel, -2000.0, 2000.0);
        g_out[tid.xy] = au2_sanitize_hdr(float4(vel, 0.0, 0.0));
        return;
    }

    // Face fluxes point right/up. Backward divergence times forward gradient
    // gives precisely the pressure stencil, including closed solid faces.
    if (g_paired && g_pass_mode == 5u) {
        // Restrict r = b - Laplacian(p). Averaging a 2x2 cell and multiplying
        // by the squared grid spacing (2h)^2 leaves the sum of residuals.
        int2 hi = 2*max_xy + 1;
        float residual = 0;
        [unroll] for (int y=0; y<2; ++y) {
            [unroll] for (int x=0; x<2; ++x) {
                int2 q = 2*p + int2(x,y);
                float c = load_c(g_tex0,q,hi).x;
                // Fluxes through the four interior faces cancel in the sum.
                residual += load_c(g_tex1,q,hi).x
                          + (c-load_c(g_tex0,q+int2(2*x-1,0),hi).x)
                          + (c-load_c(g_tex0,q+int2(0,2*y-1),hi).x);
            }
        }
        g_out[tid.xy] = au2_sanitize_hdr(float4(residual,0,0,0));
        return;
    }
    if (g_paired && g_pass_mode == 6u) {
        float correction = g_tex1.SampleLevel(g_samp_clamp,uv,0).x;
        g_out[tid.xy] = au2_sanitize_hdr(float4(load_c(g_tex0,p,max_xy).x+correction,0,0,0));
        return;
    }
    if (g_paired && g_pass_mode >= 2u) {
        if (is_solid) { g_out[tid.xy] = 0; return; }
        int2 l = p-int2(1,0), r = p+int2(1,0), b = p-int2(0,1), t = p+int2(0,1);
        float4 openFace = float4(fluid_cell(l,max_xy), fluid_cell(r,max_xy),
                                 fluid_cell(b,max_xy), fluid_cell(t,max_xy));
        float2 c = load_c(g_tex0,p,max_xy).xy;
        float4 result = 0;
        if (g_pass_mode == 2u) {
            result.x = dot(openFace, float4(-load_c(g_tex0,l,max_xy).x, c.x,
                                            -load_c(g_tex0,b,max_xy).y, c.y));
        } else if (g_pass_mode == 3u) {
            float4 neighbor = float4(load_c(g_tex0,l,max_xy).x, load_c(g_tex0,r,max_xy).x,
                                     load_c(g_tex0,b,max_xy).x, load_c(g_tex0,t,max_xy).x);
            float count = dot(openFace, float4(1,1,1,1));
            float rhs = dot(openFace, neighbor) - load_c(g_tex1,p,max_xy).x;
            // Weighted Jacobi damps the alternating pressure mode.
            result.x = count > 0 ? lerp(c.x, rhs / max(1.0, count), 2.0/3.0) : 0;
        } else {
            float2 grad = float2(load_c(g_tex1,r,max_xy).x, load_c(g_tex1,t,max_xy).x)
                        - load_c(g_tex1,p,max_xy).x;
            result.xy = (c-grad) * openFace.yw;
        }
        g_out[tid.xy] = au2_sanitize_hdr(result);
        return;
    }

    if (g_pass_mode == 2u) {
        if (is_solid) {
            g_out[tid.xy] = float4(0.0, 0.0, 0.0, 0.0);
            return;
        }
        float vl = load_c(g_tex0, p + int2(-1,  0), max_xy).x;
        float vr = load_c(g_tex0, p + int2( 1,  0), max_xy).x;
        float vb = load_c(g_tex0, p + int2( 0, -1), max_xy).y;
        float vt = load_c(g_tex0, p + int2( 0,  1), max_xy).y;
        float div = 0.5 * ((vr - vl) + (vt - vb));
        g_out[tid.xy] = au2_sanitize_hdr(float4(div, 0.0, 0.0, 0.0));
        return;
    }

    if (g_pass_mode == 3u) {
        // Jacobi Pressure Poisson Iteration: p' = 0.25 * (pl + pr + pb + pt - div)
        float pl = load_c(g_tex0, p + int2(-1,  0), max_xy).x;
        float pr = load_c(g_tex0, p + int2( 1,  0), max_xy).x;
        float pb = load_c(g_tex0, p + int2( 0, -1), max_xy).x;
        float pt = load_c(g_tex0, p + int2( 0,  1), max_xy).x;
        float div = load_c(g_tex1, p, max_xy).x;
        float p_new = 0.25 * (pl + pr + pb + pt - div);
        g_out[tid.xy] = au2_sanitize_hdr(float4(p_new, 0.0, 0.0, 0.0));
        return;
    }

    if (is_solid) {
        g_out[tid.xy] = float4(0.0, 0.0, 0.0, 0.0);
        return;
    }
    float2 vel = load_c(g_tex0, p, max_xy).xy;
    float pl = load_c(g_tex1, p + int2(-1,  0), max_xy).x;
    float pr = load_c(g_tex1, p + int2( 1,  0), max_xy).x;
    float pb = load_c(g_tex1, p + int2( 0, -1), max_xy).x;
    float pt = load_c(g_tex1, p + int2( 0,  1), max_xy).x;
    vel -= 0.5 * float2(pr - pl, pt - pb);
    if (tid.x == 0u || tid.x + 1u == g_width)  vel.x = 0.0;
    if (tid.y == 0u || tid.y + 1u == g_height) vel.y = 0.0;
    vel = clamp(vel, -2000.0, 2000.0);
    g_out[tid.xy] = au2_sanitize_hdr(float4(vel, 0.0, 0.0));
}
