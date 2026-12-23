// CompKit.aux2 - SmartVector Optical-Flow Surface UV Advection (cs_5_0)
// Features:
//  - Bidirectional Forward-Backward Occlusion Mask (Sundaram / Brox 2010)
//  - Exact 5-Tap Catmull-Rom Bicubic Advection on R32G32_FLOAT reference UV map
//  - UV Jacobian Fold Guard (det(J) < 0.15 || det(J) > 6.0) + Edge-Preserving Bilateral UV Healing
//  - Outputs: 0 = Warped Ref Composite, 1 = Raw STMap UV (R32G32 + Conf), 2 = Occlusion/Confidence Mask

#include "compkit_common.hlsli"

cbuffer CBSmartVector : register(b0) {
    uint  g_width;
    uint  g_height;
    uint  g_output_mode;     // 0=WarpedRefComposite, 1=STMapUV, 2=ConfidenceMask
    uint  g_use_lighting;    // 0/1 intrinsic shading ratio transfer
    float g_inv_occ_sigma2;
    float g_blend;
    float g_bilateral_sigma;
    float g_uv_decay;
};

Texture2D<float4>   g_curr_color : register(t0);
Texture2D<float2>   g_flow_fwd   : register(t1);
Texture2D<float2>   g_flow_bwd   : register(t2);
Texture2D<float2>   g_uv_prev    : register(t3);
Texture2D<float>    g_conf_prev  : register(t4);
Texture2D<float4>   g_ref_color  : register(t5);
SamplerState        g_samp_lin   : register(s0);

RWTexture2D<float2> g_uv_out     : register(u0);
RWTexture2D<float>  g_conf_out   : register(u1);
RWTexture2D<float4> g_color_out  : register(u2);

float2 sample_catmull_rom_5tap(Texture2D<float2> tex, SamplerState smp, float2 uv, float2 tex_size, float2 inv_size) {
    float2 pos = uv * tex_size;
    float2 tc1 = floor(pos - 0.5f) + 0.5f;
    float2 f   = pos - tc1;
    float2 f2  = f * f;
    float2 f3  = f2 * f;

    float2 w0  = f2 - 0.5f * (f3 + f);
    float2 w1  = 1.5f * f3 - 2.5f * f2 + 1.0f;
    float2 w3  = 0.5f * (f3 - f2);
    float2 w2  = 1.0f - w0 - w1 - w3;

    float2 w12  = w1 + w2;
    float2 tc0  = (tc1 - 1.0f) * inv_size;
    float2 tc3  = (tc1 + 2.0f) * inv_size;
    float2 tc12 = (tc1 + w2 / max(w12, float2(1e-5f, 1e-5f))) * inv_size;

    float2 res =
        tex.SampleLevel(smp, float2(tc12.x, tc0.y ), 0.0f) * (w12.x * w0.y ) +
        tex.SampleLevel(smp, float2(tc0.x,  tc12.y), 0.0f) * (w0.x  * w12.y) +
        tex.SampleLevel(smp, float2(tc12.x, tc12.y), 0.0f) * (w12.x * w12.y) +
        tex.SampleLevel(smp, float2(tc3.x,  tc12.y), 0.0f) * (w3.x  * w12.y) +
        tex.SampleLevel(smp, float2(tc12.x, tc3.y ), 0.0f) * (w12.x * w3.y );
    float wsum = w12.x * w0.y + w0.x * w12.y + w12.x * w12.y + w3.x * w12.y + w12.x * w3.y;
    return res / max(wsum, 1e-5f);
}

[numthreads(16, 16, 1)]
void cs_smartvector_init(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_width || gid.y >= g_height) return;
    float2 dims = max(float2((float)g_width, (float)g_height), float2(1.0f, 1.0f));
    float2 uv   = (float2(gid.xy) + 0.5f) / dims;
    g_uv_out[gid.xy]   = uv;
    g_conf_out[gid.xy] = 1.0f;
}

[numthreads(16, 16, 1)]
void cs_smartvector_advect(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_width || gid.y >= g_height) return;

    float2 dims     = max(float2((float)g_width, (float)g_height), float2(1.0f, 1.0f));
    float2 inv_dims = 1.0f / dims;
    float2 p        = float2(gid.xy) + 0.5f;

    float2 v_fwd      = au2_sanitize_vec2(g_flow_fwd.Load(int3(gid.xy, 0)));
    float2 p_prev     = p - v_fwd;
    float2 uv_prev_px = p_prev * inv_dims;

    float2 v_bwd  = au2_sanitize_vec2(g_flow_bwd.SampleLevel(g_samp_lin, saturate(uv_prev_px), 0.0f));
    float2 fb_err = v_fwd + v_bwd;
    float  err2   = dot(fb_err, fb_err);
    float  tau    = 0.01f * (dot(v_fwd, v_fwd) + dot(v_bwd, v_bwd)) + 0.5f;
    float  occ    = exp(-max(err2 - tau, 0.0f) * max(g_inv_occ_sigma2, 0.01f));

    float  in_b   = step(0.0f, p_prev.x) * step(p_prev.x, dims.x) * step(0.0f, p_prev.y) * step(p_prev.y, dims.y);
    float2 uv_adv = au2_sanitize_vec2(sample_catmull_rom_5tap(g_uv_prev, g_samp_lin, saturate(uv_prev_px), dims, inv_dims));
    float  c_prev = saturate(au2_sanitize_scalar(g_conf_prev.SampleLevel(g_samp_lin, saturate(uv_prev_px), 0.0f)));

    // Keep fallback identity UV if pixel left frame completely
    float2 uv_final   = (in_b > 0.5f) ? saturate(uv_adv) : (p * inv_dims);
    float  conf_final = saturate(c_prev * lerp(0.25f, 1.0f, occ) * in_b * clamp(g_uv_decay, 0.5f, 1.0f));

    g_uv_out[gid.xy]   = uv_final;
    g_conf_out[gid.xy] = conf_final;
}

[numthreads(16, 16, 1)]
void cs_smartvector_resolve(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_width || gid.y >= g_height) return;

    int2 dims_i = int2((int)g_width, (int)g_height);
    int2 c      = int2(gid.xy);
    int2 cL     = int2(max(c.x - 1, 0), c.y);
    int2 cR     = int2(min(c.x + 1, dims_i.x - 1), c.y);
    int2 cU     = int2(c.x, max(c.y - 1, 0));
    int2 cD     = int2(c.x, min(c.y + 1, dims_i.y - 1));

    float2 dims = max(float2((float)g_width, (float)g_height), float2(1.0f, 1.0f));
    float2 uv_c = au2_sanitize_vec2(g_uv_prev.Load(int3(c, 0)));
    float2 uv_l = au2_sanitize_vec2(g_uv_prev.Load(int3(cL, 0)));
    float2 uv_r = au2_sanitize_vec2(g_uv_prev.Load(int3(cR, 0)));
    float2 uv_u = au2_sanitize_vec2(g_uv_prev.Load(int3(cU, 0)));
    float2 uv_d = au2_sanitize_vec2(g_uv_prev.Load(int3(cD, 0)));

    float  conf = saturate(au2_sanitize_scalar(g_conf_prev.Load(int3(c, 0))));

    // Local UV Jacobian det(J) fold guard
    float2 dudx = (uv_r - uv_l) * (0.5f * dims);
    float2 dudy = (uv_d - uv_u) * (0.5f * dims);
    float  detJ = dudx.x * dudy.y - dudy.x * dudx.y;

    bool folded = (!au2_isfinite1(detJ) || detJ < 0.15f || detJ > 6.0f);
    if (folded) {
        conf *= 0.5f;
    }

    // Confidence-weighted edge-preserving 3x3 bilateral UV healing near folded/low-conf regions
    float4 curr_px = au2_sanitize_hdr_color(g_curr_color.Load(int3(c, 0)));
    float  luma_c  = au2_luma(curr_px.rgb);
    float  inv_sig = 1.0f / max(2.0f * g_bilateral_sigma * g_bilateral_sigma, 1e-4f);

    float2 uv_heal = uv_c;
    if (folded || conf < 0.75f) {
        float2 uv_acc = uv_c * max(conf, 0.05f);
        float  w_acc  = max(conf, 0.05f);
        [unroll]
        for (int dy = -1; dy <= 1; ++dy) {
            int sy = clamp(c.y + dy, 0, dims_i.y - 1);
            [unroll]
            for (int dx = -1; dx <= 1; ++dx) {
                if (dx == 0 && dy == 0) continue;
                int sx = clamp(c.x + dx, 0, dims_i.x - 1);
                float  cn = saturate(au2_sanitize_scalar(g_conf_prev.Load(int3(sx, sy, 0))));
                float  ln = au2_luma(au2_sanitize_hdr_color(g_curr_color.Load(int3(sx, sy, 0))).rgb);
                float  dl = ln - luma_c;
                float  w  = exp(-dl * dl * inv_sig) * cn;
                uv_acc += au2_sanitize_vec2(g_uv_prev.Load(int3(sx, sy, 0))) * w;
                w_acc  += w;
            }
        }
        uv_heal = saturate(uv_acc / max(w_acc, 1e-5f));
    }

    g_uv_out[gid.xy]   = uv_heal;
    g_conf_out[gid.xy] = conf;

    if (g_output_mode == 1u) {
        // STMap UV output (R=U, G=V, B=Conf, A=1)
        g_color_out[gid.xy] = au2_sanitize_hdr_color(float4(uv_heal.x, uv_heal.y, conf, 1.0f));
        return;
    }
    if (g_output_mode == 2u) {
        // Occlusion / Confidence Mask
        g_color_out[gid.xy] = au2_sanitize_hdr_color(float4(conf, conf, conf, 1.0f));
        return;
    }

    // Mode 0: Warped Reference Frame Composite with optional intrinsic shading ratio
    float4 ref_warped = au2_sanitize_hdr_color(g_ref_color.SampleLevel(g_samp_lin, uv_heal, 0.0f));
    if (g_use_lighting != 0u) {
        float l_ref = max(au2_luma(ref_warped.rgb), 0.05f);
        float l_cur = max(luma_c, 0.02f);
        float ratio = clamp(l_cur / l_ref, 0.45f, 2.2f);
        ref_warped.rgb *= ratio;
    }

    float w_blend = saturate(g_blend) * smoothstep(0.15f, 0.65f, conf);
    float4 out_c  = lerp(curr_px, ref_warped, w_blend);
    g_color_out[gid.xy] = au2_sanitize_hdr_color(out_c);
}
