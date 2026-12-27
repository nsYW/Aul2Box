// CompKit.aux2 - True Bidirectional Optical-Flow Frame Synthesis (Twixtor-Grade Retime) & Datamosh (cs_5_0)
// Mode 0: Symmetric bidirectional optical-flow warping with 2-step midpoint flow refinement +
//         occlusion-aware forward/backward consistency weights (vis0 / vis1)
// Mode 1: Macroblock velocity-advection Datamosh accumulator

#include "compkit_common.hlsli"

cbuffer CBFlowRetimeMosh : register(b0) {
    uint  g_width;
    uint  g_height;
    uint  g_mode;
    float g_blend_t;
    float g_advect_scale;
    float g_refresh_rate;
    float g_block_size;
    float g_motion_thresh;
    uint  g_has_prev;
    uint  g_has_bidir;
    float g_pad1;
    float g_pad2;
};

Texture2D<float4>   g_curr_color : register(t0);
Texture2D<float4>   g_prev_color : register(t1);
Texture2D<float2>   g_flow_1to0  : register(t2); // curr -> prev: prev(p - v_1to0) ~= curr(p)
Texture2D<float>    g_conf_1to0  : register(t3);
Texture2D<float2>   g_flow_0to1  : register(t4); // prev -> curr: curr(p - v_0to1) ~= prev(p)
Texture2D<float>    g_conf_0to1  : register(t5);
SamplerState        g_samp_lin   : register(s0);

RWTexture2D<float4> g_dst_color  : register(u0);

float in_bounds_mask(float2 uv) {
    return step(0.0, uv.x) * step(uv.x, 1.0) * step(0.0, uv.y) * step(uv.y, 1.0);
}

// Match sparse luma patches once per macroblock. P-frame vectors deliberately
// remain integer-valued and independent across block boundaries.
float block_luma(float4 c) {
    return dot(au2_sanitize_hdr_color(c).rgb, float3(.2126,.7152,.0722));
}
float hash_block(uint2 p, uint epoch) {
    uint x = p.x*0x8da6b343u ^ p.y*0xd8163841u ^ epoch*0xcb1ab31fu;
    x ^= x>>16; x *= 0x7feb352du; x ^= x>>15; x *= 0x846ca68bu;
    return float(x ^ (x>>16)) * (1.0/4294967296.0);
}
float2 match_block(uint2 tile, int size) {
    int2 high = int2(g_width,g_height)-1;
    float src[16];
    int2 pts[16];
    [unroll] for(int i=0;i<16;++i) {
        pts[i]=min(high,int2(tile)*size+(((int2(i&3,i>>2)*2+1)*size)>>3));
        src[i]=block_luma(g_curr_color.Load(int3(pts[i],0)));
    }
    int2 best=0;
    float cost=1e10;
    float zero=0;
    [loop] for(int stepPx=16;stepPx>=1;stepPx>>=1) {
        int2 center=best;
        [loop] for(uint k=0;k<9u;++k) {
            if(k==4 && stepPx<16) continue;
            int2 v=center+(int2(k%3u,k/3u)-1)*stepPx;
            float sad=.002*dot(float2(v),float2(v))/(1+length(float2(v)));
            [unroll] for(int j=0;j<16;++j)
                sad+=abs(src[j]-block_luma(g_prev_color.Load(int3(clamp(pts[j]+v,0,high),0))));
            if(k==4) zero=sad;
            if(sad<cost) {best=v;cost=sad;}
        }
        if(zero<.002) break;
    }
    float2 v=float2(best);
    // A scene cut has no reliable predictor. Reuse coarse, misaddressed blocks.
    if(cost>1.5 && zero-cost<.55*zero) {
        uint t=uint(g_pad1)/3;
        v=round(float2(hash_block(tile,t),hash_block(tile.yx+17,t)) * 4-2)*size;
    }
    return length(v)<g_motion_thresh ? float2(0,0) : v;
}

[numthreads(16, 16, 1)]
void cs_flow_retime_mosh(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_width || gid.y >= g_height) return;

    if (g_mode==3u) {
        uint block=max(8u,uint(g_block_size));
        if(all(gid.xy*block<uint2(g_width,g_height)))
            g_dst_color[gid.xy]=float4(match_block(gid.xy,int(block)),0,1);
        return;
    }
    int cx = (int)gid.x;
    int cy = (int)gid.y;
    float4 c_curr = au2_sanitize_hdr_color(g_curr_color.Load(int3(cx, cy, 0)));

    if (g_has_prev == 0u) {
        g_dst_color[gid.xy] = c_curr;
        return;
    }

    float2 dims    = max(float2((float)g_width, (float)g_height), float2(1.0, 1.0));
    float2 inv_dim = 1.0 / dims;
    float2 p_c     = float2(gid.xy) + 0.5;

    if (g_mode == 0u) {
        float t = saturate(g_blend_t);
        if (t <= 0.001) {
            g_dst_color[gid.xy] = au2_sanitize_hdr_color(g_prev_color.Load(int3(cx, cy, 0)));
            return;
        }
        if (t >= 0.999) {
            g_dst_color[gid.xy] = c_curr;
            return;
        }

        // Forward velocity convention (displacement from prev t=0 to curr t=1):
        //   v_from1 = +flow_1to0(q1)
        //   v_from0 = -flow_0to1(q0)
        float2 v1 = au2_sanitize_vec2(g_flow_1to0.Load(int3(cx, cy, 0)));
        float  cf1 = saturate(au2_sanitize_scalar(g_conf_1to0.Load(int3(cx, cy, 0))));

        if (g_has_bidir != 0u) {
            // 2-step symmetric midpoint velocity refinement along BOTH flow fields!
            float2 v0 = -au2_sanitize_vec2(g_flow_0to1.Load(int3(cx, cy, 0)));

            [unroll]
            for (uint step_i = 0u; step_i < 2u; ++step_i) {
                float2 q1_uv = saturate((p_c + (1.0 - t) * v1) * inv_dim);
                float2 q0_uv = saturate((p_c - t * v0) * inv_dim);
                v1 = au2_sanitize_vec2(g_flow_1to0.SampleLevel(g_samp_lin, q1_uv, 0.0));
                v0 = -au2_sanitize_vec2(g_flow_0to1.SampleLevel(g_samp_lin, q0_uv, 0.0));
            }

            // Candidate A (seeded from t=0 -> t): evaluate endpoints & forward-backward occlusion consistency
            float2 uv0_a = (p_c - t * v0) * inv_dim;
            float2 uv1_a = (p_c + (1.0 - t) * v0) * inv_dim;
            float2 f01_a = au2_sanitize_vec2(g_flow_0to1.SampleLevel(g_samp_lin, saturate(uv0_a), 0.0));
            float2 f10_at_a1 = au2_sanitize_vec2(g_flow_1to0.SampleLevel(g_samp_lin, saturate((p_c - t * v0 - f01_a) * inv_dim), 0.0));
            float  fb_err0 = length(f01_a + f10_at_a1);
            float  c01_a = saturate(au2_sanitize_scalar(g_conf_0to1.SampleLevel(g_samp_lin, saturate(uv0_a), 0.0)));
            float  vis0  = exp(-fb_err0 * fb_err0 * 0.28) * lerp(0.05, 1.0, in_bounds_mask(uv0_a)) * lerp(0.35, 1.0, c01_a);

            // Candidate B (seeded from t=1 -> t): evaluate endpoints & backward-forward occlusion consistency
            float2 uv0_b = (p_c - t * v1) * inv_dim;
            float2 uv1_b = (p_c + (1.0 - t) * v1) * inv_dim;
            float2 f10_b = au2_sanitize_vec2(g_flow_1to0.SampleLevel(g_samp_lin, saturate(uv1_b), 0.0));
            float2 f01_at_b0 = au2_sanitize_vec2(g_flow_0to1.SampleLevel(g_samp_lin, saturate((p_c + (1.0 - t) * v1 - f10_b) * inv_dim), 0.0));
            float  fb_err1 = length(f10_b + f01_at_b0);
            float  c10_b = saturate(au2_sanitize_scalar(g_conf_1to0.SampleLevel(g_samp_lin, saturate(uv1_b), 0.0)));
            float  vis1  = exp(-fb_err1 * fb_err1 * 0.28) * lerp(0.05, 1.0, in_bounds_mask(uv1_b)) * lerp(0.35, 1.0, c10_b);

            float4 c0_a = au2_sanitize_hdr_color(g_prev_color.SampleLevel(g_samp_lin, uv0_a, 0.0));
            float4 c1_a = au2_sanitize_hdr_color(g_curr_color.SampleLevel(g_samp_lin, uv1_a, 0.0));
            float4 c0_b = au2_sanitize_hdr_color(g_prev_color.SampleLevel(g_samp_lin, uv0_b, 0.0));
            float4 c1_b = au2_sanitize_hdr_color(g_curr_color.SampleLevel(g_samp_lin, uv1_b, 0.0));

            // Photometric verification across both symmetric warp candidates
            float photo_a = abs(au2_luma(c0_a.rgb) - au2_luma(c1_a.rgb));
            float photo_b = abs(au2_luma(c0_b.rgb) - au2_luma(c1_b.rgb));

            float score_a = vis0 * exp(-photo_a * 4.5);
            float score_b = vis1 * exp(-photo_b * 4.5);
            float agree   = exp(-dot(v0 - v1, v0 - v1) * 0.25);

            // When both forward & backward fields agree, blend symmetrically;
            // at disocclusion/occlusion edges where only one frame sees the surface, trust the unoccluded frame!
            float4 c0_pick = lerp((score_a >= score_b) ? c0_a : c0_b, lerp(c0_a, c0_b, 0.5), agree);
            float4 c1_pick = lerp((score_b >= score_a) ? c1_b : c1_a, lerp(c1_a, c1_b, 0.5), agree);

            float occ_bias0 = 1.0 + 4.0 * saturate(vis0 - vis1);
            float occ_bias1 = 1.0 + 4.0 * saturate(vis1 - vis0);
            float w0 = (1.0 - t) * (vis0 + 0.03) * occ_bias0;
            float w1 = t         * (vis1 + 0.03) * occ_bias1;

            float4 synth = (w0 + w1 > 1e-5) ? ((c0_pick * w0 + c1_pick * w1) / (w0 + w1)) : lerp(c0_pick, c1_pick, t);

            // Only fall back gently toward dissolve if BOTH directions fail completely (scene cut)
            float best_vis = max(vis0, vis1);
            float4 c_prev_raw = au2_sanitize_hdr_color(g_prev_color.Load(int3(cx, cy, 0)));
            float4 dissolve   = lerp(c_prev_raw, c_curr, t);
            float4 out_c      = lerp(dissolve, synth, saturate(best_vis * 2.2 + 0.20));
            g_dst_color[gid.xy] = au2_sanitize_hdr_color(out_c);
            return;
        }

        // Single-flow fallback path
        float2 uv0  = (p_c - t * v1) * inv_dim;
        float2 uv1  = (p_c + (1.0 - t) * v1) * inv_dim;
        float4 c0   = au2_sanitize_hdr_color(g_prev_color.SampleLevel(g_samp_lin, uv0, 0.0));
        float4 c1   = au2_sanitize_hdr_color(g_curr_color.SampleLevel(g_samp_lin, uv1, 0.0));
        float  w0   = (1.0 - t) * lerp(0.05, 1.0, in_bounds_mask(uv0));
        float  w1   = t         * lerp(0.05, 1.0, in_bounds_mask(uv1));
        float4 flow_interp = (w0 + w1 > 1e-5) ? ((c0 * w0 + c1 * w1) / (w0 + w1)) : lerp(c0, c1, t);
        float4 c_prev_raw  = au2_sanitize_hdr_color(g_prev_color.Load(int3(cx, cy, 0)));
        float4 out_c = lerp(lerp(c_prev_raw, c_curr, t), flow_interp, saturate(cf1 * 1.35 + 0.15));
        g_dst_color[gid.xy] = au2_sanitize_hdr_color(out_c);
        return;
    }

    if (g_mode==2u) {
        uint size=max(8u,uint(g_block_size));
        uint2 tile=gid.xy/size;
        uint epoch=uint(g_pad1)/3;
        float gate=hash_block(tile,epoch);
        float2 mv=g_flow_1to0.Load(int3(tile,0));
        float strength=g_advect_scale;
        if (gate<.14) mv=0;
        else if (gate>.74) {
            int dx=(hash_block(uint2(0,tile.y),epoch)<.5 ? -1 : 1)*int(size);
            mv.x+=dx*saturate(length(mv)*.5);
        }
        int2 src=clamp(int2(gid.xy)+int2(round(mv*strength)),0,int2(g_width,g_height)-1);
        float4 pred=au2_sanitize_hdr_color(g_prev_color.Load(int3(src,0)));
        float refresh=saturate(g_refresh_rate);
        bool intra=hash_block(tile+197,uint(g_pad1))<refresh;
        g_dst_color[gid.xy]=(intra || refresh>=1) ? c_curr : pred;
        return;
    }

    // Mode 1: Datamosh Macroblock Velocity Advection
    uint blk = (uint)clamp(round(g_block_size), 1.0, 64.0);
    int  fx  = cx;
    int  fy  = cy;
    if (blk > 1u) {
        uint bx = (gid.x / blk) * blk + (blk >> 1u);
        uint by = (gid.y / blk) * blk + (blk >> 1u);
        fx = min((int)bx, max((int)g_width  - 1, 0));
        fy = min((int)by, max((int)g_height - 1, 0));
    }

    float2 v_mosh = au2_sanitize_vec2(g_flow_1to0.Load(int3(fx, fy, 0)));
    float  v_mag  = length(v_mosh);
    if (v_mag < g_motion_thresh) {
        v_mosh = float2(0.0, 0.0);
    }

    float2 adv_uv = (p_c - v_mosh * g_advect_scale) * inv_dim;
    float4 c_adv  = au2_sanitize_hdr_color(g_prev_color.SampleLevel(g_samp_lin, adv_uv, 0.0));

    float refresh = saturate(g_refresh_rate);
    float4 out_m  = lerp(c_adv, c_curr, refresh);
    g_dst_color[gid.xy] = au2_sanitize_hdr_color(out_m);
}
