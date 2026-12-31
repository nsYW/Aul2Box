// Keep the same evaluation in the fused pass, raster gather and direct blend.
// A disabled or edge-on equation retains the original interpolated depth.
float media_view_z(float4 eq,float2 center,float fallback) {
    if (eq.w!=0) {
        precise float denom=dot(eq.xyz,float3(center,1));
        if (abs(denom)>1e-6) {
            precise float hit=eq.w/denom;
            if (isfinite(hit) && hit<0) return hit;
        }
    }
    return fallback;
}

// Pixel footprint filtering shared by rasterized and procedural media.
// Keep a unit texel footprint sharp. When the projection shrinks the
// image, integrate the four quadrants of the projected pixel instead of
// sampling a single texel at its center. Geometry coverage is separate.
float4 media_sample(Texture2D<float4> tex, SamplerState linearClamp,
                    float2 uv, float2 dx, float2 dy, float2 dims, float alpha) {
    float2 tx=dx*dims, ty=dy*dims;
    float4 p;
    [branch] if (max(dot(tx,tx),dot(ty,ty))>1.0001) {
        float2 a=(dx+dy)*0.25, b=(dx-dy)*0.25;
        p=(tex.SampleLevel(linearClamp,uv+a,0)+tex.SampleLevel(linearClamp,uv-a,0)+
           tex.SampleLevel(linearClamp,uv+b,0)+tex.SampleLevel(linearClamp,uv-b,0))*0.25;
    } else p=tex.SampleLevel(linearClamp,uv,0);
    if (!all(isfinite(p))) return 0;
    p.a=saturate(p.a);
    return p*alpha;
}

// Standalone camera media use transparent bilinear support, not clamping
// to the last row or column of the image. The footprint can be strongly
// anisotropic under an orbit. Choose each axis independently.
SamplerState planeBorder : register(s1);

// Only the internal fragment pool carries this tag. The sign bit of a
// nonnegative, premultiplied alpha distinguishes filtered coverage of a
// fully opaque card from an explicit layer-opacity fade. Strip it before
// compositing, including when a mesh or particle subsequently joins.
bool cameraCutout(float alpha,float opacity) {
    // Treat almost solid texels as interior. A strict test for alpha==1
    // cuts a ring out of the depth transition around a filtered circle.
    return opacity>=1 && alpha>0 && alpha<.99;
}

float4 sample_footprint(Texture2D<float4> tex, SamplerState border, float2 uv, float2 dx, float2 dy, float2 dims, float opacity) {
    float2 span=(abs(dx)+abs(dy))*dims;
    float4 value=0;
    [branch] if (all(span<=1.05)) {
        value=tex.SampleLevel(border,uv,0);
    } else if (all(span>=1) && all(span<3)) {
        float2 a=(dx+dy)*0.25, b=(dx-dy)*0.25;
        value=(tex.SampleLevel(border,uv+a,0)+tex.SampleLevel(border,uv-a,0)+
               tex.SampleLevel(border,uv+b,0)+tex.SampleLevel(border,uv-b,0))*0.25;
    } else {
        // Shrinking a steeply tilted quad often stretches only one
        // texture axis. Match the per-axis grid of the Script2 sampler.
        uint2 n=min(16u,1u+uint2((span+1)*0.5));
        float2 step=rcp(float2(n));
        [loop] for (uint j=0;j<n.y;++j)
            [loop] for (uint k=0;k<n.x;++k) {
                float2 offset=(float2(k,j)+0.5)*step-0.5;
                value+=tex.SampleLevel(border,uv+offset.x*dx+offset.y*dy,0);
            }
        value/=float(n.x*n.y);
    }
    if (!all(isfinite(value))) return 0;
    value.a=saturate(value.a);
    return value*opacity;
}

float4 camera_sample(Texture2D<float4> tex, float2 uv, float2 dx, float2 dy, float2 dims, float opacity) {
    return sample_footprint(tex,planeBorder,uv,dx,dy,dims,opacity);
}

float4 camera_rectangle(Texture2D<float4> tex,float2 center,float4 bounds,float4 pose,float2 dims) {
    float4 snapped=round(bounds*256.0)*(1.0/256.0);
    if (any(center<snapped.xy) || any(center>=snapped.zw)) return 0;
    // Interpolate from the same snapped edges as the coverage test.
    // A collapsed extent has already failed the half-open test above.
    precise float2 uvStep=1.0/(snapped.zw-snapped.xy);
    return camera_sample(tex,(center-snapped.xy)*uvStep,float2(uvStep.x,0),float2(0,uvStep.y),dims,pose.w);
}

float4 projected_sample(Texture2D<float4> tex,SamplerState filtering,float2 center,float2 screen,
                        float3 u,float3 v,float3 depth,float3 u2,float3 v2,float3 depth2,
                        float2 dims,float opacity,bool isolated,out float z) {
    float3 q=float3(center,1);
    if (isolated && dot(u+v,q)<0) {
        u=u2;
        v=v2;
        depth=depth2;
    }
    precise float invZ=dot(depth,q);
    precise float pz=1.0/invZ;
    z=pz;
    if (!isfinite(z) || z>=0) return 0;
    float2 local=float2(dot(u,q),dot(v,q))*z;
    float2 dx=(float2(u.x,v.x)-local*depth.x)*z;
    float2 dy=(float2(u.y,v.y)-local*depth.y)*z;
    [branch] if (isolated) {
        // Recover the finite differences of neighbouring pixels in this
        // 2x2 derivative quad analytically. No derivatives in divergent
        // flow and no dependence on the parity of a card's scissor.
        float3 corner=q-float3(float2(uint2(screen)&1u),0);
        float w=dot(depth,corner);
        float2 first=float2(dot(u,corner),dot(v,corner))/w;
        dx=(float2(u.x,v.x)-first*depth.x)/(w+depth.x);
        dy=(float2(u.y,v.y)-first*depth.y)/(w+depth.y);
        return camera_sample(tex,local+0.5,dx,dy,dims,opacity);
    }
    return media_sample(tex,filtering,local+0.5,dx,dy,dims,opacity);
}
