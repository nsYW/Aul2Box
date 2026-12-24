// Mesh3D.aux2 - Custom Min-Depth (Closest-Sample) MSAA Depth & World Normal Resolve (cs_5_0)
// Eliminates foreground/background silhouette depth averaging caused by ResolveSubresource()!

cbuffer CBResolve : register(b0) {
    uint4 g_res_params; // x=width, y=height, z=sample_count, w=0
};

Texture2DMS<float>  g_msaa_depth  : register(t0);
Texture2DMS<float4> g_msaa_normal : register(t1);

RWTexture2D<float>  g_out_depth   : register(u0);
RWTexture2D<float4> g_out_normal  : register(u1);

[numthreads(8, 8, 1)]
void cs_resolve_min_depth_normal(uint3 tid : SV_DispatchThreadID) {
    if (tid.x >= g_res_params.x || tid.y >= g_res_params.y) return;

    int2  px     = int2(tid.xy);
    uint  scnt   = max(g_res_params.z, 1u);
    float best_d = 1e6f;
    int   best_s = 0;

    [loop]
    for (uint s = 0u; s < scnt; ++s) {
        float d = g_msaa_depth.Load(px, int(s));
        if (d < best_d) {
            best_d = d;
            best_s = int(s);
        }
    }

    g_out_depth[tid.xy]  = best_d;
    g_out_normal[tid.xy] = (best_d < 9.9e5f) ? g_msaa_normal.Load(px, best_s) : float4(0.0f, 0.0f, 0.0f, 0.0f);
}
