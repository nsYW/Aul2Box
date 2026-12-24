#include "mesh3d_common.hlsli"

ShadowVSOut vsmain(VertexIn vin) {
    ShadowVSOut vout;
    float3 pos     = vin.pos;
    float3 nrm     = vin.normal;
    float3 tan_xyz = vin.tangent.xyz;

    if (g_obj_flags.x != 0u) {
        s3d_skin_dq(vin.joints, vin.weights, pos, nrm, tan_xyz);
    }

    float4 world_pos = mul(g_world, float4(pos, 1.0));
    vout.pos = mul(g_light_view_proj, world_pos);
    vout.uv  = vin.uv;
    return vout;
}
