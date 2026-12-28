#include "mesh3d_common.hlsli"

MainVSOut vsmain(VertexIn vin) {
    MainVSOut vout;

    float3 pos     = vin.pos;
    float3 nrm     = vin.normal;
    float3 tan_xyz = vin.tangent.xyz;

    if (g_obj_flags.x != 0u) {
        s3d_skin_dq(vin.joints, vin.weights, pos, nrm, tan_xyz);
    }

    float4 world_pos4 = mul(g_world, float4(pos, 1.0));
    float3 world_nrm  = mul((float3x3)g_world_inv_transpose, nrm);
    float3 world_tan  = mul((float3x3)g_world, tan_xyz);

    float n_len = length(world_nrm);
    world_nrm = (n_len > 1e-6) ? (world_nrm / n_len) : float3(0.0, 1.0, 0.0);

    world_tan = world_tan - world_nrm * dot(world_tan, world_nrm);
    float t_len = length(world_tan);
    if (t_len > 1e-6) {
        world_tan /= t_len;
    } else {
        float3 ref_up = (abs(world_nrm.y) < 0.99) ? float3(0.0, 1.0, 0.0) : float3(1.0, 0.0, 0.0);
        world_tan = normalize(cross(ref_up, world_nrm));
    }

    float4 view_pos = mul(g_view, world_pos4);

    vout.clip_pos      = mul(g_view_proj, world_pos4);
    vout.object_pos    = vin.pos;
    vout.world_pos     = world_pos4.xyz;
    vout.world_normal  = world_nrm;
    vout.world_tangent = float4(world_tan, (vin.tangent.w < 0.0) ? -1.0 : 1.0);
    vout.uv            = vin.uv;
    vout.light_pos     = mul(g_light_view_proj, world_pos4);
    vout.view_depth_p  = float4(max(-view_pos.z, 0.0), 0.0, 0.0, 0.0);
    vout.color         = vin.color;

    return vout;
}
