#include "mesh3d_common.hlsli"

Texture2D<float>       g_tex_shadow  : register(t4);
SamplerComparisonState g_samp_shadow : register(s1);


// Environment bands evaluated on the actual surface. The UV grid is
// derivative-filtered to stay attached through morph targets and dolly moves.
float3 studio_panel(float3 r, float3 axis, float3 tint, float sharpness) {
    float h = saturate(dot(r, normalize(axis)));
    return tint * (pow(h, sharpness) + .16 * pow(h, sharpness * .11));
}
float3 studio_coat(MainVSOut pin, float3 n) {
    float3 v = pin.world_pos - g_camera_pos.xyz;
    v *= rsqrt(max(dot(v,v), 1.e-12));
    if (dot(n,v)>0.) n=-n;
    float3 r=reflect(v,n);
    r.xz=float2(dot(r.xz,float2(g_ibl_params.z,-g_ibl_params.y)),dot(r.xz,g_ibl_params.yz));
    float k=saturate(abs(dot(n,v)));
    float rough=saturate(g_pbr_factors.y);
    float gloss=lerp(1.16,.17,rough);
    float3 axis=normalize(float3(-.3,.42,-.85));
    float3 env=.012+float3(.22,.32,.68)*pow(abs(r.y),3.2);
    env+=studio_panel(r,axis,float3(.9,.96,1.3),8.*gloss);
    env+=studio_panel(r,float3(.35,-.65,-.5),float3(1.,.51,.24),28.*gloss);
    env+=studio_panel(r,float3(-.6,-.33,.83),float3(.2,1.,1.7),12.*gloss);
    float strip=dot(r,normalize(float3(.69,-.23,.26)));
    float softness=.002+.035*rough+.4*fwidth(strip);
    float2 distanceToBar=abs(strip-float2(.21,.316));
    float2 bands=1.-smoothstep(float2(.032,.006),float2(.058,.018)+softness,distanceToBar);
    env+=g_coat_irid.x*(float3(.79,.92,1.)*bands.x*1.8+float3(.66,.9,1.55)*bands.y*1.89);
    env+=float3(1.,.62,.21)*smoothstep(.55,.62,r.y)*.71;
    float2 a=pin.uv;
    float time=g_render_params.z;
    float3 film=.5+.5*cos(float3(0.,1.94,4.1)+k*g_coat_irid.w*.016+6.*a.x+4.*a.y+.08*time);
    float3 tint=lerp(float3(.012,.03,.14),g_base_color.rgb,film.g*film.g);
    tint=lerp(tint,float3(.45,.129,.29),pow(saturate(film.b),3.)*.72);
    tint=lerp(g_base_color.rgb,tint,saturate(g_coat_irid.z));
    float3 c=tint*(.14+.22*k+.3*saturate(dot(axis,n)))+env*g_ibl_params.x*(.083+1.08*tint);
    float2 uv=a*float2(8.,250.);
    float2 du=max(fwidth(uv),.0001);
    float2 grid=1.-smoothstep(0.,1.12,abs(frac(uv+.5)-.5)/du);
    float pulse=pow(saturate(.5+.5*sin(6.*a.x+21.*a.y+time*18.)),12.);
    c+=saturate(g_pbr_factors.x)*(.08+pulse*.48)*dot(grid*saturate(1.-du*2.),float2(.86,.53))*float3(.22,.96,1.);
    c+=float3(.3,.89,1.)*pow(1.-k,2.3)*.64;
    return 1.-exp(-max(c,0.)*g_camera_pos.w);
}
float3 wf_unit(float3 v, float3 fallback) {
    float l2 = dot(v, v);
    return (isfinite(l2) && l2 > 1e-12) ? (v * rsqrt(l2)) : fallback;
}

PixelOutMRT psmain(MainVSOut pin, bool is_front_face : SV_IsFrontFace) {
    PixelOutMRT pout;
    uint mode = (uint)(g_render_params.x + 0.5);

    float3 N = wf_unit(pin.world_normal, float3(0.0, 0.0, 1.0));
    if (!is_front_face) N = -N;

    float3 rgb   = g_wire_color.rgb;
    float  alpha = saturate(g_base_color.a);

    if (mode == 6u) {
        rgb = studio_coat(pin, N);
    } else if (mode == 2u) {
        rgb = N * 0.5 + 0.5;
    } else if (mode == 3u) {
        float d = saturate(1.0 - pin.view_depth_p.x / max(g_viewport_params.w * 0.25, 1.0));
        rgb = float3(d * d, d, sqrt(d));
    } else if (mode == 4u) {
        float2 cell = floor(pin.uv * 16.0);
        float chk = frac((cell.x + cell.y) * 0.5) * 2.0;
        rgb = lerp(float3(pin.uv.x, pin.uv.y, 0.2), float3(0.9, 0.9, 0.95), chk * 0.35);
    } else if (mode == 5u) {
        float sh = 1.0;
        if (abs(pin.light_pos.w) > 1e-6) {
            float3 proj = pin.light_pos.xyz / pin.light_pos.w;
            float2 uv   = float2(proj.x * 0.5 + 0.5, -proj.y * 0.5 + 0.5);
            if (uv.x > 0.001 && uv.x < 0.999 && uv.y > 0.001 && uv.y < 0.999 && proj.z > 0.0 && proj.z < 1.0) {
                sh = g_tex_shadow.SampleCmpLevelZero(g_samp_shadow, uv, saturate(proj.z - g_shadow_params.y));
            }
        }
        rgb = float3(sh, sh * 0.95, sh * 0.85);
    } else {
        float3 V = wf_unit(g_camera_pos.xyz - pin.world_pos, float3(0.0, 0.0, 1.0));
        float fres = pow(saturate(1.0 - abs(dot(N, V))), 2.0);
        rgb = g_wire_color.rgb * (0.85 + 0.65 * fres);
    }

    pout.color        = s3d_sanitize_hdr_color(float4(rgb * alpha, alpha));
    pout.linear_depth = s3d_sanitize_depth(pin.view_depth_p.x);
    pout.world_normal = float4(N, 1.0);
    return pout;
}
