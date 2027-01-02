#include "gpu_renderer.hpp"
#include <optional>
#include "camera_view.hpp"
#include "layer_projected.hpp"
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
#include "scene_blit_dxbc.hpp"
#include "scene_resolve_dxbc.hpp"
#include "particle_overlay_dxbc.hpp"
#include "editor_edges_dxbc.hpp"
#include "oit_weighted_dxbc.hpp"
#include "oit_planes_dxbc.hpp"
#include "oit_plane_pair_dxbc.hpp"
#include "script_resolve_dxbc.hpp"
#include "oit_collect_dxbc.hpp"
#include "oit_sorted_dxbc.hpp"
#include "oit_measure_dxbc.hpp"
#include "oit_flatten_dxbc.hpp"
#include "oit_seed_runs_dxbc.hpp"
#include "oit_merge_runs_dxbc.hpp"
#include "oit_compose_runs_dxbc.hpp"
#include "oit_restore_dxbc.hpp"
#include "oit_rewind_dxbc.hpp"
#include "oit_resolve_dxbc.hpp"
#include "oit_resolve_ms_dxbc.hpp"
#include "ibl_equirect_cs_dxbc.hpp"
#include "ibl_irrad_cs_dxbc.hpp"
#include "ibl_prefilter_cs_dxbc.hpp"
#include "ibl_brdf_lut_cs_dxbc.hpp"
#include "msaa_resolve_cs_dxbc.hpp"
#include "xegtao_main_cs_dxbc.hpp"
#include "xegtao_apply_cs_dxbc.hpp"
#include "volumetric_light_ps_dxbc.hpp"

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
    float    detail[4];
};
static_assert(sizeof(CBMaterial) == 112 && (sizeof(CBMaterial) % 16) == 0);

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

void GpuRenderer::release_shadow_map_locked() noexcept {
    m_shadow_srv.Reset();
    m_shadow_dsv.Reset();
    m_shadow_tex.Reset();
    m_shadow_size  = 0;
    m_shadow_bytes = 0;
}

bool GpuRenderer::ensure_shadow_map_locked() {
    const uint32_t want = active_shadow_map_size();
    if (m_shadow_tex && m_shadow_dsv && m_shadow_srv && m_shadow_size == want) {
        return true;
    }

    release_shadow_map_locked();

    D3D11_TEXTURE2D_DESC td{};
    td.Width            = want;
    td.Height           = want;
    td.MipLevels        = 1;
    td.ArraySize        = 1;
    td.Format           = DXGI_FORMAT_R32_TYPELESS;
    td.SampleDesc.Count = 1;
    td.Usage            = D3D11_USAGE_DEFAULT;
    td.BindFlags        = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(m_device->CreateTexture2D(&td, nullptr, m_shadow_tex.ReleaseAndGetAddressOf()))) {
        release_shadow_map_locked();
        return false;
    }

    D3D11_DEPTH_STENCIL_VIEW_DESC dsvd{};
    dsvd.Format        = DXGI_FORMAT_D32_FLOAT;
    dsvd.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
    if (FAILED(m_device->CreateDepthStencilView(m_shadow_tex.Get(), &dsvd, m_shadow_dsv.ReleaseAndGetAddressOf()))) {
        release_shadow_map_locked();
        return false;
    }

    D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
    srvd.Format                    = DXGI_FORMAT_R32_FLOAT;
    srvd.ViewDimension             = D3D11_SRV_DIMENSION_TEXTURE2D;
    srvd.Texture2D.MipLevels       = 1;
    srvd.Texture2D.MostDetailedMip = 0;
    if (FAILED(m_device->CreateShaderResourceView(m_shadow_tex.Get(), &srvd, m_shadow_srv.ReleaseAndGetAddressOf()))) {
        release_shadow_map_locked();
        return false;
    }

    m_shadow_size  = want;
    m_shadow_bytes = static_cast<uint64_t>(want) * static_cast<uint64_t>(want) * 4ULL;
    return true;
}

uint32_t GpuRenderer::resolve_supported_msaa_locked(ID3D11Device* dev, uint32_t wanted) const noexcept {
    if (!dev) return 1u;
    static constexpr uint32_t kLadder[4] = { 8u, 4u, 2u, 1u };
    for (uint32_t cand : kLadder) {
        if (cand > wanted) continue;
        if (cand == 1u) return 1u;
        UINT q_col = 0, q_dep = 0, q_dsv = 0;
        if (SUCCEEDED(dev->CheckMultisampleQualityLevels(DXGI_FORMAT_R16G16B16A16_FLOAT, cand, &q_col)) && q_col > 0 &&
            SUCCEEDED(dev->CheckMultisampleQualityLevels(DXGI_FORMAT_R32_FLOAT, cand, &q_dep)) && q_dep > 0 &&
            SUCCEEDED(dev->CheckMultisampleQualityLevels(DXGI_FORMAT_D32_FLOAT, cand, &q_dsv)) && q_dsv > 0) {
            return cand;
        }
    }
    return 1u;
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
    ComPtr<ID3D11Device1> device1;
    if (SUCCEEDED(m_device.As(&device1))) {
        const D3D_FEATURE_LEVEL level=dev->GetFeatureLevel();
        const UINT flags=(dev->GetCreationFlags()&D3D11_CREATE_DEVICE_SINGLETHREADED)
            ? UINT(D3D11_1_CREATE_DEVICE_CONTEXT_STATE_SINGLETHREADED) : 0u;
        if (SUCCEEDED(device1->CreateDeviceContextState(flags,&level,1,D3D11_SDK_VERSION,
                __uuidof(ID3D11Device),nullptr,&m_plane_state))) device1->GetImmediateContext1(&m_plane_context);
    }

    if (FAILED(dev->CreateVertexShader(g_fullscreen_vs_dxbc, sizeof(g_fullscreen_vs_dxbc), nullptr, m_vs_fullscreen.GetAddressOf()))) return fail();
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
        sd.AddressU=sd.AddressV=D3D11_TEXTURE_ADDRESS_BORDER;
        if (FAILED(dev->CreateSamplerState(&sd, m_samp_media_border.GetAddressOf()))) return fail();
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

    // Query hardware MSAA support on FP16, R32F & D32F stepping down from requested sample count
    m_msaa_samples = resolve_supported_msaa_locked(dev, requested_msaa_samples());

    m_device_ready = true;
    return true;
}

// A camera-only project needs no PBR materials, shadow shaders, bones
// or lighting kernels. Build these at the first general pass, without
// replacing the device or losing any already gathered camera samples.
bool GpuRenderer::ensure_model_pipeline_locked() {
    if (m_def_normal_srv) return true;
    auto* dev=m_device.Get();
    auto fail = [&]() -> bool {
        release_device_resources_locked();
        return false;
    };
    if (FAILED(dev->CreateVertexShader(g_pbr_shadow_vs_dxbc, sizeof(g_pbr_shadow_vs_dxbc), nullptr, m_vs_shadow.GetAddressOf()))) return fail();
    if (FAILED(dev->CreatePixelShader(g_pbr_shadow_ps_dxbc, sizeof(g_pbr_shadow_ps_dxbc), nullptr, m_ps_shadow_alpha.GetAddressOf()))) return fail();
    if (FAILED(dev->CreateVertexShader(g_pbr_main_vs_dxbc, sizeof(g_pbr_main_vs_dxbc), nullptr, m_vs_main.GetAddressOf()))) return fail();
    if (FAILED(dev->CreatePixelShader(g_pbr_main_ps_dxbc, sizeof(g_pbr_main_ps_dxbc), nullptr, m_ps_main.GetAddressOf()))) return fail();
    if (FAILED(dev->CreatePixelShader(g_wireframe_ps_dxbc, sizeof(g_wireframe_ps_dxbc), nullptr, m_ps_wireframe.GetAddressOf()))) return fail();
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
    // The last default texture is also the readiness marker.
    if (!create_default_textures_locked()) return fail();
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
    m_depth_stamp = {};
    m_depth_camera = 0;
    m_depth_view = {};
    m_scene_light = {};
    m_oit = {};
    m_lists = {};
    m_deep = {};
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
    m_backdrop_srv.Reset();
    m_backdrop.Reset();
    m_maps.clear(); m_map_bytes=0;
    m_trace={};
    m_pending={};
    m_camera_lights={};
    m_edges={};
    ++m_edge_serial;
    m_msaa_ds.Reset();
    m_scene_color_srv.Reset();
    m_color_fallback={};
    m_ao_fallback={};
    m_resolved_depth_uav.Reset();
    m_resolved_depth_srv.Reset();
    m_empty_plane_aovs=false;
    m_plane_primed=false;
    m_resolved_depth.Reset();
    m_resolved_normal_uav.Reset();
    m_resolved_normal_srv.Reset();
    m_resolved_normal.Reset();
    m_rt_width  = 0;
    m_rt_height = 0;
    m_rt_bytes  = 0;
    m_light_rtv.Reset();
    m_light_rt.Reset();
    m_light_staging.Reset();
    m_light_rt_w     = 0;
    m_light_rt_h     = 0;
    m_light_rt_bytes = 0;
    std::memset(&m_last_aov_meta, 0, sizeof(m_last_aov_meta));
}

void GpuRenderer::release_device_resources_locked() {
    m_layer.reset();
    m_device_ready = false;
    m_gpu_timer.reset();
    m_proc_models.clear();
    m_file_models.clear();
    m_vmd_cache.clear();
    m_model_bytes = 0;

    release_rt_resources_locked();
    release_ibl_resources_locked();
    release_shadow_map_locked();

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
    m_samp_media_border.Reset();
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
    m_ps_scene_blit.Reset();
    m_ps_scene_resolve.Reset();
    m_ps_particle_overlay.Reset();
    m_probe.reset();
    m_ps_edges.Reset();
    m_cb_edges.Reset();
    m_ps_volumetric_light.Reset();
    m_cb_volumetric_light.Reset();
    m_vs_fullscreen.Reset();
    m_ps_wireframe.Reset();
    m_ps_main.Reset();
    m_vs_main.Reset();
    m_ps_shadow_alpha.Reset();
    m_vs_shadow.Reset();
    m_plane_state.Reset();
    m_plane_context.Reset();
    m_device.Reset();
}

bool GpuRenderer::ensure_ibl_locked(ID3D11DeviceContext* ctx, const RenderRequest& req, const XMFLOAT3& sun_dir) {
    // 1. Allocate cubemaps & BRDF LUT if not created yet
    if (!m_ibl_env_tex || !m_ibl_irrad_tex || !m_ibl_spec_tex || !m_brdf_lut_tex) {
        release_ibl_resources_locked();
        auto fail_ibl = [&]() -> bool {
            release_ibl_resources_locked();
            return false;
        };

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
            if (FAILED(m_device->CreateTexture2D(&td, nullptr, m_ibl_env_tex.GetAddressOf()))) return fail_ibl();

            D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
            srvd.Format                      = DXGI_FORMAT_R16G16B16A16_FLOAT;
            srvd.ViewDimension               = D3D11_SRV_DIMENSION_TEXTURECUBE;
            srvd.TextureCube.MostDetailedMip = 0;
            srvd.TextureCube.MipLevels       = static_cast<UINT>(-1);
            if (FAILED(m_device->CreateShaderResourceView(m_ibl_env_tex.Get(), &srvd, m_ibl_env_srv.GetAddressOf()))) return fail_ibl();

            D3D11_UNORDERED_ACCESS_VIEW_DESC uavd{};
            uavd.Format                         = DXGI_FORMAT_R16G16B16A16_FLOAT;
            uavd.ViewDimension                  = D3D11_UAV_DIMENSION_TEXTURE2DARRAY;
            uavd.Texture2DArray.MipSlice        = 0;
            uavd.Texture2DArray.FirstArraySlice = 0;
            uavd.Texture2DArray.ArraySize       = 6;
            if (FAILED(m_device->CreateUnorderedAccessView(m_ibl_env_tex.Get(), &uavd, m_ibl_env_uav.GetAddressOf()))) return fail_ibl();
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
            if (FAILED(m_device->CreateTexture2D(&td, nullptr, m_ibl_irrad_tex.GetAddressOf()))) return fail_ibl();

            D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
            srvd.Format                      = DXGI_FORMAT_R16G16B16A16_FLOAT;
            srvd.ViewDimension               = D3D11_SRV_DIMENSION_TEXTURECUBE;
            srvd.TextureCube.MostDetailedMip = 0;
            srvd.TextureCube.MipLevels       = 1;
            if (FAILED(m_device->CreateShaderResourceView(m_ibl_irrad_tex.Get(), &srvd, m_ibl_irrad_srv.GetAddressOf()))) return fail_ibl();

            D3D11_UNORDERED_ACCESS_VIEW_DESC uavd{};
            uavd.Format                         = DXGI_FORMAT_R16G16B16A16_FLOAT;
            uavd.ViewDimension                  = D3D11_UAV_DIMENSION_TEXTURE2DARRAY;
            uavd.Texture2DArray.MipSlice        = 0;
            uavd.Texture2DArray.FirstArraySlice = 0;
            uavd.Texture2DArray.ArraySize       = 6;
            if (FAILED(m_device->CreateUnorderedAccessView(m_ibl_irrad_tex.Get(), &uavd, m_ibl_irrad_uav.GetAddressOf()))) return fail_ibl();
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
            if (FAILED(m_device->CreateTexture2D(&td, nullptr, m_ibl_spec_tex.GetAddressOf()))) return fail_ibl();

            D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
            srvd.Format                      = DXGI_FORMAT_R16G16B16A16_FLOAT;
            srvd.ViewDimension               = D3D11_SRV_DIMENSION_TEXTURECUBE;
            srvd.TextureCube.MostDetailedMip = 0;
            srvd.TextureCube.MipLevels       = kIblSpecMips;
            if (FAILED(m_device->CreateShaderResourceView(m_ibl_spec_tex.Get(), &srvd, m_ibl_spec_srv.GetAddressOf()))) return fail_ibl();

            for (uint32_t m = 0; m < kIblSpecMips; ++m) {
                D3D11_UNORDERED_ACCESS_VIEW_DESC uavd{};
                uavd.Format                         = DXGI_FORMAT_R16G16B16A16_FLOAT;
                uavd.ViewDimension                  = D3D11_UAV_DIMENSION_TEXTURE2DARRAY;
                uavd.Texture2DArray.MipSlice        = m;
                uavd.Texture2DArray.FirstArraySlice = 0;
                uavd.Texture2DArray.ArraySize       = 6;
                if (FAILED(m_device->CreateUnorderedAccessView(m_ibl_spec_tex.Get(), &uavd, m_ibl_spec_uav[m].GetAddressOf()))) return fail_ibl();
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
            if (FAILED(m_device->CreateTexture2D(&td, nullptr, m_brdf_lut_tex.GetAddressOf()))) return fail_ibl();
            if (FAILED(m_device->CreateShaderResourceView(m_brdf_lut_tex.Get(), nullptr, m_brdf_lut_srv.GetAddressOf()))) return fail_ibl();
            if (FAILED(m_device->CreateUnorderedAccessView(m_brdf_lut_tex.Get(), nullptr, m_brdf_lut_uav.GetAddressOf()))) return fail_ibl();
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

bool GpuRenderer::DeepResolve::allocate(ID3D11Device* dev, Buffer& buffer, UINT n, UINT stride, uint64_t& bytes) {
    if (n<=buffer.count) return true;
    Buffer next;
    D3D11_BUFFER_DESC desc{};
    // Geometric growth avoids reallocation on small fluctuations in coverage.
    next.count=(std::max)(n,buffer.count+buffer.count/8u);
    desc.ByteWidth=next.count*stride;
    desc.StructureByteStride=stride;
    desc.BindFlags=D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
    desc.MiscFlags=D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    if (FAILED(dev->CreateBuffer(&desc,nullptr,&next.resource)) ||
        FAILED(dev->CreateShaderResourceView(next.resource.Get(),nullptr,&next.srv)) ||
        FAILED(dev->CreateUnorderedAccessView(next.resource.Get(),nullptr,&next.uav))) return false;
    bytes+=uint64_t(next.count-buffer.count)*stride;
    buffer=std::move(next);
    return true;
}

bool GpuRenderer::DeepResolve::prepare(ID3D11Device* dev, UINT capacity, uint64_t& bytes) {
    auto shader=[&](auto& out,const auto& code) {
        return out || SUCCEEDED(dev->CreateComputeShader(code,sizeof(code),nullptr,out.GetAddressOf()));
    };
    if (!shader(measure,g_oit_measure_dxbc) || !shader(flatten,g_oit_flatten_dxbc) ||
        !shader(seed,g_oit_seed_runs_dxbc) || !shader(merge,g_oit_merge_runs_dxbc) ||
        !shader(compose,g_oit_compose_runs_dxbc) || !shader(restore,g_oit_restore_dxbc)) return false;
    if (!constants) {
        D3D11_BUFFER_DESC desc{};
        desc.ByteWidth=16;
        desc.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        if (FAILED(dev->CreateBuffer(&desc,nullptr,&constants))) return false;
        bytes+=16;
    }
    return allocate(dev,lists,1+capacity/33,16,bytes);
}

bool GpuRenderer::ensure_lists_locked(bool scene) {
    // A persistent list owns a rewind shader. Its opaque snapshot can
    // be absent until an actual model or general resolve is requested.
    if (m_lists.gather && (!scene || m_lists.rewind)) return true;
    FragmentLists next;
    const uint32_t pixels=scene ? m_rt_width*m_rt_height :
        (std::min)(m_rt_width,kTileSide)*(std::min)(m_rt_height,kTileSide);
    // Rasterized triangles share a coverage bitset. A single invocation
    // owns each pixel of the plane resolve, so its cache state needs no
    // atomics. Keep the ordinary per-sample head layout for meshes.
    const uint32_t heads=1+pixels*m_msaa_samples+(scene ? ((pixels+31)/32)+pixels : 0);
    next.pixels=pixels;
    next.capacity=(std::clamp)(pixels*m_msaa_samples*4u,65536u,scene ? 8388608u : 4194304u);
    if (FAILED(m_device->CreatePixelShader(g_oit_collect_dxbc,sizeof(g_oit_collect_dxbc),nullptr,&next.gather)) ||
        FAILED(m_device->CreatePixelShader(g_oit_sorted_dxbc,sizeof(g_oit_sorted_dxbc),nullptr,&next.composite))) return false;
    if (scene) m_device->CreatePixelShader(g_oit_planes_dxbc,sizeof(g_oit_planes_dxbc),nullptr,&next.planes);
    if (next.planes) m_device->CreatePixelShader(g_oit_plane_pair_dxbc,sizeof(g_oit_plane_pair_dxbc),nullptr,&next.plane_pair);
    if (scene && FAILED(m_device->CreateComputeShader(g_oit_rewind_dxbc,
        sizeof(g_oit_rewind_dxbc),nullptr,&next.rewind))) return false;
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
    desc.ByteWidth=48;
    desc.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    if (FAILED(m_device->CreateBuffer(&desc,nullptr,&next.constants))) return false;
    // Renaming the ordinary draw parameters must not rename the entire
    // layer lookup table. Only an insertion between two prior depth ties
    // needs to upload ranges. Bind b7 even for the branch that skips it.
    static_assert(MediaOrder::capacity==1024);
    if (next.planes && (!create_dynamic_cb(m_device.Get(),272,next.rectangle) ||
        !create_dynamic_cb(m_device.Get(),MediaOrder::capacity*4,next.layer_ranges))) {
        next.rectangle.Reset();
        next.layer_ranges.Reset();
        next.plane_pair.Reset();
        next.planes.Reset();
    }
    desc.ByteWidth=20;
    desc.BindFlags=0;
    desc.Usage=D3D11_USAGE_STAGING;
    desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    if (FAILED(m_device->CreateBuffer(&desc,nullptr,&next.count))) return false;
    next.bytes=heads*4ULL+next.capacity*24ULL+68+(next.rectangle ? 272+MediaOrder::capacity*4 : 0);
    m_rt_bytes-=(std::min)(m_rt_bytes,m_lists.bytes);
    m_rt_bytes+=next.bytes;
    m_plane_primed=false;
    m_lists=std::move(next);
    return true;
}

// A projective quad with positive clip W reaches its extrema at its corners.
// A two-pixel guard absorbs rasterization rounding. Keep the full viewport
// for unstable or eye-plane crossings. The rasterizer enforces this bound.
D3D11_RECT GpuRenderer::projected_bounds(float width,float height,
        const XMFLOAT4X4& view,const XMFLOAT4X4& proj,UINT viewport_width,UINT viewport_height) {
    const LONG w=LONG(viewport_width), h=LONG(viewport_height);
    const D3D11_RECT full{0,0,w,h};
    const XMMATRIX v=XMLoadFloat4x4(&view),p=XMLoadFloat4x4(&proj);
    D3D11_RECT box{w,h,0,0};
    for (int i=0;i<4;++i) {
        const auto local=XMVectorSet((i&1 ? .5f:-.5f)*width,
                                      (i&2 ? .5f:-.5f)*height,0,1);
        XMFLOAT4 clip;
        XMStoreFloat4(&clip,XMVector4Transform(XMVector4Transform(local,v),p));
        if (!(clip.w>1e-3f) || !std::isfinite(clip.w)) return full;
        float x=(1+clip.x/clip.w)*.5f*float(w), y=(1-clip.y/clip.w)*.5f*float(h);
        if (!std::isfinite(x) || !std::isfinite(y)) return full;
        const LONG ix=LONG((std::clamp)(x,0.f,float(w)));
        const LONG iy=LONG((std::clamp)(y,0.f,float(h)));
        box.left=(std::min)(box.left,ix); box.right=(std::max)(box.right,ix);
        box.top=(std::min)(box.top,iy); box.bottom=(std::max)(box.bottom,iy);
    }
    return {(std::max)(0L,box.left-2),(std::max)(0L,box.top-2),
            (std::min)(w,box.right+3),(std::min)(h,box.bottom+3)};
}

// All prior direct writes are contained in saved. Extend only into
// untouched host pixels. Never copy the already composited center over
// the original backdrop, even when the next callback is a mesh.
static D3D11_RECT save_plane_background(ID3D11DeviceContext* ctx, ID3D11Texture2D* background,
        ID3D11Texture2D* source, D3D11_RECT saved, D3D11_RECT clip, LONG w, LONG h,
        bool standalone=false) {
    if (clip.left>=saved.left && clip.top>=saved.top &&
        clip.right<=saved.right && clip.bottom<=saved.bottom) return saved;
    const bool fresh=saved.right==0;
    // Standalone script batches never append a second plane in the same
    // run, so copy only the exact projected clip box. Multi-plane runs
    // keep a modest guard band to absorb small adjacent cards without
    // needlessly inflating 30%-area scenes into full-frame copies.
    const LONG pad=standalone ? 0L : (std::clamp)((clip.right-clip.left+clip.bottom-clip.top)/4,16L,64L);
    D3D11_RECT next{(std::max)(0L,clip.left-pad),(std::max)(0L,clip.top-pad),
                    (std::min)(w,clip.right+pad),(std::min)(h,clip.bottom+pad)};
    if (!fresh) {
        next.left=(std::min)(saved.left,next.left);
        next.top=(std::min)(saved.top,next.top);
        next.right=(std::max)(saved.right,next.right);
        next.bottom=(std::max)(saved.bottom,next.bottom);
    }
    const bool full=int64_t(next.right-next.left)*(next.bottom-next.top)*2>=int64_t(w)*h;
    if (full) next={0,0,w,h};
    auto copy=[&](LONG l,LONG t,LONG r,LONG b) {
        if (l>=r || t>=b) return;
        const D3D11_BOX box{UINT(l),UINT(t),0,UINT(r),UINT(b),1};
        ctx->CopySubresourceRegion(background,0,box.left,box.top,0,source,0,&box);
    };
    if (fresh) {
        if (full) ctx->CopyResource(background,source);
        else copy(next.left,next.top,next.right,next.bottom);
    } else {
        copy(next.left,next.top,next.right,saved.top);
        copy(next.left,saved.bottom,next.right,next.bottom);
        copy(next.left,saved.top,saved.left,saved.bottom);
        copy(saved.right,saved.top,next.right,saved.bottom);
    }
    return next;
}

bool GpuRenderer::sync_plane_count_locked(ID3D11DeviceContext* ctx) {
    auto& lists=m_lists;
    if (!lists.plane_samples) return true;
    if (lists.reserved_planes) {
        // ps_planes publishes exactly this value, including transparent
        // holes. No synchronous readback before a mesh/particle append.
        if (lists.plane_max_nodes>lists.capacity) return false;
        lists.used=UINT(lists.plane_max_nodes);
        lists.plane_samples=0;
        return true;
    }
    D3D11_BOX first{0,0,0,4,1,1};
    ctx->CopySubresourceRegion(lists.count.Get(),0,0,0,0,lists.heads.Get(),0,&first);
    D3D11_MAPPED_SUBRESOURCE map{};
    if (FAILED(ctx->Map(lists.count.Get(),0,D3D11_MAP_READ,0,&map))) return false;
    const UINT count=*static_cast<const UINT*>(map.pData);
    ctx->Unmap(lists.count.Get(),0);
    if (count>lists.capacity) return false;
    lists.used=count;
    lists.plane_samples=0;
    return true;
}

bool GpuRenderer::draw_sorted_locked(ID3D11DeviceContext* ctx, const GpuModel& model,
        const XMMATRIX& world, const RenderRequest& req, bool skin, uint32_t bones, int& draws,
        bool append, const ScenePass& pass, const Aul2ParticleScene* particles, const Aul2ParticleView& camera,
        ID3D11RenderTargetView* destination, bool isolated) {
    // Script batches use atomic allocation instead of the two reserved
    // triangle slots per pixel of a regular plane.
    auto* script_target=req.script_batch ? destination : nullptr;
    if (script_target) destination=nullptr;
    const bool persistent=pass.transparent;
    struct Rect { UINT x,y,w,h; };
    std::vector<Rect> pending;
    bool first=persistent;
    if (persistent) {
        if (!isolated) ctx->OMSetRenderTargets(0,nullptr,nullptr);
        if (!script_target && !destination && (!append || !particles)) ctx->CopyResource(m_lists.opaque.Get(),m_msaa_color.Get());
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
    if (!destination) ctx->PSSetConstantBuffers(5,1,lists.constants.GetAddressOf());
    if (!append) {
        lists.plane_samples=0;
        lists.order.count=0;
    }
    const bool bounded=pass.plane_limit!=0;
    const auto& clip=m_plane_clip;
    if (!bounded && !sync_plane_count_locked(ctx)) return false;
    const UINT previous=append ? lists.used : 0;
    lists.used=previous;
    auto rollback=[&] {
        if (!previous) {
            ctx->ClearUnorderedAccessViewUint(outputs[0],zero);
            return;
        }
        const UINT params[12]={0,0,m_rt_width,m_rt_height,m_msaa_samples,lists.capacity,0,previous};
        ctx->UpdateSubresource(lists.constants.Get(),0,nullptr,params,0,0);
        ctx->CSSetConstantBuffers(5,1,lists.constants.GetAddressOf());
        ctx->CSSetShader(lists.rewind.Get(),nullptr,0);
        ctx->CSSetShaderResources(0,1,inputs+1);
        ctx->CSSetUnorderedAccessViews(0,1,outputs,nullptr);
        ctx->Dispatch((m_rt_width+7)/8,(m_rt_height+7)/8,1);
        ctx->CSSetUnorderedAccessViews(0,1,empty,nullptr);
        ctx->CSSetShaderResources(0,1,none);
        ++draws;
    };
    auto grow=[&](UINT requested) {
        // Top eight link bits store particle edge softness. Index zero terminates a list.
        constexpr UINT limit=0xffffffu;
        // Scratch from a previous view must never block this view's list growth.
        // No sort can still be using it when we handle a gather overflow.
        if (requested<=lists.capacity) return true;
        if (requested>limit) return false;
        const uint64_t vram_budget=active_vram_budget_bytes();
        const uint64_t actual=m_rt_bytes+m_model_bytes+m_ibl_bytes+m_trace.bytes+m_map_bytes+m_shadow_bytes+m_light_rt_bytes;
        const uint64_t extra=uint64_t(requested-lists.capacity)*24;
        if (actual+extra>vram_budget) {
            const uint64_t deep_freed=uint64_t(m_deep.order.count)*4+uint64_t(m_deep.jobs.count)*16;
            m_rt_bytes-=(std::min)(m_rt_bytes,deep_freed);
            m_deep.order={};
            m_deep.jobs={};
        }
        const uint64_t resident=m_rt_bytes+m_model_bytes+m_ibl_bytes+m_trace.bytes+m_map_bytes+m_shadow_bytes+m_light_rt_bytes;
        const UINT budget=resident<vram_budget ?
            static_cast<UINT>((vram_budget-resident)/24) : 0;
        const UINT max_count=(std::min)(limit,lists.capacity+budget);
        if (requested>max_count) return false;
        const UINT capacity=(std::min)(max_count,requested+requested/8);
        D3D11_BUFFER_DESC desc{};
        lists.nodes->GetDesc(&desc);
        desc.ByteWidth=capacity*desc.StructureByteStride;
        ComPtr<ID3D11Buffer> nodes;
        ComPtr<ID3D11ShaderResourceView> srv;
        ComPtr<ID3D11UnorderedAccessView> uav;
        if (FAILED(m_device->CreateBuffer(&desc,nullptr,&nodes)) ||
            FAILED(m_device->CreateShaderResourceView(nodes.Get(),nullptr,&srv)) ||
            FAILED(m_device->CreateUnorderedAccessView(nodes.Get(),nullptr,&uav))) return false;
        if (previous) {
            const D3D11_BOX region{0,0,0,previous*desc.StructureByteStride,1,1};
            ctx->CopySubresourceRegion(nodes.Get(),0,0,0,0,lists.nodes.Get(),0,&region);
        }
        lists.nodes=std::move(nodes);
        lists.srv[1]=std::move(srv);
        lists.uav[1]=std::move(uav);
        inputs[1]=lists.srv[1].Get();
        outputs[1]=lists.uav[1].Get();
        const uint64_t added_bytes=uint64_t(capacity-lists.capacity)*desc.StructureByteStride;
        m_rt_bytes+=added_bytes;
        lists.bytes+=added_bytes;
        lists.capacity=capacity;
        return true;
    };
    auto& deep=m_deep;
    auto run=[&](ID3D11ComputeShader* shader,UINT x,UINT y=1,UINT z=1) {
        ctx->CSSetShader(shader,nullptr,0);
        ctx->Dispatch(x,y,z);
        ++draws;
    };
    auto bind=[&](bool sorting) {
        ID3D11Buffer* cb[]={lists.constants.Get(),deep.constants.Get()};
        ID3D11UnorderedAccessView* out[]={outputs[0],deep.lists.uav.Get(),
            sorting ? deep.jobs.uav.Get() : nullptr,sorting ? deep.order.uav.Get() : nullptr};
        ID3D11ShaderResourceView* depth=persistent ? m_msaa_depth_lin_srv.Get() : nullptr;
        ID3D11ShaderResourceView* in[]={inputs[1],m_msaa_samples>1 ? depth : nullptr,
            m_msaa_samples==1 ? depth : nullptr};
        ctx->CSSetConstantBuffers(5,2,cb);
        ctx->CSSetShaderResources(1,3,in);
        ctx->CSSetUnorderedAccessViews(0,4,out,nullptr);
    };
    auto unbind=[&] {
        ID3D11ShaderResourceView* srvs[3]{};
        ID3D11UnorderedAccessView* uavs[4]{};
        ctx->CSSetUnorderedAccessViews(0,4,uavs,nullptr);
        ctx->CSSetShaderResources(1,3,srvs);
    };
    // One fullscreen invocation owns all samples of one projected
    // media quad. Keep the hardware gather for clipped, degenerate or
    // unusually large projections outside the integer edge budget.
    struct Tile {
        UINT x,y,width,height,samples,capacity,flags,limit;
        float mediaDepthScale; UINT blend, signed_media, padding;
    };
    static_assert(sizeof(Tile)==48);
    struct DirectParams {
        Tile tile;
        XMFLOAT4 bounds,pose,size;
        ProjectedPlane projected;
        UINT first_sibling,clip_blend,padding[2];
    } direct{};
    static_assert(sizeof(DirectParams)==sizeof(FragmentLists::PlaneSlot::params));
    // The measured depth blend spans focal/1024 host pixels. The
    // camera's view-space unit is 256 pixels, independent of the model.
    const float mediaDepthScale=pass.standalone_media && camera.focal>0.f ?
        (256.f*1024.f)/camera.focal : 0.f;
    bool projective=false;
    ComPtr<ID3D11ShaderResourceView> rectangle;
    if (destination && particles && req.media_plane && lists.rectangle) {
        XMFLOAT4X4 view,projection;
        std::memcpy(&view,camera.local_to_view,sizeof(view));
        std::memcpy(&projection,camera.projection,sizeof(projection));
        if (project_rectangle(direct.bounds,direct.pose,view,projection,float(req.media_width),
                              float(req.media_height),float(m_rt_width),float(m_rt_height),camera.alpha)) {
            direct.projected.u.w=req.media_split ? 0.f : 1.f;
        } else {
            projective=project_plane(direct.projected,view,projection,float(req.media_width),
                float(req.media_height),float(m_rt_width),float(m_rt_height),clip,camera,req);
            // Script2 polygons compare raster-interpolated depth, including
            // against preceding obj.draw cards. Special blends and clipping
            // pairs keep the common support plane used by their compositors.
            if (projective && req.media_script && !pass.signed_media &&
                !req.media_clip_pair && (view._13 || view._23))
                direct.projected.z.w=0;
            direct.pose.z=req.media_split ? 1.f : 0.f;
            direct.pose.w=camera.alpha;
        }
        if (direct.pose.x || projective) {
            auto* src=static_cast<const PlaneInput*>(particles->state)->image;
            // collect_layer verified the descriptor before passing us
            // this exact texture, including format and SRV bindability.
            m_device->CreateShaderResourceView(src,nullptr,&rectangle);
        }
    }
    if (req.media_blend && !req.script_batch && (!rectangle || (append && !lists.only_fused))) return false;
    // A successful direct draw leaves only pipeline state in the private
    // context. All borrowed resources, UAVs and depth SRVs were unbound.
    // A hardware raster gather changes the shaders and must prime anew.
    const bool reuse=isolated && rectangle && m_plane_primed;
    // A fused-only run never touched the raster coverage bitset or any
    // head outside plane_union. If the next first plane already owns the
    // backdrop covering that small region, clear the previous heads in
    // the same pixel invocation instead of clearing the entire buffer.
    const bool all_fused=rectangle && (!append || lists.only_fused);
    // Standalone cards cover all lanes or none. Preserve every head so
    // another plane, split or model can still use the entire depth chain.
    const bool pair=all_fused && pass.standalone_media && lists.plane_samples<2 &&
                    m_msaa_samples==4 && lists.plane_pair;
    D3D11_RECT dirty=clip;
    bool reset_heads=false;
    if (rectangle && !append && lists.only_fused) {
        const auto& old=lists.plane_union;
        // Both ps_plane_pair and ps_planes discard non-covered pixels on
        // the first plane after zeroing mediaHeads/stateIndex, so old
        // bounds do not need to reside in saved_region.
        dirty={(std::min)(clip.left,old.left),(std::min)(clip.top,old.top),
               (std::max)(clip.right,old.right),(std::max)(clip.bottom,old.bottom)};
        reset_heads=uint64_t(dirty.right-dirty.left)*(dirty.bottom-dirty.top)*3<=lists.pixels;
    }
    lists.only_fused=false; // Failure or hardware rasterization invalidates the proof.
    if (isolated) m_plane_primed=false;
    bool retried=false;
    while (first || !pending.empty()) {
        const Rect r=first ? Rect{0,0,m_rt_width,m_rt_height} : pending.back();
        if (first) first=false;
        else pending.pop_back();
        // The maximum possible node count grows monotonically within a
        // direct run. Borrow unused tail storage for exact per-pixel sums
        // only while the gather provably cannot reach it.
        // Two or fewer planes cannot amortize maintaining the summary.
        // A fused rectangle cannot cover a sample twice. Return the
        // second triangle's conservative reservation before publishing
        // the watermark, even when later layers use the raster pipeline.
        const uint64_t area=uint64_t(clip.right-clip.left)*(clip.bottom-clip.top);
        const uint64_t watermark=pass.plane_limit-(rectangle ? area*m_msaa_samples : 0);
        const bool cache=destination && append && lists.plane_samples>=2 &&
                         watermark+lists.pixels<=lists.capacity;
        // High bits give the shader an order-independent upper bound
        // on the number of FP32 source-over operations per sample.
        const UINT operations=lists.plane_samples+(rectangle ? 1u : 2u);
        // One depth for an entire axis-aligned billboard. A new global
        // minimum is also nearest for every covered sample. Perspective
        // or clipped cards invalidate this proof for the rest of the run.
        const float flat_depth=rectangle && !projective ? -direct.pose.z : 0.f;
        const MediaOrder::Key tieKey{req.media_support_plane,req.scene_layer};
        const UINT order=destination ? lists.order.mode(tieKey) : 0;
        const bool nearest=append && flat_depth>0 && (flat_depth<lists.plane_nearest ||
                           (!order && flat_depth==lists.plane_nearest));
        // Direct planes use one reserved rectangle per triangle. The
        // resolve publishes the new allocation watermark once per plane.
        // General draws retain the original tile origin and mesh cutoff.
        const Tile tile={destination ? UINT(clip.left) : r.x,destination ? UINT(clip.top) : r.y,
                           r.w,r.h,m_msaa_samples,lists.capacity,
                           destination ? ((cache ? 26u : 10u) | (rectangle ? (projective ? 96u : 32u) : 0u) | (nearest ? 128u : 0u) | (operations<<9))
                                       : (script_target ? 1024u : 0u) | (pass.media_only ? 256u : 0u) | (pass.ordered_media ? 512u : 0u) | (pass.particles ? 2u : persistent ? 1u : 0u),
                           destination ? UINT(watermark) : pass.mesh_cutoff,mediaDepthScale,req.media_blend,pass.signed_media,order};
        if (destination) {
            direct.tile=tile;
            direct.first_sibling=req.media_group_parts ? lists.order.first_sibling(tieKey) : 0;
            // On a group cut the clipped card may arrive before its upper
            // backdrop. Only a verified adjacent pair can use the spare
            // MSAA lane reserved by the first fully covered fragment.
            if (req.media_clip_pair && all_fused && pass.standalone_media && m_msaa_samples>1) {
                if (operations==1) direct.clip_blend=req.media_blend;
                else if (operations==2 && append && !req.media_blend && order==1 &&
                         lists.pending_clip_layer==req.scene_layer+1)
                    direct.clip_blend=lists.pending_clip_blend;
            }
            direct.size={float(req.media_width),float(req.media_height),
                         float(clip.right-clip.left),float(clip.bottom-clip.top)};
            D3D11_MAPPED_SUBRESOURCE mapped{};
            // A stationary stack often changes its source images every frame.
            // Cache only the exact b5/b6 bytes, never borrowed textures or b7.
            ID3D11Buffer* cb=nullptr;
            if (rectangle && lists.plane_samples<FragmentLists::slot_count) {
                if (!lists.slots) lists.slots.reset(new (std::nothrow) FragmentLists::PlaneSlot[FragmentLists::slot_count]);
                if (lists.slots) {
                    auto& slot=lists.slots[lists.plane_samples];
                    if (std::memcmp(slot.params,&direct,sizeof(direct))) {
                        std::memcpy(slot.params,&direct,sizeof(direct));
                        slot.ready=false;
                    } else {
                        if (!slot.buffer) {
                            D3D11_BUFFER_DESC bd{};
                            bd.ByteWidth=sizeof(direct);
                            bd.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
                            D3D11_SUBRESOURCE_DATA data{&direct,0,0};
                            if (SUCCEEDED(m_device->CreateBuffer(&bd,&data,&slot.buffer))) {
                                m_rt_bytes+=sizeof(direct);
                                lists.bytes+=sizeof(direct);
                                slot.ready=true;
                            }
                        } else if (!slot.ready) {
                            ctx->UpdateSubresource(slot.buffer.Get(),0,nullptr,&direct,0,0);
                            slot.ready=true;
                        }
                        cb=slot.buffer.Get();
                    }
                }
            }
            if (!cb) {
                cb=lists.rectangle.Get();
                if (FAILED(ctx->Map(cb,0,D3D11_MAP_WRITE_DISCARD,0,&mapped))) return false;
                std::memcpy(mapped.pData,&direct,sizeof(direct));
                ctx->Unmap(cb,0);
            }
            if (order>1) {
                if (FAILED(ctx->Map(lists.layer_ranges.Get(),0,D3D11_MAP_WRITE_DISCARD,0,&mapped))) return false;
                lists.order.encode(static_cast<UINT*>(mapped.pData),tieKey);
                ctx->Unmap(lists.layer_ranges.Get(),0);
            }
            ID3D11Buffer* bindings[]={cb,cb,lists.layer_ranges.Get()};
            ctx->PSSetConstantBuffers(5,reuse ? 2 : 3,bindings);
        } else ctx->UpdateSubresource(lists.constants.Get(),0,nullptr,&tile,0,0);
        if (!append && !reset_heads) ctx->ClearUnorderedAccessViewUint(outputs[0],zero);
        if (!rectangle) {
            // Script2 tests its edges once per pixel. The UAV-only pass
            // rasterizes at the center; the resolve tests that fragment
            // against each independent mesh/particle depth sample.
            auto* gather_depth=req.script_batch ? nullptr : m_msaa_dsv.Get();
            ctx->OMSetRenderTargetsAndUnorderedAccessViews(0,nullptr,gather_depth,0,2,outputs,nullptr);
            // The opaque set can grow after any gather. Apply its depth test
            // exactly once, in the final resolve, for every transparent sample.
            ctx->OMSetDepthStencilState(persistent ? m_ds_none.Get() :
                (req.scene_camera ? m_scene_read.Get() : m_ds_blend.Get()),0);
            ctx->RSSetViewports(1,&whole);
            if (!req.media_plane) {
                ctx->IASetInputLayout(m_input_layout.Get());
                ctx->VSSetShader(m_vs_main.Get(),nullptr,0);
                ctx->PSSetShader(req.trace_scene ? m_trace.collect.Get() : lists.gather.Get(),nullptr,0);
            }
            const int n=particles ? (particles->gather(particles->state,&camera) ? 1 : -1)
                                  : draw_model_main_locked(ctx,model,world,req,false,false,skin,bones,true);
            ctx->OMSetRenderTargetsAndUnorderedAccessViews(0,nullptr,nullptr,0,2,empty,nullptr);
            if (n<0) {
                // The internal plane callback fails only before submitting Draw.
                if (persistent && !bounded) rollback();
                return false;
            }
            draws+=n;
            if (!n && !append) break;
        }
        // Include the deep-list sizes in the existing overflow readback.
        // The CPU never reads individual samples or fragment colors.
        struct Counts { UINT roots, records, blocks, longest; } sizes{};
        const bool measured=!bounded && deep.prepare(m_device.Get(),lists.capacity,m_rt_bytes);
        if (measured) {
            D3D11_BOX header{0,0,0,16,1,1};
            ctx->UpdateSubresource(deep.lists.resource.Get(),0,&header,zero,0,0);
            bind(false);
            run(deep.measure.Get(),(r.w+7)/8,(r.h+7)/8,m_msaa_samples);
            unbind();
            ctx->CopySubresourceRegion(lists.count.Get(),0,0,0,0,deep.lists.resource.Get(),0,&header);
        }
        UINT count=0;
        if (bounded) {
            lists.reserved_planes=destination!=nullptr;
            if (destination) lists.order.add(UINT(watermark),tieKey);
            lists.pending_clip_blend=destination && operations==1 ? direct.clip_blend : 0;
            lists.pending_clip_layer=req.scene_layer;
            lists.plane_samples+=req.script_batch ? req.script_batch->count/(req.script_batch->triangles ? 3u : 2u) :
                                 rectangle ? 1 : 2;
            lists.plane_max_nodes=watermark;
            lists.plane_nearest=append ? (std::min)(lists.plane_nearest,flat_depth) : flat_depth;
            auto& box=lists.plane_union;
            if (!append) box=clip;
            else {
                box.left=(std::min)(box.left,clip.left); box.top=(std::min)(box.top,clip.top);
                box.right=(std::max)(box.right,clip.right); box.bottom=(std::max)(box.bottom,clip.bottom);
            }
        } else {
            D3D11_BOX box{0,0,0,4,1,1};
            ctx->CopySubresourceRegion(lists.count.Get(),0,16,0,0,lists.heads.Get(),0,&box);
            D3D11_MAPPED_SUBRESOURCE map{};
            if (FAILED(ctx->Map(lists.count.Get(),0,D3D11_MAP_READ,0,&map))) {
                if (persistent) rollback();
                return false;
            }
            if (measured) std::memcpy(&sizes,map.pData,sizeof(sizes));
            count=static_cast<const UINT*>(map.pData)[4];
            ctx->Unmap(lists.count.Get(),0);
            if (count<=lists.capacity) lists.used=count;
            if (count==0) continue;
            if (count>lists.capacity) {
                if (persistent) {
                    rollback();
                    if (retried || !grow(count)) return false;
                    retried=true;
                    pending.push_back(r);
                    continue;
                }
                if (r.w==1 && r.h==1) return false;
                if (r.w>=r.h) {
                    pending.push_back({r.x,r.y,r.w/2,r.h});
                    pending.push_back({r.x+r.w/2,r.y,r.w-r.w/2,r.h});
                } else {
                    pending.push_back({r.x,r.y,r.w,r.h/2});
                    pending.push_back({r.x,r.y+r.h/2,r.w,r.h-r.h/2});
                }
                continue;
            }
        }
        const bool sorted=measured && sizes.roots && sizes.roots<=count/33 &&
            sizes.records>=sizes.roots*33 && sizes.records<=count &&
            sizes.blocks>=sizes.roots && sizes.blocks<=count && sizes.longest<=count &&
            DeepResolve::allocate(m_device.Get(),deep.jobs,sizes.blocks,16,m_rt_bytes) &&
            DeepResolve::allocate(m_device.Get(),deep.order,2*sizes.records,4,m_rt_bytes);
        const UINT root_groups=(sizes.roots+63)/64;
        if (!sorted && !isolated) ctx->PSSetShaderResources(4,2,none);
        if (sorted) {
            bind(true);
            run(deep.flatten.Get(),root_groups);
            const UINT x=(std::min)(sizes.blocks,32768u), y=(sizes.blocks+32767)/32768;
            run(deep.seed.Get(),x,y);
            UINT merge[]={64u,0u,sizes.records,0u};
            for (; merge[0]<sizes.longest; merge[0]*=2u) {
                ctx->UpdateSubresource(deep.constants.Get(),0,nullptr,merge,0,0);
                run(deep.merge.Get(),x,y);
                std::swap(merge[1],merge[2]);
            }
            ctx->UpdateSubresource(deep.constants.Get(),0,nullptr,merge,0,0);
            // Media compose runs one lane per list after the shared
            // sort. Models and particles still use one group per block.
            if (pass.media_only) run(deep.compose.Get(),root_groups);
            else run(deep.compose.Get(),x,y);
            unbind();
            ID3D11ShaderResourceView* resolved[]={deep.lists.srv.Get(),deep.jobs.srv.Get()};
            ctx->PSSetShaderResources(4,2,resolved);
        } else if (!bounded && (!measured || sizes.roots)) {
            Tile fallback=tile;
            fallback.flags|=4u;
            ctx->UpdateSubresource(lists.constants.Get(),0,nullptr,&fallback,0,0);
        }
        D3D11_VIEWPORT vp{float(r.x),float(r.y),float(r.w),float(r.h),0,1};
        if (bounded) {
            const auto& b=reset_heads ? dirty : destination ? clip : lists.plane_union;
            vp={float(b.left),float(b.top),float(b.right-b.left),float(b.bottom-b.top),0,1};
        }
        ctx->RSSetViewports(1,&vp);
        if (!reuse) {
            ctx->RSSetState(m_rs_cull_none.Get());
            ctx->IASetInputLayout(nullptr);
            ctx->VSSetShader(m_vs_fullscreen.Get(),nullptr,0);
            ctx->PSSetShader(script_target ? lists.script_resolve.Get() :
                             destination ? (pair ? lists.plane_pair.Get() : lists.planes.Get()) :
                             lists.composite.Get(),nullptr,0);
            if (destination) {
                ID3D11SamplerState* mediaSamplers[]={m_samp_linear_clamp.Get(),m_samp_media_border.Get()};
                ctx->PSSetSamplers(0,2,mediaSamplers);
                ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            }
            ctx->OMSetDepthStencilState(m_ds_none.Get(),0);
            ctx->OMSetBlendState((destination || script_target) ? m_bs_opaque.Get() : m_bs_premul_alpha.Get(),blend,0xffffffffu);
        }
        if (reuse && pair!=m_pair_primed)
            ctx->PSSetShader(pair ? lists.plane_pair.Get() : lists.planes.Get(),nullptr,0);
        if (script_target) {
            if (reuse) {
                ctx->PSSetShader(lists.script_resolve.Get(),nullptr,0);
                ctx->OMSetBlendState(m_bs_opaque.Get(),blend,0xffffffffu);
            }
            ctx->PSSetShaderResources(6,1,m_backdrop_srv.GetAddressOf());
            ctx->PSSetShaderResources(0,2,inputs);
            ctx->OMSetRenderTargets(1,&script_target,nullptr);
            ctx->Draw(3,0);
            ++draws;
            ctx->OMSetRenderTargets(0,nullptr,nullptr);
            ctx->PSSetShaderResources(0,2,none);
            ctx->PSSetShaderResources(6,1,none);
            lists.only_fused=false;
            return true;
        }
        if (destination) {
            ID3D11ShaderResourceView* source[]={m_backdrop_srv.Get(),rectangle ? rectangle.Get() : m_backdrop_srv.Get()};
            ctx->PSSetShaderResources(6,2,source);
        } else ctx->PSSetShaderResources(0,2,inputs);
        if (!isolated) ctx->PSSetShaderResources(2,2,none);
        const bool bind_depth_ms=(destination && !pair && m_msaa_samples>1) || (persistent && !destination);
        if (destination && !pair && m_msaa_samples>1)
            ctx->PSSetShaderResources(2,1,m_msaa_depth_lin_srv.GetAddressOf());
        if (persistent && !destination) ctx->PSSetShaderResources(m_msaa_samples>1 ? 2 : 3,1,m_msaa_depth_lin_srv.GetAddressOf());
        if (destination) ctx->OMSetRenderTargetsAndUnorderedAccessViews(1,&destination,nullptr,1,2,outputs,nullptr);
        else ctx->OMSetRenderTargets(1,m_msaa_color_rtv.GetAddressOf(),nullptr);
        ctx->Draw(3,0);
        if (destination) ctx->OMSetRenderTargetsAndUnorderedAccessViews(0,nullptr,nullptr,1,2,empty,nullptr);
        ++draws;
        if (destination) ctx->PSSetShaderResources(6,2,none);
        else ctx->PSSetShaderResources(0,2,none);
        if (bind_depth_ms) ctx->PSSetShaderResources(2,2,none);
        if (sorted) {
            ctx->PSSetShaderResources(4,2,none);
            if (persistent) {
                bind(false);
                run(deep.restore.Get(),root_groups);
                unbind();
            }
        }
    }
    lists.only_fused=all_fused;
    if (isolated) {
        m_plane_primed=true;
        m_pair_primed=pair;
    }
    else ctx->RSSetViewports(1,&whole);
    return true;
}

bool GpuRenderer::ensure_oit_locked(bool pooled) {
    const uint64_t bytes=uint64_t(m_rt_width)*m_rt_height*m_msaa_samples*12;
    if (pooled && m_oit.rtv[0]) {
        for (int i=0;i<2;++i) {
            m_oit.rtv[i].Reset();
            m_oit.srv[i].Reset();
        }
        m_rt_bytes-=bytes;
    }
    if (m_oit.blend && (pooled || m_oit.rtv[0])) return true;
    // Keep the feature lazy. Failure must not publish a partial target set.
    Transparency next;
    if (m_oit.blend) {
        next=m_oit;
    } else {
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
    }
    if (pooled) {
        m_oit=std::move(next);
        return true;
    }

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
    m_rt_bytes+=bytes;
    return true;
}

bool GpuRenderer::scratch_locked(aul2box::SurfaceLease& lease, LocalScratch& local,
                                DXGI_FORMAT format, aul2box::ScratchSurface& view) {
    const uint64_t bytes=uint64_t(m_rt_width)*m_rt_height*(format==DXGI_FORMAT_R16_FLOAT ? 2 : 8);
    if (lease.acquire(m_device.Get(),m_rt_width,m_rt_height,format)) {
        if (local.texture) {
            m_rt_bytes-=bytes;
            local={};
        }
        view.texture=lease->texture;
        view.srv=lease->srv;
        view.uav=lease->uav;
        return true;
    }
    // Older GfxCore, exhausted pool or a surface larger than the pool budget.
    if (!local.texture) {
        D3D11_TEXTURE2D_DESC td{};
        td.Width=m_rt_width; td.Height=m_rt_height; td.Format=format;
        td.MipLevels=td.ArraySize=td.SampleDesc.Count=1;
        td.Usage=D3D11_USAGE_DEFAULT;
        td.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_UNORDERED_ACCESS;
        LocalScratch next;
        if (FAILED(m_device->CreateTexture2D(&td,nullptr,&next.texture)) ||
            FAILED(m_device->CreateShaderResourceView(next.texture.Get(),nullptr,&next.srv)) ||
            FAILED(m_device->CreateUnorderedAccessView(next.texture.Get(),nullptr,&next.uav))) return false;
        local=std::move(next);
        m_rt_bytes+=bytes;
    }
    view.texture=local.texture.Get();
    view.srv=local.srv.Get();
    view.uav=local.uav.Get();
    return true;
}

bool GpuRenderer::ensure_render_targets_locked(uint32_t width, uint32_t height) {
    if (width == 0 || height == 0 || width > kMaxCanvasDim || height > kMaxCanvasDim) return false;
    const uint32_t desired_msaa = resolve_supported_msaa_locked(m_device.Get(), requested_msaa_samples());
    if (m_rt_width == width && m_rt_height == height && m_msaa_samples == desired_msaa && m_msaa_dsv &&
        m_resolved_depth_srv && m_resolved_normal_srv) {
        return true;
    }

    release_rt_resources_locked();
    m_msaa_samples = desired_msaa;
    auto fail_rt = [&]() -> bool {
        release_rt_resources_locked();
        return false;
    };

    // MSAA R32F View-Space Linear Depth Target (+ SRV for Min-Depth CS resolve)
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
        if (FAILED(m_device->CreateTexture2D(&td, nullptr, m_msaa_depth_lin.GetAddressOf()))) return fail_rt();
        if (FAILED(m_device->CreateRenderTargetView(m_msaa_depth_lin.Get(), nullptr, m_msaa_depth_lin_rtv.GetAddressOf()))) return fail_rt();
        if (m_msaa_samples > 1) {
            D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
            srvd.Format        = DXGI_FORMAT_R32_FLOAT;
            srvd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DMS;
            if (FAILED(m_device->CreateShaderResourceView(m_msaa_depth_lin.Get(), &srvd, m_msaa_depth_lin_srv.GetAddressOf()))) return fail_rt();
        } else if (FAILED(m_device->CreateShaderResourceView(m_msaa_depth_lin.Get(),nullptr,&m_msaa_depth_lin_srv))) return fail_rt();
    }

    // MSAA Hardware Depth Buffer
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
        if (FAILED(m_device->CreateTexture2D(&td, nullptr, m_msaa_ds.GetAddressOf()))) return fail_rt();
        if (FAILED(m_device->CreateDepthStencilView(m_msaa_ds.Get(), nullptr, m_msaa_dsv.GetAddressOf()))) return fail_rt();
    }

    // Keep the published depth and normal AOVs private across render calls.
    // Resolved Min-Depth R32F (SRV + UAV)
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
        if (FAILED(m_device->CreateTexture2D(&td, nullptr, m_resolved_depth.GetAddressOf()))) return fail_rt();
        if (FAILED(m_device->CreateShaderResourceView(m_resolved_depth.Get(), nullptr, m_resolved_depth_srv.GetAddressOf()))) return fail_rt();
        if (FAILED(m_device->CreateUnorderedAccessView(m_resolved_depth.Get(), nullptr, m_resolved_depth_uav.GetAddressOf()))) return fail_rt();
    }

    // Resolved World Normal FP16 (SRV + UAV)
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
        if (FAILED(m_device->CreateTexture2D(&td, nullptr, m_resolved_normal.GetAddressOf()))) return fail_rt();
        if (FAILED(m_device->CreateShaderResourceView(m_resolved_normal.Get(), nullptr, m_resolved_normal_srv.GetAddressOf()))) return fail_rt();
        if (FAILED(m_device->CreateUnorderedAccessView(m_resolved_normal.Get(), nullptr, m_resolved_normal_uav.GetAddressOf()))) return fail_rt();
    }

    m_rt_width  = width;
    m_rt_height = height;
    uint64_t px = static_cast<uint64_t>(width) * static_cast<uint64_t>(height);
    m_rt_bytes  = px * (static_cast<uint64_t>(m_msaa_samples) * (4ULL + 4ULL) + (4ULL + 8ULL));
    return true;
}

// Media-only camera runs write directly to the host framebuffer. Do not
// allocate three fullscreen FP16 MSAA surfaces for them. A mesh, particle
// or general resolve may join mid-run: allocate in place without resetting
// the existing lists, depth, background, camera stamp or current viewport.
bool GpuRenderer::ensure_model_targets_locked(bool snapshot) {
    if (m_msaa_color && (!snapshot || m_lists.opaque)) return true;
    D3D11_TEXTURE2D_DESC td{};
    td.Width=m_rt_width;
    td.Height=m_rt_height;
    td.MipLevels=td.ArraySize=1;
    td.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
    td.SampleDesc.Count=m_msaa_samples;
    td.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
    const uint64_t bytes=uint64_t(td.Width)*td.Height*m_msaa_samples*8;
    if (!m_msaa_color) {
        ComPtr<ID3D11Texture2D> color, normal;
        ComPtr<ID3D11RenderTargetView> color_rtv, normal_rtv;
        ComPtr<ID3D11ShaderResourceView> color_srv, normal_srv;
        if (FAILED(m_device->CreateTexture2D(&td,nullptr,&color)) ||
            FAILED(m_device->CreateShaderResourceView(color.Get(),nullptr,&color_srv)) ||
            FAILED(m_device->CreateRenderTargetView(color.Get(),nullptr,&color_rtv)) ||
            FAILED(m_device->CreateTexture2D(&td,nullptr,&normal)) ||
            FAILED(m_device->CreateRenderTargetView(normal.Get(),nullptr,&normal_rtv)) ||
            (m_msaa_samples>1 && FAILED(m_device->CreateShaderResourceView(normal.Get(),nullptr,&normal_srv)))) return false;
        m_msaa_color=std::move(color);
        m_msaa_color_rtv=std::move(color_rtv);
        m_scene_color_srv=std::move(color_srv);
        m_msaa_normal=std::move(normal);
        m_msaa_normal_rtv=std::move(normal_rtv);
        m_msaa_normal_srv=std::move(normal_srv);
        m_rt_bytes+=2*bytes;
    }
    if (snapshot && !m_lists.opaque) {
        if (FAILED(m_device->CreateTexture2D(&td,nullptr,&m_lists.opaque))) return false;
        m_rt_bytes+=bytes;
        m_lists.bytes+=bytes;
    }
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
    const uint64_t budget = active_vram_budget_bytes();
    auto total_used = [&]() noexcept -> uint64_t {
        return m_model_bytes + m_rt_bytes + m_ibl_bytes + m_trace.bytes + m_map_bytes + m_shadow_bytes + m_light_rt_bytes;
    };
    while (!m_maps.empty() && (total_used() + incoming_bytes) > budget) {
        const auto victim = std::min_element(m_maps.begin(), m_maps.end(), [](const auto& a, const auto& b) {
            return a.second.used < b.second.used;
        });
        m_map_bytes -= (std::min)(m_map_bytes, victim->second.bytes);
        m_maps.erase(victim);
    }
    while (!m_file_models.empty() && (total_used() + incoming_bytes) > budget) {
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
        const bool oit_enabled = g_cfg_enable_oit.load(std::memory_order_relaxed);
        const float opaque_at = (oit_enabled && req.exact_oit && req.shading_mode == 0) ? 1.0f : 0.995f;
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

        if (!is_ground) {
            cbm.detail[0]=req.sheen;
            cbm.detail[1]=req.bump;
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
uint64_t GpuRenderer::begin_editor_edges(ID3D11Texture2D* target, EditorSnapshots& snapshots) {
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
    // Hold leases in the caller across draw_poly. Reentrant rendering invalidates
    // the serial, but cannot reuse these surfaces until this callback returns.
    snapshots.pooled=snapshots.images[0].acquire(dev.Get(),desc.Width,desc.Height,format) &&
                     snapshots.images[1].acquire(dev.Get(),desc.Width,desc.Height,format);
    if (!snapshots.pooled) snapshots.images[0].reset();
    if (m_edges.image[0]) m_edges.image[0]->GetDesc(&old);
    if (snapshots.pooled) {
        m_rt_bytes-=m_edges.bytes;
        m_edges={};
    } else if (desc.Width!=old.Width || desc.Height!=old.Height || desc.Format!=old.Format) {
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
    if (!ctx) return 0;
    D3D11StateGuard guard(ctx.Get());
    ctx->CopyResource(snapshots.pooled ? snapshots.images[0]->texture : m_edges.image[0].Get(),target);
    return m_edge_serial;
}

void GpuRenderer::resolve_editor_edges(ID3D11Texture2D* target, uint64_t serial, float opacity,
                                       const EditorSnapshots& snapshots) {
    std::lock_guard<std::mutex> lock(m_gpu_mtx);
    if (!target || !m_device || !serial || serial!=m_edge_serial || (!snapshots.pooled && !m_edges.image[1])) return;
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
    if (!ctx) return;
    D3D11StateGuard guard(ctx.Get());
    const float params[4]={clamp_f(opacity,0.f,1.f),0,0,0};
    if (!m_cb_edges && !create_dynamic_cb(m_device.Get(),sizeof(params),m_cb_edges)) return;
    if (!update_cb_locked(ctx.Get(),m_cb_edges.Get(),params,sizeof(params))) return;
    ctx->PSSetConstantBuffers(0,1,m_cb_edges.GetAddressOf());
    ctx->CopyResource(snapshots.pooled ? snapshots.images[1]->texture : m_edges.image[1].Get(),target);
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
    ID3D11ShaderResourceView* views[]={snapshots.pooled ? snapshots.images[0]->srv : m_edges.view[0].Get(),
                                      snapshots.pooled ? snapshots.images[1]->srv : m_edges.view[1].Get()};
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
    if (!m_device || path.empty() || !stat_file_w(path,stamp)) return {};
    const std::wstring key=canonical_key_w(path);
    auto it=m_maps.find(key);
    if (it!=m_maps.end()) {
        if (it->second.stamp==stamp) {
            it->second.used=m_frame_counter;
            return it->second.srv;
        }
        m_map_bytes-=(std::min)(m_map_bytes,it->second.bytes);
        m_maps.erase(it);
    }
    CpuTextureData pixels;
    if (!decode_image_wic_file(path,pixels,false) || !pixels.width || !pixels.height ||
        pixels.width>kMaxCanvasDim || pixels.height>kMaxCanvasDim) return {};
    MapEntry entry{stamp,{},pixels.rgba8.size()*4/3,m_frame_counter};
    const uint64_t total_budget = active_vram_budget_bytes();
    const uint64_t map_budget = (std::min)(total_budget / 2ULL, 256ULL * 1024ULL * 1024ULL);
    while (!m_maps.empty() && (m_map_bytes + entry.bytes > map_budget ||
           (m_model_bytes + m_rt_bytes + m_ibl_bytes + m_trace.bytes + m_map_bytes + m_shadow_bytes + m_light_rt_bytes + entry.bytes) > total_budget)) {
        const auto victim=std::min_element(m_maps.begin(),m_maps.end(),[](const auto& a,const auto& b) {
            return a.second.used<b.second.used;
        });
        m_map_bytes-=(std::min)(m_map_bytes,victim->second.bytes);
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
    if (!ctx) return {};
    ctx->UpdateSubresource(image.Get(),0,nullptr,pixels.rgba8.data(),pixels.width*4,0);
    ctx->GenerateMips(entry.srv.Get());
    m_maps.emplace(key,entry);
    m_map_bytes+=entry.bytes;
    return entry.srv;
}

void GpuRenderer::add_material(ID3D11Texture2D* fb,uintptr_t camera,int layer,std::shared_ptr<SceneMaterial> mat) {
    apply_scene_node(fb, camera, layer, nullptr, 0, nullptr, std::move(mat), nullptr);
}

void GpuRenderer::add_lights(ID3D11Texture2D* fb,uintptr_t camera,int layer,const SceneLight* data,unsigned n,
                             const PublishedSceneLight* meta) {
    apply_scene_node(fb, camera, layer, data, n, meta, nullptr, nullptr);
}

bool GpuRenderer::apply_scene_node(ID3D11Texture2D* fb, uintptr_t camera, int layer,
                                   const SceneLight* lights, unsigned light_count, const PublishedSceneLight* meta,
                                   std::shared_ptr<SceneMaterial> mat, const SceneOptions* resolve_opts) {
    std::lock_guard<std::mutex> lock(m_gpu_mtx);
    const auto& now = aul2box_bus::current_render;
    if (mat && m_device) {
        for (int i = 0; i < 3; ++i) mat->textures[i] = material_map_locked(mat->paths[i]);
    }
    if (now.valid && fb && camera && ((lights && light_count > 0) || mat)) {
        if (!m_camera_lights.matches(now, fb, camera)) {
            m_camera_lights = {};
            m_camera_lights.stamp = now;
            m_camera_lights.stamp.object_id = m_camera_lights.stamp.effect_id = 0;
            m_camera_lights.camera = camera;
            m_camera_lights.target = reinterpret_cast<uintptr_t>(fb);
        }
        if (lights && light_count > 0) {
            if (m_camera_lights.lights.size() + light_count <= kMaxLights) {
                m_camera_lights.lights.insert(m_camera_lights.lights.end(), lights, lights + light_count);
            }
            if (meta) {
                bool updated = false;
                for (auto& existing : m_camera_lights.meta) {
                    if (existing.layer == meta->layer) {
                        existing = *meta;
                        updated = true;
                        break;
                    }
                }
                if (!updated) m_camera_lights.meta.push_back(*meta);
            }
        }
        if (mat) {
            m_camera_lights.materials.push_back(mat);
        }
    }
    if (!accepts_control(fb, camera, layer)) return false;
    if (lights && light_count > 0) {
        if (m_pending.lights.size() + light_count <= kMaxLights) {
            m_pending.lights.insert(m_pending.lights.end(), lights, lights + light_count);
        } else {
            log_warn(L"Mesh3D scene light sample budget exceeded");
        }
    }
    if (mat) {
        m_pending.materials.emplace_back(std::move(mat));
    }
    if (!resolve_opts) {
        m_pending.layer = layer;
        return true;
    }
    return finish_scene_locked(fb, camera, layer, *resolve_opts);
}

void GpuRenderer::publish_external_light(int slot_1based, int32_t scene_id, int32_t timeline_frame,
                                         int32_t layer, const SceneLight& light, const PublishedSceneLight& meta,
                                         uint32_t reference) noexcept {
    if (slot_1based < 1 || slot_1based > static_cast<int>(kMaxScriptLightSlots)) return;
    std::lock_guard<std::mutex> lock(m_script_lights_mtx);
    auto& s = m_script_lights[static_cast<size_t>(slot_1based - 1)];
    s.valid          = true;
    s.scene_id       = scene_id;
    s.timeline_frame = timeline_frame;
    s.layer          = layer;
    s.reference      = reference ? 1u : 0u;
    s.light          = light;
    s.meta           = meta;
}

void GpuRenderer::clear_external_light(int slot_1based) noexcept {
    if (slot_1based < 1 || slot_1based > static_cast<int>(kMaxScriptLightSlots)) return;
    std::lock_guard<std::mutex> lock(m_script_lights_mtx);
    m_script_lights[static_cast<size_t>(slot_1based - 1)] = {};
}

void GpuRenderer::clear_all_external_lights() noexcept {
    std::lock_guard<std::mutex> lock(m_script_lights_mtx);
    for (auto& s : m_script_lights) s = {};
}

void GpuRenderer::collect_active_script_lights_locked(int32_t scene_id, int32_t timeline_frame, uint32_t reference,
                                                      std::vector<SceneLight>& out_lights,
                                                      std::vector<PublishedSceneLight>* out_meta) const {
    std::lock_guard<std::mutex> lock(m_script_lights_mtx);
    const uint32_t ref_bit = reference ? 1u : 0u;
    for (const auto& s : m_script_lights) {
        if (!s.valid || s.scene_id != scene_id || s.timeline_frame != timeline_frame || s.reference != ref_bit) continue;
        if (out_lights.size() < kMaxLights) {
            out_lights.push_back(s.light);
            if (out_meta) out_meta->push_back(s.meta);
        }
    }
}

bool GpuRenderer::query_scene_light(const Aul2RenderStamp& wanted, int layer_1based, PublishedSceneLight& out) const noexcept {
    std::lock_guard<std::mutex> lock(m_gpu_mtx);
    if (!wanted.valid) return false;
    if (m_camera_lights.stamp.valid && !m_camera_lights.meta.empty() &&
        aul2box_bus::same_render(wanted, &m_camera_lights.stamp)) {
        if (layer_1based > 0) {
            const int target_layer = layer_1based - 1;
            for (const auto& entry : m_camera_lights.meta) {
                if (entry.layer == target_layer) {
                    out = entry;
                    return true;
                }
            }
        } else {
            out = m_camera_lights.meta.front();
            return true;
        }
    }
    std::vector<SceneLight> tmp_lights;
    std::vector<PublishedSceneLight> script_meta;
    collect_active_script_lights_locked(wanted.scene_id, wanted.origin_frame, wanted.reference, tmp_lights, &script_meta);
    if (script_meta.empty()) return false;
    if (layer_1based > 0) {
        const int target_layer = layer_1based - 1;
        for (const auto& entry : script_meta) {
            if (entry.layer == target_layer) {
                out = entry;
                return true;
            }
        }
        return false;
    }
    out = script_meta.front();
    return true;
}

bool GpuRenderer::finish_scene(ID3D11Texture2D* fb,uintptr_t camera,int layer,SceneOptions options) {
    std::lock_guard<std::mutex> lock(m_gpu_mtx);
    if (!accepts_control(fb,camera,layer)) return false;
    return finish_scene_locked(fb, camera, layer, options);
}

bool GpuRenderer::finish_scene_locked(ID3D11Texture2D* fb,uintptr_t camera,int layer,SceneOptions options) {
    (void)camera;
    if (!m_device) return false;
    if (m_scene_pass.particles && m_lists.plane_samples) {
        ComPtr<ID3D11DeviceContext> ctx;
        m_device->GetImmediateContext(&ctx);
        if (!ctx || !sync_plane_count_locked(ctx.Get())) return false;
    }
    auto batch=std::move(m_pending);
    m_pending={};
    if (aul2box_bus::current_render.valid) {
        std::vector<SceneLight> script_lights;
        collect_active_script_lights_locked(
            aul2box_bus::current_render.scene_id,
            aul2box_bus::current_render.origin_frame,
            aul2box_bus::current_render.reference,
            script_lights, nullptr);
        for (const auto& sl : script_lights) {
            if (batch.lights.size() >= kMaxLights) break;
            bool dup = false;
            for (const auto& ex : batch.lights) {
                if (std::memcmp(&ex, &sl, sizeof(SceneLight)) == 0) {
                    dup = true;
                    break;
                }
            }
            if (!dup) batch.lights.push_back(sl);
        }
    }
    // GPU particles have no CPU mesh. Replay only the model draws, keeping
    // tagged particle nodes while ignoring the old model nodes in the list.
    if (m_scene_pass.particles) batch.mesh_cutoff=m_lists.used;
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
    m_scene_pass.layer=m_scene_pass.high=layer;
    return true;
}

bool GpuRenderer::render(ID3D11Texture2D* target_tex, const RenderRequest& req, HostMesh* host,
                         const Aul2ParticleScene* particles) {
    std::lock_guard<std::mutex> lock(m_gpu_mtx);
    return render_locked(target_tex,req,host,nullptr,true,particles);
}

bool GpuRenderer::render_locked(ID3D11Texture2D* target_tex,const RenderRequest& req,HostMesh* host,
                                const SceneBatch* batch,bool last_model,const Aul2ParticleScene* particles) {
    if (!target_tex) return false;

    static const LARGE_INTEGER qpc_freq = [] {
        LARGE_INTEGER f{};
        QueryPerformanceFrequency(&f);
        return f;
    }();
    LARGE_INTEGER qpc_t0{};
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

    ++m_edge_serial;
    if (!ensure_device_locked(dev.Get())) return false;
    ComPtr<ID3D11DeviceContext> ctx_owner;
    ID3D11DeviceContext* ctx = m_plane_context.Get();
    if (!ctx) {
        dev->GetImmediateContext(ctx_owner.GetAddressOf());
        ctx = ctx_owner.Get();
        if (!ctx) return false;
    }
    const bool unlit_card=particles && !host && !batch && (req.media_plane || req.script_batch);
    if (!unlit_card && !ensure_model_pipeline_locked()) return false;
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
    bool continue_color = shared && (batch || last.follows_plane(req) || int64_t(req.scene_layer)==int64_t(last.high)+1 ||
                                      int64_t(req.scene_layer)==int64_t(last.low)-1);
    if (scene) {
        if (!(target_desc.BindFlags & D3D11_BIND_RENDER_TARGET) ||
            target_desc.SampleDesc.Count!=1 || target_desc.MipLevels!=1 || target_desc.ArraySize!=1) return false;
        D3D11_TEXTURE2D_DESC old{};
        if (m_backdrop) m_backdrop->GetDesc(&old);
        if (old.Format!=target_desc.Format || old.Width!=target_desc.Width || old.Height!=target_desc.Height) {
            auto desc = target_desc;
            desc.Usage=D3D11_USAGE_DEFAULT;
            desc.BindFlags=desc.MiscFlags=desc.CPUAccessFlags=0;
            m_backdrop_srv.Reset();
            if (desc.Format==DXGI_FORMAT_R16G16B16A16_FLOAT) desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
            if (FAILED(dev->CreateTexture2D(&desc,nullptr,m_backdrop.ReleaseAndGetAddressOf()))) return false;
            if (desc.BindFlags) dev->CreateShaderResourceView(m_backdrop.Get(),nullptr,&m_backdrop_srv);
            continue_color=false;
        }
    }

    const bool oit_enabled = g_cfg_enable_oit.load(std::memory_order_relaxed);
    const bool sorted = oit_enabled && req.exact_oit && req.shading_mode==0;
    // Leases outlive the state guard, including early returns. Never lend out
    // the scene's backdrop, depth samples, opaque snapshot or fragment lists.
    aul2box::SurfaceLease color_lease, ao_lease, accum_lease, reveal_lease;

    // On D3D11.1, keep the short camera-plane pipeline isolated. The
    // general PBR path retains its full guard, including on a budget miss.
    struct PlaneScope {
        ID3D11DeviceContext1* ctx;
        ComPtr<ID3DDeviceContextState> saved;
        void restore() noexcept {
            if (!saved) return;
            // draw_sorted_locked releases all borrowed texture views even
            // on a gather failure. Keep the private pipeline intact.
            ctx->SwapDeviceContextState(saved.Get(),nullptr);
            saved.Reset();
        }
        ~PlaneScope() { restore(); }
    } plane_scope{m_plane_context.Get(),{}};
    const bool script_blend=req.script_batch && req.media_blend;
    const bool small_script=req.script_batch && !shared &&
        req.script_batch->count<=(req.script_batch->triangles ? 96u : 64u);
    if ((req.media_plane || small_script || (script_blend && !shared)) && particles && scene && !batch && !host && m_plane_context &&
        (!shared || (continue_color && last.direct_planes)))
        m_plane_context->SwapDeviceContextState(m_plane_state.Get(),&plane_scope.saved);
    std::optional<D3D11StateGuard> guard;
    if (!plane_scope.saved) guard.emplace(ctx);

    const bool timer_started = !particles && m_gpu_timer.begin(dev.Get(), ctx);
    int total_draws = 0;

    // 1. Key Light Direction (also drives Nishita sky sun if no HDRI file is set)
    XMVECTOR key_dir = XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
    XMFLOAT3 sun_dir_f{ 0.0f, 1.0f, 0.0f };
    if (!unlit_card) {
        float ka = req.key_azim_deg * kDegToRad;
        float ke = clamp_f(req.key_elev_deg, req.script_mesh ? -89.f : -85.f, 89.0f) * kDegToRad;
        key_dir = XMVector3Normalize(XMVectorSet(
            std::cos(ke) * std::cos(ka),
            std::sin(ke),
            std::cos(ke) * std::sin(ka),
            0.0f));
        XMStoreFloat3(&sun_dir_f, key_dir);
    }

    // A camera card never samples the environment. Building the sky,
    // irradiance and BRDF LUT here used to stall the very first 2D draw.
    // A real particle system starting after cards still needs its own IBL.
    const bool inherit_ibl=particles && shared && last.lit && m_ibl_valid;
    if (!unlit_card && !inherit_ibl && !ensure_ibl_locked(ctx, req, sun_dir_f)) {
        if (timer_started) m_gpu_timer.end(ctx);
        return false;
    }

    // 3. Load/Cache Model, Optional Ground Plane & Optional VMD Motion
    static const GpuModel empty_model{};
    const GpuModel* model_const = nullptr;
    GpuModel* model = nullptr;
    std::optional<GpuModel> script_model;
    if (particles) {
        model_const = &empty_model;
    } else if (req.script_mesh) {
        script_model.emplace();
        if (!upload_model_to_gpu_locked(ctx,*req.script_mesh,{},*script_model)) {
            if (timer_started) m_gpu_timer.end(ctx);
            return false;
        }
        script_model->geometry=req.script_mesh;
        model=&*script_model;
    } else if (req.model_type == ProceduralMeshType::External && !req.model_path.empty()) {
        model = get_or_upload_file_model_locked(ctx, req.model_path);
    }
    if (!particles && !model) {
        ProceduralMeshType fallback = (req.model_type == ProceduralMeshType::External)
            ? ProceduralMeshType::Sphere
            : req.model_type;
        model = get_or_upload_procedural_locked(ctx, fallback);
    }
    if (!particles && !model) {
        if (timer_started) m_gpu_timer.end(ctx);
        return false;
    }
    if (!model_const) model_const = model;

    const bool draw_ground = req.ground_plane || req.shadow_catcher;
    const bool use_shadow_catcher = req.shadow_catcher && (req.shading_mode == 0);
    GpuModel* ground_model = nullptr;
    if (draw_ground) {
        ground_model = get_or_upload_procedural_locked(ctx, ProceduralMeshType::GroundPlane);
    }

    std::shared_ptr<VmdMotionData> vmd_motion;
    if (!particles && !req.motion_path.empty()) {
        vmd_motion = get_or_load_vmd_locked(req.motion_path);
    }

    // 4. Evaluate Morph Targets (glTF blendshapes + PMX vertex morphs + VMD morph curves)
    if (model && !model->morph_targets.empty()) {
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
        apply_morph_targets_locked(ctx, *model, mweights);
    }

    // 5. Evaluate 512-Bone Dual-Quaternion Skinning Palette (VMD / glTF clips / procedural twist)
    // A media plane or particle gather never uses skinning. Use member
    // scratch so render_locked avoids a 16 KiB stack probe on plane draws.
    static const DualQuatPalette identity_palette{};
    if (!particles) {
        evaluate_dual_quats(model->skeleton, req.anim_time, req.anim_clip, req.dq_twist,
                            m_dq_scratch, vmd_motion.get());
    }
    const auto& dq = particles ? identity_palette : m_dq_scratch;
    const bool use_skinning = (dq.active_bones > 0);
    if (use_skinning) {
        D3D11_MAPPED_SUBRESOURCE bmap{};
        if (SUCCEEDED(ctx->Map(m_bones_buf.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &bmap))) {
            std::memcpy(bmap.pData, dq.bones.data(), kMaxBones * sizeof(BoneDualQuat));
            ctx->Unmap(m_bones_buf.Get(), 0);
        }
    }

    const auto cutoff=batch ? batch->mesh_cutoff : continue_color ? last.mesh_cutoff : 0u;
    const bool append_fragments = cutoff || (continue_color && last.transparent);
    const bool scene_transparency = scene && (particles || append_fragments ||
        (oit_enabled && (req.opacity<0.995f ||
            std::any_of(model_const->materials.begin(),model_const->materials.end(),
                [](const auto& mat) { return mat.alpha_mode==AlphaMode::Blend; }))));
    const bool weighted=oit_enabled && !sorted && !scene_transparency && req.weighted_oit && req.shading_mode==0;
    const bool pooled_oit=weighted && m_msaa_samples==1 &&
        accum_lease.acquire_render(dev.Get(),m_rt_width,m_rt_height,DXGI_FORMAT_R16G16B16A16_FLOAT) &&
        reveal_lease.acquire_render(dev.Get(),m_rt_width,m_rt_height,DXGI_FORMAT_R32_FLOAT);
    if (!pooled_oit) accum_lease.reset();
    if ((sorted || scene_transparency) && !ensure_lists_locked(scene_transparency)) {
        if (timer_started) m_gpu_timer.end(ctx);
        return false;
    }

    // 6. Model & Ground World Matrices
    XMMATRIX group_m = req.has_group_matrix ? XMLoadFloat4x4(&req.group_matrix) : XMMatrixIdentity();
    XMMATRIX norm_m = XMMatrixIdentity();
    XMMATRIX user_m = XMMatrixIdentity();
    XMMATRIX model_world = group_m;
    XMMATRIX ground_world = group_m;
    float sc = 1.0f;
    if (!particles) {
        if (req.auto_normalize && model_const->radius > 1e-4f) {
            float inv_r = 1.15f / model_const->radius;
            norm_m = XMMatrixTranslation(-model_const->center[0], -model_const->center[1], -model_const->center[2]) *
                     XMMatrixScaling(inv_r, inv_r, inv_r);
        }
        sc = clamp_f(req.scale, 0.001f, 100.0f);
        user_m = XMMatrixScaling(sc, sc, sc) *
                 XMMatrixRotationRollPitchYaw(req.rx * kDegToRad, req.ry * kDegToRad, req.rz * kDegToRad) *
                 XMMatrixTranslation(req.tx, req.ty, req.tz);
        if (req.script_mesh) {
            // Compose before the host/group transform, including the scene geometry
            // used for tracing. Keep the ground independent of the model pose.
            const auto* q=req.script_rotation;
            const auto* s=req.script_scale;
            user_m=XMMatrixScaling(s[0],s[1],s[2]) *
                   XMMatrixRotationQuaternion(XMVectorSet(q[0],q[1],q[2],q[3])) * user_m;
        }
        model_world = norm_m * user_m * group_m;
        ground_world = XMMatrixTranslation(req.tx, req.ground_y + req.ty, req.tz) * group_m;
    }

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

    const bool precise_projection=req.media_clip_pair || script_blend;
    // Script2's vertex-colour rasterizer uses the float camera basis.
    // Texture footprints and clipped cards require the unrounded axes.
    const bool texture_view=req.use_explicit_cam && (req.media_clip_pair || (script_blend && !req.script_batch->color));
    XMMATRIX view = editing ? XMLoadFloat4x4(&req.editor.matrix)
                  : texture_view ? camera::texture_view(req.cam_pos,req.cam_target,req.cam_roll_deg)
                  : camera::roll(camera::look_at(eye,target),req.use_explicit_cam ? req.cam_roll_deg : 0.f);
    // Reversed D32F avoids rounding nearby intersection samples to the same
    // depth. The view-space MRT and the shadow map keep their original units.
    XMMATRIX proj = scene ? XMMatrixPerspectiveFovRH(fov_rad,aspect,far_z,near_z)
                           : XMMatrixPerspectiveFovRH(fov_rad,aspect,near_z,far_z);
    if (scene && focal>0 && precise_projection) {
        // Preserve the host focal length without a float atan/sin/cos
        // round-trip at subpixel raster boundaries.
        proj.r[0]=XMVectorSetX(proj.r[0],(2.f*focal)/target_desc.Width);
        proj.r[1]=XMVectorSetY(proj.r[1],(2.f*focal)/target_desc.Height);
    }
    XMMATRIX view_proj = view * proj;
    const float ao=continue_color ? (std::max)(last.ao,req.ao_strength) : req.ao_strength;
    const float radius=continue_color ? (std::max)(last.radius,req.ao_radius) : req.ao_radius;
    const bool has_particles=particles || cutoff || (continue_color && last.particles);
    ScenePass pass{stamp,req.scene_camera,target_key,req.scene_layer,scene_transparency,ao,radius,
                         req.editor,particles && shared ? last.priority : priority,has_particles,cutoff};
    pass.plane=req.media_plane || req.script_batch;
    pass.lit=!unlit_card || inherit_ibl;
    pass.ordered_media=pass.plane && !batch && !host &&
        (!req.script_batch || req.media_blend || ordered_script_batch(*req.script_batch)) &&
        (!continue_color || last.ordered_media);
    pass.signed_media=req.media_blend || (continue_color && last.signed_media);
    pass.media_only=req.media_plane && !batch && !host && (!continue_color || last.media_only);
    pass.standalone_media=pass.media_only && !req.media_split && (!continue_color || last.standalone_media);
    pass.low=continue_color ? (std::min)(last.low,req.scene_layer) : req.scene_layer;
    pass.high=continue_color ? (std::max)(last.high,req.scene_layer) : req.scene_layer;
    const float resolved_focal = (scene && focal>0) ? focal : target_desc.Height*.5f/std::tan(.5f*fov_rad);
    Aul2ParticleView particle_view{};
    if (particles) {
        XMFLOAT4X4 m{};
        XMStoreFloat4x4(&m,XMMatrixScaling(1.f/256,-1.f/256,-1.f/256)*group_m*view);
        std::memcpy(particle_view.local_to_view,&m,sizeof(m));
        XMStoreFloat4x4(&m,proj);
        std::memcpy(particle_view.projection,&m,sizeof(m));
        XMStoreFloat4x4(&m,XMMatrixTranspose(view));
        std::memcpy(particle_view.basis,&m,sizeof(particle_view.basis));
        particle_view.width=float(target_desc.Width);
        particle_view.height=float(target_desc.Height);
        particle_view.alpha=req.opacity;
        particle_view.focal=resolved_focal;
        particle_view.specular=m_ibl_spec_srv.Get();
        particle_view.irradiance=m_ibl_irrad_srv.Get();
        particle_view.brdf_lut=m_brdf_lut_ready ? m_brdf_lut_srv.Get() : nullptr;
        particle_view.env_yaw=inherit_ibl ? m_scene_light.yaw_rad : req.ibl_rot_deg*kDegToRad;
        particle_view.env_intensity=inherit_ibl ? m_scene_light.intensity : req.ibl_intensity;
        particle_view.env_max_mip=static_cast<float>(kIblSpecMips-1);
    }

    auto publish=[&](double gpu_ms) {
        // Update AOV Bus v2 Metadata
        m_last_aov_meta.struct_size = static_cast<uint32_t>(sizeof(Aul2AovMeta));
        m_depth_stamp = aul2box_bus::current_render;
        m_depth_camera=req.scene_camera;
        m_scene_light.struct_size = pass.lit ? sizeof(m_scene_light) : 0;
        XMFLOAT4X4 basis;
        if (particles) std::memcpy(&basis, particle_view.basis, sizeof(particle_view.basis));
        else XMStoreFloat4x4(&basis, XMMatrixTranspose(view));
        std::memcpy(m_scene_light.camera_to_world, &basis, sizeof(m_scene_light.camera_to_world));
        if (!inherit_ibl) {
            m_scene_light.yaw_rad = req.ibl_rot_deg * kDegToRad;
            m_scene_light.intensity = req.ibl_intensity;
        }
        m_scene_light.max_mip = static_cast<float>(kIblSpecMips - 1);
        m_scene_light.focal_px = resolved_focal;
        m_scene_light.origin_depth = -basis._34;
        m_scene_light.viewport_height = target_desc.Height;
        XMFLOAT3 eye_f{};
        XMStoreFloat3(&eye_f, eye);
        m_depth_view.eye[0] = eye_f.x;
        m_depth_view.eye[1] = eye_f.y;
        m_depth_view.eye[2] = eye_f.z;
        m_depth_view.forward[0] = -basis._31;
        m_depth_view.forward[1] = -basis._32;
        m_depth_view.forward[2] = -basis._33;
        m_depth_view.up[0] = basis._21;
        m_depth_view.up[1] = basis._22;
        m_depth_view.up[2] = basis._23;
        m_depth_view.focal_px = m_scene_light.focal_px;
        m_depth_view.editing = editing;
        if (scene) m_scene_pass=pass;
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
        const double vram_kb = static_cast<double>(m_model_bytes + m_rt_bytes + m_ibl_bytes + m_trace.bytes + m_map_bytes + m_shadow_bytes + m_light_rt_bytes) / 1024.0;
        aul2box_bus::report_gpu_metrics("Mesh3D", cpu_us, gpu_ms, vram_kb, total_draws, 0);
    };

    // Standard planes draw two triangles. Their enforced scissor gives a
    // conservative upper bound on both total nodes and fragments per sample.
    if (scene && particles && req.media_plane) {
        XMFLOAT4X4 plane_view,plane_proj;
        std::memcpy(&plane_view,particle_view.local_to_view,sizeof(plane_view));
        std::memcpy(&plane_proj,particle_view.projection,sizeof(plane_proj));
        m_plane_clip=projected_bounds(float(req.media_width),float(req.media_height),
                                      plane_view,plane_proj,m_rt_width,m_rt_height);
        const auto& b=m_plane_clip;
        const uint64_t limit=(append_fragments ? m_lists.plane_max_nodes : 0) +
            2ull*(b.right-b.left)*(b.bottom-b.top)*m_msaa_samples;
        // Larger stacks of small cards need not stall the whole GPU for
        // a count readback. Bound list traversal and screen coverage, and
        // only extend the budget on the incremental scissored resolve.
        // A standalone polygon gather has an unsorted list. A later
        // card must resolve the full chain before doing any insertions.
        const UINT layers=append_fragments && !last.standalone_batch ? m_lists.plane_samples : 0;
        const uint64_t samples=uint64_t(b.right-b.left)*(b.bottom-b.top)*m_msaa_samples;
        // Bound the total work in this draw and the longest serial walk
        // per pixel independently. Small cards can exceed 64 or 128
        // layers while still preserving a finite per-thread work bound.
        const bool small_stack=layers<MediaOrder::capacity && last.direct_planes && !batch && !host &&
            continue_color && samples*(layers+2)<=(4ull<<20);
        if ((!append_fragments || (layers && (layers<=30 || small_stack) &&
              m_lists.order.count<MediaOrder::capacity)) &&
            limit<=m_lists.capacity) pass.plane_limit=limit;
    }

    // Script2 special blends require a fresh immutable background. The
    // first ordinary batch can use the same local resolve when it fits.
    const bool batch_background=particles && scene && !continue_color && !batch && !host &&
                                m_backdrop_srv && scene_transparency;
    if (script_blend && !batch_background) return false;
    if (batch_background && (script_blend || small_script) && !m_lists.script_resolve)
        m_device->CreatePixelShader(g_script_resolve_dxbc,sizeof(g_script_resolve_dxbc),nullptr,&m_lists.script_resolve);
    if (script_blend || (small_script && batch_background && m_lists.script_resolve)) {
        XMFLOAT4X4 v,p;
        std::memcpy(&v,particle_view.local_to_view,sizeof(v));
        std::memcpy(&p,particle_view.projection,sizeof(p));
        const auto& polygons=*req.script_batch;
        m_plane_clip=script_bounds(polygons,v,p,m_rt_width,m_rt_height);
        const auto& b=m_plane_clip;
        const UINT tris=polygons.count/(polygons.triangles ? 3u : 2u);
        const uint64_t limit=uint64_t(b.right-b.left)*(b.bottom-b.top)*m_msaa_samples*tris;
        if (tris<=32 && limit<=m_lists.capacity && !append_fragments) pass.plane_limit=limit;
        else if (script_blend && !shared && !append_fragments && m_lists.script_resolve)
            pass.plane_limit=sparse_script_limit(polygons,v,p,m_rt_width,m_rt_height,m_msaa_samples,m_lists.capacity);
        pass.media_only=script_blend;
        pass.standalone_batch=!shared && pass.plane_limit && m_lists.script_resolve;
    }

    // Resolve a proven run of media planes straight into the host RTV.
    // Keep the fragment list intact so the first mesh or particle after
    // this run can re-resolve it against the real opaque depth.
    if (pass.plane_limit && (!req.script_batch || pass.standalone_batch) &&
        m_lists.planes && m_backdrop_srv && !batch && !host &&
        (!shared || (continue_color && last.direct_planes))) {
        ComPtr<ID3D11RenderTargetView> dst;
        if (SUCCEEDED(dev->CreateRenderTargetView(target_tex,nullptr,&dst))) {
            pass.direct_planes=true;
            if (pass.standalone_batch) pass.media_only=true;
            if (guard) guard->unbind_hazards();
            if (!continue_color) {
                const float clear[4]={}, far_depth[4]={1e6f,0,0,0};
                // Read-only consumers may share the empty AOVs across pure
                // plane frames. Any general pass or resize invalidates them.
                if (!m_empty_plane_aovs) {
                    ctx->ClearUnorderedAccessViewFloat(m_resolved_depth_uav.Get(),far_depth);
                    ctx->ClearUnorderedAccessViewFloat(m_resolved_normal_uav.Get(),clear);
                    m_empty_plane_aovs=true;
                }
                m_pending={};
            }
            pass.saved_region=save_plane_background(ctx,m_backdrop.Get(),target_tex,
                continue_color ? last.saved_region : D3D11_RECT{},m_plane_clip,LONG(m_rt_width),LONG(m_rt_height),
                pass.standalone_batch);
            if (!draw_sorted_locked(ctx,*model_const,model_world,req,false,0,total_draws,
                                    append_fragments,pass,particles,particle_view,dst.Get(),plane_scope.saved!=nullptr)) return false;
            m_pending.layer=pass.high;
            publish(0.);
            return true;
        }
    }

    if (plane_scope.saved) {
        plane_scope.restore();
        guard.emplace(ctx);
    }
    // A failed direct RTV creation must not leave a partial viewport
    // or bounded allocation in a normal, unscissored hardware gather.
    if (req.script_batch && !script_blend) pass.plane_limit=0;
    pass.standalone_batch=false;
    if (req.media_blend) {
        if (!script_blend) {
            if (timer_started) m_gpu_timer.end(ctx);
            return false;
        }
        guard->unbind_hazards();
        ctx->CopyResource(m_backdrop.Get(),target_tex);
    }

    if (!ensure_model_pipeline_locked() || !ensure_model_targets_locked(scene_transparency) ||
        (weighted && !ensure_oit_locked(pooled_oit)) ||
        (req.cast_shadows && !batch && !ensure_shadow_map_locked())) {
        if (timer_started) m_gpu_timer.end(ctx);
        return false;
    }
    m_empty_plane_aovs=false;
    const bool has_camera_lights = scene && !batch && m_camera_lights.matches(stamp, target_tex, req.scene_camera) &&
                                   !m_camera_lights.lights.empty();
    std::vector<SceneLight> script_lights;
    if (!batch) {
        const int32_t cur_scene_id = stamp.valid ? stamp.scene_id : 0;
        const int32_t cur_timeline = stamp.valid ? stamp.origin_frame : req.frame_index;
        const uint32_t cur_ref     = stamp.valid ? stamp.reference : 0u;
        collect_active_script_lights_locked(cur_scene_id, cur_timeline, cur_ref, script_lights, nullptr);
    }
    const bool has_script_lights = !script_lights.empty();
    // 8. Shadow Frustum
    XMVECTOR shadow_focus = XMVectorSet(req.tx, req.ty, req.tz, 1.0f);
    if (req.has_group_matrix) {
        shadow_focus = XMVector3TransformCoord(shadow_focus, group_m);
    }
    XMVECTOR shadow_dir = key_dir;
    int primary_script_idx = -1;
    if (has_script_lights) {
        primary_script_idx = 0;
        for (size_t si = 0; si < script_lights.size(); ++si) {
            if (script_lights[si].pos_or_dir_type[3] < 1.5f) {
                primary_script_idx = static_cast<int>(si);
                break;
            }
        }
    }
    int active_shadow_light_idx = -1;
    if (has_camera_lights && m_camera_lights.lights[0].pos_or_dir_type[3] < 1.5f) {
        const auto& ld = m_camera_lights.lights[0].pos_or_dir_type;
        XMVECTOR dvec = XMVectorSet(ld[0], ld[1], ld[2], 0.0f);
        if (XMVectorGetX(XMVector3LengthSq(dvec)) > 1e-6f) {
            shadow_dir = XMVector3Normalize(dvec);
            active_shadow_light_idx = 0;
        }
    } else if (has_script_lights && primary_script_idx >= 0) {
        const auto& sl = script_lights[static_cast<size_t>(primary_script_idx)];
        XMVECTOR dvec{};
        if (sl.pos_or_dir_type[3] < 1.5f) {
            dvec = XMVectorSet(sl.pos_or_dir_type[0], sl.pos_or_dir_type[1], sl.pos_or_dir_type[2], 0.0f);
        } else {
            const XMVECTOR lpos = XMVectorSet(sl.pos_or_dir_type[0], sl.pos_or_dir_type[1], sl.pos_or_dir_type[2], 1.0f);
            dvec = lpos - shadow_focus;
        }
        if (XMVectorGetX(XMVector3LengthSq(dvec)) > 1e-6f) {
            shadow_dir = XMVector3Normalize(dvec);
            const size_t base_off = has_camera_lights ? (std::min)(m_camera_lights.lights.size(), size_t(kMaxLights)) : 0u;
            if (base_off + static_cast<size_t>(primary_script_idx) < size_t(kMaxLights)) {
                active_shadow_light_idx = static_cast<int>(base_off + static_cast<size_t>(primary_script_idx));
            }
        }
    }
    float shadow_extent = (std::max)(3.8f * sc, 2.5f);
    XMVECTOR light_eye  = shadow_focus + shadow_dir * (shadow_extent * 3.0f);
    XMVECTOR light_up   = (std::abs(XMVectorGetY(shadow_dir)) > 0.98f)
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

    const uint32_t shadow_dim = (m_shadow_size > 0u) ? m_shadow_size : active_shadow_map_size();
    cbf.shadow_params[0] = req.cast_shadows ? 1.0f : 0.0f;
    cbf.shadow_params[1] = clamp_f(req.shadow_bias, 0.0001f, 0.05f);
    cbf.shadow_params[2] = 1.0f / static_cast<float>(shadow_dim);
    cbf.shadow_params[3] = 0.012f;

    float ibl_rot = req.ibl_rot_deg * kDegToRad;
    cbf.ibl_params[0] = clamp_f(req.ibl_intensity, 0.0f, 16.0f);
    cbf.ibl_params[1] = std::sin(ibl_rot);
    cbf.ibl_params[2] = std::cos(ibl_rot);
    cbf.ibl_params[3] = static_cast<float>(clamp_i(req.tonemap_mode, 0, 4));
    if (req.tonemap_mode==1) cbf.ibl_params[3] += req.agx_punchy;

    cbf.render_params[0] = static_cast<float>(clamp_i(req.shading_mode, 0, 6));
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
        XMVECTOR spot_diff = shadow_focus - sp;
        XMVECTOR sd = (XMVectorGetX(XMVector3LengthSq(spot_diff)) > 1e-10f)
            ? XMVector3Normalize(spot_diff)
            : XMVectorSet(0.0f, -1.0f, 0.0f, 0.0f);
        XMFLOAT3 sdf{};
        XMStoreFloat3(&sdf, sd);
        const float outer_deg = clamp_f(req.spot_outer_deg, 2.0f, 88.0f);
        const float inner_deg = (std::min)(clamp_f(req.spot_inner_deg, 1.0f, 80.0f), outer_deg - 0.5f);
        L2.spot_dir_inner[0]   = sdf.x;
        L2.spot_dir_inner[1]   = sdf.y;
        L2.spot_dir_inner[2]   = sdf.z;
        L2.spot_dir_inner[3]   = std::cos(inner_deg * kDegToRad);
        L2.spot_outer_flags[0] = std::cos(outer_deg * kDegToRad);
        L2.spot_outer_flags[1] = 0.0f;
    }

    if (batch && !batch->lights.empty()) {
        num_lights = static_cast<uint32_t>((std::min)(batch->lights.size(), size_t(kMaxLights)));
        std::copy_n(batch->lights.begin(), num_lights, cbf.lights);
    } else if (has_camera_lights || has_script_lights) {
        num_lights = 0u;
        if (has_camera_lights) {
            const uint32_t cam_n = static_cast<uint32_t>((std::min)(m_camera_lights.lights.size(), size_t(kMaxLights)));
            for (uint32_t i = 0; i < cam_n; ++i) {
                cbf.lights[num_lights++] = m_camera_lights.lights[i];
            }
        }
        if (has_script_lights) {
            for (const auto& sl : script_lights) {
                if (num_lights >= kMaxLights) break;
                cbf.lights[num_lights++] = sl;
            }
        }
        for (uint32_t i = 0; i < num_lights; ++i) {
            // Without Mesh3D Scene raytracing, only the single primary light driving shadow_dir matches the shadow map.
            if (static_cast<int>(i) != active_shadow_light_idx || !req.cast_shadows) {
                cbf.lights[i].spot_outer_flags[1] = 0.0f;
            }
        }
    }
    cbf.light_count[0] = num_lights;
    cbf.light_count[1] = use_skinning ? 1u : 0u;
    cbf.light_count[2] = m_ibl_from_hdri ? 1u : 0u;
    cbf.light_count[3] = scene ? 1u : 0u;
    if (!update_cb_locked(ctx, m_cb_frame.Get(), &cbf, sizeof(cbf))) {
        if (timer_started) m_gpu_timer.end(ctx);
        return false;
    }

    ctx->IASetInputLayout(m_input_layout.Get());
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    ID3D11Buffer* cbs_main[3] = { m_cb_frame.Get(), m_cb_object.Get(), m_cb_material.Get() };
    ctx->VSSetConstantBuffers(0, 3, cbs_main);
    ctx->PSSetConstantBuffers(0, 3, cbs_main);

    ID3D11ShaderResourceView* vs_bones_srv[1] = { m_bones_srv.Get() };
    ctx->VSSetShaderResources(0, 1, vs_bones_srv);

    // 10. Pass 1: Dynamic-Resolution Shadow Map Pass (with Alpha-Cutout masked caster support!)
    if (req.cast_shadows && !batch) {
        ctx->ClearDepthStencilView(m_shadow_dsv.Get(), D3D11_CLEAR_DEPTH, 1.0f, 0);
        ID3D11RenderTargetView* null_rtv = nullptr;
        ctx->OMSetRenderTargets(1, &null_rtv, m_shadow_dsv.Get());

        D3D11_VIEWPORT svp{ 0.0f, 0.0f, static_cast<float>(m_shadow_size), static_cast<float>(m_shadow_size), 0.0f, 1.0f };
        ctx->RSSetViewports(1, &svp);
        ctx->RSSetState(m_rs_shadow.Get());
        ctx->OMSetDepthStencilState(m_ds_opaque.Get(), 0);
        ctx->VSSetShader(m_vs_shadow.Get(), nullptr, 0);
        ctx->PSSetShader(nullptr, nullptr, 0);

        total_draws += draw_model_shadow_locked(ctx, *model_const, model_world, use_skinning, dq.active_bones);

        guard->unbind_hazards();
        // Rebind VS bone SRV after unbind_hazards()
        ctx->VSSetShaderResources(0, 1, vs_bones_srv);
    }

    // 11. Pass 2: 4xMSAA 3-MRT Main PBR Pass (Color + View Depth + World Normal)
    {
        const float clear_rgba[4]  = { 0.0f, 0.0f, 0.0f, !scene && req.opaque_background ? 1.f : 0.f };
        const float clear_normal[4] = {};
        const float clear_depth[4] = { 1e6f, 0.0f, 0.0f, 0.0f };
        // The fused pass has no opaque pixels, so materialize an empty
        // opaque snapshot only if a subsequent draw needs the full pipeline.
        if (shared && last.direct_planes) {
            ctx->ClearRenderTargetView(m_msaa_color_rtv.Get(), clear_rgba);
            if (append_fragments && particles) ctx->CopyResource(m_lists.opaque.Get(),m_msaa_color.Get());
        } else if (append_fragments) ctx->CopyResource(m_msaa_color.Get(),m_lists.opaque.Get());
        else if (!continue_color) ctx->ClearRenderTargetView(m_msaa_color_rtv.Get(), clear_rgba);
        if (!shared || last.direct_planes) {
            ctx->ClearRenderTargetView(m_msaa_depth_lin_rtv.Get(), clear_depth);
            ctx->ClearRenderTargetView(m_msaa_normal_rtv.Get(), clear_normal);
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
        if (batch) m_trace.bind(ctx,batch->options);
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
            total_draws += draw_model_main_locked(ctx, *ground_model, ground_world, req, true, false, false, 0, false);
        }
        // Opaque + Alpha-Cutout model submeshes
        if (!particles) total_draws += draw_model_main_locked(ctx, *model_const, model_world, req, false, false, use_skinning, dq.active_bones, false);

        // Premultiplied Alpha-Blended Pass (Shadow Catcher + transparent submeshes)
        ctx->OMSetBlendState(m_bs_premul_alpha.Get(), bf, 0xFFFFFFFFu);
        ctx->OMSetDepthStencilState(scene ? m_scene_read.Get() : m_ds_blend.Get(), 0);
        if (ground_model && use_shadow_catcher) {
            total_draws += draw_model_main_locked(ctx, *ground_model, ground_world, req, true, true, false, 0, true);
        }
        if (sorted || scene_transparency) {
            if (!draw_sorted_locked(ctx,*model_const,model_world,req,use_skinning,dq.active_bones,total_draws,
                                    append_fragments,pass,particles,particle_view)) {
                guard->unbind_hazards();
                if (timer_started) m_gpu_timer.end(ctx);
                return false;
            }
        } else if (!weighted) {
            total_draws += draw_model_main_locked(ctx, *model_const, model_world, req, false, false, use_skinning, dq.active_bones, true, &view);
        } else {
            const float one[4]={1,1,1,1};
            ID3D11RenderTargetView* targets[]={pooled_oit ? accum_lease.rtv() : m_oit.rtv[0].Get(),
                                               pooled_oit ? reveal_lease.rtv() : m_oit.rtv[1].Get()};
            ctx->ClearRenderTargetView(targets[0],bf);
            ctx->ClearRenderTargetView(targets[1],one);
            ctx->OMSetRenderTargets(2,targets,m_msaa_dsv.Get());
            ctx->OMSetBlendState(m_oit.blend.Get(),bf,0xFFFFFFFFu);
            ctx->PSSetShader(m_oit.accumulate.Get(),nullptr,0);
            int layers = draw_model_main_locked(ctx,*model_const,model_world,req,false,false,use_skinning,dq.active_bones,true);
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
                ID3D11ShaderResourceView* inputs[]={pooled_oit ? accum_lease->srv : m_oit.srv[0].Get(),
                                                     pooled_oit ? reveal_lease->srv : m_oit.srv[1].Get()};
                ctx->PSSetShaderResources(m_msaa_samples>1 ? 2 : 0,2,inputs);
                ctx->Draw(3,0);
                ++total_draws;
            }
        }

        guard->unbind_hazards();
    }

    // Weighted accumulation has been composited and all its inputs unbound.
    // Its FP16 surface can serve as the AO color scratch in this very frame.
    accum_lease.reset();
    reveal_lease.reset();
    if (!last_model) {
        m_scene_pass=pass;
        if (timer_started) m_gpu_timer.end(ctx);
        return true;
    }

    // 12. Pass 3: MSAA Resolve — Hardware Color Resolve + Custom Min-Depth/Normal CS Resolve
    // Transparent-only gathers never touch the opaque depth and normal MRTs.
    const bool reuse_depth=particles && shared && m_depth_stamp.valid &&
        aul2box_bus::same_render(m_depth_stamp,&stamp);
    m_depth_stamp = {};
    const bool apply_ao=req.shading_mode==0 && ao>.001f;
    const bool copy_fp16=!scene && target_desc.Format==DXGI_FORMAT_R16G16B16A16_FLOAT &&
        target_desc.SampleDesc.Count==1 && target_desc.ArraySize==1 && target_desc.MipLevels==1 &&
        target_desc.Usage==D3D11_USAGE_DEFAULT;
    const bool direct_fp16=copy_fp16 && !apply_ao;
    // A camera media pass with no AO can average and composite in one
    // pass, skipping both a full-frame scratch and ResolveSubresource.
    const bool plane_resolve=scene && pass.media_only && has_particles && !apply_ao &&
        m_msaa_samples>1 && m_backdrop_srv && m_scene_color_srv &&
        (m_ps_scene_resolve || SUCCEEDED(dev->CreatePixelShader(g_scene_resolve_dxbc,
            sizeof(g_scene_resolve_dxbc),nullptr,&m_ps_scene_resolve)));
    aul2box::ScratchSurface color{}, visibility{};
    if (apply_ao || (m_msaa_samples>1 && !direct_fp16 && !plane_resolve)) {
        if (!scratch_locked(color_lease,m_color_fallback,DXGI_FORMAT_R16G16B16A16_FLOAT,color) ||
            (apply_ao && !scratch_locked(ao_lease,m_ao_fallback,DXGI_FORMAT_R16_FLOAT,visibility))) {
            if (timer_started) m_gpu_timer.end(ctx);
            return false;
        }
    } else if (m_msaa_samples==1) {
        color.texture=m_msaa_color.Get();
        color.srv=m_scene_color_srv.Get();
    }
    if (m_msaa_samples>1 && !direct_fp16 && !apply_ao && !plane_resolve)
        ctx->ResolveSubresource(color.texture,0,m_msaa_color.Get(),0,DXGI_FORMAT_R16G16B16A16_FLOAT);
    if (!reuse_depth && m_msaa_samples>1) {

        CBResolve cbr{};
        cbr.params[0] = target_desc.Width;
        cbr.params[1] = target_desc.Height;
        cbr.params[2] = m_msaa_samples;
        if (!update_cb_locked(ctx,m_cb_resolve.Get(),&cbr,sizeof(cbr))) {
            if (timer_started) m_gpu_timer.end(ctx);
            return false;
        }

        ID3D11Buffer* cbs[1] = { m_cb_resolve.Get() };
        ID3D11ShaderResourceView* srvs[2] = { m_msaa_depth_lin_srv.Get(), m_msaa_normal_srv.Get() };
        ID3D11UnorderedAccessView* uavs[2] = { m_resolved_depth_uav.Get(), m_resolved_normal_uav.Get() };
        ctx->CSSetConstantBuffers(0, 1, cbs);
        ctx->CSSetShaderResources(0, 2, srvs);
        ctx->CSSetUnorderedAccessViews(0, 2, uavs, nullptr);
        ctx->CSSetShader(m_cs_msaa_resolve.Get(), nullptr, 0);
        ctx->Dispatch(div_up(target_desc.Width, 8u), div_up(target_desc.Height, 8u), 1u);
        guard->unbind_compute_io();
        ++total_draws;
    } else if (!reuse_depth) {
        ctx->CopyResource(m_resolved_depth.Get(), m_msaa_depth_lin.Get());
        ctx->CopyResource(m_resolved_normal.Get(), m_msaa_normal.Get());
    }

    // 13. Pass 4: XeGTAO (Ground-Truth Horizon-Based Ambient Occlusion) + Bilateral Multi-Bounce Apply
    if (apply_ao) {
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
        cbg.params[0] = clamp_f(ao, 0.0f, 2.0f);
        cbg.params[1] = clamp_f(radius, 0.05f, 4.0f);
        cbg.params[2] = scene ? 1.f : 0.f;
        cbg.params[3] = static_cast<float>(m_msaa_samples);
        if (!update_cb_locked(ctx,m_cb_xegtao.Get(),&cbg,sizeof(cbg))) {
            if (timer_started) m_gpu_timer.end(ctx);
            return false;
        }

        ID3D11Buffer* cbs[1] = { m_cb_xegtao.Get() };
        ctx->CSSetConstantBuffers(0, 1, cbs);

        // 13a. Horizon integration
        {
            ID3D11ShaderResourceView*  srvs[2] = { m_resolved_depth_srv.Get(), m_resolved_normal_srv.Get() };
            ID3D11UnorderedAccessView* uavs[1] = { visibility.uav };
            ctx->CSSetShaderResources(0, 2, srvs);
            ctx->CSSetUnorderedAccessViews(0, 1, uavs, nullptr);
            ctx->CSSetShader(m_cs_xegtao_main.Get(), nullptr, 0);
            ctx->Dispatch(div_up(target_desc.Width, 8u), div_up(target_desc.Height, 8u), 1u);
            guard->unbind_compute_io();
            ++total_draws;
        }

        // 13b. Depth/normal-aware 3x3 bilateral denoise + multi-bounce AO modulation
        {
            ID3D11ShaderResourceView* srvs[5] = { m_resolved_depth_srv.Get(), m_resolved_normal_srv.Get(),
                visibility.srv, m_msaa_samples==1 ? m_scene_color_srv.Get() : nullptr,
                m_msaa_samples>1 ? m_scene_color_srv.Get() : nullptr };
            ID3D11UnorderedAccessView* uavs[1] = { color.uav };
            ctx->CSSetShaderResources(0, 5, srvs);
            ctx->CSSetUnorderedAccessViews(0, 1, uavs, nullptr);
            ctx->CSSetShader(m_cs_xegtao_apply.Get(), nullptr, 0);
            ctx->Dispatch(div_up(target_desc.Width, 8u), div_up(target_desc.Height, 8u), 1u);
            guard->unbind_compute_io();
            ++total_draws;
        }
        ctx->CSSetShader(nullptr, nullptr, 0);
    }

    // 14. Present Resolved Linear FP16 HDR Output to AviUtl2 Target Texture
    if (copy_fp16) {
        if (direct_fp16 && m_msaa_samples>1)
            ctx->ResolveSubresource(target_tex,0,m_msaa_color.Get(),0,DXGI_FORMAT_R16G16B16A16_FLOAT);
        else
            ctx->CopyResource(target_tex,color.texture);
    } else if (target_desc.BindFlags & D3D11_BIND_RENDER_TARGET) {
        D3D11_RENDER_TARGET_VIEW_DESC rtvd{};
        rtvd.Format        = resolve_rtv_format(target_desc.Format);
        rtvd.ViewDimension = (target_desc.SampleDesc.Count > 1) ? D3D11_RTV_DIMENSION_TEXTURE2DMS : D3D11_RTV_DIMENSION_TEXTURE2D;
        ComPtr<ID3D11RenderTargetView> dst_rtv;
        if (FAILED(m_device->CreateRenderTargetView(target_tex, &rtvd, dst_rtv.GetAddressOf()))) {
            if (timer_started) m_gpu_timer.end(ctx);
            return false;
        }

        if (scene) {
            if (continue_color || batch) {
                if (last.direct_planes) {
                    const D3D11_RECT full{0,0,LONG(m_rt_width),LONG(m_rt_height)};
                    save_plane_background(ctx,m_backdrop.Get(),target_tex,
                        last.saved_region,full,full.right,full.bottom);
                }
            } else if (!(req.script_batch && req.media_blend)) ctx->CopyResource(m_backdrop.Get(),target_tex);
        }
        D3D11_VIEWPORT vp{ 0.0f, 0.0f, static_cast<float>(target_desc.Width), static_cast<float>(target_desc.Height), 0.0f, 1.0f };
        ctx->RSSetViewports(1, &vp);
        ctx->RSSetState(m_rs_cull_none.Get());
        ctx->OMSetDepthStencilState(m_ds_none.Get(), 0);
        const float bf[4] = { 0, 0, 0, 0 };

        ctx->IASetInputLayout(nullptr);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(m_vs_fullscreen.Get(), nullptr, 0);
        // Earlier particle layers are already in the framebuffer. Acquire only
        // from the same device, scene, render, source frame and reference pass.
        ComPtr<ID3D11ShaderResourceView> field_depth, field_color;
        bool overlay=false;
        if (scene && stamp.valid && !has_particles) {
            auto acquire=aul2box_bus::resolve_symbol<Aul2AcquireParticleFn>(
                aul2box_bus::kModParticleFX,"ParticleFX_AcquireForeground");
            Aul2ParticleForeground fg{};
            fg.struct_size=sizeof(fg);
            if (acquire && acquire(dev.Get(),&stamp,req.scene_layer,&fg)) {
                field_depth.Attach(fg.depth);
                field_color.Attach(fg.color);
                const float origin=-XMVectorGetZ(view.r[3]);
                const float plane=fg.auto_plane && origin>.001f ? origin : fg.plane;
                const float field_focal=fg.height*.5f/std::tan(.5f*fov_rad);
                const float ratio=fg.auto_units && fg.units_per_pixel>0 && field_focal>0
                    ? plane/(field_focal*fg.units_per_pixel) : 1.f;
                const float params[4]={ratio,plane-fg.plane*ratio-fg.bias,fg.softness,
                    fg.width==target_desc.Width && fg.height==target_desc.Height ? 1.f : 0.f};
                if (field_depth && field_color && std::isfinite(ratio) &&
                    (m_ps_particle_overlay || SUCCEEDED(dev->CreatePixelShader(g_particle_overlay_dxbc,
                        sizeof(g_particle_overlay_dxbc),nullptr,&m_ps_particle_overlay))) &&
                    update_cb_locked(ctx,m_cb_resolve.Get(),params,sizeof(params))) {
                    ctx->PSSetConstantBuffers(3,1,m_cb_resolve.GetAddressOf());
                    overlay=true;
                }
            }
        }
        // Media can switch from the bounded camera path to general OIT
        // mid-run. Keep that boundary pixel-exact and read the untouched
        // FP16 backdrop directly, without an extra full-frame copy.
        const bool plane_blit=plane_resolve || (scene && pass.media_only && !overlay && m_backdrop_srv &&
            (m_ps_scene_blit || SUCCEEDED(dev->CreatePixelShader(g_scene_blit_dxbc,
                sizeof(g_scene_blit_dxbc),nullptr,&m_ps_scene_blit))));
        if (scene && !plane_blit && (continue_color || batch)) ctx->CopyResource(target_tex,m_backdrop.Get());
        ctx->OMSetRenderTargets(1,dst_rtv.GetAddressOf(),nullptr);
        ctx->OMSetBlendState(scene && !plane_blit ? m_bs_premul_alpha.Get() : m_bs_opaque.Get(),bf,0xFFFFFFFFu);
        if (plane_blit) {
            ID3D11ShaderResourceView* srvs[]={plane_resolve ? m_scene_color_srv.Get() : color.srv,m_backdrop_srv.Get()};
            ctx->PSSetShader(plane_resolve ? m_ps_scene_resolve.Get() : m_ps_scene_blit.Get(),nullptr,0);
            ctx->PSSetShaderResources(0,2,srvs);
        } else {
            ctx->PSSetShader(overlay ? m_ps_particle_overlay.Get() : m_ps_blit.Get(), nullptr, 0);
            ID3D11ShaderResourceView* src_srv[] = { color.srv,
                m_resolved_depth_srv.Get(),field_depth.Get(),field_color.Get() };
            ID3D11SamplerState*       src_smp[1] = { m_samp_linear_clamp.Get() };
            ctx->PSSetShaderResources(0, overlay ? 4u : 1u, src_srv);
            ctx->PSSetSamplers(0, 1, src_smp);
        }
        ctx->Draw(3, 0);
        ++total_draws;
    } else {
        if (timer_started) m_gpu_timer.end(ctx);
        return false;
    }

    const double gpu_ms = timer_started ? m_gpu_timer.end(ctx) : particles ? 0.0 : m_gpu_timer.last_ms();

    // Submit local vertices. The host applies its own group, camera and editor transforms.
    if (host && model_const->geometry) {
        if (ground_model && ground_model->geometry && req.ground_plane) {
            const auto& floor = *ground_model->geometry;
            host->append(floor, floor.vertices, {}, req,
                         XMMatrixTranslation(req.tx, req.ty + req.ground_y, req.tz), true);
        }
        const auto& points = model_const->vb_dynamic ? model_const->morphed_scratch : model_const->geometry->vertices;
        host->append(*model_const->geometry, points, dq, req, norm_m * user_m, false);
    }

    // Retain only the contiguous run. A compositing layer or a new camera
    // ends it, so replay cannot erase a 2D layer between two model groups.
    if (!batch) {
        if (!continue_color) {
            m_pending={};
            if (scene && m_camera_lights.matches(stamp, target_tex, req.scene_camera)) {
                m_pending.lights = m_camera_lights.lights;
                m_pending.materials = m_camera_lights.materials;
            }
        }
        if (scene && stamp.valid && m_pending.complete) m_pending.layer=pass.high;
        if (scene && stamp.valid && m_pending.complete && !particles) {
            if (m_pending.models.size()>=128 || !model_const->geometry) {
                m_pending.complete=false;
            } else {
                auto& item=m_pending.models.emplace_back();
                item.request=req;
                item.object=priority.second;
                item.mesh=model_const->geometry;
                item.maps.reserve(model_const->textures.size());
                for (const auto& tex:model_const->textures) item.maps.emplace_back(tex.srv);
                if (ground_model && !use_shadow_catcher) item.floor=ground_model->geometry;
                XMStoreFloat4x4(&item.world,model_world);
                XMStoreFloat4x4(&item.floor_world,ground_world);
                if (use_skinning) item.palette=std::make_shared<DualQuatPalette>(dq);
                if (model_const->vb_dynamic) item.deformed=model_const->morphed_scratch;
            }
        }
    }

    publish(gpu_ms);

    return true;
}

void GpuRenderer::clear_cache() {
    clear_all_external_lights();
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
        release_shadow_map_locked();
    }
}

void GpuRenderer::enforce_vram_budget() {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    evict_gpu_models_to_budget_locked(0ULL);
    const uint64_t budget = active_vram_budget_bytes();
    auto total_used = [&]() noexcept -> uint64_t {
        return m_model_bytes + m_rt_bytes + m_ibl_bytes + m_trace.bytes + m_map_bytes + m_shadow_bytes + m_light_rt_bytes;
    };
    if (total_used() > budget && m_trace.bytes > 0) {
        m_trace = {};
    }
    if (total_used() > budget && m_ibl_bytes > 0) {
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
        const uint64_t before = m_model_bytes + m_rt_bytes + m_ibl_bytes + m_trace.bytes + m_map_bytes + m_shadow_bytes + m_light_rt_bytes;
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
            release_shadow_map_locked();
        } else {
            for (const auto& kv : m_file_models) {
                m_model_bytes -= (std::min)(m_model_bytes, kv.second->vram_bytes);
            }
            m_file_models.clear();
            m_vmd_cache.clear();
        }
        const uint64_t after = m_model_bytes + m_rt_bytes + m_ibl_bytes + m_trace.bytes + m_map_bytes + m_shadow_bytes + m_light_rt_bytes;
        freed = (before > after) ? (before - after) : 0;
    }
    return freed;
}

void GpuRenderer::shutdown() {
    clear_all_external_lights();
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
    if (!dev || !wanted || !wanted->valid || !out || out->struct_size < kAul2LightingV1Size) return nullptr;
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    if (dev != m_device.Get() || !m_scene_light.struct_size || !m_ibl_valid || !m_ibl_spec_srv ||
        !aul2box_bus::same_render(m_depth_stamp, wanted)) return nullptr;
    const uint32_t size = out->struct_size >= sizeof(*out) ? static_cast<uint32_t>(sizeof(*out)) :
        out->struct_size >= kAul2LightingViewSize ? kAul2LightingViewSize : kAul2LightingV1Size;
    std::memcpy(out, &m_scene_light, size);
    out->struct_size = size;
    if (size == sizeof(*out) && m_ibl_irrad_srv && m_brdf_lut_srv && m_brdf_lut_ready) {
        out->irradiance = m_ibl_irrad_srv.Get();
        out->brdf_lut = m_brdf_lut_srv.Get();
        out->irradiance->AddRef();
        out->brdf_lut->AddRef();
    }
    m_ibl_spec_srv->AddRef();
    return m_ibl_spec_srv.Get();
}

ID3D11ShaderResourceView* GpuRenderer::acquire_depth(
        ID3D11Device* dev, const Aul2RenderStamp* wanted, Aul2DepthInfo* out, uintptr_t camera) const {
    if (!out || out->struct_size < sizeof(*out) || !dev) return nullptr;
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    if (camera && (camera!=m_depth_camera || !wanted || !wanted->valid)) return nullptr;
    if (dev != m_device.Get() || !m_resolved_depth_srv || !aul2box_bus::same_render(m_depth_stamp, wanted)) return nullptr;
    if (!(m_last_aov_meta.flags & aul2box_bus::kAovFlagValid)) return nullptr;
    out->meta = m_last_aov_meta;
    out->encoding = 1;
    out->stamp = m_depth_stamp;
    auto* result = m_resolved_depth_srv.Get();
    result->AddRef();
    return result;
}

bool GpuRenderer::query_depth_camera(const Aul2RenderStamp& wanted, DepthCameraView& out) const noexcept {
    if (!wanted.valid) return false;
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    if (!m_resolved_depth_srv || !aul2box_bus::same_render(m_depth_stamp, &wanted)) return false;
    if (!(m_last_aov_meta.flags & aul2box_bus::kAovFlagValid)) return false;
    if (!(m_depth_view.focal_px > 0.f)) return false;
    out = m_depth_view;
    return true;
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
    if (out_meta->struct_size != 0u && out_meta->struct_size < sizeof(uint32_t)) {
        return false;
    }
    if (channel_id != aul2box_bus::kAovChannelDepth && channel_id != aul2box_bus::kAovChannelNormal) {
        return false;
    }
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    if (!m_device_ready || (m_last_aov_meta.flags & aul2box_bus::kAovFlagValid) == 0u) {
        return false;
    }
    if (channel_id == aul2box_bus::kAovChannelDepth && !m_resolved_depth_srv) return false;
    if (channel_id == aul2box_bus::kAovChannelNormal && !m_resolved_normal_srv) return false;
    const uint32_t dst_sz = (out_meta->struct_size >= sizeof(Aul2AovMeta))
        ? static_cast<uint32_t>(sizeof(Aul2AovMeta))
        : (out_meta->struct_size > 0 ? out_meta->struct_size : static_cast<uint32_t>(sizeof(Aul2AovMeta)));
    std::memcpy(out_meta, &m_last_aov_meta, dst_sz);
    out_meta->struct_size = dst_sz;
    return true;
}

bool GpuRenderer::render_light_3d(PIXEL_RGBA* dst, int w, int h, const Light3DParams& params) {
    if (!dst || w <= 0 || h <= 0 ||
        static_cast<uint32_t>(w) > kMaxCanvasDim ||
        static_cast<uint32_t>(h) > kMaxCanvasDim) {
        return false;
    }

    CBLight3D cb{};
    pack_light3d_cb(params, w, h, cb);

    {
        std::lock_guard<std::mutex> lk(m_gpu_mtx);
        if (m_device_ready && m_device && SUCCEEDED(m_device->GetDeviceRemovedReason())) {
            bool gpu_ok = true;
            if (!m_ps_volumetric_light) {
                gpu_ok = SUCCEEDED(m_device->CreatePixelShader(
                    g_volumetric_light_ps_dxbc, sizeof(g_volumetric_light_ps_dxbc),
                    nullptr, m_ps_volumetric_light.GetAddressOf()));
            }
            if (gpu_ok && !m_cb_volumetric_light) {
                gpu_ok = create_dynamic_cb(m_device.Get(), sizeof(CBLight3D), m_cb_volumetric_light);
            }
            const uint32_t uw = static_cast<uint32_t>(w);
            const uint32_t uh = static_cast<uint32_t>(h);
            if (gpu_ok && (!m_light_rt || !m_light_rtv || !m_light_staging ||
                           m_light_rt_w != uw || m_light_rt_h != uh)) {
                m_light_rtv.Reset();
                m_light_rt.Reset();
                m_light_staging.Reset();
                m_light_rt_w = 0;
                m_light_rt_h = 0;
                m_light_rt_bytes = 0;

                D3D11_TEXTURE2D_DESC td{};
                td.Width            = uw;
                td.Height           = uh;
                td.MipLevels        = 1;
                td.ArraySize        = 1;
                td.Format           = DXGI_FORMAT_R8G8B8A8_UNORM;
                td.SampleDesc.Count = 1;
                td.Usage            = D3D11_USAGE_DEFAULT;
                td.BindFlags        = D3D11_BIND_RENDER_TARGET;

                D3D11_TEXTURE2D_DESC sd = td;
                sd.Usage          = D3D11_USAGE_STAGING;
                sd.BindFlags      = 0;
                sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;

                if (SUCCEEDED(m_device->CreateTexture2D(&td, nullptr, m_light_rt.GetAddressOf())) &&
                    SUCCEEDED(m_device->CreateRenderTargetView(m_light_rt.Get(), nullptr, m_light_rtv.GetAddressOf())) &&
                    SUCCEEDED(m_device->CreateTexture2D(&sd, nullptr, m_light_staging.GetAddressOf()))) {
                    m_light_rt_w     = uw;
                    m_light_rt_h     = uh;
                    m_light_rt_bytes = static_cast<uint64_t>(uw) * static_cast<uint64_t>(uh) * 8ULL;
                } else {
                    m_light_rtv.Reset();
                    m_light_rt.Reset();
                    m_light_staging.Reset();
                    gpu_ok = false;
                }
            }

            if (gpu_ok && m_vs_fullscreen && m_ds_none && m_bs_opaque && m_rs_cull_none) {
                ComPtr<ID3D11DeviceContext> ctx;
                m_device->GetImmediateContext(ctx.GetAddressOf());
                if (ctx) {
                    D3D11StateGuard guard(ctx.Get());
                    guard.unbind_hazards();

                    if (update_cb_locked(ctx.Get(), m_cb_volumetric_light.Get(), &cb, sizeof(cb))) {
                        const D3D11_VIEWPORT vp{ 0.0f, 0.0f, static_cast<float>(uw), static_cast<float>(uh), 0.0f, 1.0f };
                        const float bf[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
                        ID3D11RenderTargetView* rtv = m_light_rtv.Get();
                        ID3D11Buffer* cbs[1] = { m_cb_volumetric_light.Get() };

                        ctx->RSSetViewports(1, &vp);
                        ctx->RSSetState(m_rs_cull_none.Get());
                        ctx->OMSetRenderTargets(1, &rtv, nullptr);
                        ctx->OMSetDepthStencilState(m_ds_none.Get(), 0);
                        ctx->OMSetBlendState(m_bs_opaque.Get(), bf, 0xFFFFFFFFu);
                        ctx->IASetInputLayout(nullptr);
                        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                        ctx->VSSetShader(m_vs_fullscreen.Get(), nullptr, 0);
                        ctx->PSSetShader(m_ps_volumetric_light.Get(), nullptr, 0);
                        ctx->PSSetConstantBuffers(0, 1, cbs);
                        ctx->Draw(3, 0);

                        ID3D11RenderTargetView* null_rtv = nullptr;
                        ctx->OMSetRenderTargets(1, &null_rtv, nullptr);
                        ctx->CopyResource(m_light_staging.Get(), m_light_rt.Get());

                        D3D11_MAPPED_SUBRESOURCE map{};
                        if (SUCCEEDED(ctx->Map(m_light_staging.Get(), 0, D3D11_MAP_READ, 0, &map))) {
                            const auto* src_base = static_cast<const uint8_t*>(map.pData);
                            const size_t row_bytes = static_cast<size_t>(uw) * sizeof(PIXEL_RGBA);
                            for (uint32_t y = 0; y < uh; ++y) {
                                std::memcpy(
                                    reinterpret_cast<uint8_t*>(dst) + static_cast<size_t>(y) * row_bytes,
                                    src_base + static_cast<size_t>(y) * map.RowPitch,
                                    row_bytes);
                            }
                            ctx->Unmap(m_light_staging.Get(), 0);
                            return true;
                        }
                    }
                }
            }
        }
    }

    render_light_3d_cpu(dst, w, h, cb);
    return true;
}

uint64_t GpuRenderer::vram_used_bytes() const noexcept {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    return m_model_bytes + m_rt_bytes + m_ibl_bytes + m_trace.bytes + m_map_bytes + m_shadow_bytes + m_light_rt_bytes;
}

int GpuRenderer::cached_model_count() const noexcept {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    return static_cast<int>(m_proc_models.size() + m_file_models.size());
}

int GpuRenderer::msaa_sample_count() const noexcept {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    const uint32_t wanted = requested_msaa_samples();
    if (m_device_ready && m_device) {
        return static_cast<int>(resolve_supported_msaa_locked(m_device.Get(), wanted));
    }
    return static_cast<int>(wanted);
}

uint32_t GpuRenderer::shadow_map_size() const noexcept {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    const uint32_t wanted = active_shadow_map_size();
    return (m_shadow_size > 0u && m_shadow_size == wanted) ? m_shadow_size : wanted;
}

} // namespace mesh3d
