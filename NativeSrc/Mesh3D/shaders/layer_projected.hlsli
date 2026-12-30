// Exact top-left coverage at D3D sample positions, including mirrored
// quads. Only fragments near an edge need individual sample tests.
uint readProjected(float2 center, out Layer item) {
    item=(Layer)0;
    int2 pixel=int2(center)-int2(origin);
    int4 nx=int4(planeEdges[0].x,planeEdges[1].x,planeEdges[2].x,planeEdges[3].x);
    int4 ny=int4(planeEdges[0].y,planeEdges[1].y,planeEdges[2].y,planeEdges[3].y);
    int4 bias=int4(planeEdges[0].z,planeEdges[1].z,planeEdges[2].z,planeEdges[3].z);
    int4 radius=int4(8*(abs(nx.x)+abs(ny.x)),planeEdges[1].w,planeEdges[2].w,planeEdges[3].w);
    int4 edge=(nx*pixel.x+ny*pixel.y)*16+bias;
    if (any(edge < -radius)) return 0;
    uint coverage=(1u<<samples)-1u;
    [branch] if (rectPose.z==0) {
        // A standalone image already integrates its transparent border.
        // Split pieces still need true sample coverage along shared edges.
        if (any(edge<0)) return 0;
    } else if (any(edge<radius)) {
        coverage=0;
        [loop] for (uint i=0;i<samples;++i) {
            int2 delta=0;
            if (samples>1) delta=int2(opaque_ms.GetSamplePosition(i)*16);
            if (all(edge+nx*delta.x+ny*delta.y>=0)) coverage|=1u<<i;
        }
        if (!coverage) return 0;
    }
    float z;
    item.rgba=projected_sample(planeImage,planeClamp,float2(pixel)+0.5+float2(planeU2.w,planeV2.w),center,
        planeU.xyz,planeV.xyz,planeZ.xyz,planeU2.xyz,planeV2.xyz,planeZ2.xyz,
        rectDims.xy,rectPose.w,rectPose.z==0,z);
    if (item.rgba.a<=0) return 0;
    z=media_view_z(float4(planeU.w,planeV.w,asfloat(planeEdges[0].w),planeZ.w),center,z);
    item.depth=-max(1e-5,-z);
    return coverage;
}
