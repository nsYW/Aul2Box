#include "gpu_renderer.hpp"
#include "camera_view.hpp"
#include "mesh_loaders.hpp"
#include "wic_loader.hpp"
#include "../../PublicSDK/d3d11_state_guard.hpp"

#include "pbr_shadow_vs_dxbc.hpp"
#include "pbr_shadow_ps_dxbc.hpp"
#include "pbr_main_vs_dxbc.hpp"
#include "pbr_main_ps_dxbc.hpp"
#include "wireframe_ps_dxbc.hpp"
#include "fullscreen_vs_dxbc.hpp"
#include "blit_ps_dxbc.hpp"
#include "editor_edges_dxbc.hpp"
#include "oit_weighted_dxbc.hpp"
#include "oit_collect_dxbc.hpp"
#include "oit_sorted_dxbc.hpp"
#include "oit_resolve_dxbc.hpp"
#include "oit_resolve_ms_dxbc.hpp"
#include "ibl_equirect_cs_dxbc.hpp"
#include "ibl_irrad_cs_dxbc.hpp"
#include "ibl_prefilter_cs_dxbc.hpp"
#include "ibl_brdf_lut_cs_dxbc.hpp"
#include "msaa_resolve_cs_dxbc.hpp"
#include "xegtao_main_cs_dxbc.hpp"
#include "xegtao_apply_cs_dxbc.hpp"

namespace mesh3d {

using namespace DirectX;
using Microsoft::WRL::ComPtr;
using aul2box_bus::D3D11StateGuard;

namespace {

constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;

using S3DLightCB = SceneLight;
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
    float      pcss_ao_params[4];
    uint32_t   light_count[4];

    S3DLightCB lights[kMaxLights];
};
static_assert(sizeof(CBFrame) == 368+64*kMaxLights && (sizeof(CBFrame) % 16) == 0);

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

struct CBIblGen {
    uint32_t dim[4];
    float    sun_rough[4];
};
static_assert(sizeof(CBIblGen) == 32 && (sizeof(CBIblGen) % 16) == 0);

struct CBResolve {
    uint32_t params[4];
};
static_assert(sizeof(CBResolve) == 16);

struct CBXeGtao {
    XMFLOAT4X4 view;
    float      dims[4];
    float      proj[4];
    float      params[4];
};
static_assert(sizeof(CBXeGtao) == 112 && (sizeof(CBXeGtao) % 16) == 0);

bool create_dynamic_cb(ID3D11Device* dev, UINT byte_width, ComPtr<ID3D11Buffer>& out) {
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth      = byte_width;
    bd.Usage          = D3D11_USAGE_DYNAMIC;
    bd.BindFlags      = D3D11_BIND_CONSTANT_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    return SUCCEEDED(dev->CreateBuffer(&bd, nullptr, out.ReleaseAndGetAddressOf()));
}

inline UINT div_up(UINT a, UINT b) noexcept {
    return (a + b - 1u) / b;
}

} // namespace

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

std::shared_ptr<VmdMotionData> GpuRenderer::get_or_load_vmd_locked(const std::wstring& path) {
    if (path.empty()) return nullptr;
    FileStamp st{};
    if (!stat_file_w(path, st)) return nullptr;
    std::wstring key = canonical_key_w(path);

    auto it = m_vmd_cache.find(key);
    if (it != m_vmd_cache.end() && it->second.stamp == st && it->second.data && it->second.data->valid) {
        it->second.last_tick = ++m_vmd_tick;
        return it->second.data;
    }

    auto vmd = std::make_shared<VmdMotionData>();
    if (!load_vmd_motion(path, *vmd) || !vmd->valid) {
        return nullptr;
    }

    while (m_vmd_cache.size() >= 8) {
        auto oldest = m_vmd_cache.begin();
        for (auto vit = m_vmd_cache.begin(); vit != m_vmd_cache.end(); ++vit) {
            if (vit->second.last_tick < oldest->second.last_tick) oldest = vit;
        }
        m_vmd_cache.erase(oldest);
    }
    m_vmd_cache[key] = CachedVmd{ st, ++m_vmd_tick, vmd };
    return vmd;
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

    // Create all 14 embedded DXBC shaders
    if (FAILED(dev->CreateVertexShader(g_pbr_shadow_vs_dxbc, sizeof(g_pbr_shadow_vs_dxbc), nullptr, m_vs_shadow.GetAddressOf()))) return fail();
    if (FAILED(dev->CreatePixelShader(g_pbr_shadow_ps_dxbc, sizeof(g_pbr_shadow_ps_dxbc), nullptr, m_ps_shadow_alpha.GetAddressOf()))) return fail();
    if (FAILED(dev->CreateVertexShader(g_pbr_main_vs_dxbc, sizeof(g_pbr_main_vs_dxbc), nullptr, m_vs_main.GetAddressOf()))) return fail();
    if (FAILED(dev->CreatePixelShader(g_pbr_main_ps_dxbc, sizeof(g_pbr_main_ps_dxbc), nullptr, m_ps_main.GetAddressOf()))) return fail();
    if (FAILED(dev->CreatePixelShader(g_wireframe_ps_dxbc, sizeof(g_wireframe_ps_dxbc), nullptr, m_ps_wireframe.GetAddressOf()))) return fail();
    if (FAILED(dev->CreateVertexShader(g_fullscreen_vs_dxbc, sizeof(g_fullscreen_vs_dxbc), nullptr, m_vs_fullscreen.GetAddressOf()))) return fail();
    if (FAILED(dev->CreatePixelShader(g_blit_ps_dxbc, sizeof(g_blit_ps_dxbc), nullptr, m_ps_blit.GetAddressOf()))) return fail();
    if (FAILED(dev->CreateComputeShader(g_ibl_equirect_cs_dxbc, sizeof(g_ibl_equirect_cs_dxbc), nullptr, m_cs_ibl_equirect.GetAddressOf()))) return fail();
    if (FAILED(dev->CreateComputeShader(g_ibl_irrad_cs_dxbc, sizeof(g_ibl_irrad_cs_dxbc), nullptr, m_cs_ibl_irrad.GetAddressOf()))) return fail();
    if (FAILED(dev->CreateComputeShader(g_ibl_prefilter_cs_dxbc, sizeof(g_ibl_prefilter_cs_dxbc), nullptr, m_cs_ibl_prefilter.GetAddressOf()))) return fail();
    if (FAILED(dev->CreateComputeShader(g_ibl_brdf_lut_cs_dxbc, sizeof(g_ibl_brdf_lut_cs_dxbc), nullptr, m_cs_ibl_brdf_lut.GetAddressOf()))) return fail();
    if (FAILED(dev->CreateComputeShader(g_msaa_resolve_cs_dxbc, sizeof(g_msaa_resolve_cs_dxbc), nullptr, m_cs_msaa_resolve.GetAddressOf()))) return fail();
    if (FAILED(dev->CreateComputeShader(g_xegtao_main_cs_dxbc, sizeof(g_xegtao_main_cs_dxbc), nullptr, m_cs_xegtao_main.GetAddressOf()))) return fail();
    if (FAILED(dev->CreateComputeShader(g_xegtao_apply_cs_dxbc, sizeof(g_xegtao_apply_cs_dxbc), nullptr, m_cs_xegtao_apply.GetAddressOf()))) return fail();

    // 64-byte Vertex3D with 16-bit BLENDINDICES0 supporting 512 bones
    const D3D11_INPUT_ELEMENT_DESC layout[] = {
        { "POSITION",     0, DXGI_FORMAT_R32G32B32_FLOAT,    0,  0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "NORMAL",       0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TANGENT",      0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD",     0, DXGI_FORMAT_R32G32_FLOAT,       0, 40, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "COLOR",        0, DXGI_FORMAT_R8G8B8A8_UNORM,     0, 48, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "BLENDINDICES", 0, DXGI_FORMAT_R16G16B16A16_UINT,  0, 52, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "BLENDWEIGHT",  0, DXGI_FORMAT_R8G8B8A8_UNORM,     0, 60, D3D11_INPUT_PER_VERTEX_DATA, 0 },
    };
    if (FAILED(dev->CreateInputLayout(layout, static_cast<UINT>(sizeof(layout) / sizeof(layout[0])),
                                      g_pbr_main_vs_dxbc, sizeof(g_pbr_main_vs_dxbc),
                                      m_input_layout.GetAddressOf()))) {
        return fail();
    }

    if (!create_dynamic_cb(dev, sizeof(CBFrame),    m_cb_frame))    return fail();
    if (!create_dynamic_cb(dev, sizeof(CBObject),   m_cb_object))   return fail();
    if (!create_dynamic_cb(dev, sizeof(CBMaterial), m_cb_material)) return fail();
    if (!create_dynamic_cb(dev, sizeof(CBIblGen),   m_cb_ibl_gen))  return fail();
    if (!create_dynamic_cb(dev, sizeof(CBResolve),  m_cb_resolve))  return fail();
    if (!create_dynamic_cb(dev, sizeof(CBXeGtao),   m_cb_xegtao))   return fail();

    // 512-bone dynamic StructuredBuffer<BoneDualQuat> SRV
    {
        std::vector<BoneDualQuat> init_bones(kMaxBones);
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth           = kMaxBones * static_cast<UINT>(sizeof(BoneDualQuat));
        bd.Usage               = D3D11_USAGE_DYNAMIC;
        bd.BindFlags           = D3D11_BIND_SHADER_RESOURCE;
        bd.CPUAccessFlags      = D3D11_CPU_ACCESS_WRITE;
        bd.MiscFlags           = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        bd.StructureByteStride = static_cast<UINT>(sizeof(BoneDualQuat));
        D3D11_SUBRESOURCE_DATA init{ init_bones.data(), 0, 0 };
        if (FAILED(dev->CreateBuffer(&bd, &init, m_bones_buf.GetAddressOf()))) return fail();

        D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
        srvd.Format              = DXGI_FORMAT_UNKNOWN;
        srvd.ViewDimension       = D3D11_SRV_DIMENSION_BUFFER;
        srvd.Buffer.FirstElement = 0;
        srvd.Buffer.NumElements  = kMaxBones;
        if (FAILED(dev->CreateShaderResourceView(m_bones_buf.Get(), &srvd, m_bones_srv.GetAddressOf()))) return fail();
    }

    // Samplers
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
        D3D11_SAMPLER_DESC sd{};
        sd.Filter         = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sd.AddressU       = D3D11_TEXTURE_ADDRESS_WRAP;
        sd.AddressV       = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.AddressW       = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
        sd.MinLOD         = 0.0f;
        sd.MaxLOD         = D3D11_FLOAT32_MAX;
        if (FAILED(dev->CreateSamplerState(&sd, m_samp_equirect.GetAddressOf()))) return fail();
    }

    // Rasterizer States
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

    // Depth-Stencil States
    {
        D3D11_DEPTH_STENCIL_DESC ds{};
        ds.DepthEnable    = TRUE;
        ds.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
        ds.DepthFunc      = D3D11_COMPARISON_LESS_EQUAL;
        if (FAILED(dev->CreateDepthStencilState(&ds, m_ds_opaque.GetAddressOf()))) return fail();

        ds.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
        if (FAILED(dev->CreateDepthStencilState(&ds, m_ds_blend.GetAddressOf()))) return fail();

        ds.DepthFunc = D3D11_COMPARISON_GREATER_EQUAL;
        if (FAILED(dev->CreateDepthStencilState(&ds,m_scene_read.GetAddressOf()))) return fail();
        ds.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
        if (FAILED(dev->CreateDepthStencilState(&ds,m_scene_write.GetAddressOf()))) return fail();
        ds.DepthFunc=D3D11_COMPARISON_GREATER;
        if (FAILED(dev->CreateDepthStencilState(&ds,m_scene_strict.GetAddressOf()))) return fail();

        ds.DepthEnable    = FALSE;
        ds.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
        if (FAILED(dev->CreateDepthStencilState(&ds, m_ds_none.GetAddressOf()))) return fail();
    }

    // 3-MRT Blend States (IndependentBlendEnable so RT1 linear depth & RT2 world normal are never alpha-blended)
    {
        D3D11_BLEND_DESC bd{};
        bd.IndependentBlendEnable = TRUE;
        bd.RenderTarget[0].BlendEnable           = FALSE;
        bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        bd.RenderTarget[1].BlendEnable           = FALSE;
        bd.RenderTarget[1].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_RED;
        bd.RenderTarget[2].BlendEnable           = FALSE;
        bd.RenderTarget[2].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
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
        bd.RenderTarget[2].BlendEnable           = FALSE;
        bd.RenderTarget[2].RenderTargetWriteMask = 0;
        if (FAILED(dev->CreateBlendState(&bd, m_bs_premul_alpha.GetAddressOf()))) return fail();
    }

    // Check 4xMSAA support on FP16, R32F & D32F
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

void GpuRenderer::release_ibl_resources_locked() {
    m_ibl_env_uav.Reset();
    m_ibl_env_srv.Reset();
    m_ibl_env_tex.Reset();
    m_ibl_irrad_uav.Reset();
    m_ibl_irrad_srv.Reset();
    m_ibl_irrad_tex.Reset();
    for (uint32_t m = 0; m < kIblSpecMips; ++m) m_ibl_spec_uav[m].Reset();
    m_ibl_spec_srv.Reset();
    m_ibl_spec_tex.Reset();
    m_brdf_lut_uav.Reset();
    m_brdf_lut_srv.Reset();
    m_brdf_lut_tex.Reset();
    m_brdf_lut_ready = false;
    m_ibl_valid      = false;
    m_ibl_from_hdri  = false;
    m_ibl_hdri_key.clear();
    m_ibl_hdri_stamp = FileStamp{};
    m_ibl_sun_q[0] = m_ibl_sun_q[1] = -9999;
    m_ibl_bytes = 0;
}

void GpuRenderer::release_rt_resources_locked() {
    m_oit = {};
    m_lists = {};
    m_msaa_color_rtv.Reset();
    m_msaa_color.Reset();
    m_msaa_depth_lin_srv.Reset();
    m_msaa_depth_lin_rtv.Reset();
    m_msaa_depth_lin.Reset();
    m_msaa_normal_srv.Reset();
    m_msaa_normal_rtv.Reset();
    m_msaa_normal.Reset();
    m_msaa_dsv.Reset();
    m_scene_pass = {};
    m_backdrop.Reset();
    m_maps.clear(); m_map_bytes=0;
    m_trace={};
    m_pending={};
    m_edges={};
    ++m_edge_serial;
    m_msaa_ds.Reset();
    m_resolved_color_uav.Reset();
    m_resolved_color_srv.Reset();
    m_resolved_color.Reset();
    m_resolved_depth_uav.Reset();
    m_resolved_depth_srv.Reset();
    m_resolved_depth.Reset();
    m_resolved_normal_uav.Reset();
    m_resolved_normal_srv.Reset();
    m_resolved_normal.Reset();
    m_gtao_raw_uav.Reset();
    m_gtao_raw_srv.Reset();
    m_gtao_raw.Reset();
    m_rt_width  = 0;
    m_rt_height = 0;
    m_rt_bytes  = 0;
    std::memset(&m_last_aov_meta, 0, sizeof(m_last_aov_meta));
}

void GpuRenderer::release_device_resources_locked() {
    m_device_ready = false;
    m_gpu_timer.reset();
    m_proc_models.clear();
    m_file_models.clear();
    m_vmd_cache.clear();
    m_model_bytes = 0;

    release_rt_resources_locked();
    release_ibl_resources_locked();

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
    m_scene_write.Reset();
    m_scene_strict.Reset();
    m_scene_read.Reset();
    m_ds_opaque.Reset();
    m_rs_shadow.Reset();
    m_rs_wireframe.Reset();
    m_rs_cull_none.Reset();
    m_rs_cull_back.Reset();
    m_samp_equirect.Reset();
    m_samp_linear_clamp.Reset();
    m_samp_shadow.Reset();
    m_samp_pbr.Reset();
    m_bones_srv.Reset();
    m_bones_buf.Reset();
    m_cb_xegtao.Reset();
    m_cb_resolve.Reset();
    m_cb_ibl_gen.Reset();
    m_cb_material.Reset();
    m_cb_object.Reset();
    m_cb_frame.Reset();
    m_input_layout.Reset();
    m_cs_xegtao_apply.Reset();
    m_cs_xegtao_main.Reset();
    m_cs_msaa_resolve.Reset();
    m_cs_ibl_brdf_lut.Reset();
    m_cs_ibl_prefilter.Reset();
    m_cs_ibl_irrad.Reset();
    m_cs_ibl_equirect.Reset();
    m_ps_blit.Reset();
    m_probe.reset();
    m_ps_edges.Reset();
    m_cb_edges.Reset();
    m_vs_fullscreen.Reset();
    m_ps_wireframe.Reset();
    m_ps_main.Reset();
    m_vs_main.Reset();
    m_ps_shadow_alpha.Reset();
    m_vs_shadow.Reset();
    m_device.Reset();
}

bool GpuRenderer::ensure_ibl_locked(ID3D11DeviceContext* ctx, const RenderRequest& req, const XMFLOAT3& sun_dir) {
    // 1. Allocate cubemaps & BRDF LUT if not created yet
    if (!m_ibl_env_tex || !m_ibl_irrad_tex || !m_ibl_spec_tex || !m_brdf_lut_tex) {
        release_ibl_resources_locked();

        // Env cubemap (256^2 x 6, full mip chain for filtered GGX importance sampling)
        {
            D3D11_TEXTURE2D_DESC td{};
            td.Width            = kIblEnvSize;
            td.Height           = kIblEnvSize;
            td.MipLevels        = 0;
            td.ArraySize        = 6;
            td.Format           = DXGI_FORMAT_R16G16B16A16_FLOAT;
            td.SampleDesc.Count = 1;
            td.Usage            = D3D11_USAGE_DEFAULT;
            td.BindFlags        = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET | D3D11_BIND_UNORDERED_ACCESS;
            td.MiscFlags        = D3D11_RESOURCE_MISC_TEXTURECUBE | D3D11_RESOURCE_MISC_GENERATE_MIPS;
            if (FAILED(m_device->CreateTexture2D(&td, nullptr, m_ibl_env_tex.GetAddressOf()))) return false;

            D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
            srvd.Format                      = DXGI_FORMAT_R16G16B16A16_FLOAT;
            srvd.ViewDimension               = D3D11_SRV_DIMENSION_TEXTURECUBE;
            srvd.TextureCube.MostDetailedMip = 0;
            srvd.TextureCube.MipLevels       = static_cast<UINT>(-1);
            if (FAILED(m_device->CreateShaderResourceView(m_ibl_env_tex.Get(), &srvd, m_ibl_env_srv.GetAddressOf()))) return false;

            D3D11_UNORDERED_ACCESS_VIEW_DESC uavd{};
            uavd.Format                         = DXGI_FORMAT_R16G16B16A16_FLOAT;
            uavd.ViewDimension                  = D3D11_UAV_DIMENSION_TEXTURE2DARRAY;
            uavd.Texture2DArray.MipSlice        = 0;
            uavd.Texture2DArray.FirstArraySlice = 0;
            uavd.Texture2DArray.ArraySize       = 6;
            if (FAILED(m_device->CreateUnorderedAccessView(m_ibl_env_tex.Get(), &uavd, m_ibl_env_uav.GetAddressOf()))) return false;
        }

        // Irradiance cubemap (32^2 x 6)
        {
            D3D11_TEXTURE2D_DESC td{};
            td.Width            = kIblIrradSize;
            td.Height           = kIblIrradSize;
            td.MipLevels        = 1;
            td.ArraySize        = 6;
            td.Format           = DXGI_FORMAT_R16G16B16A16_FLOAT;
            td.SampleDesc.Count = 1;
            td.Usage            = D3D11_USAGE_DEFAULT;
            td.BindFlags        = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
            td.MiscFlags        = D3D11_RESOURCE_MISC_TEXTURECUBE;
            if (FAILED(m_device->CreateTexture2D(&td, nullptr, m_ibl_irrad_tex.GetAddressOf()))) return false;

            D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
            srvd.Format                      = DXGI_FORMAT_R16G16B16A16_FLOAT;
            srvd.ViewDimension               = D3D11_SRV_DIMENSION_TEXTURECUBE;
            srvd.TextureCube.MostDetailedMip = 0;
            srvd.TextureCube.MipLevels       = 1;
            if (FAILED(m_device->CreateShaderResourceView(m_ibl_irrad_tex.Get(), &srvd, m_ibl_irrad_srv.GetAddressOf()))) return false;

            D3D11_UNORDERED_ACCESS_VIEW_DESC uavd{};
            uavd.Format                         = DXGI_FORMAT_R16G16B16A16_FLOAT;
            uavd.ViewDimension                  = D3D11_UAV_DIMENSION_TEXTURE2DARRAY;
            uavd.Texture2DArray.MipSlice        = 0;
            uavd.Texture2DArray.FirstArraySlice = 0;
            uavd.Texture2DArray.ArraySize       = 6;
            if (FAILED(m_device->CreateUnorderedAccessView(m_ibl_irrad_tex.Get(), &uavd, m_ibl_irrad_uav.GetAddressOf()))) return false;
        }

        // GGX Specular Prefilter cubemap (128^2 x 6, 5 roughness mips)
        {
            D3D11_TEXTURE2D_DESC td{};
            td.Width            = kIblSpecSize;
            td.Height           = kIblSpecSize;
            td.MipLevels        = kIblSpecMips;
            td.ArraySize        = 6;
            td.Format           = DXGI_FORMAT_R16G16B16A16_FLOAT;
            td.SampleDesc.Count = 1;
            td.Usage            = D3D11_USAGE_DEFAULT;
            td.BindFlags        = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
            td.MiscFlags        = D3D11_RESOURCE_MISC_TEXTURECUBE;
            if (FAILED(m_device->CreateTexture2D(&td, nullptr, m_ibl_spec_tex.GetAddressOf()))) return false;

            D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
            srvd.Format                      = DXGI_FORMAT_R16G16B16A16_FLOAT;
            srvd.ViewDimension               = D3D11_SRV_DIMENSION_TEXTURECUBE;
            srvd.TextureCube.MostDetailedMip = 0;
            srvd.TextureCube.MipLevels       = kIblSpecMips;
            if (FAILED(m_device->CreateShaderResourceView(m_ibl_spec_tex.Get(), &srvd, m_ibl_spec_srv.GetAddressOf()))) return false;

            for (uint32_t m = 0; m < kIblSpecMips; ++m) {
                D3D11_UNORDERED_ACCESS_VIEW_DESC uavd{};
                uavd.Format                         = DXGI_FORMAT_R16G16B16A16_FLOAT;
                uavd.ViewDimension                  = D3D11_UAV_DIMENSION_TEXTURE2DARRAY;
                uavd.Texture2DArray.MipSlice        = m;
                uavd.Texture2DArray.FirstArraySlice = 0;
                uavd.Texture2DArray.ArraySize       = 6;
                if (FAILED(m_device->CreateUnorderedAccessView(m_ibl_spec_tex.Get(), &uavd, m_ibl_spec_uav[m].GetAddressOf()))) return false;
            }
        }

        // 2D Split-Sum BRDF LUT (128x128 R16G16_FLOAT)
        {
            D3D11_TEXTURE2D_DESC td{};
            td.Width            = kBrdfLutSize;
            td.Height           = kBrdfLutSize;
            td.MipLevels        = 1;
            td.ArraySize        = 1;
            td.Format           = DXGI_FORMAT_R16G16_FLOAT;
            td.SampleDesc.Count = 1;
            td.Usage            = D3D11_USAGE_DEFAULT;
            td.BindFlags        = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
            if (FAILED(m_device->CreateTexture2D(&td, nullptr, m_brdf_lut_tex.GetAddressOf()))) return false;
            if (FAILED(m_device->CreateShaderResourceView(m_brdf_lut_tex.Get(), nullptr, m_brdf_lut_srv.GetAddressOf()))) return false;
            if (FAILED(m_device->CreateUnorderedAccessView(m_brdf_lut_tex.Get(), nullptr, m_brdf_lut_uav.GetAddressOf()))) return false;
        }

        m_ibl_bytes =
            (static_cast<uint64_t>(kIblEnvSize) * kIblEnvSize * 6ULL * 8ULL * 4ULL) / 3ULL +
            static_cast<uint64_t>(kIblIrradSize) * kIblIrradSize * 6ULL * 8ULL +
            (static_cast<uint64_t>(kIblSpecSize) * kIblSpecSize * 6ULL * 8ULL * 4ULL) / 3ULL +
            static_cast<uint64_t>(kBrdfLutSize) * kBrdfLutSize * 4ULL;
    }

    auto unbind_cs_io = [&]() {
        ID3D11UnorderedAccessView* null_uav = nullptr;
        ID3D11ShaderResourceView*  null_srv = nullptr;
        ctx->CSSetUnorderedAccessViews(0, 1, &null_uav, nullptr);
        ctx->CSSetShaderResources(0, 1, &null_srv);
    };

    // 2. Compute 2D Split-Sum BRDF LUT once per device
    if (!m_brdf_lut_ready) {
        CBIblGen cb{};
        cb.dim[0] = kBrdfLutSize;
        cb.dim[1] = kBrdfLutSize;
        update_cb_locked(ctx, m_cb_ibl_gen.Get(), &cb, sizeof(cb));
        ID3D11Buffer* cbs[1] = { m_cb_ibl_gen.Get() };
        ID3D11UnorderedAccessView* uavs[1] = { m_brdf_lut_uav.Get() };
        ctx->CSSetConstantBuffers(0, 1, cbs);
        ctx->CSSetUnorderedAccessViews(0, 1, uavs, nullptr);
        ctx->CSSetShader(m_cs_ibl_brdf_lut.Get(), nullptr, 0);
        ctx->Dispatch(div_up(kBrdfLutSize, 8u), div_up(kBrdfLutSize, 8u), 1u);
        unbind_cs_io();
        m_brdf_lut_ready = true;
    }

    // 3. Determine whether HDRI file or Nishita sun changed
    bool want_hdri = false;
    FileStamp hdri_stamp{};
    std::wstring hdri_key;
    if (!req.hdri_path.empty() && stat_file_w(req.hdri_path, hdri_stamp)) {
        want_hdri = true;
        hdri_key  = canonical_key_w(req.hdri_path);
    }

    const int sun_q0 = static_cast<int>(std::lround(req.key_azim_deg / 5.0f));
    const int sun_q1 = static_cast<int>(std::lround(req.key_elev_deg / 5.0f));

    if (m_ibl_valid) {
        if (want_hdri && m_ibl_from_hdri && m_ibl_hdri_key == hdri_key && m_ibl_hdri_stamp == hdri_stamp) {
            return true;
        }
        if (!want_hdri && !m_ibl_from_hdri && m_ibl_sun_q[0] == sun_q0 && m_ibl_sun_q[1] == sun_q1) {
            return true;
        }
    }

    ComPtr<ID3D11Texture2D> eq_tex;
    ComPtr<ID3D11ShaderResourceView> eq_srv;
    bool loaded_hdri = false;
    if (want_hdri) {
        HdriImageFP16 img;
        if (load_hdri_equirect_fp16(req.hdri_path, img) && img.valid && !img.rgba16f.empty()) {
            D3D11_TEXTURE2D_DESC td{};
            td.Width            = img.width;
            td.Height           = img.height;
            td.MipLevels        = 1;
            td.ArraySize        = 1;
            td.Format           = DXGI_FORMAT_R16G16B16A16_FLOAT;
            td.SampleDesc.Count = 1;
            td.Usage            = D3D11_USAGE_IMMUTABLE;
            td.BindFlags        = D3D11_BIND_SHADER_RESOURCE;
            D3D11_SUBRESOURCE_DATA init{};
            init.pSysMem     = img.rgba16f.data();
            init.SysMemPitch = img.width * 8u;
            if (SUCCEEDED(m_device->CreateTexture2D(&td, &init, eq_tex.GetAddressOf())) &&
                SUCCEEDED(m_device->CreateShaderResourceView(eq_tex.Get(), nullptr, eq_srv.GetAddressOf()))) {
                loaded_hdri = true;
            }
        }
    }

    ID3D11Buffer* cbs[1] = { m_cb_ibl_gen.Get() };
    ctx->CSSetConstantBuffers(0, 1, cbs);

    // 3a. Equirectangular HDRI -> CubeMap OR Analytical Nishita Physical HDR Sky
    {
        CBIblGen cb{};
        cb.dim[0]       = kIblEnvSize;
        cb.dim[1]       = kIblEnvSize;
        cb.dim[2]       = loaded_hdri ? 1u : 0u;
        cb.sun_rough[0] = sun_dir.x;
        cb.sun_rough[1] = sun_dir.y;
        cb.sun_rough[2] = sun_dir.z;
        cb.sun_rough[3] = 0.0f;
        update_cb_locked(ctx, m_cb_ibl_gen.Get(), &cb, sizeof(cb));

        ID3D11ShaderResourceView*  srvs[1]  = { loaded_hdri ? eq_srv.Get() : m_def_white_srv.Get() };
        ID3D11SamplerState*        samps[1] = { m_samp_equirect.Get() };
        ID3D11UnorderedAccessView* uavs[1]  = { m_ibl_env_uav.Get() };
        ctx->CSSetShaderResources(0, 1, srvs);
        ctx->CSSetSamplers(0, 1, samps);
        ctx->CSSetUnorderedAccessViews(0, 1, uavs, nullptr);
        ctx->CSSetShader(m_cs_ibl_equirect.Get(), nullptr, 0);
        ctx->Dispatch(div_up(kIblEnvSize, 8u), div_up(kIblEnvSize, 8u), 6u);
        unbind_cs_io();

        ctx->GenerateMips(m_ibl_env_srv.Get());
    }

    // 3b. Cosine-Weighted Diffuse Irradiance Cubemap
    {
        CBIblGen cb{};
        cb.dim[0] = kIblIrradSize;
        cb.dim[1] = kIblIrradSize;
        cb.dim[2] = kIblEnvSize;
        update_cb_locked(ctx, m_cb_ibl_gen.Get(), &cb, sizeof(cb));

        ID3D11ShaderResourceView*  srvs[1]  = { m_ibl_env_srv.Get() };
        ID3D11SamplerState*        samps[1] = { m_samp_linear_clamp.Get() };
        ID3D11UnorderedAccessView* uavs[1]  = { m_ibl_irrad_uav.Get() };
        ctx->CSSetShaderResources(0, 1, srvs);
        ctx->CSSetSamplers(0, 1, samps);
        ctx->CSSetUnorderedAccessViews(0, 1, uavs, nullptr);
        ctx->CSSetShader(m_cs_ibl_irrad.Get(), nullptr, 0);
        ctx->Dispatch(div_up(kIblIrradSize, 8u), div_up(kIblIrradSize, 8u), 6u);
        unbind_cs_io();
    }

    // 3c. GGX Roughness-Mip Specular Prefilter Cubemap (5 mips)
    {
        ID3D11ShaderResourceView* srvs[1]  = { m_ibl_env_srv.Get() };
        ID3D11SamplerState*       samps[1] = { m_samp_linear_clamp.Get() };
        ctx->CSSetShaderResources(0, 1, srvs);
        ctx->CSSetSamplers(0, 1, samps);
        ctx->CSSetShader(m_cs_ibl_prefilter.Get(), nullptr, 0);

        for (uint32_t mip = 0; mip < kIblSpecMips; ++mip) {
            const uint32_t dim = (std::max)(kIblSpecSize >> mip, 1u);
            CBIblGen cb{};
            cb.dim[0]       = dim;
            cb.dim[1]       = dim;
            cb.dim[2]       = kIblEnvSize;
            cb.sun_rough[3] = static_cast<float>(mip) / static_cast<float>(kIblSpecMips - 1u);
            update_cb_locked(ctx, m_cb_ibl_gen.Get(), &cb, sizeof(cb));

            ID3D11UnorderedAccessView* uavs[1] = { m_ibl_spec_uav[mip].Get() };
            ctx->CSSetUnorderedAccessViews(0, 1, uavs, nullptr);
            ctx->Dispatch(div_up(dim, 8u), div_up(dim, 8u), 6u);
        }
        unbind_cs_io();
    }

    ctx->CSSetShader(nullptr, nullptr, 0);
    m_ibl_valid      = true;
    m_ibl_from_hdri  = loaded_hdri;
    m_ibl_hdri_key   = loaded_hdri ? hdri_key : std::wstring{};
    m_ibl_hdri_stamp = loaded_hdri ? hdri_stamp : FileStamp{};
    m_ibl_sun_q[0]   = sun_q0;
    m_ibl_sun_q[1]   = sun_q1;
    return true;
}

// The working set is bounded independently of the output dimensions.
// A tile that needs more nodes is split and redrawn before compositing.
static constexpr uint32_t kTileSide=1024;

bool GpuRenderer::ensure_lists_locked(bool scene) {
    if (m_lists.gather && (!scene || m_lists.opaque)) return true;
    FragmentLists next;
    const uint32_t pixels=scene ? m_rt_width*m_rt_height :
        (std::min)(m_rt_width,kTileSide)*(std::min)(m_rt_height,kTileSide);
    const uint32_t heads=1+pixels*m_msaa_samples;
    next.pixels=pixels;
    next.capacity=(std::clamp)(pixels*m_msaa_samples*4u,65536u,scene ? 8388608u : 4194304u);
    if (scene) {
        D3D11_TEXTURE2D_DESC td{};
        m_msaa_color->GetDesc(&td);
        if (FAILED(m_device->CreateTexture2D(&td,nullptr,&next.opaque))) return false;
    }
    if (FAILED(m_device->CreatePixelShader(g_oit_collect_dxbc,sizeof(g_oit_collect_dxbc),nullptr,&next.gather)) ||
        FAILED(m_device->CreatePixelShader(g_oit_sorted_dxbc,sizeof(g_oit_sorted_dxbc),nullptr,&next.composite))) return false;
    auto structured=[&](int i, UINT count, UINT stride, ID3D11Buffer** buffer) {
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth=count*stride;
        bd.StructureByteStride=stride;
        bd.BindFlags=D3D11_BIND_UNORDERED_ACCESS|D3D11_BIND_SHADER_RESOURCE;
        bd.MiscFlags=D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        return SUCCEEDED(m_device->CreateBuffer(&bd,nullptr,buffer)) &&
               SUCCEEDED(m_device->CreateUnorderedAccessView(*buffer,nullptr,&next.uav[i])) &&
               SUCCEEDED(m_device->CreateShaderResourceView(*buffer,nullptr,&next.srv[i]));
    };
    if (!structured(0,heads,4,&next.heads) || !structured(1,next.capacity,24,&next.nodes)) return false;
    D3D11_BUFFER_DESC desc{};
    desc.ByteWidth=32;
    desc.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    if (FAILED(m_device->CreateBuffer(&desc,nullptr,&next.constants))) return false;
    desc.ByteWidth=4;
    desc.BindFlags=0;
    desc.Usage=D3D11_USAGE_STAGING;
    desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    if (FAILED(m_device->CreateBuffer(&desc,nullptr,&next.count))) return false;
    if (m_lists.gather) m_rt_bytes-=(1+m_lists.pixels*m_msaa_samples)*4ULL+m_lists.capacity*24ULL+36;
    m_rt_bytes+=heads*4ULL+next.capacity*24ULL+36;
    if (scene) m_rt_bytes+=uint64_t(pixels)*m_msaa_samples*8;
    m_lists=std::move(next);
    return true;
}

bool GpuRenderer::draw_sorted_locked(ID3D11DeviceContext* ctx, const GpuModel& model,
        const XMMATRIX& world, const RenderRequest& req, bool skin, uint32_t bones, int& draws,
        bool persistent, bool append) {
    struct Rect { UINT x,y,w,h; };
    std::vector<Rect> pending;
    if (persistent) {
        pending.push_back({0,0,m_rt_width,m_rt_height});
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        ctx->CopyResource(m_lists.opaque.Get(),m_msaa_color.Get());
    } else for(UINT y=0;y<m_rt_height;y+=kTileSide) for(UINT x=0;x<m_rt_width;x+=kTileSide)
        pending.push_back({x,y,(std::min)(kTileSide,m_rt_width-x),(std::min)(kTileSide,m_rt_height-y)});
    auto& lists=m_lists;
    const UINT zero[4]={};
    const float blend[4]={};
    D3D11_VIEWPORT whole{0,0,float(m_rt_width),float(m_rt_height),0,1};
    ID3D11UnorderedAccessView* outputs[]={lists.uav[0].Get(),lists.uav[1].Get()};
    ID3D11UnorderedAccessView* empty[2]={};
    ID3D11ShaderResourceView* inputs[]={lists.srv[0].Get(),lists.srv[1].Get()};
    ID3D11ShaderResourceView* none[2]={};
    ctx->PSSetConstantBuffers(5,1,lists.constants.GetAddressOf());
    while (!pending.empty()) {
        const Rect r=pending.back();
        pending.pop_back();
        const UINT tile[]={r.x,r.y,r.w,r.h,m_msaa_samples,lists.capacity,persistent ? 1u : 0u,0};
        ctx->UpdateSubresource(lists.constants.Get(),0,nullptr,tile,0,0);
        if (!append) ctx->ClearUnorderedAccessViewUint(outputs[0],zero);
        ctx->OMSetRenderTargetsAndUnorderedAccessViews(0,nullptr,m_msaa_dsv.Get(),0,2,outputs,nullptr);
        // The opaque set can grow after any gather. Apply its depth test
        // exactly once, in the final resolve, for every transparent sample.
        ctx->OMSetDepthStencilState(persistent ? m_ds_none.Get() :
            (req.scene_camera ? m_scene_read.Get() : m_ds_blend.Get()),0);
        ctx->RSSetViewports(1,&whole);
        ctx->IASetInputLayout(m_input_layout.Get());
        ctx->VSSetShader(m_vs_main.Get(),nullptr,0);
        ctx->PSSetShader(req.trace_scene ? m_trace.collect.Get() : lists.gather.Get(),nullptr,0);
        const int n=draw_model_main_locked(ctx,model,world,req,false,false,skin,bones,true);
        draws+=n;
        ctx->OMSetRenderTargetsAndUnorderedAccessViews(0,nullptr,nullptr,0,2,empty,nullptr);
        if (!n && !append) break;
        // Only four bytes cross the bus. Never combine an incomplete list.
        D3D11_BOX box{0,0,0,4,1,1};
        ctx->CopySubresourceRegion(lists.count.Get(),0,0,0,0,lists.heads.Get(),0,&box);
        D3D11_MAPPED_SUBRESOURCE map{};
        if (FAILED(ctx->Map(lists.count.Get(),0,D3D11_MAP_READ,0,&map))) return false;
        const UINT count=*static_cast<const UINT*>(map.pData);
        ctx->Unmap(lists.count.Get(),0);
        if (count==0) continue;
        if (count>lists.capacity) {
            // Never reuse a partially populated scene list. The caller can
            // still fall back to the bounded per-model renderer.
            if (persistent || (r.w==1 && r.h==1)) return false;
            if (r.w>=r.h) {
                pending.push_back({r.x,r.y,r.w/2,r.h});
                pending.push_back({r.x+r.w/2,r.y,r.w-r.w/2,r.h});
            } else {
                pending.push_back({r.x,r.y,r.w,r.h/2});
                pending.push_back({r.x,r.y+r.h/2,r.w,r.h-r.h/2});
            }
            continue;
        }
        D3D11_VIEWPORT vp{float(r.x),float(r.y),float(r.w),float(r.h),0,1};
        ctx->RSSetViewports(1,&vp);
        ctx->RSSetState(m_rs_cull_none.Get());
        ctx->IASetInputLayout(nullptr);
        ctx->VSSetShader(m_vs_fullscreen.Get(),nullptr,0);
        ctx->PSSetShader(lists.composite.Get(),nullptr,0);
        ctx->PSSetShaderResources(0,2,inputs);
        ctx->PSSetShaderResources(2,2,none);
        if (persistent) ctx->PSSetShaderResources(m_msaa_samples>1 ? 2 : 3,1,m_msaa_depth_lin_srv.GetAddressOf());
        ctx->OMSetDepthStencilState(m_ds_none.Get(),0);
        ctx->OMSetBlendState(m_bs_premul_alpha.Get(),blend,0xffffffffu);
        ctx->OMSetRenderTargets(1,m_msaa_color_rtv.GetAddressOf(),nullptr);
        ctx->Draw(3,0);
        ++draws;
        ctx->PSSetShaderResources(0,2,none);
        if (persistent) ctx->PSSetShaderResources(2,2,none);
    }
    ctx->RSSetViewports(1,&whole);
    return true;
}

bool GpuRenderer::ensure_oit_locked() {
    if (m_oit.blend) return true;
    // Keep the feature lazy. Failure must not publish a partial target set.
    Transparency next;
    const bool ms = m_msaa_samples>1;
    if (FAILED(m_device->CreatePixelShader(g_oit_weighted_dxbc,sizeof(g_oit_weighted_dxbc),nullptr,&next.accumulate)) ||
        FAILED(m_device->CreatePixelShader(ms ? g_oit_resolve_ms_dxbc : g_oit_resolve_dxbc,
            ms ? sizeof(g_oit_resolve_ms_dxbc) : sizeof(g_oit_resolve_dxbc),nullptr,&next.resolve))) return false;

    D3D11_BLEND_DESC bd{};
    bd.IndependentBlendEnable=TRUE;
    auto& sum=bd.RenderTarget[0];
    sum.BlendEnable=TRUE;
    sum.SrcBlend=sum.SrcBlendAlpha=sum.DestBlend=sum.DestBlendAlpha=D3D11_BLEND_ONE;
    sum.BlendOp=sum.BlendOpAlpha=D3D11_BLEND_OP_ADD;
    sum.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
    auto& reveal=bd.RenderTarget[1];
    reveal=sum;
    reveal.SrcBlend=reveal.SrcBlendAlpha=D3D11_BLEND_ZERO;
    reveal.DestBlend=D3D11_BLEND_INV_SRC_COLOR;
    reveal.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_RED;
    if (FAILED(m_device->CreateBlendState(&bd,&next.blend))) return false;

    D3D11_TEXTURE2D_DESC td{};
    m_msaa_color->GetDesc(&td);
    td.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
    for (int j=0;j<2;++j) {
        td.Format=j==0 ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_R32_FLOAT;
        ComPtr<ID3D11Texture2D> target;
        if (FAILED(m_device->CreateTexture2D(&td,nullptr,&target)) ||
            FAILED(m_device->CreateRenderTargetView(target.Get(),nullptr,&next.rtv[j])) ||
            FAILED(m_device->CreateShaderResourceView(target.Get(),nullptr,&next.srv[j]))) return false;
    }
    m_oit=std::move(next);
    m_rt_bytes+=uint64_t(td.Width)*td.Height*td.SampleDesc.Count*12;
    return true;
}

bool GpuRenderer::ensure_render_targets_locked(uint32_t width, uint32_t height) {
    if (width == 0 || height == 0 || width > kMaxCanvasDim || height > kMaxCanvasDim) return false;
    if (m_rt_width == width && m_rt_height == height && m_msaa_color_rtv && m_msaa_dsv &&
        m_resolved_color_uav && m_resolved_depth_srv && m_resolved_normal_srv && m_gtao_raw_uav) {
        return true;
    }

    release_rt_resources_locked();

    // 1. MSAA FP16 HDR Color Target
    {
        D3D11_TEXTURE2D_DESC td{};
        td.Width            = width;
        td.Height           = height;
        td.MipLevels        = 1;
        td.ArraySize        = 1;
        td.Format           = DXGI_FORMAT_R16G16B16A16_FLOAT;
        td.SampleDesc.Count = m_msaa_samples;
        td.Usage            = D3D11_USAGE_DEFAULT;
        td.BindFlags        = D3D11_BIND_RENDER_TARGET;
        if (FAILED(m_device->CreateTexture2D(&td, nullptr, m_msaa_color.GetAddressOf()))) return false;
        if (FAILED(m_device->CreateRenderTargetView(m_msaa_color.Get(), nullptr, m_msaa_color_rtv.GetAddressOf()))) return false;
    }

    // 2. MSAA R32F View-Space Linear Depth Target (+ SRV for Min-Depth CS resolve)
    {
        D3D11_TEXTURE2D_DESC td{};
        td.Width            = width;
        td.Height           = height;
        td.MipLevels        = 1;
        td.ArraySize        = 1;
        td.Format           = DXGI_FORMAT_R32_FLOAT;
        td.SampleDesc.Count = m_msaa_samples;
        td.Usage            = D3D11_USAGE_DEFAULT;
        td.BindFlags        = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(m_device->CreateTexture2D(&td, nullptr, m_msaa_depth_lin.GetAddressOf()))) return false;
        if (FAILED(m_device->CreateRenderTargetView(m_msaa_depth_lin.Get(), nullptr, m_msaa_depth_lin_rtv.GetAddressOf()))) return false;
        if (m_msaa_samples > 1) {
            D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
            srvd.Format        = DXGI_FORMAT_R32_FLOAT;
            srvd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DMS;
            if (FAILED(m_device->CreateShaderResourceView(m_msaa_depth_lin.Get(), &srvd, m_msaa_depth_lin_srv.GetAddressOf()))) return false;
        } else if (FAILED(m_device->CreateShaderResourceView(m_msaa_depth_lin.Get(),nullptr,&m_msaa_depth_lin_srv))) return false;
    }

    // 3. MSAA FP16 World Normal Target (+ SRV for Min-Depth-Matched CS resolve)
    {
        D3D11_TEXTURE2D_DESC td{};
        td.Width            = width;
        td.Height           = height;
        td.MipLevels        = 1;
        td.ArraySize        = 1;
        td.Format           = DXGI_FORMAT_R16G16B16A16_FLOAT;
        td.SampleDesc.Count = m_msaa_samples;
        td.Usage            = D3D11_USAGE_DEFAULT;
        td.BindFlags        = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(m_device->CreateTexture2D(&td, nullptr, m_msaa_normal.GetAddressOf()))) return false;
        if (FAILED(m_device->CreateRenderTargetView(m_msaa_normal.Get(), nullptr, m_msaa_normal_rtv.GetAddressOf()))) return false;
        if (m_msaa_samples > 1) {
            D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
            srvd.Format        = DXGI_FORMAT_R16G16B16A16_FLOAT;
            srvd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DMS;
            if (FAILED(m_device->CreateShaderResourceView(m_msaa_normal.Get(), &srvd, m_msaa_normal_srv.GetAddressOf()))) return false;
        }
    }

    // 4. MSAA Hardware Depth Buffer
    {
        D3D11_TEXTURE2D_DESC td{};
        td.Width            = width;
        td.Height           = height;
        td.MipLevels        = 1;
        td.ArraySize        = 1;
        td.Format           = DXGI_FORMAT_D32_FLOAT;
        td.SampleDesc.Count = m_msaa_samples;
        td.Usage            = D3D11_USAGE_DEFAULT;
        td.BindFlags        = D3D11_BIND_DEPTH_STENCIL;
        if (FAILED(m_device->CreateTexture2D(&td, nullptr, m_msaa_ds.GetAddressOf()))) return false;
        if (FAILED(m_device->CreateDepthStencilView(m_msaa_ds.Get(), nullptr, m_msaa_dsv.GetAddressOf()))) return false;
    }

    // 5. Resolved Single-Sample FP16 Color (SRV + UAV for XeGTAO apply & Blit)
    {
        D3D11_TEXTURE2D_DESC td{};
        td.Width            = width;
        td.Height           = height;
        td.MipLevels        = 1;
        td.ArraySize        = 1;
        td.Format           = DXGI_FORMAT_R16G16B16A16_FLOAT;
        td.SampleDesc.Count = 1;
        td.Usage            = D3D11_USAGE_DEFAULT;
        td.BindFlags        = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
        if (FAILED(m_device->CreateTexture2D(&td, nullptr, m_resolved_color.GetAddressOf()))) return false;
        if (FAILED(m_device->CreateShaderResourceView(m_resolved_color.Get(), nullptr, m_resolved_color_srv.GetAddressOf()))) return false;
        if (FAILED(m_device->CreateUnorderedAccessView(m_resolved_color.Get(), nullptr, m_resolved_color_uav.GetAddressOf()))) return false;
    }

    // 6. Resolved Min-Depth R32F (SRV + UAV)
    {
        D3D11_TEXTURE2D_DESC td{};
        td.Width            = width;
        td.Height           = height;
        td.MipLevels        = 1;
        td.ArraySize        = 1;
        td.Format           = DXGI_FORMAT_R32_FLOAT;
        td.SampleDesc.Count = 1;
        td.Usage            = D3D11_USAGE_DEFAULT;
        td.BindFlags        = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
        if (FAILED(m_device->CreateTexture2D(&td, nullptr, m_resolved_depth.GetAddressOf()))) return false;
        if (FAILED(m_device->CreateShaderResourceView(m_resolved_depth.Get(), nullptr, m_resolved_depth_srv.GetAddressOf()))) return false;
        if (FAILED(m_device->CreateUnorderedAccessView(m_resolved_depth.Get(), nullptr, m_resolved_depth_uav.GetAddressOf()))) return false;
    }

    // 7. Resolved World Normal FP16 (SRV + UAV)
    {
        D3D11_TEXTURE2D_DESC td{};
        td.Width            = width;
        td.Height           = height;
        td.MipLevels        = 1;
        td.ArraySize        = 1;
        td.Format           = DXGI_FORMAT_R16G16B16A16_FLOAT;
        td.SampleDesc.Count = 1;
        td.Usage            = D3D11_USAGE_DEFAULT;
        td.BindFlags        = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
        if (FAILED(m_device->CreateTexture2D(&td, nullptr, m_resolved_normal.GetAddressOf()))) return false;
        if (FAILED(m_device->CreateShaderResourceView(m_resolved_normal.Get(), nullptr, m_resolved_normal_srv.GetAddressOf()))) return false;
        if (FAILED(m_device->CreateUnorderedAccessView(m_resolved_normal.Get(), nullptr, m_resolved_normal_uav.GetAddressOf()))) return false;
    }

    // 8. XeGTAO Raw Visibility Buffer (R16_FLOAT SRV + UAV)
    {
        D3D11_TEXTURE2D_DESC td{};
        td.Width            = width;
        td.Height           = height;
        td.MipLevels        = 1;
        td.ArraySize        = 1;
        td.Format           = DXGI_FORMAT_R16_FLOAT;
        td.SampleDesc.Count = 1;
        td.Usage            = D3D11_USAGE_DEFAULT;
        td.BindFlags        = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
        if (FAILED(m_device->CreateTexture2D(&td, nullptr, m_gtao_raw.GetAddressOf()))) return false;
        if (FAILED(m_device->CreateShaderResourceView(m_gtao_raw.Get(), nullptr, m_gtao_raw_srv.GetAddressOf()))) return false;
        if (FAILED(m_device->CreateUnorderedAccessView(m_gtao_raw.Get(), nullptr, m_gtao_raw_uav.GetAddressOf()))) return false;
    }

    m_rt_width  = width;
    m_rt_height = height;
    uint64_t px = static_cast<uint64_t>(width) * static_cast<uint64_t>(height);
    m_rt_bytes  = px * (static_cast<uint64_t>(m_msaa_samples) * (8ULL + 4ULL + 8ULL + 4ULL) + (8ULL + 4ULL + 8ULL + 2ULL));
    return true;
}

bool GpuRenderer::upload_model_to_gpu_locked(ID3D11DeviceContext* ctx, const CpuModelData& cpu, const FileStamp& stamp, GpuModel& out) {
    out = GpuModel{};
    if (!cpu.valid || cpu.vertices.empty() || cpu.indices.size() < 3) return false;

    uint64_t vb_bytes = cpu.vertices.size() * sizeof(Vertex3D);
    uint64_t ib_bytes = cpu.indices.size() * sizeof(uint32_t);
    if (vb_bytes > 0x7FFFFFFFULL || ib_bytes > 0x7FFFFFFFULL) return false;

    const bool has_morphs = !cpu.morph_targets.empty();
    {
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth      = static_cast<UINT>(vb_bytes);
        bd.Usage          = has_morphs ? D3D11_USAGE_DYNAMIC : D3D11_USAGE_IMMUTABLE;
        bd.BindFlags      = D3D11_BIND_VERTEX_BUFFER;
        bd.CPUAccessFlags = has_morphs ? D3D11_CPU_ACCESS_WRITE : 0u;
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
    out.vb_dynamic = has_morphs;
    out.materials  = cpu.materials;
    out.submeshes  = cpu.submeshes;
    // Static bind-pose bounds. Transparent ordering is optional, keeping the
    // original material order for authored models that rely on it.
    out.submesh_centers.clear();
    if (cpu.submeshes.size() > 1) {
        out.submesh_centers.reserve(cpu.submeshes.size());
        for (const auto& sub : cpu.submeshes) {
            XMVECTOR lo = XMVectorReplicate(FLT_MAX);
            XMVECTOR hi = XMVectorReplicate(-FLT_MAX);
            const size_t end = (std::min)(cpu.indices.size(), size_t(sub.index_offset) + sub.index_count);
            for (size_t i = sub.index_offset; i < end; ++i) {
                const auto index = cpu.indices[i];
                if (index >= cpu.vertices.size()) continue;
                const auto* xyz = cpu.vertices[index].pos;
                const auto pt = XMVectorSet(xyz[0], xyz[1], xyz[2], 1.0f);
                lo = XMVectorMin(lo, pt);
                hi = XMVectorMax(hi, pt);
            }
            XMFLOAT3 mid{};
            XMStoreFloat3(&mid, XMVectorLerp(lo, hi, 0.5f));
            out.submesh_centers.push_back(mid);
        }
    }
    out.skeleton   = cpu.skeleton;
    if (has_morphs) {
        out.morph_targets = cpu.morph_targets;
        out.base_vertices = cpu.vertices;
        out.morphed_scratch.resize(cpu.vertices.size());
        out.last_morph_weights.assign(cpu.morph_targets.size(), -1.0f);
    }
    std::memcpy(out.center,   cpu.center,   sizeof(out.center));
    std::memcpy(out.bbox_min, cpu.bbox_min, sizeof(out.bbox_min));
    std::memcpy(out.bbox_max, cpu.bbox_max, sizeof(out.bbox_max));
    out.radius = cpu.radius;
    return true;
}

void GpuRenderer::apply_morph_targets_locked(ID3D11DeviceContext* ctx, GpuModel& model, const std::vector<float>& weights) {
    if (!model.vb_dynamic || model.morph_targets.empty() || model.base_vertices.empty()) return;

    const size_t n_w = (std::min)(weights.size(), model.morph_targets.size());
    bool changed = (model.last_morph_weights.size() != n_w);
    if (!changed) {
        for (size_t i = 0; i < n_w; ++i) {
            if (std::abs(model.last_morph_weights[i] - weights[i]) > 1e-5f) {
                changed = true;
                break;
            }
        }
    }
    if (!changed) return;

    model.morphed_scratch = model.base_vertices;
    bool any_nrm_changed = false;
    for (size_t ti = 0; ti < n_w; ++ti) {
        const float w = weights[ti];
        if (std::abs(w) < 1e-5f) continue;
        for (const auto& d : model.morph_targets[ti].deltas) {
            if (d.vertex_index >= model.morphed_scratch.size()) continue;
            Vertex3D& v = model.morphed_scratch[d.vertex_index];
            v.pos[0] += d.dpos[0] * w;
            v.pos[1] += d.dpos[1] * w;
            v.pos[2] += d.dpos[2] * w;
            if (d.dnrm[0] != 0.0f || d.dnrm[1] != 0.0f || d.dnrm[2] != 0.0f) {
                v.normal[0] += d.dnrm[0] * w;
                v.normal[1] += d.dnrm[1] * w;
                v.normal[2] += d.dnrm[2] * w;
                any_nrm_changed = true;
            }
        }
    }
    if (any_nrm_changed) {
        for (auto& v : model.morphed_scratch) {
            float l2 = v.normal[0] * v.normal[0] + v.normal[1] * v.normal[1] + v.normal[2] * v.normal[2];
            if (l2 > 1e-8f) {
                float inv = 1.0f / std::sqrt(l2);
                v.normal[0] *= inv;
                v.normal[1] *= inv;
                v.normal[2] *= inv;
            }
        }
    }

    D3D11_MAPPED_SUBRESOURCE map{};
    if (SUCCEEDED(ctx->Map(model.vb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &map))) {
        std::memcpy(map.pData, model.morphed_scratch.data(), model.morphed_scratch.size() * sizeof(Vertex3D));
        ctx->Unmap(model.vb.Get(), 0);
        model.last_morph_weights.assign(weights.begin(), weights.begin() + static_cast<std::ptrdiff_t>(n_w));
    }
}

void GpuRenderer::evict_gpu_models_to_budget_locked(uint64_t incoming_bytes) {
    while (!m_file_models.empty() && (m_model_bytes + m_rt_bytes + m_ibl_bytes + m_trace.bytes + m_map_bytes + incoming_bytes) > kDefaultVramBudget) {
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
    gm->geometry = std::make_shared<CpuModelData>(std::move(cpu));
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
    gm->geometry = cpu_data;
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

int GpuRenderer::draw_model_shadow_locked(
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
    if (!update_cb_locked(ctx, m_cb_object.Get(), &cbo, sizeof(cbo))) return 0;

    UINT stride = sizeof(Vertex3D);
    UINT offset = 0;
    ID3D11Buffer* vb = model.vb.Get();
    ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
    ctx->IASetIndexBuffer(model.ib.Get(), DXGI_FORMAT_R32_UINT, 0);

    ID3D11SamplerState* smp[1] = { m_samp_pbr.Get() };
    ctx->PSSetSamplers(0, 1, smp);

    int draws = 0;
    bool alpha_ps_bound = false;
    for (const auto& sub : model.submeshes) {
        if (sub.index_count < 3) continue;
        const auto& mat = (sub.material_index >= 0 && static_cast<size_t>(sub.material_index) < model.materials.size())
            ? model.materials[static_cast<size_t>(sub.material_index)]
            : model.materials[0];
        if (mat.alpha_mode == AlphaMode::Blend && mat.base_color[3] < 0.25f) continue;

        if (mat.alpha_mode == AlphaMode::Mask) {
            CBMaterial cbm{};
            cbm.base_color[3]     = clamp_f(mat.base_color[3], 0.0f, 1.0f);
            cbm.emissive_alpha[3] = (mat.alpha_cutoff > 0.001f) ? mat.alpha_cutoff : 0.5f;
            ID3D11ShaderResourceView* alb_srv = m_def_white_srv.Get();
            if (mat.albedo_tex >= 0 && static_cast<size_t>(mat.albedo_tex) < model.textures.size() &&
                model.textures[static_cast<size_t>(mat.albedo_tex)].srv) {
                alb_srv = model.textures[static_cast<size_t>(mat.albedo_tex)].srv.Get();
                cbm.mat_flags[0] = 1u;
            }
            if (!update_cb_locked(ctx, m_cb_material.Get(), &cbm, sizeof(cbm))) continue;
            ctx->PSSetShaderResources(0, 1, &alb_srv);
            if (!alpha_ps_bound) {
                ctx->PSSetShader(m_ps_shadow_alpha.Get(), nullptr, 0);
                alpha_ps_bound = true;
            }
        } else if (alpha_ps_bound) {
            ctx->PSSetShader(nullptr, nullptr, 0);
            alpha_ps_bound = false;
        }

        ctx->DrawIndexed(sub.index_count, sub.index_offset, 0);
        ++draws;
    }
    return draws;
}

int GpuRenderer::draw_model_main_locked(
    ID3D11DeviceContext* ctx,
    const GpuModel& model,
    const XMMATRIX& world,
    const RenderRequest& req,
    bool is_ground,
    bool is_shadow_catcher,
    bool use_skinning,
    uint32_t bone_count,
    bool alpha_blend_pass, const XMMATRIX* view)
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
    cbo.obj_flags[3] = is_shadow_catcher ? 1u : 0u;
    if (!update_cb_locked(ctx, m_cb_object.Get(), &cbo, sizeof(cbo))) return 0;

    UINT stride = sizeof(Vertex3D);
    UINT offset = 0;
    ID3D11Buffer* vb = model.vb.Get();
    ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
    ctx->IASetIndexBuffer(model.ib.Get(), DXGI_FORMAT_R32_UINT, 0);

    const bool is_wire = (req.shading_mode == 1);
    int draws = 0;

    std::vector<std::pair<float, size_t>> order;
    if (view && req.sort_transparent && alpha_blend_pass && !model.submesh_centers.empty()) {
        const XMMATRIX world_view = world * *view;
        order.reserve(model.submesh_centers.size());
        for (size_t i = 0; i < model.submesh_centers.size(); ++i) {
            const auto c = XMLoadFloat3(&model.submesh_centers[i]);
            const float z = XMVectorGetZ(XMVector3TransformCoord(c, world_view));
            order.emplace_back(std::isfinite(z) ? z : 0.0f, i);
        }
        // Right-handed view: smaller Z is farther. Index breaks ties deterministically.
        std::sort(order.begin(), order.end());
    }
    for (size_t i = 0; i < model.submeshes.size(); ++i) {
        const auto& sub = model.submeshes[order.empty() ? i : order[i].second];
        if (sub.index_count < 3) continue;
        const auto& mat = (sub.material_index >= 0 && static_cast<size_t>(sub.material_index) < model.materials.size())
            ? model.materials[static_cast<size_t>(sub.material_index)]
            : model.materials[0];

        // The legacy cutoff writes depth and loses all rear contributions.
        // Keep that behavior outside the opt-in PBR fragment-list path.
        const float opaque_at = (req.exact_oit && req.shading_mode == 0) ? 1.0f : 0.995f;
        const bool sub_is_blend = is_shadow_catcher || (mat.alpha_mode == AlphaMode::Blend) ||
                                  (!is_ground && req.opacity < opaque_at);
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

        uint32_t mr_flag  = 0u;
        uint32_t occ_flag = 0u;
        ID3D11ShaderResourceView* srvs[9] = {
            pick_srv(mat.albedo_tex,    m_def_white_srv.Get(),  cbm.mat_flags[0]),
            pick_srv(mat.normal_tex,    m_def_normal_srv.Get(), cbm.mat_flags[1]),
            pick_srv(mat.mr_tex,        m_def_white_srv.Get(),  mr_flag),
            pick_srv(mat.emissive_tex,  m_def_white_srv.Get(),  cbm.mat_flags[3]),
            m_shadow_srv.Get(),
            m_ibl_irrad_srv.Get(),
            m_ibl_spec_srv.Get(),
            m_brdf_lut_srv.Get(),
            pick_srv(mat.occlusion_tex, m_def_white_srv.Get(),  occ_flag),
        };
        if (!is_ground) for (auto it=req.materials.rbegin();it!=req.materials.rend();++it) {
            const auto& surface=**it;
            if (surface.part && surface.part!=sub.material_index+1) continue;
            std::copy_n(surface.albedo,3,cbm.base_color);
            std::copy_n(surface.emission,3,cbm.emissive_alpha);
            cbm.pbr_factors[0]=surface.metal;
            cbm.pbr_factors[1]=surface.rough;
            cbm.coat_irid[0]=surface.coat;
            if (surface.textures[0]) {srvs[0]=surface.textures[0].Get(); cbm.mat_flags[0]=1;}
            if (surface.textures[1]) {srvs[1]=surface.textures[1].Get(); cbm.mat_flags[1]=1;}
            if (surface.textures[2]) {srvs[2]=surface.textures[2].Get(); mr_flag=1; occ_flag=0;}
            cbm.wire_color[0]=surface.transmission;
            cbm.wire_color[1]=surface.ior;
            cbm.mat_flags[0]|=2u;
            break;
        }
        cbm.mat_flags[2] = mr_flag | (occ_flag << 1u);

        if (!update_cb_locked(ctx, m_cb_material.Get(), &cbm, sizeof(cbm))) continue;

        ctx->PSSetShaderResources(0, 9, srvs);
        if (is_wire) {
            ctx->RSSetState(m_rs_wireframe.Get());
        } else {
            ctx->RSSetState((mat.double_sided || is_shadow_catcher) ? m_rs_cull_none.Get() : m_rs_cull_back.Get());
        }
        ctx->DrawIndexed(sub.index_count, sub.index_offset, 0);
        ++draws;
    }
    return draws;
}

static DXGI_FORMAT resolve_rtv_format(DXGI_FORMAT f) noexcept {
    switch (f) {
        case DXGI_FORMAT_R16G16B16A16_TYPELESS: return DXGI_FORMAT_R16G16B16A16_FLOAT;
        case DXGI_FORMAT_R32G32B32A32_TYPELESS: return DXGI_FORMAT_R32G32B32A32_FLOAT;
        case DXGI_FORMAT_R8G8B8A8_TYPELESS:     return DXGI_FORMAT_R8G8B8A8_UNORM;
        case DXGI_FORMAT_B8G8R8A8_TYPELESS:     return DXGI_FORMAT_B8G8R8A8_UNORM;
        case DXGI_FORMAT_R10G10B10A2_TYPELESS:  return DXGI_FORMAT_R10G10B10A2_UNORM;
        default: return f;
    }
}

// Never hold the GPU lock over draw_poly. A nested draw or resource reset
// invalidates the pending pair of snapshots instead of filtering a stale frame.
uint64_t GpuRenderer::begin_editor_edges(ID3D11Texture2D* target) {
    std::lock_guard<std::mutex> lock(m_gpu_mtx);
    ++m_edge_serial;
    if (!target || !m_device_ready) return 0;
    ComPtr<ID3D11Device> dev;
    target->GetDevice(&dev);
    if (dev.Get()!=m_device.Get()) return 0;
    D3D11_TEXTURE2D_DESC desc{}, old{};
    target->GetDesc(&desc);
    if (!(desc.BindFlags & D3D11_BIND_RENDER_TARGET) || desc.SampleDesc.Count!=1 ||
        desc.MipLevels!=1 || desc.ArraySize!=1) return 0;
    const DXGI_FORMAT format=resolve_rtv_format(desc.Format);
    UINT stride=4;
    switch (format) {
        case DXGI_FORMAT_R16G16B16A16_FLOAT: stride=8; break;
        case DXGI_FORMAT_R32G32B32A32_FLOAT: stride=16; break;
        case DXGI_FORMAT_R8G8B8A8_UNORM:
        case DXGI_FORMAT_B8G8R8A8_UNORM:
        case DXGI_FORMAT_R10G10B10A2_UNORM: break;
        default: return 0;
    }
    const uint64_t bytes=2ULL*stride*desc.Width*desc.Height;
    if (bytes>(128ULL<<20)) return 0;
    if (!m_ps_edges && FAILED(dev->CreatePixelShader(g_editor_edges_dxbc,sizeof(g_editor_edges_dxbc),
                                                      nullptr,&m_ps_edges))) return 0;
    if (m_edges.image[0]) m_edges.image[0]->GetDesc(&old);
    if (desc.Width!=old.Width || desc.Height!=old.Height || desc.Format!=old.Format) {
        m_rt_bytes-=m_edges.bytes;
        m_edges={};
        desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        desc.Usage=D3D11_USAGE_DEFAULT;
        desc.MiscFlags=desc.CPUAccessFlags=0;
        D3D11_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Format=format;
        srv.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D;
        srv.Texture2D.MipLevels=1;
        EditorEdges edges;
        for (int i=0;i<2;++i) {
            if (FAILED(dev->CreateTexture2D(&desc,nullptr,&edges.image[i])) ||
                FAILED(dev->CreateShaderResourceView(edges.image[i].Get(),&srv,&edges.view[i]))) return 0;
        }
        edges.bytes=bytes;
        m_edges=std::move(edges);
        m_rt_bytes+=bytes;
    }
    ComPtr<ID3D11DeviceContext> ctx;
    dev->GetImmediateContext(&ctx);
    ctx->CopyResource(m_edges.image[0].Get(),target);
    return m_edge_serial;
}

void GpuRenderer::resolve_editor_edges(ID3D11Texture2D* target, uint64_t serial, float opacity) {
    std::lock_guard<std::mutex> lock(m_gpu_mtx);
    if (!serial || serial!=m_edge_serial || !m_edges.image[1]) return;
    ++m_edge_serial;
    D3D11_TEXTURE2D_DESC desc{};
    target->GetDesc(&desc);
    D3D11_RENDER_TARGET_VIEW_DESC view{};
    view.Format=resolve_rtv_format(desc.Format);
    view.ViewDimension=D3D11_RTV_DIMENSION_TEXTURE2D;
    ComPtr<ID3D11RenderTargetView> rtv;
    if (FAILED(m_device->CreateRenderTargetView(target,&view,&rtv))) return;
    ComPtr<ID3D11DeviceContext> ctx;
    m_device->GetImmediateContext(&ctx);
    D3D11StateGuard guard(ctx.Get());
    guard.unbind_hazards();
    const float params[4]={clamp_f(opacity,0.f,1.f),0,0,0};
    if (!m_cb_edges && !create_dynamic_cb(m_device.Get(),sizeof(params),m_cb_edges)) return;
    if (!update_cb_locked(ctx.Get(),m_cb_edges.Get(),params,sizeof(params))) return;
    ctx->PSSetConstantBuffers(0,1,m_cb_edges.GetAddressOf());
    ctx->CopyResource(m_edges.image[1].Get(),target);
    const D3D11_VIEWPORT vp{0,0,float(desc.Width),float(desc.Height),0,1};
    ctx->RSSetViewports(1,&vp);
    ctx->RSSetState(m_rs_cull_none.Get());
    ctx->OMSetRenderTargets(1,rtv.GetAddressOf(),nullptr);
    ctx->OMSetDepthStencilState(m_ds_none.Get(),0);
    ctx->OMSetBlendState(m_bs_opaque.Get(),nullptr,0xffffffff);
    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(m_vs_fullscreen.Get(),nullptr,0);
    ctx->PSSetShader(m_ps_edges.Get(),nullptr,0);
    ID3D11ShaderResourceView* views[]={m_edges.view[0].Get(),m_edges.view[1].Get()};
    ctx->PSSetShaderResources(0,2,views);
    ctx->Draw(3,0);
}

bool GpuRenderer::accepts_control(ID3D11Texture2D* fb,uintptr_t camera,int layer) const {
    const auto& pass=m_scene_pass;
    return !m_pending.models.empty() && m_pending.complete && layer==m_pending.layer+1 &&
        pass.stamp.valid && aul2box_bus::same_render(aul2box_bus::current_render,&pass.stamp) &&
        pass.camera==camera && pass.target==reinterpret_cast<uintptr_t>(fb);
}

ComPtr<ID3D11ShaderResourceView> GpuRenderer::material_map_locked(const std::wstring& path) {
    FileStamp stamp;
    if (path.empty() || !stat_file_w(path,stamp)) return {};
    auto it=m_maps.find(path);
    if (it!=m_maps.end()) {
        if (it->second.stamp==stamp) {
            it->second.used=m_frame_counter;
            return it->second.srv;
        }
        m_map_bytes-=it->second.bytes;
        m_maps.erase(it);
    }
    CpuTextureData pixels;
    if (!decode_image_wic_file(path,pixels,false) || !pixels.width || !pixels.height ||
        pixels.width>kMaxCanvasDim || pixels.height>kMaxCanvasDim) return {};
    MapEntry entry{stamp,{},pixels.rgba8.size()*4/3,m_frame_counter};
    while (!m_maps.empty() && m_map_bytes+entry.bytes>256ULL*1024*1024) {
        const auto victim=std::min_element(m_maps.begin(),m_maps.end(),[](const auto& a,const auto& b) {
            return a.second.used<b.second.used;
        });
        m_map_bytes-=victim->second.bytes;
        m_maps.erase(victim);
    }
    D3D11_TEXTURE2D_DESC d{};
    d.Width=pixels.width; d.Height=pixels.height; d.ArraySize=d.SampleDesc.Count=1;
    d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
    d.MiscFlags=D3D11_RESOURCE_MISC_GENERATE_MIPS;
    d.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    ComPtr<ID3D11Texture2D> image;
    if (FAILED(m_device->CreateTexture2D(&d,nullptr,&image)) ||
        FAILED(m_device->CreateShaderResourceView(image.Get(),nullptr,&entry.srv))) return {};
    ComPtr<ID3D11DeviceContext> ctx;
    m_device->GetImmediateContext(&ctx);
    ctx->UpdateSubresource(image.Get(),0,nullptr,pixels.rgba8.data(),pixels.width*4,0);
    ctx->GenerateMips(entry.srv.Get());
    m_maps.emplace(path,entry);
    m_map_bytes+=entry.bytes;
    return entry.srv;
}

void GpuRenderer::add_material(ID3D11Texture2D* fb,uintptr_t camera,int layer,std::shared_ptr<SceneMaterial> mat) {
    std::lock_guard<std::mutex> lock(m_gpu_mtx);
    if (!accepts_control(fb,camera,layer)) return;
    for (int i=0;i<3;++i) mat->textures[i]=material_map_locked(mat->paths[i]);
    m_pending.materials.emplace_back(std::move(mat));
    m_pending.layer=layer;
}

void GpuRenderer::add_lights(ID3D11Texture2D* fb,uintptr_t camera,int layer,const SceneLight* data,unsigned n) {
    std::lock_guard<std::mutex> lock(m_gpu_mtx);
    if (!accepts_control(fb,camera,layer)) return;
    if (m_pending.lights.size()+n<=kMaxLights)
        m_pending.lights.insert(m_pending.lights.end(),data,data+n);
    else log_warn(L"Mesh3D scene light sample budget exceeded");
    m_pending.layer=layer;
}

bool GpuRenderer::finish_scene(ID3D11Texture2D* fb,uintptr_t camera,int layer,SceneOptions options) {
    std::lock_guard<std::mutex> lock(m_gpu_mtx);
    if (!accepts_control(fb,camera,layer)) return false;
    auto batch=std::move(m_pending);
    m_pending={};
    batch.options=options;
    struct Restore {
        Aul2RenderStamp saved=aul2box_bus::current_render;
        ~Restore(){ aul2box_bus::current_render=saved; }
    } restore;
    m_scene_pass={};
    for (auto& item:batch.models) {
        auto& r=item.request;
        for (const auto& mat:batch.materials)
            if (!mat->layer || mat->layer==r.scene_layer+1) r.materials.push_back(mat);
        r.trace_scene=true;
    }
    if (!m_trace.prepare(m_device.Get(),batch)) {
        log_warn(L"Mesh3D scene geometry exceeds trace limits or cannot be uploaded");
        return false;
    }
    for (auto& item:batch.models) {
        auto& r=item.request;
        aul2box_bus::current_render.object_id=item.object;
        r.ibl_intensity=options.environment;
        r.cast_shadows=options.shadows;
        if (!render_locked(fb,r,nullptr,&batch,&item==&batch.models.back())) {
            m_scene_pass={};
            return false;
        }
    }
    m_scene_pass.layer=layer;
    return true;
}

bool GpuRenderer::render(ID3D11Texture2D* target_tex, const RenderRequest& req, HostMesh* host) {
    std::lock_guard<std::mutex> lock(m_gpu_mtx);
    return render_locked(target_tex,req,host,nullptr,true);
}

bool GpuRenderer::render_locked(ID3D11Texture2D* target_tex,const RenderRequest& req,HostMesh* host,
                                const SceneBatch* batch,bool last_model) {
    if (!target_tex) return false;

    LARGE_INTEGER qpc_freq{}, qpc_t0{};
    QueryPerformanceFrequency(&qpc_freq);
    QueryPerformanceCounter(&qpc_t0);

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

    ++m_edge_serial;
    if (!ensure_device_locked(dev.Get())) return false;
    if (!ensure_render_targets_locked(target_desc.Width, target_desc.Height)) return false;

    const bool scene = req.scene_camera != 0;
    if (scene && m_edges.bytes) {
        m_rt_bytes-=m_edges.bytes;
        m_edges={};
    }
    const ScenePass last = m_scene_pass;
    m_scene_pass = {}; // Any abort or standalone render invalidates the chain.
    auto stamp = aul2box_bus::current_render;
    const auto priority=std::make_pair(req.model_type,stamp.object_id);
    stamp.object_id = stamp.effect_id = 0;
    const auto target_key = reinterpret_cast<uintptr_t>(target_tex);
    const bool editing=scene && req.editor.focal_px>0;
    const bool shared=scene && last.continues(req,target_tex,editing);
    // Adjacent 3D layers resolve their covered samples together, against the
    // untouched backdrop. Preserve intervening 2D layers if there is a gap.
    bool continue_color = shared && req.scene_layer-last.layer==1;
    if (scene) {
        if (!(target_desc.BindFlags & D3D11_BIND_RENDER_TARGET) ||
            target_desc.SampleDesc.Count!=1 || target_desc.MipLevels!=1 || target_desc.ArraySize!=1) return false;
        D3D11_TEXTURE2D_DESC old{};
        if (m_backdrop) m_backdrop->GetDesc(&old);
        if (old.Format!=target_desc.Format || old.Width!=target_desc.Width || old.Height!=target_desc.Height) {
            auto desc = target_desc;
            desc.Usage=D3D11_USAGE_DEFAULT;
            desc.BindFlags=desc.MiscFlags=desc.CPUAccessFlags=0;
            if (FAILED(dev->CreateTexture2D(&desc,nullptr,m_backdrop.ReleaseAndGetAddressOf()))) return false;
            continue_color=false;
        }
    }

    const bool sorted = req.exact_oit && req.shading_mode==0;
    const bool weighted = !sorted && req.weighted_oit && req.shading_mode==0;
    if (sorted && !ensure_lists_locked()) return false;
    if (weighted && !ensure_oit_locked()) return false;

    // Acquire Canonical Full-Pipeline RAII State Guard
    D3D11StateGuard guard(ctx.Get());

    const bool timer_started = m_gpu_timer.begin(dev.Get(), ctx.Get());
    int total_draws = 0;

    // 1. Key Light Direction (also drives Nishita sky sun if no HDRI file is set)
    float ka = req.key_azim_deg * kDegToRad;
    float ke = clamp_f(req.key_elev_deg, -85.0f, 89.0f) * kDegToRad;
    XMVECTOR key_dir = XMVector3Normalize(XMVectorSet(
        std::cos(ke) * std::cos(ka),
        std::sin(ke),
        std::cos(ke) * std::sin(ka),
        0.0f));
    XMFLOAT3 sun_dir_f{};
    XMStoreFloat3(&sun_dir_f, key_dir);

    // 2. Ensure GPU Cubemap IBL (cached per HDRI file or Nishita sun angle)
    if (!ensure_ibl_locked(ctx.Get(), req, sun_dir_f)) {
        if (timer_started) m_gpu_timer.end(ctx.Get());
        return false;
    }

    // 3. Load/Cache Model, Optional Ground Plane & Optional VMD Motion
    GpuModel* model = nullptr;
    GpuModel script_model;
    if (req.script_mesh) {
        if (!upload_model_to_gpu_locked(ctx.Get(),*req.script_mesh,{},script_model)) {
            if (timer_started) m_gpu_timer.end(ctx.Get());
            return false;
        }
        script_model.geometry=req.script_mesh;
        model=&script_model;
    } else if (req.model_type == ProceduralMeshType::External && !req.model_path.empty()) {
        model = get_or_upload_file_model_locked(ctx.Get(), req.model_path);
    }
    if (!model) {
        ProceduralMeshType fallback = (req.model_type == ProceduralMeshType::External)
            ? ProceduralMeshType::Sphere
            : req.model_type;
        model = get_or_upload_procedural_locked(ctx.Get(), fallback);
    }
    if (!model) {
        if (timer_started) m_gpu_timer.end(ctx.Get());
        return false;
    }

    const bool draw_ground = req.ground_plane || req.shadow_catcher;
    const bool use_shadow_catcher = req.shadow_catcher && (req.shading_mode == 0);
    GpuModel* ground_model = nullptr;
    if (draw_ground) {
        ground_model = get_or_upload_procedural_locked(ctx.Get(), ProceduralMeshType::GroundPlane);
    }

    std::shared_ptr<VmdMotionData> vmd_motion;
    if (!req.motion_path.empty()) {
        vmd_motion = get_or_load_vmd_locked(req.motion_path);
    }

    // 4. Evaluate Morph Targets (glTF blendshapes + PMX vertex morphs + VMD morph curves)
    if (!model->morph_targets.empty()) {
        std::vector<float> mweights;
        evaluate_morph_weights(
            model->skeleton,
            model->morph_targets,
            vmd_motion.get(),
            req.anim_time,
            req.anim_clip,
            req.morph_index,
            req.morph_weight,
            mweights);
        apply_morph_targets_locked(ctx.Get(), *model, mweights);
    }

    // 5. Evaluate 512-Bone Dual-Quaternion Skinning Palette (VMD / glTF clips / procedural twist)
    DualQuatPalette dq{};
    evaluate_dual_quats(model->skeleton, req.anim_time, req.anim_clip, req.dq_twist, dq, vmd_motion.get());
    const bool use_skinning = (dq.active_bones > 0);
    if (use_skinning) {
        D3D11_MAPPED_SUBRESOURCE bmap{};
        if (SUCCEEDED(ctx->Map(m_bones_buf.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &bmap))) {
            std::memcpy(bmap.pData, dq.bones.data(), kMaxBones * sizeof(BoneDualQuat));
            ctx->Unmap(m_bones_buf.Get(), 0);
        }
    }

    const bool append_fragments = continue_color && last.transparent;
    const bool scene_transparency = scene && (append_fragments || req.opacity<0.995f ||
        std::any_of(model->materials.begin(),model->materials.end(),
            [](const auto& mat) { return mat.alpha_mode==AlphaMode::Blend; }));
    if (scene_transparency && !ensure_lists_locked(true)) {
        if (timer_started) m_gpu_timer.end(ctx.Get());
        return false;
    }

    // 6. Model & Ground World Matrices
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

    // 7. Camera Matrices
    XMVECTOR eye{}, target{};
    if (editing) {
        eye=XMVectorSetW(XMLoadFloat3(&req.editor.eye),1.f);
    } else if (req.use_explicit_cam) {
        eye    = XMVectorSet(req.cam_pos[0], req.cam_pos[1], req.cam_pos[2], 1.0f);
        target = XMVectorSet(req.cam_target[0], req.cam_target[1], req.cam_target[2], 1.0f);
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

    float aspect  = static_cast<float>(target_desc.Width) / static_cast<float>((std::max)(target_desc.Height, 1u));
    float fov_rad = clamp_f(req.cam_fov_deg, 10.0f, 130.0f) * kDegToRad;
    const float focal=editing ? req.editor.focal_px : req.focal_px;
    if (scene && focal>0) fov_rad=2.f*atanf(target_desc.Height*0.5f/focal);
    float near_z  = 0.08f;
    float far_z   = 250.0f;

    XMMATRIX view = editing ? XMLoadFloat4x4(&req.editor.matrix)
                            : camera::roll(camera::look_at(eye,target),req.use_explicit_cam ? req.cam_roll_deg : 0.f);
    // Reversed D32F avoids rounding nearby intersection samples to the same
    // depth. The view-space MRT and the shadow map keep their original units.
    XMMATRIX proj = scene ? XMMatrixPerspectiveFovRH(fov_rad,aspect,far_z,near_z)
                           : XMMatrixPerspectiveFovRH(fov_rad,aspect,near_z,far_z);
    XMMATRIX view_proj = view * proj;

    // 8. Shadow Frustum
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

    // 9. Populate Frame Constant Buffer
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
    cbf.render_params[3] = static_cast<float>(kIblSpecMips - 1u);

    cbf.pcss_ao_params[0] = clamp_f(req.shadow_softness, 0.001f, 0.08f);
    cbf.pcss_ao_params[1] = clamp_f(req.shadow_catcher_opacity, 0.0f, 1.0f);
    cbf.pcss_ao_params[2] = clamp_f(req.ao_strength, 0.0f, 2.0f);
    cbf.pcss_ao_params[3] = clamp_f(req.ao_radius, 0.05f, 4.0f);

    uint32_t num_lights = 0;
    {
        S3DLightCB& L0 = cbf.lights[num_lights++];
        L0.pos_or_dir_type[0]  = sun_dir_f.x;
        L0.pos_or_dir_type[1]  = sun_dir_f.y;
        L0.pos_or_dir_type[2]  = sun_dir_f.z;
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

    if (batch && !batch->lights.empty()) {
        num_lights=static_cast<uint32_t>(batch->lights.size());
        std::copy(batch->lights.begin(),batch->lights.end(),cbf.lights);
    }
    cbf.light_count[0] = num_lights;
    cbf.light_count[1] = use_skinning ? 1u : 0u;
    cbf.light_count[2] = m_ibl_from_hdri ? 1u : 0u;
    cbf.light_count[3] = scene ? 1u : 0u;
    if (!update_cb_locked(ctx.Get(), m_cb_frame.Get(), &cbf, sizeof(cbf))) {
        if (timer_started) m_gpu_timer.end(ctx.Get());
        return false;
    }

    ctx->IASetInputLayout(m_input_layout.Get());
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    ID3D11Buffer* cbs_main[3] = { m_cb_frame.Get(), m_cb_object.Get(), m_cb_material.Get() };
    ctx->VSSetConstantBuffers(0, 3, cbs_main);
    ctx->PSSetConstantBuffers(0, 3, cbs_main);

    ID3D11ShaderResourceView* vs_bones_srv[1] = { m_bones_srv.Get() };
    ctx->VSSetShaderResources(0, 1, vs_bones_srv);

    // 10. Pass 1: 2048^2 Shadow Map Pass (with Alpha-Cutout masked caster support!)
    if (req.cast_shadows && !batch) {
        ctx->ClearDepthStencilView(m_shadow_dsv.Get(), D3D11_CLEAR_DEPTH, 1.0f, 0);
        ID3D11RenderTargetView* null_rtv = nullptr;
        ctx->OMSetRenderTargets(1, &null_rtv, m_shadow_dsv.Get());

        D3D11_VIEWPORT svp{ 0.0f, 0.0f, static_cast<float>(kShadowMapSize), static_cast<float>(kShadowMapSize), 0.0f, 1.0f };
        ctx->RSSetViewports(1, &svp);
        ctx->RSSetState(m_rs_shadow.Get());
        ctx->OMSetDepthStencilState(m_ds_opaque.Get(), 0);
        ctx->VSSetShader(m_vs_shadow.Get(), nullptr, 0);
        ctx->PSSetShader(nullptr, nullptr, 0);

        total_draws += draw_model_shadow_locked(ctx.Get(), *model, model_world, use_skinning, dq.active_bones);

        guard.unbind_hazards();
        // Rebind VS bone SRV after unbind_hazards()
        ctx->VSSetShaderResources(0, 1, vs_bones_srv);
    }

    // 11. Pass 2: 4xMSAA 3-MRT Main PBR Pass (Color + View Depth + World Normal)
    {
        const float clear_rgba[4]  = { 0.0f, 0.0f, 0.0f, 0.0f };
        const float clear_depth[4] = { 1e6f, 0.0f, 0.0f, 0.0f };
        if (append_fragments) ctx->CopyResource(m_msaa_color.Get(),m_lists.opaque.Get());
        if (!continue_color) ctx->ClearRenderTargetView(m_msaa_color_rtv.Get(), clear_rgba);
        if (!shared) {
            ctx->ClearRenderTargetView(m_msaa_depth_lin_rtv.Get(), clear_depth);
            ctx->ClearRenderTargetView(m_msaa_normal_rtv.Get(), clear_rgba);
            ctx->ClearDepthStencilView(m_msaa_dsv.Get(), D3D11_CLEAR_DEPTH, scene ? 0.f : 1.f, 0);
        }

        ID3D11RenderTargetView* rtvs[3] = {
            m_msaa_color_rtv.Get(),
            m_msaa_depth_lin_rtv.Get(),
            m_msaa_normal_rtv.Get()
        };
        ctx->OMSetRenderTargets(3, rtvs, m_msaa_dsv.Get());

        D3D11_VIEWPORT vp{ 0.0f, 0.0f, static_cast<float>(target_desc.Width), static_cast<float>(target_desc.Height), 0.0f, 1.0f };
        ctx->RSSetViewports(1, &vp);

        ctx->VSSetShader(m_vs_main.Get(), nullptr, 0);
        if (batch) m_trace.bind(ctx.Get(),batch->options);
        ctx->PSSetShader(batch ? m_trace.opaque.Get() : (req.shading_mode==0 ? m_ps_main.Get() : m_ps_wireframe.Get()),nullptr,0);

        ID3D11SamplerState* samps[3] = { m_samp_pbr.Get(), m_samp_shadow.Get(), m_samp_linear_clamp.Get() };
        ctx->PSSetSamplers(0, 3, samps);

        const float bf[4] = { 0, 0, 0, 0 };
        ctx->OMSetBlendState(m_bs_opaque.Get(), bf, 0xFFFFFFFFu);
        // Two intersecting surfaces can round to identical D32 samples.
        // Break exact ties by model and object identity without biasing depth.
        const bool strict=shared && priority<last.priority;
        const auto scene_depth=strict ? m_scene_strict.Get() : m_scene_write.Get();
        ctx->OMSetDepthStencilState(scene ? scene_depth : m_ds_opaque.Get(), 0);

        // Opaque solid floor (if ground_plane is on and NOT Shadow Catcher)
        if (ground_model && !use_shadow_catcher) {
            total_draws += draw_model_main_locked(ctx.Get(), *ground_model, ground_world, req, true, false, false, 0, false);
        }
        // Opaque + Alpha-Cutout model submeshes
        total_draws += draw_model_main_locked(ctx.Get(), *model, model_world, req, false, false, use_skinning, dq.active_bones, false);

        // Premultiplied Alpha-Blended Pass (Shadow Catcher + transparent submeshes)
        ctx->OMSetBlendState(m_bs_premul_alpha.Get(), bf, 0xFFFFFFFFu);
        ctx->OMSetDepthStencilState(scene ? m_scene_read.Get() : m_ds_blend.Get(), 0);
        if (ground_model && use_shadow_catcher) {
            total_draws += draw_model_main_locked(ctx.Get(), *ground_model, ground_world, req, true, true, false, 0, true);
        }
        if (sorted || scene_transparency) {
            if (!draw_sorted_locked(ctx.Get(),*model,model_world,req,use_skinning,dq.active_bones,total_draws,
                                    scene_transparency,append_fragments)) {
                guard.unbind_hazards();
                if (timer_started) m_gpu_timer.end(ctx.Get());
                return false;
            }
        } else if (!weighted) {
            total_draws += draw_model_main_locked(ctx.Get(), *model, model_world, req, false, false, use_skinning, dq.active_bones, true, &view);
        } else {
            const float one[4]={1,1,1,1};
            ID3D11RenderTargetView* targets[]={m_oit.rtv[0].Get(),m_oit.rtv[1].Get()};
            ctx->ClearRenderTargetView(targets[0],bf);
            ctx->ClearRenderTargetView(targets[1],one);
            ctx->OMSetRenderTargets(2,targets,m_msaa_dsv.Get());
            ctx->OMSetBlendState(m_oit.blend.Get(),bf,0xFFFFFFFFu);
            ctx->PSSetShader(m_oit.accumulate.Get(),nullptr,0);
            int layers = draw_model_main_locked(ctx.Get(),*model,model_world,req,false,false,use_skinning,dq.active_bones,true);
            total_draws+=layers;
            if (layers>0) {
                ctx->OMSetRenderTargets(1,m_msaa_color_rtv.GetAddressOf(),nullptr);
                ctx->OMSetDepthStencilState(m_ds_none.Get(),0);
                ctx->OMSetBlendState(m_bs_premul_alpha.Get(),bf,0xFFFFFFFFu);
                ctx->RSSetState(m_rs_cull_none.Get());
                ctx->IASetInputLayout(nullptr);
                ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                ctx->VSSetShader(m_vs_fullscreen.Get(),nullptr,0);
                ctx->PSSetShader(m_oit.resolve.Get(),nullptr,0);
                ID3D11ShaderResourceView* inputs[]={m_oit.srv[0].Get(),m_oit.srv[1].Get()};
                ctx->PSSetShaderResources(m_msaa_samples>1 ? 2 : 0,2,inputs);
                ctx->Draw(3,0);
                ++total_draws;
            }
        }

        guard.unbind_hazards();
    }

    const float ao=continue_color ? (std::max)(last.ao,req.ao_strength) : req.ao_strength;
    const float radius=continue_color ? (std::max)(last.radius,req.ao_radius) : req.ao_radius;
    if (!last_model) {
        m_scene_pass={stamp,req.scene_camera,target_key,req.scene_layer,scene_transparency,ao,radius,req.editor,priority};
        if (timer_started) m_gpu_timer.end(ctx.Get());
        return true;
    }

    // 12. Pass 3: MSAA Resolve — Hardware Color Resolve + Custom Min-Depth/Normal CS Resolve
    if (m_msaa_samples > 1) {
        ctx->ResolveSubresource(m_resolved_color.Get(), 0, m_msaa_color.Get(), 0, DXGI_FORMAT_R16G16B16A16_FLOAT);

        CBResolve cbr{};
        cbr.params[0] = target_desc.Width;
        cbr.params[1] = target_desc.Height;
        cbr.params[2] = m_msaa_samples;
        update_cb_locked(ctx.Get(), m_cb_resolve.Get(), &cbr, sizeof(cbr));

        ID3D11Buffer* cbs[1] = { m_cb_resolve.Get() };
        ID3D11ShaderResourceView* srvs[2] = { m_msaa_depth_lin_srv.Get(), m_msaa_normal_srv.Get() };
        ID3D11UnorderedAccessView* uavs[2] = { m_resolved_depth_uav.Get(), m_resolved_normal_uav.Get() };
        ctx->CSSetConstantBuffers(0, 1, cbs);
        ctx->CSSetShaderResources(0, 2, srvs);
        ctx->CSSetUnorderedAccessViews(0, 2, uavs, nullptr);
        ctx->CSSetShader(m_cs_msaa_resolve.Get(), nullptr, 0);
        ctx->Dispatch(div_up(target_desc.Width, 8u), div_up(target_desc.Height, 8u), 1u);
        guard.unbind_compute_io();
        ++total_draws;
    } else {
        ctx->CopyResource(m_resolved_color.Get(), m_msaa_color.Get());
        ctx->CopyResource(m_resolved_depth.Get(), m_msaa_depth_lin.Get());
        ctx->CopyResource(m_resolved_normal.Get(), m_msaa_normal.Get());
    }

    // 13. Pass 4: XeGTAO (Ground-Truth Horizon-Based Ambient Occlusion) + Bilateral Multi-Bounce Apply
    if (req.shading_mode == 0 && ao > 0.001f) {
        const float half_tan = std::tan(fov_rad * 0.5f);
        CBXeGtao cbg{};
        XMStoreFloat4x4(&cbg.view, view);
        cbg.dims[0]   = static_cast<float>(target_desc.Width);
        cbg.dims[1]   = static_cast<float>(target_desc.Height);
        cbg.dims[2]   = 1.0f / static_cast<float>(target_desc.Width);
        cbg.dims[3]   = 1.0f / static_cast<float>(target_desc.Height);
        cbg.proj[0]   = aspect * half_tan;
        cbg.proj[1]   = half_tan;
        cbg.proj[2]   = 0.5f * static_cast<float>(target_desc.Height) / (std::max)(half_tan, 1e-4f);
        cbg.proj[3]   = scene ? 0.f : static_cast<float>(req.frame_index);
        cbg.params[0] = clamp_f(req.ao_strength, 0.0f, 2.0f);
        cbg.params[1] = clamp_f(radius, 0.05f, 4.0f);
        cbg.params[2] = scene ? 1.f : 0.f;
        cbg.params[3] = 0.0f;
        update_cb_locked(ctx.Get(), m_cb_xegtao.Get(), &cbg, sizeof(cbg));

        ID3D11Buffer* cbs[1] = { m_cb_xegtao.Get() };
        ctx->CSSetConstantBuffers(0, 1, cbs);

        // 13a. Horizon integration
        {
            ID3D11ShaderResourceView*  srvs[2] = { m_resolved_depth_srv.Get(), m_resolved_normal_srv.Get() };
            ID3D11UnorderedAccessView* uavs[1] = { m_gtao_raw_uav.Get() };
            ctx->CSSetShaderResources(0, 2, srvs);
            ctx->CSSetUnorderedAccessViews(0, 1, uavs, nullptr);
            ctx->CSSetShader(m_cs_xegtao_main.Get(), nullptr, 0);
            ctx->Dispatch(div_up(target_desc.Width, 8u), div_up(target_desc.Height, 8u), 1u);
            guard.unbind_compute_io();
            ++total_draws;
        }

        // 13b. Depth/normal-aware 3x3 bilateral denoise + multi-bounce AO modulation
        {
            ID3D11ShaderResourceView*  srvs[3] = { m_resolved_depth_srv.Get(), m_resolved_normal_srv.Get(), m_gtao_raw_srv.Get() };
            ID3D11UnorderedAccessView* uavs[1] = { m_resolved_color_uav.Get() };
            ctx->CSSetShaderResources(0, 3, srvs);
            ctx->CSSetUnorderedAccessViews(0, 1, uavs, nullptr);
            ctx->CSSetShader(m_cs_xegtao_apply.Get(), nullptr, 0);
            ctx->Dispatch(div_up(target_desc.Width, 8u), div_up(target_desc.Height, 8u), 1u);
            guard.unbind_compute_io();
            ++total_draws;
        }
        ctx->CSSetShader(nullptr, nullptr, 0);
    }

    // 14. Present Resolved Linear FP16 HDR Output to AviUtl2 Target Texture
    if (!scene && target_desc.Format == DXGI_FORMAT_R16G16B16A16_FLOAT && target_desc.SampleDesc.Count == 1) {
        ctx->CopyResource(target_tex, m_resolved_color.Get());
    } else if (target_desc.BindFlags & D3D11_BIND_RENDER_TARGET) {
        D3D11_RENDER_TARGET_VIEW_DESC rtvd{};
        rtvd.Format        = resolve_rtv_format(target_desc.Format);
        rtvd.ViewDimension = (target_desc.SampleDesc.Count > 1) ? D3D11_RTV_DIMENSION_TEXTURE2DMS : D3D11_RTV_DIMENSION_TEXTURE2D;
        ComPtr<ID3D11RenderTargetView> dst_rtv;
        if (FAILED(m_device->CreateRenderTargetView(target_tex, &rtvd, dst_rtv.GetAddressOf()))) {
            if (timer_started) m_gpu_timer.end(ctx.Get());
            return false;
        }

        if (scene) {
            if (continue_color || batch) ctx->CopyResource(target_tex,m_backdrop.Get());
            else ctx->CopyResource(m_backdrop.Get(),target_tex);
        }
        ID3D11RenderTargetView* rtv_arr[1] = { dst_rtv.Get() };
        ctx->OMSetRenderTargets(1, rtv_arr, nullptr);
        D3D11_VIEWPORT vp{ 0.0f, 0.0f, static_cast<float>(target_desc.Width), static_cast<float>(target_desc.Height), 0.0f, 1.0f };
        ctx->RSSetViewports(1, &vp);
        ctx->RSSetState(m_rs_cull_none.Get());
        ctx->OMSetDepthStencilState(m_ds_none.Get(), 0);
        const float bf[4] = { 0, 0, 0, 0 };
        ctx->OMSetBlendState(scene ? m_bs_premul_alpha.Get() : m_bs_opaque.Get(), bf, 0xFFFFFFFFu);

        ctx->IASetInputLayout(nullptr);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(m_vs_fullscreen.Get(), nullptr, 0);
        ctx->PSSetShader(m_ps_blit.Get(), nullptr, 0);
        ID3D11ShaderResourceView* src_srv[1] = { m_resolved_color_srv.Get() };
        ID3D11SamplerState*       src_smp[1] = { m_samp_linear_clamp.Get() };
        ctx->PSSetShaderResources(0, 1, src_srv);
        ctx->PSSetSamplers(0, 1, src_smp);
        ctx->Draw(3, 0);
        ++total_draws;
    } else {
        if (timer_started) m_gpu_timer.end(ctx.Get());
        return false;
    }

    const double gpu_ms = timer_started ? m_gpu_timer.end(ctx.Get()) : m_gpu_timer.last_ms();

    // Submit local vertices. The host applies its own group, camera and editor transforms.
    if (host && model->geometry) {
        if (ground_model && ground_model->geometry && req.ground_plane) {
            const auto& floor = *ground_model->geometry;
            host->append(floor, floor.vertices, {}, req,
                         XMMatrixTranslation(req.tx, req.ty + req.ground_y, req.tz), true);
        }
        const auto& points = model->vb_dynamic ? model->morphed_scratch : model->geometry->vertices;
        host->append(*model->geometry, points, dq, req, norm_m * user_m, false);
    }

    // Retain only the contiguous run. A compositing layer or a new camera
    // ends it, so replay cannot erase a 2D layer between two model groups.
    if (!batch) {
        if (!continue_color) m_pending={};
        if (scene && stamp.valid && m_pending.complete) {
            m_pending.layer=req.scene_layer;
            if (m_pending.models.size()>=128 || !model->geometry) {
                m_pending.complete=false;
            } else {
                auto& item=m_pending.models.emplace_back();
                item.request=req;
                item.object=priority.second;
                item.mesh=model->geometry;
                item.maps.reserve(model->textures.size());
                for (const auto& tex:model->textures) item.maps.emplace_back(tex.srv);
                if (ground_model && !use_shadow_catcher) item.floor=ground_model->geometry;
                XMStoreFloat4x4(&item.world,model_world);
                XMStoreFloat4x4(&item.floor_world,ground_world);
                if (use_skinning) item.palette=std::make_shared<DualQuatPalette>(dq);
                if (model->vb_dynamic) item.deformed=model->morphed_scratch;
            }
        }
    }

    // Update AOV Bus v2 Metadata
    m_last_aov_meta.struct_size = static_cast<uint32_t>(sizeof(Aul2AovMeta));
    m_depth_stamp = aul2box_bus::current_render;
    m_scene_light.struct_size = sizeof(m_scene_light);
    XMFLOAT4X4 basis;
    XMStoreFloat4x4(&basis, XMMatrixTranspose(view));
    std::memcpy(m_scene_light.camera_to_world, &basis, sizeof(m_scene_light.camera_to_world));
    m_scene_light.yaw_rad = req.ibl_rot_deg * kDegToRad;
    m_scene_light.max_mip = static_cast<float>(kIblSpecMips - 1);
    m_scene_light.intensity = req.ibl_intensity;
    m_scene_light.focal_px = target_desc.Height * .5f / std::tan(.5f * fov_rad);
    m_scene_light.origin_depth = -basis._34;
    if (scene) m_scene_pass={stamp,req.scene_camera,target_key,req.scene_layer,scene_transparency,ao,radius,req.editor,priority};
    m_last_aov_meta.frame_id    = ++m_frame_counter;
    m_last_aov_meta.width       = target_desc.Width;
    m_last_aov_meta.height      = target_desc.Height;
    m_last_aov_meta.flags       = aul2box_bus::kAovFlagValid |
                                  aul2box_bus::kAovFlagHasDepth |
                                  aul2box_bus::kAovFlagHasNormal |
                                  aul2box_bus::kAovFlagHasViewProj |
                                  aul2box_bus::kAovFlagLinearDepth;
    m_last_aov_meta.depth_near  = near_z;
    m_last_aov_meta.depth_far   = far_z;
    XMFLOAT4X4 vp_store{};
    XMStoreFloat4x4(&vp_store, view_proj);
    std::memcpy(m_last_aov_meta.view_proj, &vp_store, sizeof(m_last_aov_meta.view_proj));
    m_last_aov_meta.gpu_time_ms = gpu_ms;

    // Report telemetry to PerfOpt v2 Bus (graceful no-op if PerfOpt not loaded)
    LARGE_INTEGER qpc_t1{};
    QueryPerformanceCounter(&qpc_t1);
    const double cpu_us = (qpc_freq.QuadPart > 0)
        ? (static_cast<double>(qpc_t1.QuadPart - qpc_t0.QuadPart) * 1.0e6 / static_cast<double>(qpc_freq.QuadPart))
        : 0.0;
    const double vram_kb = static_cast<double>(m_model_bytes + m_rt_bytes + m_ibl_bytes + m_trace.bytes + m_map_bytes) / 1024.0;
    aul2box_bus::report_gpu_metrics("Mesh3D", cpu_us, gpu_ms, vram_kb, total_draws, 0);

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
        m_vmd_cache.clear();
        m_model_bytes = 0;
        release_rt_resources_locked();
        release_ibl_resources_locked();
    }
}

uint64_t GpuRenderer::evict_memory(int pressure_level) {
    uint64_t freed = 0;
    if (pressure_level <= aul2box_bus::kPressureOk) return 0;

    {
        std::lock_guard<std::mutex> lk(m_cpu_mtx);
        m_cpu_cache.clear();
    }
    {
        std::lock_guard<std::mutex> lk(m_gpu_mtx);
        const uint64_t before = m_model_bytes + m_rt_bytes + m_ibl_bytes + m_trace.bytes + m_map_bytes;
        m_trace={};
        m_maps.clear();
        m_map_bytes=0;
        if (pressure_level >= aul2box_bus::kPressureCrit) {
            m_proc_models.clear();
            m_file_models.clear();
            m_vmd_cache.clear();
            m_model_bytes = 0;
            release_rt_resources_locked();
            release_ibl_resources_locked();
        } else {
            for (const auto& kv : m_file_models) {
                m_model_bytes -= (std::min)(m_model_bytes, kv.second->vram_bytes);
            }
            m_file_models.clear();
            m_vmd_cache.clear();
        }
        const uint64_t after = m_model_bytes + m_rt_bytes + m_ibl_bytes + m_trace.bytes + m_map_bytes;
        freed = (before > after) ? (before - after) : 0;
    }
    return freed;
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

ID3D11ShaderResourceView* GpuRenderer::acquire_ibl(
        ID3D11Device* dev, const Aul2RenderStamp* wanted, Aul2SceneLighting* out) const {
    if (!dev || !wanted || !wanted->valid || !out || out->struct_size < sizeof(*out)) return nullptr;
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    if (dev != m_device.Get() || !m_ibl_valid || !m_ibl_spec_srv ||
        !aul2box_bus::same_render(m_depth_stamp, wanted)) return nullptr;
    *out = m_scene_light;
    m_ibl_spec_srv->AddRef();
    return m_ibl_spec_srv.Get();
}

ID3D11ShaderResourceView* GpuRenderer::acquire_depth(
        ID3D11Device* dev, const Aul2RenderStamp* wanted, Aul2DepthInfo* out) const {
    if (!out || out->struct_size < sizeof(*out) || !dev) return nullptr;
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    if (dev != m_device.Get() || !m_resolved_depth_srv || !aul2box_bus::same_render(m_depth_stamp, wanted)) return nullptr;
    if (!(m_last_aov_meta.flags & aul2box_bus::kAovFlagValid)) return nullptr;
    out->meta = m_last_aov_meta;
    out->encoding = 1;
    out->stamp = m_depth_stamp;
    auto* result = m_resolved_depth_srv.Get();
    result->AddRef();
    return result;
}

ID3D11ShaderResourceView* GpuRenderer::get_last_depth_srv() const noexcept {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    if (ID3D11ShaderResourceView* p = m_resolved_depth_srv.Get()) {
        p->AddRef();
        return p;
    }
    return nullptr;
}

ID3D11ShaderResourceView* GpuRenderer::get_last_normal_srv() const noexcept {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    if (ID3D11ShaderResourceView* p = m_resolved_normal_srv.Get()) {
        p->AddRef();
        return p;
    }
    return nullptr;
}

bool GpuRenderer::get_aov_meta(uint32_t channel_id, Aul2AovMeta* out_meta) const noexcept {
    if (!out_meta) return false;
    if (channel_id != aul2box_bus::kAovChannelDepth && channel_id != aul2box_bus::kAovChannelNormal) {
        return false;
    }
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    if ((m_last_aov_meta.flags & aul2box_bus::kAovFlagValid) == 0u) {
        return false;
    }
    const uint32_t dst_sz = (out_meta->struct_size >= sizeof(Aul2AovMeta))
        ? static_cast<uint32_t>(sizeof(Aul2AovMeta))
        : (out_meta->struct_size > 0 ? out_meta->struct_size : static_cast<uint32_t>(sizeof(Aul2AovMeta)));
    std::memcpy(out_meta, &m_last_aov_meta, dst_sz);
    out_meta->struct_size = dst_sz;
    return true;
}

uint64_t GpuRenderer::vram_used_bytes() const noexcept {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    return m_model_bytes + m_rt_bytes + m_ibl_bytes + m_trace.bytes + m_map_bytes;
}

int GpuRenderer::cached_model_count() const noexcept {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    return static_cast<int>(m_proc_models.size() + m_file_models.size());
}

int GpuRenderer::msaa_sample_count() const noexcept {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    return static_cast<int>(m_msaa_samples);
}

} // namespace mesh3d
