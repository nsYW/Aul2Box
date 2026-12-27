struct TraceNode { float3 lo; uint escape; float3 hi; uint leaf; };
struct TraceFace { float3 a; float3 ab; float3 ac; float metal; float4 color; float3 emit; float transmission;
    float2 uv0; float2 uv1; float2 uv2; uint map; float cutoff;
};
Texture2D<float4> traceTextures[8] : register(t11);
float4 sampleTraceMap(TraceFace f,float u,float v) {
    float2 uv=f.uv0+(f.uv1-f.uv0)*u+(f.uv2-f.uv0)*v;
    // Shader Model 5.0 requires literal resource indices.
    switch (f.map) {
    case 1: return traceTextures[0].SampleLevel(g_samp_pbr,uv,0);
    case 2: return traceTextures[1].SampleLevel(g_samp_pbr,uv,0);
    case 3: return traceTextures[2].SampleLevel(g_samp_pbr,uv,0);
    case 4: return traceTextures[3].SampleLevel(g_samp_pbr,uv,0);
    case 5: return traceTextures[4].SampleLevel(g_samp_pbr,uv,0);
    case 6: return traceTextures[5].SampleLevel(g_samp_pbr,uv,0);
    case 7: return traceTextures[6].SampleLevel(g_samp_pbr,uv,0);
    case 8: return traceTextures[7].SampleLevel(g_samp_pbr,uv,0);
    default: return 1;
    }
}
StructuredBuffer<TraceNode> sceneNodes : register(t9);
StructuredBuffer<TraceFace> sceneFaces : register(t10);
cbuffer Transport : register(b4) {
    uint nodeCount, raySamples, enableShadows, unused;
    float rayLimit, reflectionMix, indirectScale, traceBias;
};

float3 inverseRay(float3 d) {
    return (d<0 ? -1.0 : 1.0)/max(abs(d),1.e-12);
}

uint traceScene(float3 o,float3 d,inout float limit,bool anyHit,out float4 texel) {
    texel=1;
    float3 inv=inverseRay(d);
    uint hit=0xffffffffu;
    uint node=0;
    [loop] while (node<nodeCount) {
        TraceNode b=sceneNodes[node];
        float3 a=(b.lo-o)*inv, z=(b.hi-o)*inv;
        float3 nearT=min(a,z), farT=max(a,z);
        float beginT=max(max(nearT.x,nearT.y),max(nearT.z,0));
        float endT=min(min(farT.x,farT.y),min(farT.z,limit));
        if (endT<beginT) {node=b.escape;continue;}
        ++node;
        [loop] for (uint j=0;j<(b.leaf&15u);++j) {
            uint tri=(b.leaf>>4)+j;
            TraceFace f=sceneFaces[tri];
            float3 p=cross(d,f.ac);
            float det=dot(f.ab,p);
            if (abs(det)<1.e-10) continue;
            float3 v=o-f.a;
            float u=dot(v,p)/det;
            if (u<0 || u>1) continue;
            float3 q=cross(v,f.ab);
            float w=dot(d,q)/det;
            if (w<0 || u+w>1) continue;
            float t=dot(f.ac,q)/det;
            if (t>traceBias && t<limit) {
                float4 sampleColor=1;
                if(f.map) sampleColor=sampleTraceMap(f,u,w);
                float alpha=sampleColor.a*f.color.a;
                if (alpha<f.cutoff || alpha<=.001) continue;
                float opacity=alpha*(1-f.transmission);
                if (anyHit && opacity<=.001) continue;
                texel=sampleColor;
                if (anyHit && opacity>=.999) return tri;
                limit=t; hit=tri;
            }
        }
    }
    return hit;
}

float visibility(float3 world,float3 n,float3 l,S3DLight light) {
    if (!enableShadows || light.spot_outer_flags.y<.5) return 1;
    float limit=light.pos_or_dir_type.w<1.5 ? rayLimit : min(rayLimit,length(light.pos_or_dir_type.xyz-world)-traceBias);
    float4 texel;
    uint hit=traceScene(world+n*traceBias,l,limit,true,texel);
    if (hit==0xffffffffu) return 1;
    TraceFace face=sceneFaces[hit];
    return 1-saturate(texel.a*face.color.a*(1-face.transmission));
}

// One secondary surface. Evaluate emitted radiance and reflected direct
// lighting in scene-linear units, before camera exposure or tone mapping.
float3 incoming(float3 origin,float3 ray,out float coverage) {
    float t=rayLimit;
    float4 texel;
    uint hit=traceScene(origin,ray,t,false,texel);
    coverage=0;
    if (hit==0xffffffffu) return 0;
    TraceFace face=sceneFaces[hit];
    float3 n=normalize(cross(face.ab,face.ac));
    if (dot(n,ray)>0) n=-n;
    float3 p=origin+t*ray;
    float3 diffuse=s3d_srgb_to_linear(texel.rgb)*face.color.rgb*(1-face.metal)*S3D_INV_PI;
    float3 result=face.emit+diffuse*g_ibl_params.x*g_tex_ibl_irrad.SampleLevel(g_samp_clamp,rotate_ibl_dir(n),0).rgb;
    [loop] for(uint i=0;i<min(S3D_MAX_LIGHTS,g_light_count.x);++i) {
        S3DLight light=g_lights[i];
        float3 l=light.pos_or_dir_type.xyz;
        float weight=1;
        if (light.pos_or_dir_type.w>1.5) {
            l-=p;
            float r2=max(dot(l,l),1.e-6);
            l*=rsqrt(r2);
            float q=r2/max(.01,light.color_range.w*light.color_range.w);
            float win=saturate(1-q*q);
            weight=win*win/(r2+.25);
            float facing=dot(-l,light.spot_dir_inner.xyz);
            if (light.pos_or_dir_type.w>3.5) weight*=saturate(facing);
            else if (light.pos_or_dir_type.w>2.5) {
                float cosOut=light.spot_outer_flags.x;
                float fade=saturate((facing-cosOut)/max(.0001,light.spot_dir_inner.w-cosOut));
                weight*=fade*fade;
            }
        }
        weight*=saturate(dot(n,l));
        if (weight>0) result+=diffuse*light.color_range.xyz*(weight*visibility(p,n,l,light));
    }
    coverage=saturate(texel.a*face.color.a*(1-face.transmission));
    return result;
}

float3 tangentVector(float3 n) {
    return normalize(cross(abs(n.z)<.999 ? float3(0,0,1) : float3(0,1,0),n));
}

float3 shadeTransport(float3 direct,float3 pointWS,float3 N,float3 geom,float3 V,float rough,
                      float3 diffuse,float3 F0,float3 base,float2 dfg,float2 xy,float3 oldSpec) {
    float3 o=pointWS+geom*traceBias;
    float3 tangent=tangentVector(N),bitangent=cross(N,tangent);
    float3 spec=0,gi=0;
    float blocked=0;
    uint count=clamp(raySamples,1u,16u);
    uint active=(reflectionMix>0 || indirectScale>0) ? count : 0;
    float scramble=s3d_ign(floor(xy));
    [loop] for (uint s=0;s<active;++s) {
        float u=(s+.5)/count;
        float angle=S3D_TWO_PI*frac(scramble+s*.618033989);
        float sn,cs;
        sincos(angle,sn,cs);
        float3 ring=cs*tangent+sn*bitangent;
        float a;
        if (indirectScale>0) {
            float3 d=N*sqrt(1-u)+ring*sqrt(u);
            if(dot(d,geom)>0) {
                float3 Li=incoming(o,d,a);
                gi+=Li*a;
            }
        }
        if (reflectionMix>0) {
            float r=rough*rough*sqrt(u/max(1-u,.00001));
            float3 d=reflect(-V,normalize(N+r*ring));
            if(dot(d,geom)>0) {
                float3 Li=incoming(o,d,a);
                spec+=Li*a;
                blocked+=a;
            }
        }
    }
    // Cosine hemisphere sampling cancels the Lambertian 1/pi and cosine.
    float3 f=saturate(F0*dfg.x+dfg.y);
    direct+=((1-f)*diffuse*gi*indirectScale+(spec*f-blocked*oldSpec)*reflectionMix)/count;
    if ((g_mat_flags.x&2u)!=0 && g_wire_color.x>0) {
        float eta=1.0/max(g_wire_color.y,1);
        float3 d=refract(-V,N,eta);
        if (dot(d,d)>0) {
            float t=rayLimit;
            float3 inside=pointWS-geom*traceBias;
            float4 exitTexel;
            uint exitFace=traceScene(inside,d,t,false,exitTexel);
            if (exitFace!=0xffffffffu && sceneFaces[exitFace].transmission>0) {
                TraceFace face=sceneFaces[exitFace];
                float3 exitNormal=normalize(cross(face.ab,face.ac));
                if(dot(exitNormal,d)>0) exitNormal=-exitNormal;
                float3 exitRay=refract(d,exitNormal,1.0/eta);
                d=dot(exitRay,exitRay)>.0001 ? exitRay : reflect(d,exitNormal);
                inside+=t*refract(-V,N,eta)+d*traceBias;
            }
            float cov;
            float3 behind=incoming(inside,d,cov);
            float3 sky=g_tex_ibl_spec.SampleLevel(g_samp_clamp,rotate_ibl_dir(d),0).rgb*g_ibl_params.x;
            direct=lerp(direct,base*lerp(sky,behind,cov),g_wire_color.x*(1-f));
        }
    }
    return max(direct,0);
}
