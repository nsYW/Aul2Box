#include "mesh3d_common.hlsli"

float4 vsmain(VertexIn vin) : SV_Position {
    float3 pos = vin.pos;
    float3 nrm = vin.normal;
    float3 tan_xyz = vin.tangent.xyz;

    if (g_obj_flags.x != 0u) {
        s3d_skin_dq(vin.joints, vin.weights, pos, nrm, tan_xyz);
    }

    float4 world_pos = mul(g_world, float4(pos, 1.0));
    return mul(g_light_view_proj, world_pos);
}
