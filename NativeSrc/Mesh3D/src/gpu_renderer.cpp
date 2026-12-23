#include "gpu_renderer.hpp"
#include "d3d11_state_guard.hpp"
#include "mesh_loaders.hpp"

#include "../shaders/generated/pbr_shadow_vs_dxbc.hpp"
#include "../shaders/generated/pbr_main_vs_dxbc.hpp"
#include "../shaders/generated/pbr_main_ps_dxbc.hpp"
#include "../shaders/generated/wireframe_ps_dxbc.hpp"
#include "../shaders/generated/fullscreen_vs_dxbc.hpp"
#include "../shaders/generated/blit_ps_dxbc.hpp"

namespace mesh3d {

using namespace DirectX;
using Microsoft::WRL::ComPtr;

namespace {

constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;

struct S3DLightCB {
    float pos_or_dir_type[4];
    float color_range[4];
    float spot_dir_inner[4];
    float spot_outer_flags[4];
};
static_assert(sizeof(S3DLightCB) == 64);

struct CBFrame {
    XMFLOAT4X4 view;
    XMFLOAT4X4 proj;
    XMFLOAT4X4 view_proj;
    XMFLOAT4X4 light_view_proj;

    float      camera_pos[4];
    float      viewport_params[4];
    float      shadow_params[4];
    float      ibl_params[4];
    float      render_params[4];
    uint32_t   light_count[4];

    float      sh_coeff[9][4];
    S3DLightCB lights[kMaxLights];
};
static_assert(sizeof(CBFrame) == 752 && (sizeof(CBFrame) % 16) == 0);

struct CBObject {
    XMFLOAT4X4 world;
    XMFLOAT4X4 world_inv_transpose;
    uint32_t   obj_flags[4];
};
static_assert(sizeof(CBObject) == 144 && (sizeof(CBObject) % 16) == 0);

struct CBMaterial {
    float    base_color[4];
    float    pbr_factors[4];
    float    coat_irid[4];
    float    emissive_alpha[4];
    float    wire_color[4];
    uint32_t mat_flags[4];
};
static_assert(sizeof(CBMaterial) == 96 && (sizeof(CBMaterial) % 16) == 0);

struct CBBones {
    XMFLOAT4 real_q[kMaxBones];
    XMFLOAT4 dual_q[kMaxBones];
};
static_assert(sizeof(CBBones) == 4096 && (sizeof(CBBones) % 16) == 0);

void fill_studio_sh_l2(float sh[9][4], float rot_rad) noexcept {
    const float base[9][3] = {
        { 0.58f,  0.61f,  0.68f },
        { 0.22f,  0.25f,  0.30f },
        { 0.08f,  0.07f,  0.06f },
        { 0.16f,  0.14f,  0.11f },
        { 0.09f,  0.08f,  0.06f },
        { 0.04f,  0.04f,  0.05f },
        {-0.03f, -0.02f, -0.01f },
        { 0.05f,  0.04f,  0.03f },
        { 0.06f,  0.05f,  0.04f },
    };
    float c = std::cos(rot_rad);
    float s = std::sin(rot_rad);
    for (int i = 0; i < 9; ++i) {
        sh[i][0] = base[i][0];
        sh[i][1] = base[i][1];
        sh[i][2] = base[i][2];
        sh[i][3] = 0.0f;
    }
    for (int ch = 0; ch < 3; ++ch) {
        float lx = base[3][ch];
        float lz = base[2][ch];
        sh[3][ch] = lx * c - lz * s;
        sh[2][ch] = lx * s + lz * c;
    }
}

bool create_dynamic_cb(ID3D11Device* dev, UINT byte_width, ComPtr<ID3D11Buffer>& out) {
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth      = byte_width;
    bd.Usage          = D3D11_USAGE_DYNAMIC;
    bd.BindFlags      = D3D11_BIND_CONSTANT_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    return SUCCEEDED(dev->CreateBuffer(&bd, nullptr, out.ReleaseAndGetAddressOf()));
}

}

bool GpuRenderer::stat_file_w(const std::wstring& path, FileStamp& out) noexcept {
    out = FileStamp{};
    if (path.empty()) return false;
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) {
        return false;
    }
    out.mtime = (static_cast<uint64_t>(fad.ftLastWriteTime.dwHighDateTime) << 32u) |
                 static_cast<uint64_t>(fad.ftLastWriteTime.dwLowDateTime);
    out.size  = (static_cast<uint64_t>(fad.nFileSizeHigh) << 32u) |
                 static_cast<uint64_t>(fad.nFileSizeLow);
    return true;
}

std::wstring GpuRenderer::canonical_key_w(const std::wstring& path) {
    if (path.empty()) return {};
    DWORD need = GetFullPathNameW(path.c_str(), 0, nullptr, nullptr);
    std::wstring full = path;
    if (need > 0 && need < 32768) {
        std::wstring buf(need, L'\0');
        DWORD got = GetFullPathNameW(path.c_str(), need, buf.data(), nullptr);
        if (got > 0 && got < need) {
            buf.resize(got);
            full = std::move(buf);
        }
    }
    for (wchar_t& ch : full) {
        if (ch == L'/') ch = L'\\';
        if (ch >= L'A' && ch <= L'Z') ch = static_cast<wchar_t>(ch - L'A' + L'a');
    }
    return full;
}

bool GpuRenderer::preload_model_cpu(const std::wstring& path) {
    if (path.empty()) return false;
    FileStamp st{};
    if (!stat_file_w(path, st)) return false;
    std::wstring key = canonical_key_w(path);

    {
        std::lock_guard<std::mutex> lk(m_cpu_mtx);
        auto it = m_cpu_cache.find(key);
        if (it != m_cpu_cache.end() && it->second.stamp == st && it->second.data && it->second.data->valid) {
            it->second.last_tick = ++m_cpu_tick;
            return true;
        }
    }

    auto loaded = std::make_shared<CpuModelData>();
    if (!load_model_from_file(path, *loaded) || !loaded->valid) {
        return false;
    }

    std::lock_guard<std::mutex> lk(m_cpu_mtx);
    while (m_cpu_cache.size() >= 16) {
        auto oldest = m_cpu_cache.begin();
        for (auto it = m_cpu_cache.begin(); it != m_cpu_cache.end(); ++it) {
            if (it->second.last_tick < oldest->second.last_tick) oldest = it;
        }
        m_cpu_cache.erase(oldest);
    }
    m_cpu_cache[key] = CpuCachedModel{ st, ++m_cpu_tick, std::move(loaded) };
    return true;
}

MeshInfoSummary GpuRenderer::get_mesh_info_cpu(const std::wstring& path) {
    MeshInfoSummary empty{};
    if (path.empty()) return empty;
    if (!preload_model_cpu(path)) return empty;
    std::wstring key = canonical_key_w(path);
    std::lock_guard<std::mutex> lk(m_cpu_mtx);
    auto it = m_cpu_cache.find(key);
    if (it == m_cpu_cache.end() || !it->second.data) return empty;
    return summarize_model(*it->second.data);
}

bool GpuRenderer::create_default_textures_locked() {
    auto make_1x1 = [&](uint32_t rgba, ComPtr<ID3D11Texture2D>& tex, ComPtr<ID3D11ShaderResourceView>& srv) -> bool {
        D3D11_TEXTURE2D_DESC td{};
        td.Width            = 1;
        td.Height           = 1;
        td.MipLevels        = 1;
        td.ArraySize        = 1;
        td.Format           = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage            = D3D11_USAGE_IMMUTABLE;
        td.BindFlags        = D3D11_BIND_SHADER_RESOURCE;

        D3D11_SUBRESOURCE_DATA init{};
        init.pSysMem     = &rgba;
        init.SysMemPitch = 4;
        if (FAILED(m_device->CreateTexture2D(&td, &init, tex.ReleaseAndGetAddressOf()))) return false;
        if (FAILED(m_device->CreateShaderResourceView(tex.Get(), nullptr, srv.ReleaseAndGetAddressOf()))) return false;
        return true;
    };

    if (!make_1x1(0xFFFFFFFFu, m_def_white_tex, m_def_white_srv)) return false;
    if (!make_1x1(0xFFFF8080u, m_def_normal_tex, m_def_normal_srv)) return false;
    return true;
}

bool GpuRenderer::create_shadow_map_locked() {
    D3D11_TEXTURE2D_DESC td{};
    td.Width            = kShadowMapSize;
    td.Height           = kShadowMapSize;
    td.MipLevels        = 1;
    td.ArraySize        = 1;
    td.Format           = DXGI_FORMAT_R32_TYPELESS;
    td.SampleDesc.Count = 1;
    td.Usage            = D3D11_USAGE_DEFAULT;
    td.BindFlags        = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(m_device->CreateTexture2D(&td, nullptr, m_shadow_tex.ReleaseAndGetAddressOf()))) return false;

    D3D11_DEPTH_STENCIL_VIEW_DESC dsvd{};
    dsvd.Format        = DXGI_FORMAT_D32_FLOAT;
    dsvd.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
    if (FAILED(m_device->CreateDepthStencilView(m_shadow_tex.Get(), &dsvd, m_shadow_dsv.ReleaseAndGetAddressOf()))) return false;

    D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
    srvd.Format                    = DXGI_FORMAT_R32_FLOAT;
    srvd.ViewDimension             = D3D11_SRV_DIMENSION_TEXTURE2D;
    srvd.Texture2D.MipLevels       = 1;
    srvd.Texture2D.MostDetailedMip = 0;
    if (FAILED(m_device->CreateShaderResourceView(m_shadow_tex.Get(), &srvd, m_shadow_srv.ReleaseAndGetAddressOf()))) return false;
    return true;
}

bool GpuRenderer::ensure_device_locked(ID3D11Device* dev) {
    if (!dev) return false;
    if (FAILED(dev->GetDeviceRemovedReason())) {
        release_device_resources_locked();
        return false;
    }
    if (m_device_ready && m_device.Get() == dev) {
        return true;
    }

    auto fail = [&]() -> bool {
        release_device_resources_locked();
        return false;
    };

    release_device_resources_locked();
    m_device = dev;

    if (FAILED(dev->CreateVertexShader(g_pbr_shadow_vs_dxbc, sizeof(g_pbr_shadow_vs_dxbc), nullptr, m_vs_shadow.GetAddressOf()))) return fail();
    if (FAILED(dev->CreateVertexShader(g_pbr_main_vs_dxbc, sizeof(g_pbr_main_vs_dxbc), nullptr, m_vs_main.GetAddressOf()))) return fail();
    if (FAILED(dev->CreatePixelShader(g_pbr_main_ps_dxbc, sizeof(g_pbr_main_ps_dxbc), nullptr, m_ps_main.GetAddressOf()))) return fail();
    if (FAILED(dev->CreatePixelShader(g_wireframe_ps_dxbc, sizeof(g_wireframe_ps_dxbc), nullptr, m_ps_wireframe.GetAddressOf()))) return fail();
    if (FAILED(dev->CreateVertexShader(g_fullscreen_vs_dxbc, sizeof(g_fullscreen_vs_dxbc), nullptr, m_vs_fullscreen.GetAddressOf()))) return fail();
    if (FAILED(dev->CreatePixelShader(g_blit_ps_dxbc, sizeof(g_blit_ps_dxbc), nullptr, m_ps_blit.GetAddressOf()))) return fail();

    const D3D11_INPUT_ELEMENT_DESC layout[] = {
        { "POSITION",     0, DXGI_FORMAT_R32G32B32_FLOAT,    0,  0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "NORMAL",       0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TANGENT",      0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD",     0, DXGI_FORMAT_R32G32_FLOAT,       0, 40, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "COLOR",        0, DXGI_FORMAT_R8G8B8A8_UNORM,     0, 48, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "BLENDINDICES", 0, DXGI_FORMAT_R8G8B8A8_UINT,      0, 52, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "BLENDWEIGHT",  0, DXGI_FORMAT_R8G8B8A8_UNORM,     0, 56, D3D11_INPUT_PER_VERTEX_DATA, 0 },
    };
    if (FAILED(dev->CreateInputLayout(layout, static_cast<UINT>(sizeof(layout) / sizeof(layout[0])),
                                      g_pbr_main_vs_dxbc, sizeof(g_pbr_main_vs_dxbc),
                                      m_input_layout.GetAddressOf()))) {
        return fail();
    }

    if (!create_dynamic_cb(dev, sizeof(CBFrame),    m_cb_frame))    return fail();
    if (!create_dynamic_cb(dev, sizeof(CBObject),   m_cb_object))   return fail();
    if (!create_dynamic_cb(dev, sizeof(CBMaterial), m_cb_material)) return fail();
    if (!create_dynamic_cb(dev, sizeof(CBBones),    m_cb_bones))    return fail();

    {
        D3D11_SAMPLER_DESC sd{};
        sd.Filter         = D3D11_FILTER_ANISOTROPIC;
        sd.AddressU       = D3D11_TEXTURE_ADDRESS_WRAP;
        sd.AddressV       = D3D11_TEXTURE_ADDRESS_WRAP;
        sd.AddressW       = D3D11_TEXTURE_ADDRESS_WRAP;
        sd.MaxAnisotropy  = 8;
        sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
        sd.MinLOD         = 0.0f;
        sd.MaxLOD         = D3D11_FLOAT32_MAX;
        if (FAILED(dev->CreateSamplerState(&sd, m_samp_pbr.GetAddressOf()))) return fail();
    }
    {
        D3D11_SAMPLER_DESC sd{};
        sd.Filter         = D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
        sd.AddressU       = D3D11_TEXTURE_ADDRESS_BORDER;
        sd.AddressV       = D3D11_TEXTURE_ADDRESS_BORDER;
        sd.AddressW       = D3D11_TEXTURE_ADDRESS_BORDER;
        sd.BorderColor[0] = sd.BorderColor[1] = sd.BorderColor[2] = sd.BorderColor[3] = 1.0f;
        sd.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL;
        sd.MinLOD         = 0.0f;
        sd.MaxLOD         = D3D11_FLOAT32_MAX;
        if (FAILED(dev->CreateSamplerState(&sd, m_samp_shadow.GetAddressOf()))) return fail();
    }
    {
        D3D11_SAMPLER_DESC sd{};
        sd.Filter         = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sd.AddressU       = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.AddressV       = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.AddressW       = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
        sd.MinLOD         = 0.0f;
        sd.MaxLOD         = D3D11_FLOAT32_MAX;
        if (FAILED(dev->CreateSamplerState(&sd, m_samp_linear_clamp.GetAddressOf()))) return fail();
    }

    {
        D3D11_RASTERIZER_DESC rd{};
        rd.FillMode              = D3D11_FILL_SOLID;
        rd.CullMode              = D3D11_CULL_BACK;
        rd.FrontCounterClockwise = TRUE;
        rd.DepthClipEnable       = TRUE;
        rd.MultisampleEnable     = TRUE;
        rd.AntialiasedLineEnable = TRUE;
        if (FAILED(dev->CreateRasterizerState(&rd, m_rs_cull_back.GetAddressOf()))) return fail();

        rd.CullMode = D3D11_CULL_NONE;
        if (FAILED(dev->CreateRasterizerState(&rd, m_rs_cull_none.GetAddressOf()))) return fail();

        rd.FillMode = D3D11_FILL_WIREFRAME;
        rd.CullMode = D3D11_CULL_NONE;
        if (FAILED(dev->CreateRasterizerState(&rd, m_rs_wireframe.GetAddressOf()))) return fail();

        D3D11_RASTERIZER_DESC sd{};
        sd.FillMode              = D3D11_FILL_SOLID;
        sd.CullMode              = D3D11_CULL_NONE;
        sd.FrontCounterClockwise = TRUE;
        sd.DepthBias             = 250;
        sd.DepthBiasClamp        = 0.02f;
        sd.SlopeScaledDepthBias  = 1.75f;
        sd.DepthClipEnable       = TRUE;
        if (FAILED(dev->CreateRasterizerState(&sd, m_rs_shadow.GetAddressOf()))) return fail();
    }

    {
        D3D11_DEPTH_STENCIL_DESC ds{};
        ds.DepthEnable    = TRUE;
        ds.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
        ds.DepthFunc      = D3D11_COMPARISON_LESS_EQUAL;
        if (FAILED(dev->CreateDepthStencilState(&ds, m_ds_opaque.GetAddressOf()))) return fail();

        ds.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
        if (FAILED(dev->CreateDepthStencilState(&ds, m_ds_blend.GetAddressOf()))) return fail();

        ds.DepthEnable = FALSE;
        ds.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
        if (FAILED(dev->CreateDepthStencilState(&ds, m_ds_none.GetAddressOf()))) return fail();
    }

    // 7. Blend States (IndependentBlendEnable so RT1 linear depth is never alpha-blended!)
    {
        D3D11_BLEND_DESC bd{};
        bd.IndependentBlendEnable = TRUE;
        bd.RenderTarget[0].BlendEnable           = FALSE;
        bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        bd.RenderTarget[1].BlendEnable           = FALSE;
        bd.RenderTarget[1].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_RED;
        if (FAILED(dev->CreateBlendState(&bd, m_bs_opaque.GetAddressOf()))) return fail();

        bd.RenderTarget[0].BlendEnable           = TRUE;
        bd.RenderTarget[0].SrcBlend              = D3D11_BLEND_ONE;
        bd.RenderTarget[0].DestBlend             = D3D11_BLEND_INV_SRC_ALPHA;
        bd.RenderTarget[0].BlendOp               = D3D11_BLEND_OP_ADD;
        bd.RenderTarget[0].SrcBlendAlpha         = D3D11_BLEND_ONE;
        bd.RenderTarget[0].DestBlendAlpha        = D3D11_BLEND_INV_SRC_ALPHA;
        bd.RenderTarget[0].BlendOpAlpha          = D3D11_BLEND_OP_ADD;
        bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        bd.RenderTarget[1].BlendEnable           = FALSE;
        bd.RenderTarget[1].RenderTargetWriteMask = 0;
        if (FAILED(dev->CreateBlendState(&bd, m_bs_premul_alpha.GetAddressOf()))) return fail();
    }

    // 8. Check 4xMSAA support on FP16 & R32F & D32F
    m_msaa_samples = 1;
    for (UINT cand : { 4u, 2u }) {
        UINT q_col = 0, q_dep = 0, q_dsv = 0;
        if (SUCCEEDED(dev->CheckMultisampleQualityLevels(DXGI_FORMAT_R16G16B16A16_FLOAT, cand, &q_col)) && q_col > 0 &&
            SUCCEEDED(dev->CheckMultisampleQualityLevels(DXGI_FORMAT_R32_FLOAT, cand, &q_dep)) && q_dep > 0 &&
            SUCCEEDED(dev->CheckMultisampleQualityLevels(DXGI_FORMAT_D32_FLOAT, cand, &q_dsv)) && q_dsv > 0) {
            m_msaa_samples = cand;
            break;
        }
    }

    if (!create_default_textures_locked()) return fail();
    if (!create_shadow_map_locked()) return fail();
    m_device_ready = true;
    return true;
}

void GpuRenderer::release_rt_resources_locked() {
    m_msaa_color_rtv.Reset();
    m_msaa_color.Reset();
    m_msaa_depth_lin_rtv.Reset();
    m_msaa_depth_lin.Reset();
    m_msaa_dsv.Reset();
    m_msaa_ds.Reset();
    m_resolved_color_srv.Reset();
    m_resolved_color.Reset();
    m_resolved_depth_srv.Reset();
    m_resolved_depth.Reset();
    m_rt_width  = 0;
    m_rt_height = 0;
    m_rt_bytes  = 0;
}

void GpuRenderer::release_device_resources_locked() {
    m_device_ready = false;
    m_proc_models.clear();
    m_file_models.clear();
    m_model_bytes = 0;

    release_rt_resources_locked();

    m_shadow_srv.Reset();
    m_shadow_dsv.Reset();
    m_shadow_tex.Reset();

    m_def_normal_srv.Reset();
    m_def_normal_tex.Reset();
    m_def_white_srv.Reset();
    m_def_white_tex.Reset();

    m_bs_premul_alpha.Reset();
    m_bs_opaque.Reset();
    m_ds_none.Reset();
    m_ds_blend.Reset();
    m_ds_opaque.Reset();
    m_rs_shadow.Reset();
    m_rs_wireframe.Reset();
    m_rs_cull_none.Reset();
    m_rs_cull_back.Reset();
    m_samp_linear_clamp.Reset();
    m_samp_shadow.Reset();
    m_samp_pbr.Reset();
    m_cb_bones.Reset();
    m_cb_material.Reset();
    m_cb_object.Reset();
    m_cb_frame.Reset();
    m_input_layout.Reset();
    m_ps_blit.Reset();
    m_vs_fullscreen.Reset();
    m_ps_wireframe.Reset();
    m_ps_main.Reset();
    m_vs_main.Reset();
    m_vs_shadow.Reset();
    m_device.Reset();
}

bool GpuRenderer::ensure_render_targets_locked(uint32_t width, uint32_t height) {
    if (width == 0 || height == 0 || width > kMaxCanvasDim || height > kMaxCanvasDim) return false;
    if (m_rt_width == width && m_rt_height == height && m_msaa_color_rtv && m_msaa_dsv && m_resolved_depth_srv) {
        return true;
    }

    release_rt_resources_locked();

    // 1. 4xMSAA FP16 HDR Color Target
    {
        D3D11_TEXTURE2D_DESC td{};
        td.Width              = width;
        td.Height             = height;
        td.MipLevels          = 1;
        td.ArraySize          = 1;
        td.Format             = DXGI_FORMAT_R16G16B16A16_FLOAT;
        td.SampleDesc.Count   = m_msaa_samples;
        td.Usage              = D3D11_USAGE_DEFAULT;
        td.BindFlags          = D3D11_BIND_RENDER_TARGET;
        if (FAILED(m_device->CreateTexture2D(&td, nullptr, m_msaa_color.GetAddressOf()))) return false;
        if (FAILED(m_device->CreateRenderTargetView(m_msaa_color.Get(), nullptr, m_msaa_color_rtv.GetAddressOf()))) return false;
    }

    {
        D3D11_TEXTURE2D_DESC td{};
        td.Width              = width;
        td.Height             = height;
        td.MipLevels          = 1;
        td.ArraySize          = 1;
        td.Format             = DXGI_FORMAT_R32_FLOAT;
        td.SampleDesc.Count   = m_msaa_samples;
        td.Usage              = D3D11_USAGE_DEFAULT;
        td.BindFlags          = D3D11_BIND_RENDER_TARGET;
        if (FAILED(m_device->CreateTexture2D(&td, nullptr, m_msaa_depth_lin.GetAddressOf()))) return false;
        if (FAILED(m_device->CreateRenderTargetView(m_msaa_depth_lin.Get(), nullptr, m_msaa_depth_lin_rtv.GetAddressOf()))) return false;
    }

    {
        D3D11_TEXTURE2D_DESC td{};
        td.Width              = width;
        td.Height             = height;
        td.MipLevels          = 1;
        td.ArraySize          = 1;
        td.Format             = DXGI_FORMAT_D32_FLOAT;
        td.SampleDesc.Count   = m_msaa_samples;
        td.Usage              = D3D11_USAGE_DEFAULT;
        td.BindFlags          = D3D11_BIND_DEPTH_STENCIL;
        if (FAILED(m_device->CreateTexture2D(&td, nullptr, m_msaa_ds.GetAddressOf()))) return false;
        if (FAILED(m_device->CreateDepthStencilView(m_msaa_ds.Get(), nullptr, m_msaa_dsv.GetAddressOf()))) return false;
    }

    {
        D3D11_TEXTURE2D_DESC td{};
        td.Width              = width;
        td.Height             = height;
        td.MipLevels          = 1;
        td.ArraySize          = 1;
        td.Format             = DXGI_FORMAT_R32_FLOAT;
        td.SampleDesc.Count   = 1;
        td.Usage              = D3D11_USAGE_DEFAULT;
        td.BindFlags          = D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(m_device->CreateTexture2D(&td, nullptr, m_resolved_depth.GetAddressOf()))) return false;
        if (FAILED(m_device->CreateShaderResourceView(m_resolved_depth.Get(), nullptr, m_resolved_depth_srv.GetAddressOf()))) return false;
    }

    m_rt_width  = width;
    m_rt_height = height;
    uint64_t px = static_cast<uint64_t>(width) * static_cast<uint64_t>(height);
    m_rt_bytes  = px * (static_cast<uint64_t>(m_msaa_samples) * (8ULL + 4ULL + 4ULL) + 4ULL);
    return true;
}

bool GpuRenderer::upload_model_to_gpu_locked(ID3D11DeviceContext* ctx, const CpuModelData& cpu, const FileStamp& stamp, GpuModel& out) {
    out = GpuModel{};
    if (!cpu.valid || cpu.vertices.empty() || cpu.indices.size() < 3) return false;

    uint64_t vb_bytes = cpu.vertices.size() * sizeof(Vertex3D);
    uint64_t ib_bytes = cpu.indices.size() * sizeof(uint32_t);
    if (vb_bytes > 0x7FFFFFFFULL || ib_bytes > 0x7FFFFFFFULL) return false;

    {
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = static_cast<UINT>(vb_bytes);
        bd.Usage     = D3D11_USAGE_IMMUTABLE;
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        D3D11_SUBRESOURCE_DATA init{ cpu.vertices.data(), 0, 0 };
        if (FAILED(m_device->CreateBuffer(&bd, &init, out.vb.GetAddressOf()))) return false;
    }

    {
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = static_cast<UINT>(ib_bytes);
        bd.Usage     = D3D11_USAGE_IMMUTABLE;
        bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
        D3D11_SUBRESOURCE_DATA init{ cpu.indices.data(), 0, 0 };
        if (FAILED(m_device->CreateBuffer(&bd, &init, out.ib.GetAddressOf()))) return false;
    }

    uint64_t total_vram = vb_bytes + ib_bytes;

    out.textures.resize(cpu.textures.size());
    for (size_t i = 0; i < cpu.textures.size(); ++i) {
        const auto& ct = cpu.textures[i];
        if (ct.width == 0 || ct.height == 0 || ct.rgba8.size() < static_cast<size_t>(ct.width) * ct.height * 4u) {
            continue;
        }
        D3D11_TEXTURE2D_DESC td{};
        td.Width            = ct.width;
        td.Height           = ct.height;
        td.MipLevels        = 0;
        td.ArraySize        = 1;
        td.Format           = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage            = D3D11_USAGE_DEFAULT;
        td.BindFlags        = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        td.MiscFlags        = D3D11_RESOURCE_MISC_GENERATE_MIPS;

        ComPtr<ID3D11Texture2D> tex;
        ComPtr<ID3D11ShaderResourceView> srv;
        if (SUCCEEDED(m_device->CreateTexture2D(&td, nullptr, tex.GetAddressOf())) &&
            SUCCEEDED(m_device->CreateShaderResourceView(tex.Get(), nullptr, srv.GetAddressOf()))) {
            ctx->UpdateSubresource(tex.Get(), 0, nullptr, ct.rgba8.data(), ct.width * 4u, 0);
            ctx->GenerateMips(srv.Get());
            uint64_t tb = (static_cast<uint64_t>(ct.width) * ct.height * 4ULL * 4ULL) / 3ULL;
            out.textures[i].tex   = std::move(tex);
            out.textures[i].srv   = std::move(srv);
            out.textures[i].bytes = tb;
            total_vram += tb;
        }
    }

    out.stamp      = stamp;
    out.last_tick  = ++m_gpu_tick;
    out.vram_bytes = total_vram;
    out.materials  = cpu.materials;
    out.submeshes  = cpu.submeshes;
    out.skeleton   = cpu.skeleton;
    std::memcpy(out.center,   cpu.center,   sizeof(out.center));
    std::memcpy(out.bbox_min, cpu.bbox_min, sizeof(out.bbox_min));
    std::memcpy(out.bbox_max, cpu.bbox_max, sizeof(out.bbox_max));
    out.radius     = cpu.radius;
    return true;
}

void GpuRenderer::evict_gpu_models_to_budget_locked(uint64_t incoming_bytes) {
    while (!m_file_models.empty() && (m_model_bytes + m_rt_bytes + incoming_bytes) > kDefaultVramBudget) {
        auto oldest = m_file_models.begin();
        for (auto it = m_file_models.begin(); it != m_file_models.end(); ++it) {
            if (it->second->last_tick < oldest->second->last_tick) oldest = it;
        }
        m_model_bytes -= (std::min)(m_model_bytes, oldest->second->vram_bytes);
        m_file_models.erase(oldest);
    }
}

GpuRenderer::GpuModel* GpuRenderer::get_or_upload_procedural_locked(ID3D11DeviceContext* ctx, ProceduralMeshType type) {
    int key = static_cast<int>(type);
    auto it = m_proc_models.find(key);
    if (it != m_proc_models.end()) {
        it->second->last_tick = ++m_gpu_tick;
        return it->second.get();
    }

    CpuModelData cpu;
    if (!build_procedural_mesh(type, cpu)) return nullptr;

    auto gm = std::make_unique<GpuModel>();
    if (!upload_model_to_gpu_locked(ctx, cpu, FileStamp{}, *gm)) return nullptr;
    m_model_bytes += gm->vram_bytes;
    GpuModel* ptr = gm.get();
    m_proc_models.emplace(key, std::move(gm));
    return ptr;
}

GpuRenderer::GpuModel* GpuRenderer::get_or_upload_file_model_locked(ID3D11DeviceContext* ctx, const std::wstring& path) {
    if (path.empty()) return nullptr;
    FileStamp st{};
    if (!stat_file_w(path, st)) return nullptr;
    std::wstring key = canonical_key_w(path);

    auto it = m_file_models.find(key);
    if (it != m_file_models.end() && it->second->stamp == st) {
        it->second->last_tick = ++m_gpu_tick;
        return it->second.get();
    }

    std::shared_ptr<CpuModelData> cpu_data;
    {
        std::lock_guard<std::mutex> clk(m_cpu_mtx);
        auto cit = m_cpu_cache.find(key);
        if (cit != m_cpu_cache.end() && cit->second.stamp == st && cit->second.data && cit->second.data->valid) {
            cpu_data = cit->second.data;
        }
    }
    if (!cpu_data) {
        cpu_data = std::make_shared<CpuModelData>();
        if (!load_model_from_file(path, *cpu_data) || !cpu_data->valid) {
            return nullptr;
        }
    }

    if (it != m_file_models.end()) {
        m_model_bytes -= (std::min)(m_model_bytes, it->second->vram_bytes);
        m_file_models.erase(it);
    }

    uint64_t est_bytes = cpu_data->vertices.size() * sizeof(Vertex3D) + cpu_data->indices.size() * sizeof(uint32_t);
    evict_gpu_models_to_budget_locked(est_bytes);

    auto gm = std::make_unique<GpuModel>();
    if (!upload_model_to_gpu_locked(ctx, *cpu_data, st, *gm)) return nullptr;
    m_model_bytes += gm->vram_bytes;
    GpuModel* ptr = gm.get();
    m_file_models.emplace(key, std::move(gm));
    return ptr;
}

bool GpuRenderer::update_cb_locked(ID3D11DeviceContext* ctx, ID3D11Buffer* cb, const void* data, size_t bytes) {
    if (!ctx || !cb || !data || bytes == 0) return false;
    D3D11_MAPPED_SUBRESOURCE map{};
    if (FAILED(ctx->Map(cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &map))) return false;
    std::memcpy(map.pData, data, bytes);
    ctx->Unmap(cb, 0);
    return true;
}

void GpuRenderer::draw_model_shadow_locked(
    ID3D11DeviceContext* ctx,
    const GpuModel& model,
    const XMMATRIX& world,
    bool use_skinning,
    uint32_t bone_count)
{
    CBObject cbo{};
    XMStoreFloat4x4(&cbo.world, world);
    XMStoreFloat4x4(&cbo.world_inv_transpose, XMMatrixIdentity());
    cbo.obj_flags[0] = use_skinning ? 1u : 0u;
    cbo.obj_flags[1] = bone_count;
    cbo.obj_flags[2] = 0u;
    cbo.obj_flags[3] = 0u;
    if (!update_cb_locked(ctx, m_cb_object.Get(), &cbo, sizeof(cbo))) return;

    UINT stride = sizeof(Vertex3D);
    UINT offset = 0;
    ID3D11Buffer* vb = model.vb.Get();
    ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
    ctx->IASetIndexBuffer(model.ib.Get(), DXGI_FORMAT_R32_UINT, 0);

    for (const auto& sub : model.submeshes) {
        if (sub.index_count < 3) continue;
        const auto& mat = (sub.material_index >= 0 && static_cast<size_t>(sub.material_index) < model.materials.size())
            ? model.materials[static_cast<size_t>(sub.material_index)]
            : model.materials[0];
        if (mat.alpha_mode == AlphaMode::Blend && mat.base_color[3] < 0.25f) continue;
        ctx->DrawIndexed(sub.index_count, sub.index_offset, 0);
    }
}

void GpuRenderer::draw_model_main_locked(
    ID3D11DeviceContext* ctx,
    const GpuModel& model,
    const XMMATRIX& world,
    const RenderRequest& req,
    bool is_ground,
    bool use_skinning,
    uint32_t bone_count,
    bool alpha_blend_pass)
{
    CBObject cbo{};
    XMStoreFloat4x4(&cbo.world, world);
    XMVECTOR det{};
    XMMATRIX inv = XMMatrixInverse(&det, world);
    XMMATRIX inv_t = (std::abs(XMVectorGetX(det)) > 1e-8f) ? XMMatrixTranspose(inv) : XMMatrixIdentity();
    XMStoreFloat4x4(&cbo.world_inv_transpose, inv_t);
    cbo.obj_flags[0] = use_skinning ? 1u : 0u;
    cbo.obj_flags[1] = bone_count;
    cbo.obj_flags[2] = 1u;
    cbo.obj_flags[3] = 0u;
    if (!update_cb_locked(ctx, m_cb_object.Get(), &cbo, sizeof(cbo))) return;

    UINT stride = sizeof(Vertex3D);
    UINT offset = 0;
    ID3D11Buffer* vb = model.vb.Get();
    ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
    ctx->IASetIndexBuffer(model.ib.Get(), DXGI_FORMAT_R32_UINT, 0);

    const bool is_wire = (req.shading_mode == 1);

    for (const auto& sub : model.submeshes) {
        if (sub.index_count < 3) continue;
        const auto& mat = (sub.material_index >= 0 && static_cast<size_t>(sub.material_index) < model.materials.size())
            ? model.materials[static_cast<size_t>(sub.material_index)]
            : model.materials[0];

        bool sub_is_blend = (mat.alpha_mode == AlphaMode::Blend) || (!is_ground && req.opacity < 0.995f);
        if (sub_is_blend != alpha_blend_pass) continue;

        CBMaterial cbm{};
        if (is_ground) {
            cbm.base_color[0]     = mat.base_color[0];
            cbm.base_color[1]     = mat.base_color[1];
            cbm.base_color[2]     = mat.base_color[2];
            cbm.base_color[3]     = 1.0f;
            cbm.pbr_factors[0]    = mat.metallic;
            cbm.pbr_factors[1]    = mat.roughness;
            cbm.pbr_factors[2]    = 0.0f;
            cbm.pbr_factors[3]    = 0.0f;
            cbm.coat_irid[0]      = 0.08f;
            cbm.coat_irid[1]      = 0.25f;
            cbm.coat_irid[2]      = 0.0f;
            cbm.coat_irid[3]      = 400.0f;
            cbm.emissive_alpha[0] = cbm.emissive_alpha[1] = cbm.emissive_alpha[2] = 0.0f;
            cbm.emissive_alpha[3] = 0.0f;
        } else if (req.override_material) {
            cbm.base_color[0]     = srgb_to_linear_scalar(req.albedo_rgb[0]);
            cbm.base_color[1]     = srgb_to_linear_scalar(req.albedo_rgb[1]);
            cbm.base_color[2]     = srgb_to_linear_scalar(req.albedo_rgb[2]);
            cbm.base_color[3]     = clamp_f(req.opacity, 0.0f, 1.0f);
            cbm.pbr_factors[0]    = clamp_f(req.metallic, 0.0f, 1.0f);
            cbm.pbr_factors[1]    = clamp_f(req.roughness, 0.045f, 1.0f);
            cbm.pbr_factors[2]    = clamp_f(req.anisotropy, -0.95f, 0.95f);
            cbm.pbr_factors[3]    = clamp_f(req.normal_strength, 0.0f, 3.0f);
            cbm.coat_irid[0]      = clamp_f(req.clearcoat, 0.0f, 1.0f);
            cbm.coat_irid[1]      = clamp_f(req.clearcoat_roughness, 0.045f, 1.0f);
            cbm.coat_irid[2]      = clamp_f(req.iridescence, 0.0f, 1.0f);
            cbm.coat_irid[3]      = clamp_f(req.film_thickness_nm, 100.0f, 1200.0f);
            cbm.emissive_alpha[0] = mat.emissive[0] * req.emissive_boost;
            cbm.emissive_alpha[1] = mat.emissive[1] * req.emissive_boost;
            cbm.emissive_alpha[2] = mat.emissive[2] * req.emissive_boost;
            cbm.emissive_alpha[3] = (mat.alpha_mode == AlphaMode::Mask) ? mat.alpha_cutoff : 0.0f;
        } else {
            cbm.base_color[0]     = mat.base_color[0];
            cbm.base_color[1]     = mat.base_color[1];
            cbm.base_color[2]     = mat.base_color[2];
            cbm.base_color[3]     = clamp_f(mat.base_color[3] * req.opacity, 0.0f, 1.0f);
            cbm.pbr_factors[0]    = clamp_f(mat.metallic, 0.0f, 1.0f);
            cbm.pbr_factors[1]    = clamp_f(mat.roughness, 0.045f, 1.0f);
            cbm.pbr_factors[2]    = clamp_f(req.anisotropy, -0.95f, 0.95f);
            cbm.pbr_factors[3]    = clamp_f(mat.normal_scale * req.normal_strength, 0.0f, 3.0f);
            cbm.coat_irid[0]      = clamp_f(req.clearcoat, 0.0f, 1.0f);
            cbm.coat_irid[1]      = clamp_f(req.clearcoat_roughness, 0.045f, 1.0f);
            cbm.coat_irid[2]      = clamp_f(req.iridescence, 0.0f, 1.0f);
            cbm.coat_irid[3]      = clamp_f(req.film_thickness_nm, 100.0f, 1200.0f);
            cbm.emissive_alpha[0] = mat.emissive[0] * req.emissive_boost;
            cbm.emissive_alpha[1] = mat.emissive[1] * req.emissive_boost;
            cbm.emissive_alpha[2] = mat.emissive[2] * req.emissive_boost;
            cbm.emissive_alpha[3] = (mat.alpha_mode == AlphaMode::Mask) ? mat.alpha_cutoff : 0.0f;
        }

        cbm.wire_color[0] = req.wire_color_rgb[0];
        cbm.wire_color[1] = req.wire_color_rgb[1];
        cbm.wire_color[2] = req.wire_color_rgb[2];
        cbm.wire_color[3] = clamp_f(req.iridescence_ior, 1.05f, 2.5f);

        auto pick_srv = [&](int tidx, ID3D11ShaderResourceView* def_srv, uint32_t& flag) -> ID3D11ShaderResourceView* {
            if (!is_ground && tidx >= 0 && static_cast<size_t>(tidx) < model.textures.size() && model.textures[static_cast<size_t>(tidx)].srv) {
                flag = 1u;
                return model.textures[static_cast<size_t>(tidx)].srv.Get();
            }
            flag = 0u;
            return def_srv;
        };

        ID3D11ShaderResourceView* srvs[5] = {
            pick_srv(mat.albedo_tex,   m_def_white_srv.Get(),  cbm.mat_flags[0]),
            pick_srv(mat.normal_tex,   m_def_normal_srv.Get(), cbm.mat_flags[1]),
            pick_srv(mat.mr_tex,       m_def_white_srv.Get(),  cbm.mat_flags[2]),
            pick_srv(mat.emissive_tex, m_def_white_srv.Get(),  cbm.mat_flags[3]),
            m_shadow_srv.Get()
        };

        if (!update_cb_locked(ctx, m_cb_material.Get(), &cbm, sizeof(cbm))) continue;

        ctx->PSSetShaderResources(0, 5, srvs);
        if (is_wire) {
            ctx->RSSetState(m_rs_wireframe.Get());
        } else {
            ctx->RSSetState(mat.double_sided ? m_rs_cull_none.Get() : m_rs_cull_back.Get());
        }
        ctx->DrawIndexed(sub.index_count, sub.index_offset, 0);
    }
}

bool GpuRenderer::render(ID3D11Texture2D* target_tex, const RenderRequest& req) {
    if (!target_tex) return false;

    D3D11_TEXTURE2D_DESC target_desc{};
    target_tex->GetDesc(&target_desc);
    if (target_desc.Width == 0 || target_desc.Height == 0 ||
        target_desc.Width > kMaxCanvasDim || target_desc.Height > kMaxCanvasDim) {
        return false;
    }

    ComPtr<ID3D11Device> dev;
    target_tex->GetDevice(dev.GetAddressOf());
    if (!dev) return false;
    ComPtr<ID3D11DeviceContext> ctx;
    dev->GetImmediateContext(ctx.GetAddressOf());
    if (!ctx) return false;

    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    if (!ensure_device_locked(dev.Get())) return false;
    if (!ensure_render_targets_locked(target_desc.Width, target_desc.Height)) return false;

    // Acquire RAII Full Pipeline State Guard (saves IA/VS/PS/RS/OM, restores on exit!)
    D3D11StateGuard guard(ctx.Get());

    GpuModel* model = nullptr;
    if (req.model_type == ProceduralMeshType::External && !req.model_path.empty()) {
        model = get_or_upload_file_model_locked(ctx.Get(), req.model_path);
    }
    if (!model) {
        ProceduralMeshType fallback = (req.model_type == ProceduralMeshType::External)
            ? ProceduralMeshType::Sphere
            : req.model_type;
        model = get_or_upload_procedural_locked(ctx.Get(), fallback);
    }
    if (!model) return false;

    GpuModel* ground_model = nullptr;
    if (req.ground_plane) {
        ground_model = get_or_upload_procedural_locked(ctx.Get(), ProceduralMeshType::GroundPlane);
    }

    XMMATRIX norm_m = XMMatrixIdentity();
    if (req.auto_normalize && model->radius > 1e-4f) {
        float inv_r = 1.15f / model->radius;
        norm_m = XMMatrixTranslation(-model->center[0], -model->center[1], -model->center[2]) *
                 XMMatrixScaling(inv_r, inv_r, inv_r);
    }
    float sc = clamp_f(req.scale, 0.001f, 100.0f);
    XMMATRIX user_m = XMMatrixScaling(sc, sc, sc) *
                      XMMatrixRotationRollPitchYaw(req.rx * kDegToRad, req.ry * kDegToRad, req.rz * kDegToRad) *
                      XMMatrixTranslation(req.tx, req.ty, req.tz);
    XMMATRIX group_m = req.has_group_matrix ? XMLoadFloat4x4(&req.group_matrix) : XMMatrixIdentity();
    XMMATRIX model_world = norm_m * user_m * group_m;

    XMMATRIX ground_world = XMMatrixTranslation(req.tx, req.ground_y + req.ty, req.tz) * group_m;

    DualQuatPalette dq{};
    evaluate_dual_quats(model->skeleton, req.anim_time, req.anim_clip, req.dq_twist, dq);
    bool use_skinning = (dq.active_bones > 0);
    if (use_skinning) {
        CBBones cbb{};
        std::memcpy(cbb.real_q, dq.real_q.data(), sizeof(cbb.real_q));
        std::memcpy(cbb.dual_q, dq.dual_q.data(), sizeof(cbb.dual_q));
        update_cb_locked(ctx.Get(), m_cb_bones.Get(), &cbb, sizeof(cbb));
    }

    XMVECTOR eye{}, target{}, up = XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
    if (req.use_explicit_cam) {
        eye    = XMVectorSet(req.cam_pos[0], req.cam_pos[1], req.cam_pos[2], 1.0f);
        target = XMVectorSet(req.cam_target[0], req.cam_target[1], req.cam_target[2], 1.0f);
        XMVECTOR fwd = target - eye;
        if (XMVectorGetX(XMVector3LengthSq(fwd)) < 1e-6f) {
            eye = XMVectorSet(0.0f, 0.0f, 4.2f, 1.0f);
            fwd = XMVectorSet(0.0f, 0.0f, -1.0f, 0.0f);
        } else {
            fwd = XMVector3Normalize(fwd);
        }
        if (std::abs(XMVectorGetY(fwd)) > 0.995f) {
            up = XMVectorSet(0.0f, 0.0f, -1.0f, 0.0f);
        }
        if (std::abs(req.cam_roll_deg) > 1e-4f) {
            XMMATRIX roll_m = XMMatrixRotationAxis(fwd, req.cam_roll_deg * kDegToRad);
            up = XMVector3TransformNormal(up, roll_m);
        }
    } else {
        float yaw   = req.cam_yaw_deg * kDegToRad;
        float pitch = clamp_f(req.cam_pitch_deg, -88.0f, 88.0f) * kDegToRad;
        float dist  = clamp_f(req.cam_dist, 0.25f, 200.0f);
        float cx = dist * std::cos(pitch) * std::sin(yaw);
        float cy = dist * std::sin(pitch);
        float cz = dist * std::cos(pitch) * std::cos(yaw);
        eye    = XMVectorSet(cx, cy, cz, 1.0f);
        target = XMVectorSet(0.0f, 0.0f, 0.0f, 1.0f);
    }

    float aspect = static_cast<float>(target_desc.Width) / static_cast<float>((std::max)(target_desc.Height, 1u));
    float fov_rad = clamp_f(req.cam_fov_deg, 10.0f, 130.0f) * kDegToRad;
    float near_z  = 0.08f;
    float far_z   = 250.0f;

    XMMATRIX view      = XMMatrixLookAtRH(eye, target, up);
    XMMATRIX proj      = XMMatrixPerspectiveFovRH(fov_rad, aspect, near_z, far_z);
    XMMATRIX view_proj = view * proj;

    float ka = req.key_azim_deg * kDegToRad;
    float ke = clamp_f(req.key_elev_deg, -85.0f, 89.0f) * kDegToRad;
    XMVECTOR key_dir = XMVector3Normalize(XMVectorSet(
        std::cos(ke) * std::cos(ka),
        std::sin(ke),
        std::cos(ke) * std::sin(ka),
        0.0f));

    XMVECTOR shadow_focus = XMVectorSet(req.tx, req.ty, req.tz, 1.0f);
    if (req.has_group_matrix) {
        shadow_focus = XMVector3TransformCoord(shadow_focus, group_m);
    }
    float shadow_extent = (std::max)(3.8f * sc, 2.5f);
    XMVECTOR light_eye  = shadow_focus + key_dir * (shadow_extent * 3.0f);
    XMVECTOR light_up   = (std::abs(XMVectorGetY(key_dir)) > 0.98f)
        ? XMVectorSet(0.0f, 0.0f, 1.0f, 0.0f)
        : XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
    XMMATRIX light_view = XMMatrixLookAtRH(light_eye, shadow_focus, light_up);
    XMMATRIX light_proj = XMMatrixOrthographicRH(shadow_extent * 2.0f, shadow_extent * 2.0f, 0.2f, shadow_extent * 7.0f);
    XMMATRIX light_vp   = light_view * light_proj;

    CBFrame cbf{};
    XMStoreFloat4x4(&cbf.view,            view);
    XMStoreFloat4x4(&cbf.proj,            proj);
    XMStoreFloat4x4(&cbf.view_proj,       view_proj);
    XMStoreFloat4x4(&cbf.light_view_proj, light_vp);

    XMFLOAT3 eye_f{};
    XMStoreFloat3(&eye_f, eye);
    cbf.camera_pos[0] = eye_f.x;
    cbf.camera_pos[1] = eye_f.y;
    cbf.camera_pos[2] = eye_f.z;
    cbf.camera_pos[3] = std::pow(2.0f, clamp_f(req.exposure_ev, -10.0f, 10.0f));

    cbf.viewport_params[0] = static_cast<float>(target_desc.Width);
    cbf.viewport_params[1] = static_cast<float>(target_desc.Height);
    cbf.viewport_params[2] = near_z;
    cbf.viewport_params[3] = far_z;

    cbf.shadow_params[0] = req.cast_shadows ? 1.0f : 0.0f;
    cbf.shadow_params[1] = clamp_f(req.shadow_bias, 0.0001f, 0.05f);
    cbf.shadow_params[2] = 1.0f / static_cast<float>(kShadowMapSize);
    cbf.shadow_params[3] = 0.012f;

    float ibl_rot = req.ibl_rot_deg * kDegToRad;
    cbf.ibl_params[0] = clamp_f(req.ibl_intensity, 0.0f, 16.0f);
    cbf.ibl_params[1] = std::sin(ibl_rot);
    cbf.ibl_params[2] = std::cos(ibl_rot);
    cbf.ibl_params[3] = static_cast<float>(clamp_i(req.tonemap_mode, 0, 4));

    cbf.render_params[0] = static_cast<float>(clamp_i(req.shading_mode, 0, 5));
    cbf.render_params[1] = static_cast<float>(req.frame_index);
    cbf.render_params[2] = req.anim_time;
    cbf.render_params[3] = 0.0f;

    fill_studio_sh_l2(cbf.sh_coeff, ibl_rot);

    uint32_t num_lights = 0;
    {
        XMFLOAT3 kd{};
        XMStoreFloat3(&kd, key_dir);
        S3DLightCB& L0 = cbf.lights[num_lights++];
        L0.pos_or_dir_type[0]  = kd.x;
        L0.pos_or_dir_type[1]  = kd.y;
        L0.pos_or_dir_type[2]  = kd.z;
        L0.pos_or_dir_type[3]  = 1.0f;
        L0.color_range[0]      = srgb_to_linear_scalar(req.key_rgb[0]) * clamp_f(req.key_intensity, 0.0f, 64.0f);
        L0.color_range[1]      = srgb_to_linear_scalar(req.key_rgb[1]) * clamp_f(req.key_intensity, 0.0f, 64.0f);
        L0.color_range[2]      = srgb_to_linear_scalar(req.key_rgb[2]) * clamp_f(req.key_intensity, 0.0f, 64.0f);
        L0.color_range[3]      = 100.0f;
        L0.spot_outer_flags[1] = req.cast_shadows ? 1.0f : 0.0f;
    }
    if (req.rim_intensity > 0.001f && num_lights < kMaxLights) {
        S3DLightCB& L1 = cbf.lights[num_lights++];
        L1.pos_or_dir_type[0]  = -eye_f.x * 0.85f;
        L1.pos_or_dir_type[1]  =  2.4f;
        L1.pos_or_dir_type[2]  = -eye_f.z * 0.85f;
        L1.pos_or_dir_type[3]  = 2.0f;
        float rim_scale        = clamp_f(req.rim_intensity, 0.0f, 64.0f) * 8.0f;
        L1.color_range[0]      = srgb_to_linear_scalar(req.rim_rgb[0]) * rim_scale;
        L1.color_range[1]      = srgb_to_linear_scalar(req.rim_rgb[1]) * rim_scale;
        L1.color_range[2]      = srgb_to_linear_scalar(req.rim_rgb[2]) * rim_scale;
        L1.color_range[3]      = 24.0f;
        L1.spot_outer_flags[1] = 0.0f;
    }
    if (req.spot_enable && req.spot_intensity > 0.001f && num_lights < kMaxLights) {
        S3DLightCB& L2 = cbf.lights[num_lights++];
        L2.pos_or_dir_type[0]  = req.spot_pos[0];
        L2.pos_or_dir_type[1]  = req.spot_pos[1];
        L2.pos_or_dir_type[2]  = req.spot_pos[2];
        L2.pos_or_dir_type[3]  = 3.0f;
        float s_scale          = clamp_f(req.spot_intensity, 0.0f, 64.0f) * 10.0f;
        L2.color_range[0]      = srgb_to_linear_scalar(req.spot_rgb[0]) * s_scale;
        L2.color_range[1]      = srgb_to_linear_scalar(req.spot_rgb[1]) * s_scale;
        L2.color_range[2]      = srgb_to_linear_scalar(req.spot_rgb[2]) * s_scale;
        L2.color_range[3]      = 32.0f;
        XMVECTOR sp = XMVectorSet(req.spot_pos[0], req.spot_pos[1], req.spot_pos[2], 0.0f);
        XMVECTOR sd = XMVector3Normalize(shadow_focus - sp);
        XMFLOAT3 sdf{};
        XMStoreFloat3(&sdf, sd);
        L2.spot_dir_inner[0]   = sdf.x;
        L2.spot_dir_inner[1]   = sdf.y;
        L2.spot_dir_inner[2]   = sdf.z;
        L2.spot_dir_inner[3]   = std::cos(clamp_f(req.spot_inner_deg, 1.0f, 80.0f) * kDegToRad);
        L2.spot_outer_flags[0] = std::cos(clamp_f(req.spot_outer_deg, 2.0f, 88.0f) * kDegToRad);
        L2.spot_outer_flags[1] = 0.0f;
    }

    cbf.light_count[0] = num_lights;
    cbf.light_count[1] = use_skinning ? 1u : 0u;
    if (!update_cb_locked(ctx.Get(), m_cb_frame.Get(), &cbf, sizeof(cbf))) return false;

    ctx->IASetInputLayout(m_input_layout.Get());
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    ID3D11Buffer* vs_cbs[4] = { m_cb_frame.Get(), m_cb_object.Get(), m_cb_material.Get(), m_cb_bones.Get() };
    ctx->VSSetConstantBuffers(0, 4, vs_cbs);
    ctx->PSSetConstantBuffers(0, 3, vs_cbs);

    if (req.cast_shadows) {
        ctx->ClearDepthStencilView(m_shadow_dsv.Get(), D3D11_CLEAR_DEPTH, 1.0f, 0);
        ID3D11RenderTargetView* null_rtv = nullptr;
        ctx->OMSetRenderTargets(1, &null_rtv, m_shadow_dsv.Get());

        D3D11_VIEWPORT svp{ 0.0f, 0.0f, static_cast<float>(kShadowMapSize), static_cast<float>(kShadowMapSize), 0.0f, 1.0f };
        ctx->RSSetViewports(1, &svp);
        ctx->RSSetState(m_rs_shadow.Get());
        ctx->OMSetDepthStencilState(m_ds_opaque.Get(), 0);
        ctx->VSSetShader(m_vs_shadow.Get(), nullptr, 0);
        ctx->PSSetShader(nullptr, nullptr, 0);

        draw_model_shadow_locked(ctx.Get(), *model, model_world, use_skinning, dq.active_bones);

        guard.unbind_hazards();
    }

    {
        const float clear_rgba[4]  = { 0.0f, 0.0f, 0.0f, 0.0f };
        const float clear_depth[4] = { 1e6f, 0.0f, 0.0f, 0.0f };
        ctx->ClearRenderTargetView(m_msaa_color_rtv.Get(), clear_rgba);
        ctx->ClearRenderTargetView(m_msaa_depth_lin_rtv.Get(), clear_depth);
        ctx->ClearDepthStencilView(m_msaa_dsv.Get(), D3D11_CLEAR_DEPTH, 1.0f, 0);

        ID3D11RenderTargetView* rtvs[2] = { m_msaa_color_rtv.Get(), m_msaa_depth_lin_rtv.Get() };
        ctx->OMSetRenderTargets(2, rtvs, m_msaa_dsv.Get());

        D3D11_VIEWPORT vp{ 0.0f, 0.0f, static_cast<float>(target_desc.Width), static_cast<float>(target_desc.Height), 0.0f, 1.0f };
        ctx->RSSetViewports(1, &vp);

        ctx->VSSetShader(m_vs_main.Get(), nullptr, 0);
        ctx->PSSetShader((req.shading_mode == 0) ? m_ps_main.Get() : m_ps_wireframe.Get(), nullptr, 0);

        ID3D11SamplerState* samps[2] = { m_samp_pbr.Get(), m_samp_shadow.Get() };
        ctx->PSSetSamplers(0, 2, samps);

        const float bf[4] = { 0, 0, 0, 0 };
        ctx->OMSetBlendState(m_bs_opaque.Get(), bf, 0xFFFFFFFFu);
        ctx->OMSetDepthStencilState(m_ds_opaque.Get(), 0);

        if (ground_model) {
            draw_model_main_locked(ctx.Get(), *ground_model, ground_world, req, true, false, 0, false);
        }
        draw_model_main_locked(ctx.Get(), *model, model_world, req, false, use_skinning, dq.active_bones, false);

        ctx->OMSetBlendState(m_bs_premul_alpha.Get(), bf, 0xFFFFFFFFu);
        ctx->OMSetDepthStencilState(m_ds_blend.Get(), 0);
        draw_model_main_locked(ctx.Get(), *model, model_world, req, false, use_skinning, dq.active_bones, true);

        guard.unbind_hazards();
    }

    if (m_msaa_samples > 1) {
        ctx->ResolveSubresource(m_resolved_depth.Get(), 0, m_msaa_depth_lin.Get(), 0, DXGI_FORMAT_R32_FLOAT);
    } else {
        ctx->CopyResource(m_resolved_depth.Get(), m_msaa_depth_lin.Get());
    }

    if (target_desc.Format == DXGI_FORMAT_R16G16B16A16_FLOAT && target_desc.SampleDesc.Count == 1) {
        if (m_msaa_samples > 1) {
            ctx->ResolveSubresource(target_tex, 0, m_msaa_color.Get(), 0, DXGI_FORMAT_R16G16B16A16_FLOAT);
        } else {
            ctx->CopyResource(target_tex, m_msaa_color.Get());
        }
    } else if (target_desc.BindFlags & D3D11_BIND_RENDER_TARGET) {
        // Non-FP16 target (e.g. RGBA8 / PA64): lazily allocate non-MSAA FP16 resolve buffer & blit
        if (!m_resolved_color || !m_resolved_color_srv) {
            D3D11_TEXTURE2D_DESC td{};
            td.Width            = target_desc.Width;
            td.Height           = target_desc.Height;
            td.MipLevels        = 1;
            td.ArraySize        = 1;
            td.Format           = DXGI_FORMAT_R16G16B16A16_FLOAT;
            td.SampleDesc.Count = 1;
            td.Usage            = D3D11_USAGE_DEFAULT;
            td.BindFlags        = D3D11_BIND_SHADER_RESOURCE;
            if (FAILED(m_device->CreateTexture2D(&td, nullptr, m_resolved_color.ReleaseAndGetAddressOf()))) return false;
            if (FAILED(m_device->CreateShaderResourceView(m_resolved_color.Get(), nullptr, m_resolved_color_srv.ReleaseAndGetAddressOf()))) return false;
        }
        if (m_msaa_samples > 1) {
            ctx->ResolveSubresource(m_resolved_color.Get(), 0, m_msaa_color.Get(), 0, DXGI_FORMAT_R16G16B16A16_FLOAT);
        } else {
            ctx->CopyResource(m_resolved_color.Get(), m_msaa_color.Get());
        }

        auto resolve_rtv_format = [](DXGI_FORMAT f) noexcept -> DXGI_FORMAT {
            switch (f) {
                case DXGI_FORMAT_R16G16B16A16_TYPELESS: return DXGI_FORMAT_R16G16B16A16_FLOAT;
                case DXGI_FORMAT_R32G32B32A32_TYPELESS: return DXGI_FORMAT_R32G32B32A32_FLOAT;
                case DXGI_FORMAT_R8G8B8A8_TYPELESS:     return DXGI_FORMAT_R8G8B8A8_UNORM;
                case DXGI_FORMAT_B8G8R8A8_TYPELESS:     return DXGI_FORMAT_B8G8R8A8_UNORM;
                case DXGI_FORMAT_R10G10B10A2_TYPELESS:  return DXGI_FORMAT_R10G10B10A2_UNORM;
                default: return f;
            }
        };
        D3D11_RENDER_TARGET_VIEW_DESC rtvd{};
        rtvd.Format        = resolve_rtv_format(target_desc.Format);
        rtvd.ViewDimension = (target_desc.SampleDesc.Count > 1) ? D3D11_RTV_DIMENSION_TEXTURE2DMS : D3D11_RTV_DIMENSION_TEXTURE2D;
        ComPtr<ID3D11RenderTargetView> dst_rtv;
        if (FAILED(m_device->CreateRenderTargetView(target_tex, &rtvd, dst_rtv.GetAddressOf()))) return false;

        ID3D11RenderTargetView* rtv_arr[1] = { dst_rtv.Get() };
        ctx->OMSetRenderTargets(1, rtv_arr, nullptr);
        D3D11_VIEWPORT vp{ 0.0f, 0.0f, static_cast<float>(target_desc.Width), static_cast<float>(target_desc.Height), 0.0f, 1.0f };
        ctx->RSSetViewports(1, &vp);
        ctx->RSSetState(m_rs_cull_none.Get());
        ctx->OMSetDepthStencilState(m_ds_none.Get(), 0);
        const float bf[4] = { 0, 0, 0, 0 };
        ctx->OMSetBlendState(m_bs_opaque.Get(), bf, 0xFFFFFFFFu);

        ctx->IASetInputLayout(nullptr);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(m_vs_fullscreen.Get(), nullptr, 0);
        ctx->PSSetShader(m_ps_blit.Get(), nullptr, 0);
        ID3D11ShaderResourceView* src_srv[1] = { m_resolved_color_srv.Get() };
        ID3D11SamplerState*       src_smp[1] = { m_samp_linear_clamp.Get() };
        ctx->PSSetShaderResources(0, 1, src_srv);
        ctx->PSSetSamplers(0, 1, src_smp);
        ctx->Draw(3, 0);
    } else {
        return false;
    }

    return true;
}

void GpuRenderer::clear_cache() {
    {
        std::lock_guard<std::mutex> lk(m_cpu_mtx);
        m_cpu_cache.clear();
    }
    {
        std::lock_guard<std::mutex> lk(m_gpu_mtx);
        m_proc_models.clear();
        m_file_models.clear();
        m_model_bytes = 0;
        release_rt_resources_locked();
    }
}

void GpuRenderer::shutdown() {
    {
        std::lock_guard<std::mutex> lk(m_cpu_mtx);
        m_cpu_cache.clear();
    }
    {
        std::lock_guard<std::mutex> lk(m_gpu_mtx);
        release_device_resources_locked();
    }
}

ID3D11ShaderResourceView* GpuRenderer::get_last_depth_srv() const noexcept {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    if (ID3D11ShaderResourceView* p = m_resolved_depth_srv.Get()) {
        p->AddRef();
        return p;
    }
    return nullptr;
}

uint64_t GpuRenderer::vram_used_bytes() const noexcept {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    return m_model_bytes + m_rt_bytes;
}

int GpuRenderer::cached_model_count() const noexcept {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    return static_cast<int>(m_proc_models.size() + m_file_models.size());
}

int GpuRenderer::msaa_sample_count() const noexcept {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    return static_cast<int>(m_msaa_samples);
}

}
