// Pixel footprint filtering shared by rasterized and procedural media.
// Keep a unit texel footprint sharp. When the projection shrinks the
// image, integrate the four quadrants of the projected pixel instead of
// sampling a single texel at its center. Geometry coverage is separate.
float media_edge(float2 uv,float2 dims) {
    float2 a=saturate(min(uv,1-uv)*dims+0.5);
    return a.x*a.y;
}
float4 media_sample(Texture2D<float4> tex, SamplerState linearClamp,
                    float2 uv, float2 dx, float2 dy, float2 dims, float alpha,bool isolated=false) {
    float2 tx=dx*dims, ty=dy*dims;
    float4 p;
    [branch] if (max(dot(tx,tx),dot(ty,ty))>1.0001) {
        float2 a=(dx+dy)*0.25, b=(dx-dy)*0.25;
        float4 weights=0.25;
        float2 edge=min(uv,1-uv)*dims;
        [branch] if (isolated && any(edge<0.5+0.25*(abs(tx)+abs(ty)))) {
            // Bilinear support at the transparent edge of a standalone
            // image. Split tiles retain clamping to avoid dark seams.
            weights*=float4(media_edge(uv+a,dims),media_edge(uv-a,dims),
                            media_edge(uv+b,dims),media_edge(uv-b,dims));
            // Inside the image, geometry already accounts for the covered
            // fraction. Normalize only that portion of the footprint to
            // avoid attenuating a partially covered pixel twice.
            if (all(edge>=0)) {
                float2 footprint=max(max(abs(tx),abs(ty)),1e-6);
                float2 area=saturate(0.5+edge/footprint);
                weights/=max(area.x*area.y,dot(weights,1.0.xxxx));
            }
        }
        p=tex.SampleLevel(linearClamp,uv+a,0)*weights.x+tex.SampleLevel(linearClamp,uv-a,0)*weights.y+
          tex.SampleLevel(linearClamp,uv+b,0)*weights.z+tex.SampleLevel(linearClamp,uv-b,0)*weights.w;
    } else p=tex.SampleLevel(linearClamp,uv,0);
    if (!all(isfinite(p))) return 0;
    p.a=saturate(p.a);
    return p*alpha;
}

float4 projected_sample(Texture2D<float4> tex,SamplerState filtering,float2 center,
                        float3 u,float3 v,float3 depth,float2 dims,float opacity,bool isolated,out float z) {
    float3 q=float3(center,1);
    z=rcp(dot(depth,q));
    if (!isfinite(z) || z>=0) return 0;
    float2 local=float2(dot(u,q),dot(v,q))*z;
    float2 dx=(float2(u.x,v.x)-local*depth.x)*z;
    float2 dy=(float2(u.y,v.y)-local*depth.y)*z;
    return media_sample(tex,filtering,local+0.5,dx,dy,dims,opacity,isolated);
}
