// CompKit.aux2 - True Bidirectional Optical-Flow Frame Synthesis (Twixtor-Grade Retime) & Datamosh (cs_5_0)
// Mode 0: Symmetric bidirectional optical-flow warping with 2-step midpoint flow refinement +
//         occlusion-aware forward/backward consistency weights (vis0 / vis1)
// Mode 1: Continuous motion feedback. Mode 2: block tear. Internal mode 3: block search.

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
    int g_profile;
    float2 g_pan, g_center;
    float2 g_basis;
    float g_mix, g_amplitude;
    float g_phase, g_cycles, g_zoom, g_seed;
    uint g_slot, g_used, g_capacity, g_hold;
};

Texture2D<float4>   g_curr_color : register(t0);
Texture2D<float4>   g_prev_color : register(t1);
Texture2D<float2>   g_flow_1to0  : register(t2); // curr -> prev: prev(p - v_1to0) ~= curr(p)
Texture2D<float>    g_conf_1to0  : register(t3);
Texture2D<float2>   g_flow_0to1  : register(t4); // prev -> curr: curr(p - v_0to1) ~= prev(p)
Texture2D<float>    g_conf_0to1  : register(t5);
Texture2D<float4>   g_aux        : register(t6); // Original predecessor (flow) or macroblock predictions
Texture2DArray<float2> g_past : register(t7);
RWTexture2DArray<float2> g_record : register(u2);
SamplerState        g_samp_lin   : register(s0);

RWTexture2D<float4> g_dst_color  : register(u0);
RWTexture2D<float4> g_history    : register(u1);

void emit_mosh(uint2 pixel, float4 color, float4 current) {
    color = au2_sanitize_hdr_color(color);
    if (color.a < 1e-5 && current.a > 0) color = current;
    g_dst_color[pixel] = lerp(current, color, saturate(g_mix));
    g_history[pixel] = color;
}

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
float4 match_block(uint2 tile, int size) {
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
    float mismatch = smoothstep(.25, 2.25, cost);
    return float4(length(v)<g_motion_thresh ? float2(0,0) : v, mismatch, 1);
}

// Motion field processing. All offsets are forward motion in receiver pixels.
static const float TAU_MOSH = 6.28318530718;

float2 gated(float2 v) {
    v = au2_sanitize_vec2(v);
    return v * smoothstep(g_motion_thresh, g_motion_thresh+.35, length(v));
}

float2 flow_at(float2 uv) {
    return gated(g_flow_1to0.SampleLevel(g_samp_lin,uv,0));
}

// 12..15: independent tiles, horizontal runs, column drops and intermittent bursts.
float2 scatter(float2 p) {
    uint2 tile = uint2(p / g_block_size);
    uint epoch = uint(g_pad1) / max(g_hold,1u) + 65537u * uint(g_seed);
    if (g_profile == 13) tile.x /= 8u;
    if (g_profile == 14) tile.y /= 8u;
    float2 r = 2*float2(hash_block(tile,epoch),hash_block(tile.yx+71,epoch+5))-1;
    if (g_profile == 13) r.y = 0;
    if (g_profile == 14) r.x = 0;
    if (g_profile == 15) {
        float burst = hash_block(tile/3u,epoch+11);
        r = burst < .65 ? 0 : round(r*4)*burst;
    }
    return g_amplitude*r;
}

// 16..27: weight vector components by position, optionally suppress the other axis.
float2 spatial_flow(float2 v, float2 uv) {
    int id = g_profile - 16;
    if (id < 8) {
        float2 w = (id >= 4) ? 1-uv : uv;
        float keep = (id & 1) ? 0 : 1;
        return v * ((id & 2) ? float2(keep,w.y) : float2(w.x,keep));
    }
    return v * float2((id==9 || id==11) ? 1-uv.x : uv.x,
                      (id==9 || id==10) ? 1-uv.y : uv.y);
}

float2 average_flow(float2 v, float2 uv, float2 inv_dim) {
    if (g_profile == 28) return .5*(v.x+v.y).xx;
    if (g_profile>=33 && g_profile<=36) {
        int count = g_profile-32;
        float2 diff = g_block_size*inv_dim;
        float2 total = v+flow_at(uv-float2(diff.x,0));
        if (count>=2) total+=flow_at(uv+float2(diff.x,0));
        if (count>=3) total+=flow_at(uv-float2(0,diff.y));
        if (count>=4) total+=flow_at(uv+float2(0,diff.y));
        return total/(count+1);
    }
    if (g_used == 0) return v;
    float2 sum = 0;
    [loop] for (uint i=1; i<=g_used; ++i) {
        uint layer = (g_slot + g_capacity - i) % max(1u,g_capacity);
        sum += gated(g_past.SampleLevel(g_samp_lin,float3(uv,layer),0));
    }
    return g_profile<33 ? sum/float(g_used) : v+sum;
}

// 40..44: reflect both the address and the direction of motion.
float2 mirror_flow(float2 uv) {
    bool flipX = g_profile==40 || (g_profile==41 && uv.x>.5) || (g_profile==42 && uv.x<.5);
    bool flipY = (g_profile==43 && uv.y>.5) || (g_profile==44 && uv.y<.5);
    float2 signXY = float2(flipX ? -1 : 1, flipY ? -1 : 1);
    return flow_at(.5+(uv-.5)*signXY)*signXY;
}

float2 sweep_flow(float2 v, float2 uv) {
    bool horizontal = g_profile < 47;
    float dir = (g_profile & 1) ? 1 : -1;
    float pos = horizontal ? uv.x : uv.y;
    float distance = frac(pos*dir - g_phase + .5)-.5;
    float band = 1-smoothstep(.02,.25,abs(distance));
    float2 push = horizontal ? float2(dir,0) : float2(0,dir);
    return (v+push*g_amplitude)*band;
}
// 49..74: axial waves, envelopes, tapered waves and quadrature.
float2 wave_flow(float2 v, float2 uv) {
    int id = g_profile-49;
    float2 a = TAU_MOSH*(uv.yx*g_cycles+g_phase);
    if (id<16) {
        bool x = (id & 2)==0;
        float t = x ? uv.x : uv.y;
        float theta = x ? a.x : a.y;
        float middle = sin(TAU_MOSH*.5*t);
        float outside = 1-middle;
        float wave = sin(theta);
        if (id<4) wave *= middle;
        else if (id<8) wave *= outside;
        else if (id<12) wave = abs(wave)*outside;
        else wave = sin(theta-TAU_MOSH*g_phase)*cos(TAU_MOSH*g_phase);
        float keep = (id & 1) ? 0 : 1;
        return x ? float2(v.x+wave*g_amplitude,v.y*keep)
                 : float2(v.x*keep,v.y+wave*g_amplitude);
    }
    if (id==16) return v+g_amplitude*sin(a);
    if (id>=24) return v+g_amplitude*(id==24 ? float2(cos(a.x),sin(a.y)) : float2(sin(a.x),cos(a.y)));
    uint variant = uint(id-17);
    float taper = variant%3u==0 ? uv.x : (variant%3u==1 ? 1-uv.x : sin(uv.x*TAU_MOSH*.5));
    float wave = sin(a.x)*taper;
    if (variant>=3) wave = sin(a.x+taper*TAU_MOSH)*taper*taper;
    if (variant==6) wave = sin(a.x+sin(uv.x*TAU_MOSH))*sin(uv.x*TAU_MOSH);
    return v+float2(g_amplitude*wave,0);
}

float2 history_position(float2 p, float2 inv_dim) {
    if (g_profile == 6) return p;
    if (g_profile >= 1 && g_profile <= 4) {
        float2 d=p-g_center-g_pan;
        return g_center+float2(dot(d,g_basis),dot(d,float2(-g_basis.y,g_basis.x)));
    }
    if (g_profile == 10) {
        float mag = clamp(1+g_zoom*g_advect_scale*sin(TAU_MOSH*g_phase),.1,13);
        return g_center+(p-g_center)/mag;
    }
    if (g_profile == 11) {
        // Invert a pair of elementary shears in reverse order. No singular matrices.
        p.y -= g_pan.y*(p.x-g_center.x)*inv_dim.x*2;
        p.x -= g_pan.x*(p.y-g_center.y)*inv_dim.y*2;
        return p;
    }
    if (g_profile>=12 && g_profile<=15) return p-g_advect_scale*scatter(p);
    float2 uv = p*inv_dim;
    if (g_profile>=40 && g_profile<=44) return p-g_advect_scale*mirror_flow(uv);
    float2 v = gated(g_flow_1to0.Load(int3(int2(p),0)));
    if (g_profile == 5) v = -v;
    if (g_profile>=7 && g_profile<=9) {
        float2 axes = float2(g_profile==8 ? 0 : 1, g_profile==9 ? 0 : 1);
        return p-axes*(g_pan+v*g_advect_scale);
    }
    if (g_profile>=16 && g_profile<=27) v = spatial_flow(v,uv);
    else if (g_profile>=28 && g_profile<=39) v = average_flow(v,uv,inv_dim);
    else if (g_profile>=45 && g_profile<=48) v = sweep_flow(v,uv);
    else if (g_profile>=49 && g_profile<=74) v = wave_flow(v,uv);
    // 0 and 75 use the measured flow directly (object or donor).
    return p-v*g_advect_scale;
}

[numthreads(16, 16, 1)]
void cs_flow_retime_mosh(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_width || gid.y >= g_height) return;

    if (g_mode==4u) {
        float2 uv = (float2(gid.xy)+.5)/float2(g_width,g_height);
        g_record[uint3(gid.xy,g_slot)] = au2_sanitize_vec2(g_flow_1to0.SampleLevel(g_samp_lin,uv,0));
        return;
    }
    if (g_mode==5u) {
        float2 uv = (float2(gid.xy)+.5)/float2(g_width,g_height);
        g_dst_color[gid.xy] = au2_sanitize_hdr_color(g_curr_color.SampleLevel(g_samp_lin,uv,0));
        return;
    }
    if (g_mode==3u) {
        uint block=max(8u,uint(g_block_size));
        if(all(gid.xy*block<uint2(g_width,g_height)))
            g_dst_color[gid.xy]=match_block(gid.xy,int(block));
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
        float4 prediction=g_aux.Load(int3(tile,0));
        float2 mv=prediction.xy;
        float strength=g_advect_scale;
        if (gate<.14) mv=0;
        else {
            float row=hash_block(uint2(tile.x/8u,tile.y),epoch);
            if (row>.72 || gate>.78) {
                float kick = row>.72 ? (row>.86 ? 1 : -1) : (gate>.89 ? 1 : -1);
                mv.x += kick * size * (1 + 2 * prediction.z) * saturate(length(mv)*.5);
            }
        }
        int2 src=clamp(int2(gid.xy)+int2(round(mv*strength)),0,int2(g_width,g_height)-1);
        float4 pred=au2_sanitize_hdr_color(g_prev_color.Load(int3(src,0)));
        float refresh=saturate(g_refresh_rate);
        bool intra=hash_block(tile+197,uint(g_pad1))<refresh;
        emit_mosh(gid.xy, (intra || refresh>=1) ? c_curr : pred, c_curr);
        return;
    }

    float2 q = history_position(p_c,inv_dim);
    // Reflect the predictor at the border, without clamped color streaks.
    float2 uv=1-abs(frac(q*inv_dim*.5)*2-1);
    float4 prior=au2_sanitize_hdr_color(g_prev_color.SampleLevel(g_samp_lin,uv,0));
    emit_mosh(gid.xy,lerp(prior,c_curr,saturate(g_refresh_rate)),c_curr);
}
