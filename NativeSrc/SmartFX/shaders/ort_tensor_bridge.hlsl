// SmartFX.aux2 - GPU Compute Tensor Bridge for DirectML / ONNX Runtime
// Converts D3D11 FP16 Texture2D <-> NCHW FP32/FP16 linear tensor buffers directly on the GPU!
// Entry points: cs_tex_to_nchw, cs_nchw_to_tex

#include "smartfx_common.hlsli"

cbuffer CBOrtBridge : register(b0) {
    uint  g_tex_w;
    uint  g_tex_h;
    uint  g_tensor_w;
    uint  g_tensor_h;
    uint  g_channels;
    uint  g_post_mode;
    float g_norm_mean_r;
    float g_norm_mean_g;
    float g_norm_mean_b;
    float g_norm_inv_std_r;
    float g_norm_inv_std_g;
    float g_norm_inv_std_b;
    float g_out_min;
    float g_out_inv_range;
    float g_pad0;
    float g_pad1;
};

Texture2D<float4>       g_src_tex    : register(t0);
StructuredBuffer<float> g_in_tensor  : register(t1);
SamplerState            g_samp       : register(s0);

RWStructuredBuffer<float> g_out_tensor : register(u0);
RWTexture2D<float4>       g_dst_tex    : register(u1);

// Preprocess: D3D11 FP16 Texture -> NCHW FP32 Tensor [1, 3, tensor_h, tensor_w]
[numthreads(16, 16, 1)]
void cs_tex_to_nchw(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_tensor_w || gid.y >= g_tensor_h) return;

    float2 uv = (float2(gid.xy) + 0.5) / max(float2((float)g_tensor_w, (float)g_tensor_h), float2(1.0, 1.0));
    float4 c  = au2_sanitize_hdr_color(g_src_tex.SampleLevel(g_samp, uv, 0.0));
    float3 rgb = saturate(c.rgb);

    float3 norm_rgb = float3(
        (rgb.r - g_norm_mean_r) * g_norm_inv_std_r,
        (rgb.g - g_norm_mean_g) * g_norm_inv_std_g,
        (rgb.b - g_norm_mean_b) * g_norm_inv_std_b
    );

    uint plane = g_tensor_w * g_tensor_h;
    uint idx   = gid.y * g_tensor_w + gid.x;

    g_out_tensor[idx] = au2_sanitize_scalar(norm_rgb.r);
    if (g_channels >= 2u) {
        g_out_tensor[plane + idx] = au2_sanitize_scalar(norm_rgb.g);
    }
    if (g_channels >= 3u) {
        g_out_tensor[plane * 2u + idx] = au2_sanitize_scalar(norm_rgb.b);
    }
    if (g_channels >= 4u) {
        g_out_tensor[plane * 3u + idx] = saturate(c.a);
    }
}

// Postprocess: NCHW FP32 Tensor [1, C, tensor_h, tensor_w] -> D3D11 FP16 Texture2D (with bilinear resample)
float sample_nchw_bilinear(uint ch, float2 uv) {
    float fx = clamp(uv.x * (float)g_tensor_w - 0.5, 0.0, max((float)g_tensor_w - 1.0, 0.0));
    float fy = clamp(uv.y * (float)g_tensor_h - 0.5, 0.0, max((float)g_tensor_h - 1.0, 0.0));
    uint max_x = (g_tensor_w > 0u) ? (g_tensor_w - 1u) : 0u;
    uint max_y = (g_tensor_h > 0u) ? (g_tensor_h - 1u) : 0u;
    uint x0 = (uint)floor(fx);
    uint y0 = (uint)floor(fy);
    uint x1 = min(x0 + 1u, max_x);
    uint y1 = min(y0 + 1u, max_y);
    float tx = fx - (float)x0;
    float ty = fy - (float)y0;

    uint base = ch * g_tensor_w * g_tensor_h;
    float v00 = au2_sanitize_scalar(g_in_tensor[base + y0 * g_tensor_w + x0]);
    float v10 = au2_sanitize_scalar(g_in_tensor[base + y0 * g_tensor_w + x1]);
    float v01 = au2_sanitize_scalar(g_in_tensor[base + y1 * g_tensor_w + x0]);
    float v11 = au2_sanitize_scalar(g_in_tensor[base + y1 * g_tensor_w + x1]);

    return lerp(lerp(v00, v10, tx), lerp(v01, v11, tx), ty);
}

[numthreads(16, 16, 1)]
void cs_nchw_to_tex(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_tex_w || gid.y >= g_tex_h) return;

    float2 uv = (float2(gid.xy) + 0.5) / max(float2((float)g_tex_w, (float)g_tex_h), float2(1.0, 1.0));
    float4 src_c = au2_sanitize_hdr_color(g_src_tex.Load(int3(gid.xy, 0)));

    if (g_post_mode == 1u) {
        float d_raw = sample_nchw_bilinear(0u, uv);
        float d_norm = saturate((d_raw - g_out_min) * g_out_inv_range);
        g_dst_tex[gid.xy] = float4(d_norm, d_norm, d_norm, 1.0);
        return;
    }

    if (g_post_mode == 2u) {
        float m_raw = sample_nchw_bilinear(0u, uv);
        float m_val = (m_raw < -0.05 || m_raw > 1.05) ? (1.0 / (1.0 + exp(-clamp(m_raw, -12.0, 12.0)))) : saturate(m_raw);
        g_dst_tex[gid.xy] = float4(m_val, m_val, m_val, src_c.a);
        return;
    }

    float r = sample_nchw_bilinear(0u, uv);
    float g = (g_channels >= 3u) ? sample_nchw_bilinear(1u, uv) : r;
    float b = (g_channels >= 3u) ? sample_nchw_bilinear(2u, uv) : r;
    g_dst_tex[gid.xy] = au2_sanitize_hdr_color(float4(r, g, b, src_c.a));
}
