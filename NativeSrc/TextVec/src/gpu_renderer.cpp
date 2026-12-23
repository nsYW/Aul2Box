#include "gpu_renderer.hpp"
#include "d3d11_state_guard.hpp"
#include "vector_tess.hpp"

#include <unordered_set>

#include "../shaders/generated/vec_tri_vs_dxbc.hpp"
#include "../shaders/generated/vec_tri_ps_dxbc.hpp"
#include "../shaders/generated/mtsdf_gen_dxbc.hpp"
#include "../shaders/generated/mtsdf_correct_dxbc.hpp"
#include "../shaders/generated/mtsdf_render_vs_dxbc.hpp"
#include "../shaders/generated/mtsdf_render_ps_dxbc.hpp"
#include "../shaders/generated/fullscreen_vs_dxbc.hpp"
#include "../shaders/generated/blit_ps_dxbc.hpp"

namespace textvec {

using Microsoft::WRL::ComPtr;

namespace {

struct CBVectorDraw {
    float canvas_params[4];
    float paint_params[4];
    float grad_geom[4];
    float grad_extra[4];
    float solid_color[4];
    float stop_colors[8][4];
    float stop_offsets[2][4];
};
static_assert(sizeof(CBVectorDraw) == 240 && (sizeof(CBVectorDraw) % 16) == 0);

struct CBMtsdfGen {
    float    glyph_bounds[4];
    float    mtsdf_params[4];
    uint32_t tile_info[4];
};
static_assert(sizeof(CBMtsdfGen) == 48 && (sizeof(CBMtsdfGen) % 16) == 0);

struct CBMtsdfCorrect {
    uint32_t atlas_dst[4];
    float    corr_cfg[4];
};
static_assert(sizeof(CBMtsdfCorrect) == 32 && (sizeof(CBMtsdfCorrect) % 16) == 0);

struct CBMtsdfDraw {
    float screen_info[4];
    float fill_color[4];
    float outline_color1[4];
    float outline_color2[4];
    float glow_color[4];
    float shadow_color[4];
    float style_params[4];
    float pass_params[4];
};
static_assert(sizeof(CBMtsdfDraw) == 128 && (sizeof(CBMtsdfDraw) % 16) == 0);

DXGI_FORMAT resolve_typed_rtv_format(DXGI_FORMAT fmt) noexcept {
    switch (fmt) {
        case DXGI_FORMAT_R16G16B16A16_TYPELESS: return DXGI_FORMAT_R16G16B16A16_FLOAT;
        case DXGI_FORMAT_R32G32B32A32_TYPELESS: return DXGI_FORMAT_R32G32B32A32_FLOAT;
        case DXGI_FORMAT_R8G8B8A8_TYPELESS:     return DXGI_FORMAT_R8G8B8A8_UNORM;
        case DXGI_FORMAT_B8G8R8A8_TYPELESS:     return DXGI_FORMAT_B8G8R8A8_UNORM;
        case DXGI_FORMAT_R10G10B10A2_TYPELESS:  return DXGI_FORMAT_R10G10B10A2_UNORM;
        default:                                return fmt;
    }
}

bool create_dynamic_cb(ID3D11Device* dev, UINT bytes, ComPtr<ID3D11Buffer>& out) {
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth      = bytes;
    bd.Usage          = D3D11_USAGE_DYNAMIC;
    bd.BindFlags      = D3D11_BIND_CONSTANT_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    return SUCCEEDED(dev->CreateBuffer(&bd, nullptr, out.ReleaseAndGetAddressOf()));
}

}

bool VectorGpuRenderer::load_or_get_svg_cpu(const std::wstring& path, VectorScene& out_scene) {
    out_scene = VectorScene{};
    if (path.empty()) return false;
    FileStamp st{};
    if (!stat_file_w(path, st)) return false;
    std::wstring key = canonical_path_key_w(path);

    {
        std::lock_guard<std::mutex> lk(m_cpu_mtx);
        auto it = m_svg_cache.find(key);
        if (it != m_svg_cache.end() && it->second.stamp == st && it->second.scene.valid) {
            it->second.tick = ++m_cpu_tick;
            out_scene = it->second.scene;
            return true;
        }
    }

    VectorScene parsed;
    if (!load_svg_file(path, parsed) || !parsed.valid) return false;

    {
        std::lock_guard<std::mutex> lk(m_cpu_mtx);
        while (m_svg_cache.size() >= 32) {
            auto oldest = m_svg_cache.begin();
            for (auto it = m_svg_cache.begin(); it != m_svg_cache.end(); ++it) {
                if (it->second.tick < oldest->second.tick) oldest = it;
            }
            m_svg_cache.erase(oldest);
        }
        m_svg_cache[key] = CachedSvg{ st, ++m_cpu_tick, parsed };
    }
    out_scene = std::move(parsed);
    return true;
}

std::shared_ptr<LottieDocument> VectorGpuRenderer::load_or_get_lottie_cpu(const std::wstring& path) {
    if (path.empty()) return nullptr;
    FileStamp st{};
    if (!stat_file_w(path, st)) return nullptr;
    std::wstring key = canonical_path_key_w(path);

    {
        std::lock_guard<std::mutex> lk(m_cpu_mtx);
        auto it = m_lottie_cache.find(key);
        if (it != m_lottie_cache.end() && it->second.stamp == st && it->second.doc) {
            it->second.tick = ++m_cpu_tick;
            return it->second.doc;
        }
    }

    auto doc = load_lottie_file(path);
    if (!doc) return nullptr;

    {
        std::lock_guard<std::mutex> lk(m_cpu_mtx);
        while (m_lottie_cache.size() >= 32) {
            auto oldest = m_lottie_cache.begin();
            for (auto it = m_lottie_cache.begin(); it != m_lottie_cache.end(); ++it) {
                if (it->second.tick < oldest->second.tick) oldest = it;
            }
            m_lottie_cache.erase(oldest);
        }
        m_lottie_cache[key] = CachedLottie{ st, ++m_cpu_tick, doc };
    }
    return doc;
}

FileInfoSummary VectorGpuRenderer::get_file_info_cpu(const std::wstring& path) {
    FileInfoSummary info{};
    if (path.empty()) return info;
    std::wstring ext = get_lower_ext_w(path);

    if (ext == L".json" || ext == L".lottie") {
        auto doc = load_or_get_lottie_cpu(path);
        if (doc) return summarize_lottie(*doc);
    }

    if (ext == L".svg" || ext.empty()) {
        VectorScene sc;
        if (load_or_get_svg_cpu(path, sc) && sc.valid) {
            info.valid  = 1;
            info.format = 1;
            info.width  = static_cast<int>(std::llround(sc.view_w));
            info.height = static_cast<int>(std::llround(sc.view_h));
            info.fps    = 0;
            info.duration_ms = 0;
            info.shapes = static_cast<int>(sc.shapes.size());
            info.layers = sc.layer_count;
            return info;
        }
    }

    auto doc = load_or_get_lottie_cpu(path);
    if (doc) return summarize_lottie(*doc);
    VectorScene sc;
    if (load_or_get_svg_cpu(path, sc) && sc.valid) {
        info.valid  = 1;
        info.format = 1;
        info.width  = static_cast<int>(std::llround(sc.view_w));
        info.height = static_cast<int>(std::llround(sc.view_h));
        info.shapes = static_cast<int>(sc.shapes.size());
        info.layers = sc.layer_count;
    }
    return info;
}

bool VectorGpuRenderer::update_cb(ID3D11DeviceContext* ctx, ID3D11Buffer* cb, const void* data, size_t bytes) {
    if (!ctx || !cb || !data || bytes == 0) return false;
    D3D11_MAPPED_SUBRESOURCE map{};
    if (FAILED(ctx->Map(cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &map))) return false;
    std::memcpy(map.pData, data, bytes);
    ctx->Unmap(cb, 0);
    return true;
}

bool VectorGpuRenderer::ensure_device_locked(ID3D11Device* dev) {
    if (!dev) return false;
    if (FAILED(dev->GetDeviceRemovedReason())) {
        log_warn(L"TextVec detected D3D11 device removal; releasing GPU resources");
        release_device_resources_locked();
        return false;
    }
    if (m_device_ready && m_device.Get() == dev) {
        return true;
    }

    release_device_resources_locked();
    m_device = dev;

    auto fail = [&]() -> bool {
        release_device_resources_locked();
        return false;
    };

    if (FAILED(dev->CreateVertexShader(g_vec_tri_vs_dxbc,      sizeof(g_vec_tri_vs_dxbc),      nullptr, m_vs_vec.GetAddressOf()))) return fail();
    if (FAILED(dev->CreatePixelShader(g_vec_tri_ps_dxbc,       sizeof(g_vec_tri_ps_dxbc),      nullptr, m_ps_vec.GetAddressOf()))) return fail();
    if (FAILED(dev->CreateComputeShader(g_mtsdf_gen_cs_dxbc,   sizeof(g_mtsdf_gen_cs_dxbc),    nullptr, m_cs_mtsdf_gen.GetAddressOf()))) return fail();
    if (FAILED(dev->CreateComputeShader(g_mtsdf_correct_cs_dxbc, sizeof(g_mtsdf_correct_cs_dxbc), nullptr, m_cs_mtsdf_correct.GetAddressOf()))) return fail();
    if (FAILED(dev->CreateVertexShader(g_mtsdf_render_vs_dxbc, sizeof(g_mtsdf_render_vs_dxbc), nullptr, m_vs_mtsdf_render.GetAddressOf()))) return fail();
    if (FAILED(dev->CreatePixelShader(g_mtsdf_render_ps_dxbc,  sizeof(g_mtsdf_render_ps_dxbc), nullptr, m_ps_mtsdf_render.GetAddressOf()))) return fail();
    if (FAILED(dev->CreateVertexShader(g_fullscreen_vs_dxbc,   sizeof(g_fullscreen_vs_dxbc),   nullptr, m_vs_fullscreen.GetAddressOf()))) return fail();
    if (FAILED(dev->CreatePixelShader(g_blit_ps_dxbc,          sizeof(g_blit_ps_dxbc),         nullptr, m_ps_blit.GetAddressOf()))) return fail();

    {
        const D3D11_INPUT_ELEMENT_DESC vec_il[] = {
            { "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT,       0,  0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,       0,  8, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        };
        if (FAILED(dev->CreateInputLayout(vec_il, 3, g_vec_tri_vs_dxbc, sizeof(g_vec_tri_vs_dxbc), m_il_vec.GetAddressOf()))) return fail();

        const D3D11_INPUT_ELEMENT_DESC glyph_il[] = {
            { "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT,       0,  0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,       0,  8, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 1, DXGI_FORMAT_R32G32_FLOAT,       0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 2, DXGI_FORMAT_R32_FLOAT,          0, 40, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        };
        if (FAILED(dev->CreateInputLayout(glyph_il, 5, g_mtsdf_render_vs_dxbc, sizeof(g_mtsdf_render_vs_dxbc), m_il_glyph.GetAddressOf()))) return fail();
    }

    if (!create_dynamic_cb(dev, sizeof(CBVectorDraw),   m_cb_vec))           return fail();
    if (!create_dynamic_cb(dev, sizeof(CBMtsdfGen),     m_cb_mtsdf_gen))     return fail();
    if (!create_dynamic_cb(dev, sizeof(CBMtsdfCorrect), m_cb_mtsdf_correct)) return fail();
    if (!create_dynamic_cb(dev, sizeof(CBMtsdfDraw),    m_cb_mtsdf_draw))    return fail();

    {
        D3D11_RASTERIZER_DESC rd{};
        rd.FillMode              = D3D11_FILL_SOLID;
        rd.CullMode              = D3D11_CULL_NONE;
        rd.FrontCounterClockwise = FALSE;
        rd.DepthClipEnable       = TRUE;
        rd.MultisampleEnable     = TRUE;
        rd.AntialiasedLineEnable = TRUE;
        if (FAILED(dev->CreateRasterizerState(&rd, m_rs_msaa.GetAddressOf()))) return fail();
    }
    {
        D3D11_DEPTH_STENCIL_DESC ds{};
        ds.DepthEnable    = FALSE;
        ds.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
        if (FAILED(dev->CreateDepthStencilState(&ds, m_ds_none.GetAddressOf()))) return fail();
    }
    {
        D3D11_BLEND_DESC bd{};
        bd.RenderTarget[0].BlendEnable           = TRUE;
        bd.RenderTarget[0].SrcBlend              = D3D11_BLEND_ONE;
        bd.RenderTarget[0].DestBlend             = D3D11_BLEND_INV_SRC_ALPHA;
        bd.RenderTarget[0].BlendOp               = D3D11_BLEND_OP_ADD;
        bd.RenderTarget[0].SrcBlendAlpha         = D3D11_BLEND_ONE;
        bd.RenderTarget[0].DestBlendAlpha        = D3D11_BLEND_INV_SRC_ALPHA;
        bd.RenderTarget[0].BlendOpAlpha          = D3D11_BLEND_OP_ADD;
        bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        if (FAILED(dev->CreateBlendState(&bd, m_bs_premul.GetAddressOf()))) return fail();

        bd.RenderTarget[0].BlendEnable = FALSE;
        if (FAILED(dev->CreateBlendState(&bd, m_bs_opaque.GetAddressOf()))) return fail();
    }
    {
        D3D11_SAMPLER_DESC sd{};
        sd.Filter         = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
        sd.AddressU       = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.AddressV       = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.AddressW       = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
        sd.MinLOD         = 0.0f;
        sd.MaxLOD         = D3D11_FLOAT32_MAX;
        if (FAILED(dev->CreateSamplerState(&sd, m_samp_linear_clamp.GetAddressOf()))) return fail();
    }

    m_msaa_samples = 1;
    for (UINT cand : { 4u, 2u }) {
        UINT q = 0;
        if (SUCCEEDED(dev->CheckMultisampleQualityLevels(DXGI_FORMAT_R16G16B16A16_FLOAT, cand, &q)) && q > 0) {
            m_msaa_samples = cand;
            break;
        }
    }

    m_device_ready = true;
    return true;
}

bool VectorGpuRenderer::ensure_render_targets_locked(uint32_t width, uint32_t height) {
    if (width == 0 || height == 0 || width > kMaxCanvasDim || height > kMaxCanvasDim) return false;
    if (m_rt_width == width && m_rt_height == height && m_msaa_color_rtv) {
        return true;
    }
    release_rt_resources_locked();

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

    m_rt_width  = width;
    m_rt_height = height;
    m_rt_bytes  = static_cast<uint64_t>(width) * static_cast<uint64_t>(height) * static_cast<uint64_t>(m_msaa_samples) * 8ULL;
    return true;
}

bool VectorGpuRenderer::ensure_mtsdf_atlas_locked() {
    if (m_mtsdf_atlas && m_mtsdf_atlas_uav && m_mtsdf_atlas_srv && m_mtsdf_raw_uav && m_mtsdf_raw_srv) {
        return true;
    }
    {
        D3D11_TEXTURE2D_DESC td{};
        td.Width            = kMtsdfTileSize;
        td.Height           = kMtsdfTileSize;
        td.MipLevels        = 1;
        td.ArraySize        = 1;
        td.Format           = DXGI_FORMAT_R16G16B16A16_FLOAT;
        td.SampleDesc.Count = 1;
        td.Usage            = D3D11_USAGE_DEFAULT;
        td.BindFlags        = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(m_device->CreateTexture2D(&td, nullptr, m_mtsdf_raw_tile.ReleaseAndGetAddressOf()))) return false;
        if (FAILED(m_device->CreateUnorderedAccessView(m_mtsdf_raw_tile.Get(), nullptr, m_mtsdf_raw_uav.ReleaseAndGetAddressOf()))) return false;
        if (FAILED(m_device->CreateShaderResourceView(m_mtsdf_raw_tile.Get(), nullptr, m_mtsdf_raw_srv.ReleaseAndGetAddressOf()))) return false;
    }
    // 2. 1024x1024 Persistent MTSDF Atlas
    {
        D3D11_TEXTURE2D_DESC td{};
        td.Width            = kMtsdfAtlasSize;
        td.Height           = kMtsdfAtlasSize;
        td.MipLevels        = 1;
        td.ArraySize        = 1;
        td.Format           = DXGI_FORMAT_R16G16B16A16_FLOAT;
        td.SampleDesc.Count = 1;
        td.Usage            = D3D11_USAGE_DEFAULT;
        td.BindFlags        = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(m_device->CreateTexture2D(&td, nullptr, m_mtsdf_atlas.ReleaseAndGetAddressOf()))) return false;
        if (FAILED(m_device->CreateUnorderedAccessView(m_mtsdf_atlas.Get(), nullptr, m_mtsdf_atlas_uav.ReleaseAndGetAddressOf()))) return false;
        if (FAILED(m_device->CreateShaderResourceView(m_mtsdf_atlas.Get(), nullptr, m_mtsdf_atlas_srv.ReleaseAndGetAddressOf()))) return false;
    }
    m_atlas_bytes = static_cast<uint64_t>(kMtsdfAtlasSize) * kMtsdfAtlasSize * 8ULL +
                    static_cast<uint64_t>(kMtsdfTileSize) * kMtsdfTileSize * 8ULL;
    m_atlas_map.clear();
    m_slot_owner.fill(0);
    return true;
}

bool VectorGpuRenderer::ensure_dynamic_vb_ib_locked(size_t vb_bytes, size_t ib_bytes) {
    if (vb_bytes > m_vec_vb_cap) {
        size_t cap = (std::max)(vb_bytes, (std::max)(m_vec_vb_cap * 2, static_cast<size_t>(65536)));
        if (cap > 128ULL * 1024ULL * 1024ULL) return false;
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth      = static_cast<UINT>(cap);
        bd.Usage          = D3D11_USAGE_DYNAMIC;
        bd.BindFlags      = D3D11_BIND_VERTEX_BUFFER;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if (FAILED(m_device->CreateBuffer(&bd, nullptr, m_vec_vb.ReleaseAndGetAddressOf()))) return false;
        m_vec_vb_cap = cap;
    }
    if (ib_bytes > m_vec_ib_cap) {
        size_t cap = (std::max)(ib_bytes, (std::max)(m_vec_ib_cap * 2, static_cast<size_t>(65536)));
        if (cap > 128ULL * 1024ULL * 1024ULL) return false;
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth      = static_cast<UINT>(cap);
        bd.Usage          = D3D11_USAGE_DYNAMIC;
        bd.BindFlags      = D3D11_BIND_INDEX_BUFFER;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if (FAILED(m_device->CreateBuffer(&bd, nullptr, m_vec_ib.ReleaseAndGetAddressOf()))) return false;
        m_vec_ib_cap = cap;
    }
    return true;
}

bool VectorGpuRenderer::ensure_glyph_vb_locked(size_t vb_bytes) {
    if (vb_bytes > m_glyph_vb_cap) {
        size_t cap = (std::max)(vb_bytes, (std::max)(m_glyph_vb_cap * 2, static_cast<size_t>(32768)));
        if (cap > 32ULL * 1024ULL * 1024ULL) return false;
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth      = static_cast<UINT>(cap);
        bd.Usage          = D3D11_USAGE_DYNAMIC;
        bd.BindFlags      = D3D11_BIND_VERTEX_BUFFER;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if (FAILED(m_device->CreateBuffer(&bd, nullptr, m_glyph_vb.ReleaseAndGetAddressOf()))) return false;
        m_glyph_vb_cap = cap;
    }
    return true;
}

bool VectorGpuRenderer::ensure_seg_buf_locked(size_t seg_count) {
    if (seg_count == 0) return true;
    if (seg_count <= m_seg_cap && m_seg_buf && m_seg_srv) return true;
    size_t cap = (std::max)(seg_count, (std::max)(m_seg_cap * 2, static_cast<size_t>(512)));
    if (cap > 65536) return false;

    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth           = static_cast<UINT>(cap * sizeof(MtsdfSegmentGPU));
    bd.Usage               = D3D11_USAGE_DYNAMIC;
    bd.BindFlags           = D3D11_BIND_SHADER_RESOURCE;
    bd.CPUAccessFlags      = D3D11_CPU_ACCESS_WRITE;
    bd.MiscFlags           = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    bd.StructureByteStride = sizeof(MtsdfSegmentGPU);
    if (FAILED(m_device->CreateBuffer(&bd, nullptr, m_seg_buf.ReleaseAndGetAddressOf()))) return false;

    D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
    sd.Format              = DXGI_FORMAT_UNKNOWN;
    sd.ViewDimension       = D3D11_SRV_DIMENSION_BUFFER;
    sd.Buffer.FirstElement = 0;
    sd.Buffer.NumElements  = static_cast<UINT>(cap);
    if (FAILED(m_device->CreateShaderResourceView(m_seg_buf.Get(), &sd, m_seg_srv.ReleaseAndGetAddressOf()))) return false;

    m_seg_cap = cap;
    return true;
}

void VectorGpuRenderer::release_rt_resources_locked() {
    m_msaa_color_rtv.Reset();
    m_msaa_color.Reset();
    m_resolved_color_srv.Reset();
    m_resolved_color.Reset();
    m_rt_width  = 0;
    m_rt_height = 0;
    m_rt_bytes  = 0;
}

void VectorGpuRenderer::release_device_resources_locked() {
    // CRITICAL: NEVER touch ID3D11DeviceContext (or call ClearState/Flush) here!
    // UninitializePlugin() runs on the UI thread while other plugins/host own the ImmediateContext.
    m_device_ready = false;

    release_rt_resources_locked();

    m_atlas_map.clear();
    m_slot_owner.fill(0);
    m_atlas_bytes = 0;
    m_seg_srv.Reset();
    m_seg_buf.Reset();
    m_seg_cap = 0;
    m_mtsdf_atlas_srv.Reset();
    m_mtsdf_atlas_uav.Reset();
    m_mtsdf_atlas.Reset();
    m_mtsdf_raw_srv.Reset();
    m_mtsdf_raw_uav.Reset();
    m_mtsdf_raw_tile.Reset();

    m_glyph_vb.Reset();
    m_glyph_vb_cap = 0;
    m_vec_ib.Reset();
    m_vec_vb.Reset();
    m_vec_vb_cap = 0;
    m_vec_ib_cap = 0;

    m_samp_linear_clamp.Reset();
    m_bs_opaque.Reset();
    m_bs_premul.Reset();
    m_ds_none.Reset();
    m_rs_msaa.Reset();

    m_cb_mtsdf_draw.Reset();
    m_cb_mtsdf_correct.Reset();
    m_cb_mtsdf_gen.Reset();
    m_cb_vec.Reset();

    m_il_glyph.Reset();
    m_il_vec.Reset();

    m_ps_blit.Reset();
    m_vs_fullscreen.Reset();
    m_ps_mtsdf_render.Reset();
    m_vs_mtsdf_render.Reset();
    m_cs_mtsdf_correct.Reset();
    m_cs_mtsdf_gen.Reset();
    m_ps_vec.Reset();
    m_vs_vec.Reset();

    m_device.Reset();
}

bool VectorGpuRenderer::render_vector_mesh_locked(
    ID3D11DeviceContext*     ctx,
    uint32_t                 width,
    uint32_t                 height,
    const TessellatedMesh2D& mesh)
{
    const float clear_rgba[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    ctx->ClearRenderTargetView(m_msaa_color_rtv.Get(), clear_rgba);

    if (mesh.vertices.empty() || mesh.indices.empty() || mesh.batches.empty()) {
        return true;
    }

    const size_t vb_bytes = mesh.vertices.size() * sizeof(VecVertexGPU);
    const size_t ib_bytes = mesh.indices.size()  * sizeof(uint32_t);
    if (!ensure_dynamic_vb_ib_locked(vb_bytes, ib_bytes)) return false;

    {
        D3D11_MAPPED_SUBRESOURCE mv{};
        if (FAILED(ctx->Map(m_vec_vb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mv))) return false;
        std::memcpy(mv.pData, mesh.vertices.data(), vb_bytes);
        ctx->Unmap(m_vec_vb.Get(), 0);

        D3D11_MAPPED_SUBRESOURCE mi{};
        if (FAILED(ctx->Map(m_vec_ib.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mi))) return false;
        std::memcpy(mi.pData, mesh.indices.data(), ib_bytes);
        ctx->Unmap(m_vec_ib.Get(), 0);
    }

    ID3D11RenderTargetView* rtv = m_msaa_color_rtv.Get();
    ctx->OMSetRenderTargets(1, &rtv, nullptr);
    D3D11_VIEWPORT vp{ 0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f, 1.0f };
    ctx->RSSetViewports(1, &vp);
    ctx->RSSetState(m_rs_msaa.Get());
    ctx->OMSetDepthStencilState(m_ds_none.Get(), 0);
    const float bf[4] = { 0, 0, 0, 0 };
    ctx->OMSetBlendState(m_bs_premul.Get(), bf, 0xFFFFFFFFu);

    ctx->IASetInputLayout(m_il_vec.Get());
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    UINT stride = sizeof(VecVertexGPU);
    UINT offset = 0;
    ID3D11Buffer* vb = m_vec_vb.Get();
    ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
    ctx->IASetIndexBuffer(m_vec_ib.Get(), DXGI_FORMAT_R32_UINT, 0);

    ctx->VSSetShader(m_vs_vec.Get(), nullptr, 0);
    ctx->PSSetShader(m_ps_vec.Get(), nullptr, 0);
    ID3D11Buffer* cb = m_cb_vec.Get();
    ctx->VSSetConstantBuffers(0, 1, &cb);
    ctx->PSSetConstantBuffers(0, 1, &cb);

    for (const auto& batch : mesh.batches) {
        if (batch.index_count < 3) continue;

        CBVectorDraw cbd{};
        cbd.canvas_params[0] = 1.0f / static_cast<float>(width);
        cbd.canvas_params[1] = 1.0f / static_cast<float>(height);
        cbd.canvas_params[2] = clamp_f(batch.hdr_boost, 0.0f, 32.0f);
        cbd.canvas_params[3] = clamp_f(batch.opacity, 0.0f, 1.0f);

        if (batch.paint.kind == PaintKind::LinearGradient && !batch.paint.stops.empty()) {
            cbd.paint_params[0] = 1.0f;
            cbd.paint_params[1] = static_cast<float>((std::min)(batch.paint.stops.size(), static_cast<size_t>(8)));
            cbd.paint_params[2] = static_cast<float>(batch.paint.spread_mode);
            cbd.grad_geom[0]    = batch.paint.x0;
            cbd.grad_geom[1]    = batch.paint.y0;
            cbd.grad_geom[2]    = batch.paint.x1;
            cbd.grad_geom[3]    = batch.paint.y1;
        } else if (batch.paint.kind == PaintKind::RadialGradient && !batch.paint.stops.empty()) {
            cbd.paint_params[0] = 2.0f;
            cbd.paint_params[1] = static_cast<float>((std::min)(batch.paint.stops.size(), static_cast<size_t>(8)));
            cbd.paint_params[2] = static_cast<float>(batch.paint.spread_mode);
            cbd.grad_geom[0]    = batch.paint.x0;
            cbd.grad_geom[1]    = batch.paint.y0;
            cbd.grad_geom[2]    = batch.paint.x1;
            cbd.grad_geom[3]    = batch.paint.y1;
            cbd.grad_extra[0]   = (std::max)(batch.paint.radius, 1e-4f);
        } else {
            cbd.paint_params[0] = 0.0f;
            cbd.solid_color[0]  = batch.paint.solid.r;
            cbd.solid_color[1]  = batch.paint.solid.g;
            cbd.solid_color[2]  = batch.paint.solid.b;
            cbd.solid_color[3]  = batch.paint.solid.a;
        }

        const size_t nstops = (std::min)(batch.paint.stops.size(), static_cast<size_t>(8));
        for (size_t i = 0; i < nstops; ++i) {
            const auto& st = batch.paint.stops[i];
            cbd.stop_colors[i][0] = st.color.r;
            cbd.stop_colors[i][1] = st.color.g;
            cbd.stop_colors[i][2] = st.color.b;
            cbd.stop_colors[i][3] = st.color.a;
            cbd.stop_offsets[i >> 2][i & 3] = st.offset;
        }

        if (!update_cb(ctx, m_cb_vec.Get(), &cbd, sizeof(cbd))) continue;
        ctx->DrawIndexed(batch.index_count, batch.index_offset, 0);
    }

    return true;
}

bool VectorGpuRenderer::bake_mtsdf_glyph_locked(
    ID3D11DeviceContext*           ctx,
    D3D11StateGuard&               guard,
    const MtsdfGlyphGeometry&      geom,
    std::array<bool, kAtlasSlots>& pinned,
    AtlasSlot&                     out_slot)
{
    auto it = m_atlas_map.find(geom.key);
    if (it != m_atlas_map.end()) {
        it->second.last_tick = ++m_atlas_tick;
        if (it->second.slot_idx < kAtlasSlots) {
            pinned[it->second.slot_idx] = true;
        }
        out_slot = it->second;
        return true;
    }

    if (geom.segments.empty()) return false;
    if (!ensure_seg_buf_locked(geom.segments.size())) return false;

    uint32_t slot_idx = 0;
    bool found_free = false;
    for (uint32_t i = 0; i < kAtlasSlots; ++i) {
        if (m_slot_owner[i] == 0 && !pinned[i]) {
            slot_idx = i;
            found_free = true;
            break;
        }
    }
    if (!found_free) {
        uint64_t best_tick = UINT64_MAX;
        uint64_t evict_key = 0;
        for (const auto& kv : m_atlas_map) {
            if (kv.second.slot_idx < kAtlasSlots && pinned[kv.second.slot_idx]) continue;
            if (kv.second.last_tick < best_tick) {
                best_tick = kv.second.last_tick;
                slot_idx  = kv.second.slot_idx;
                evict_key = kv.first;
            }
        }
        if (evict_key == 0) {
            return false;
        }
        m_atlas_map.erase(evict_key);
        m_slot_owner[slot_idx] = 0; // Clear owner BEFORE Map/update_cb so any failure never leaks the slot
    }

    {
        D3D11_MAPPED_SUBRESOURCE map{};
        if (FAILED(ctx->Map(m_seg_buf.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &map))) return false;
        std::memcpy(map.pData, geom.segments.data(), geom.segments.size() * sizeof(MtsdfSegmentGPU));
        ctx->Unmap(m_seg_buf.Get(), 0);
    }

    // PASS A: Analytical 4-Channel MTSDF Compute Generator -> 64x64 m_mtsdf_raw_tile
    {
        CBMtsdfGen cbg{};
        cbg.glyph_bounds[0] = geom.bbox_min_x;
        cbg.glyph_bounds[1] = geom.bbox_min_y;
        cbg.glyph_bounds[2] = geom.scale_x;
        cbg.glyph_bounds[3] = geom.scale_y;
        cbg.mtsdf_params[0] = kMtsdfPxRange;
        cbg.mtsdf_params[1] = static_cast<float>(kMtsdfTileSize);
        cbg.mtsdf_params[2] = static_cast<float>(geom.segments.size());
        cbg.mtsdf_params[3] = geom.winding_sign;
        cbg.tile_info[0]    = 0u;
        if (!update_cb(ctx, m_cb_mtsdf_gen.Get(), &cbg, sizeof(cbg))) return false;

        ID3D11Buffer* cb = m_cb_mtsdf_gen.Get();
        ID3D11ShaderResourceView* srv = m_seg_srv.Get();
        ID3D11UnorderedAccessView* uav = m_mtsdf_raw_uav.Get();

        ctx->CSSetShader(m_cs_mtsdf_gen.Get(), nullptr, 0);
        ctx->CSSetConstantBuffers(0, 1, &cb);
        ctx->CSSetShaderResources(0, 1, &srv);
        ctx->CSSetUnorderedAccessViews(0, 1, &uav, nullptr);
        ctx->Dispatch(kMtsdfTileSize / 8u, kMtsdfTileSize / 8u, 1u);
        guard.unbind_compute_io();
    }

    const uint32_t gx = slot_idx % kAtlasGrid;
    const uint32_t gy = slot_idx / kAtlasGrid;
    const uint32_t dst_x = gx * kMtsdfTileSize;
    const uint32_t dst_y = gy * kMtsdfTileSize;

    {
        CBMtsdfCorrect cbc{};
        cbc.atlas_dst[0] = dst_x;
        cbc.atlas_dst[1] = dst_y;
        cbc.atlas_dst[2] = kMtsdfTileSize;
        cbc.corr_cfg[0]  = kMtsdfPxRange;
        cbc.corr_cfg[1]  = 1.05f;
        if (!update_cb(ctx, m_cb_mtsdf_correct.Get(), &cbc, sizeof(cbc))) return false;

        ID3D11Buffer* cb = m_cb_mtsdf_correct.Get();
        ID3D11ShaderResourceView* srv = m_mtsdf_raw_srv.Get();
        ID3D11UnorderedAccessView* uav = m_mtsdf_atlas_uav.Get();

        ctx->CSSetShader(m_cs_mtsdf_correct.Get(), nullptr, 0);
        ctx->CSSetConstantBuffers(0, 1, &cb);
        ctx->CSSetShaderResources(0, 1, &srv);
        ctx->CSSetUnorderedAccessViews(0, 1, &uav, nullptr);
        ctx->Dispatch(kMtsdfTileSize / 8u, kMtsdfTileSize / 8u, 1u);
        guard.unbind_compute_io();
    }

    const float inv_atlas = 1.0f / static_cast<float>(kMtsdfAtlasSize);
    AtlasSlot slot{};
    slot.key       = geom.key;
    slot.slot_idx  = slot_idx;
    slot.last_tick = ++m_atlas_tick;
    slot.u0 = (static_cast<float>(dst_x) + 0.5f) * inv_atlas;
    slot.v0 = (static_cast<float>(dst_y) + 0.5f) * inv_atlas;
    slot.u1 = (static_cast<float>(dst_x + kMtsdfTileSize) - 0.5f) * inv_atlas;
    slot.v1 = (static_cast<float>(dst_y + kMtsdfTileSize) - 0.5f) * inv_atlas;

    m_slot_owner[slot_idx] = geom.key;
    m_atlas_map[geom.key]  = slot;
    pinned[slot_idx]       = true;
    out_slot = slot;
    return true;
}

bool VectorGpuRenderer::render_mtsdf_text_locked(
    ID3D11DeviceContext*    ctx,
    D3D11StateGuard&        guard,
    uint32_t                width,
    uint32_t                height,
    const MtsdfTextRequest& req)
{
    if (!ensure_mtsdf_atlas_locked()) return false;

    ShapedTextLayout shaped;
    m_typo.shape_text(req, static_cast<float>(width) * 0.92f, shaped);

    const float clear_rgba[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    ctx->ClearRenderTargetView(m_msaa_color_rtv.Get(), clear_rgba);

    if (shaped.glyphs.empty()) return true;

    // Partition glyphs into batches containing at most kAtlasSlots unique glyphs each
    // so mid-frame baking NEVER evicts a glyph referenced by the active batch!
    std::vector<std::pair<size_t, size_t>> batches;
    {
        std::unordered_set<uint64_t> batch_keys;
        batch_keys.reserve((std::min)(shaped.glyphs.size(), static_cast<size_t>(kAtlasSlots)));
        size_t batch_start = 0;
        for (size_t i = 0; i < shaped.glyphs.size(); ++i) {
            const auto& pg = shaped.glyphs[i];
            if (pg.geom && !pg.geom->segments.empty()) {
                if (batch_keys.find(pg.geom->key) == batch_keys.end()) {
                    if (batch_keys.size() >= kAtlasSlots) {
                        batches.emplace_back(batch_start, i);
                        batch_start = i;
                        batch_keys.clear();
                    }
                    batch_keys.insert(pg.geom->key);
                }
            }
        }
        if (batch_start < shaped.glyphs.size()) {
            batches.emplace_back(batch_start, shaped.glyphs.size());
        }
    }

    const float text_cx = 0.5f * (shaped.bounds_min_x + shaped.bounds_max_x);
    const float text_cy = 0.5f * (shaped.bounds_min_y + shaped.bounds_max_y);
    const float canvas_cx = static_cast<float>(width)  * 0.5f + req.pos_x;
    const float canvas_cy = static_cast<float>(height) * 0.5f + req.pos_y;
    const float zoom = clamp_f(req.zoom, 0.1f, 100.0f);

    Mat2D text_xform = Mat2D::translate(canvas_cx, canvas_cy) *
                       Mat2D::rotate_deg(req.rotate_deg) *
                       Mat2D::scale(zoom, zoom) *
                       Mat2D::translate(-text_cx, -text_cy);

    std::vector<AtlasSlot>        slots(shaped.glyphs.size());
    std::vector<bool>             slot_ok(shaped.glyphs.size(), false);
    std::array<bool, kAtlasSlots> pinned{};

    auto bake_batch_range = [&](size_t b0, size_t b1) {
        // Unbind PS SRV before CS writes to m_mtsdf_atlas_uav (zero D3D11 SRV/UAV hazards!)
        guard.unbind_hazards();
        pinned.fill(false);
        for (size_t i = b0; i < b1; ++i) {
            slot_ok[i] = false;
            const auto& pg = shaped.glyphs[i];
            if (pg.geom && !pg.geom->segments.empty()) {
                slot_ok[i] = bake_mtsdf_glyph_locked(ctx, guard, *pg.geom, pinned, slots[i]);
            }
        }
        ctx->CSSetShader(nullptr, nullptr, 0);
        guard.unbind_compute_io();
    };

    auto build_quad_verts_range = [&](size_t b0, size_t b1, float dx, float dy, bool include_color_layers, std::vector<GlyphVertexGPU>& verts) {
        verts.clear();
        verts.reserve((b1 - b0) * 6);
        for (size_t i = b0; i < b1; ++i) {
            if (!slot_ok[i]) continue;
            const auto& pg = shaped.glyphs[i];
            if (!include_color_layers && pg.is_color_layer) continue;

            const auto& g = *pg.geom;
            const auto& sl = slots[i];

            float lx0 = pg.origin_x + g.bbox_min_x * pg.em_scale;
            float ly0 = pg.origin_y + g.bbox_min_y * pg.em_scale;
            float lx1 = pg.origin_x + g.bbox_max_x * pg.em_scale;
            float ly1 = pg.origin_y + g.bbox_max_y * pg.em_scale;

            Vec2 p00 = text_xform.apply({ lx0, ly0 }) + Vec2(dx, dy);
            Vec2 p10 = text_xform.apply({ lx1, ly0 }) + Vec2(dx, dy);
            Vec2 p11 = text_xform.apply({ lx1, ly1 }) + Vec2(dx, dy);
            Vec2 p01 = text_xform.apply({ lx0, ly1 }) + Vec2(dx, dy);

            float use_t = pg.is_color_layer ? 1.0f : 0.0f;
            auto make_v = [&](Vec2 p, float u, float v, float gu, float gv) -> GlyphVertexGPU {
                GlyphVertexGPU gvtx{};
                gvtx.pos[0]      = p.x; gvtx.pos[1] = p.y;
                gvtx.uv[0]       = u;   gvtx.uv[1]  = v;
                gvtx.glyph_uv[0] = gu;  gvtx.glyph_uv[1] = gv;
                gvtx.tint[0]     = pg.tint[0];
                gvtx.tint[1]     = pg.tint[1];
                gvtx.tint[2]     = pg.tint[2];
                gvtx.tint[3]     = pg.tint[3];
                gvtx.use_tint    = use_t;
                return gvtx;
            };

            GlyphVertexGPU v00 = make_v(p00, sl.u0, sl.v0, 0.0f, 0.0f);
            GlyphVertexGPU v10 = make_v(p10, sl.u1, sl.v0, 1.0f, 0.0f);
            GlyphVertexGPU v11 = make_v(p11, sl.u1, sl.v1, 1.0f, 1.0f);
            GlyphVertexGPU v01 = make_v(p01, sl.u0, sl.v1, 0.0f, 1.0f);

            verts.push_back(v00); verts.push_back(v10); verts.push_back(v11);
            verts.push_back(v00); verts.push_back(v11); verts.push_back(v01);
        }
    };

    float avg_bias = 0.0f;
    int   fg_cnt   = 0;
    for (const auto& pg : shaped.glyphs) {
        if (!pg.is_color_layer) { avg_bias += pg.extra_weight_bias; ++fg_cnt; }
    }
    if (fg_cnt > 0) avg_bias /= static_cast<float>(fg_cnt);

    // Reference MTSDF half-range in 1x-zoom pixels: 8 texels out of ~48 texels of font_size -> ~font_size / 6
    const float ref_range_px = (std::max)(clamp_f(req.font_size, 8.0f, 1024.0f) / 6.0f, 4.0f);
    const float px_to_norm   = 0.5f / ref_range_px;

    CBMtsdfDraw cbd{};
    cbd.screen_info[0]    = 1.0f / static_cast<float>(width);
    cbd.screen_info[1]    = 1.0f / static_cast<float>(height);
    cbd.screen_info[2]    = static_cast<float>(kMtsdfAtlasSize);
    cbd.screen_info[3]    = kMtsdfPxRange;

    cbd.fill_color[0]     = srgb_to_linear_scalar(req.fill_rgb[0]);
    cbd.fill_color[1]     = srgb_to_linear_scalar(req.fill_rgb[1]);
    cbd.fill_color[2]     = srgb_to_linear_scalar(req.fill_rgb[2]);
    cbd.fill_color[3]     = clamp_f(req.fill_opacity, 0.0f, 1.0f);

    cbd.outline_color1[0] = srgb_to_linear_scalar(req.outline_rgb1[0]);
    cbd.outline_color1[1] = srgb_to_linear_scalar(req.outline_rgb1[1]);
    cbd.outline_color1[2] = srgb_to_linear_scalar(req.outline_rgb1[2]);
    cbd.outline_color1[3] = clamp_f(req.outline_width * px_to_norm, 0.0f, 0.45f);

    cbd.outline_color2[0] = srgb_to_linear_scalar(req.outline_rgb2[0]);
    cbd.outline_color2[1] = srgb_to_linear_scalar(req.outline_rgb2[1]);
    cbd.outline_color2[2] = srgb_to_linear_scalar(req.outline_rgb2[2]);
    cbd.outline_color2[3] = clamp_f(req.bevel_strength, 0.0f, 2.0f);

    cbd.glow_color[0]     = srgb_to_linear_scalar(req.glow_rgb[0]);
    cbd.glow_color[1]     = srgb_to_linear_scalar(req.glow_rgb[1]);
    cbd.glow_color[2]     = srgb_to_linear_scalar(req.glow_rgb[2]);
    cbd.glow_color[3]     = clamp_f(req.glow_radius * px_to_norm, 0.0f, 0.48f);

    cbd.shadow_color[0]   = srgb_to_linear_scalar(req.shadow_rgb[0]);
    cbd.shadow_color[1]   = srgb_to_linear_scalar(req.shadow_rgb[1]);
    cbd.shadow_color[2]   = srgb_to_linear_scalar(req.shadow_rgb[2]);
    cbd.shadow_color[3]   = clamp_f(req.shadow_opacity, 0.0f, 1.0f);

    cbd.style_params[0]   = clamp_f(req.hdr_boost, 0.0f, 32.0f);
    cbd.style_params[1]   = clamp_f(req.glow_intensity, 0.0f, 16.0f);
    cbd.style_params[2]   = clamp_f(req.shadow_blur * px_to_norm, 0.005f, 0.48f);
    cbd.style_params[3]   = avg_bias;

    auto bind_mtsdf_draw_pipeline = [&]() {
        ID3D11RenderTargetView* rtv = m_msaa_color_rtv.Get();
        ctx->OMSetRenderTargets(1, &rtv, nullptr);
        D3D11_VIEWPORT vp{ 0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f, 1.0f };
        ctx->RSSetViewports(1, &vp);
        ctx->RSSetState(m_rs_msaa.Get());
        ctx->OMSetDepthStencilState(m_ds_none.Get(), 0);
        const float bf[4] = { 0, 0, 0, 0 };
        ctx->OMSetBlendState(m_bs_premul.Get(), bf, 0xFFFFFFFFu);

        ctx->IASetInputLayout(m_il_glyph.Get());
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(m_vs_mtsdf_render.Get(), nullptr, 0);
        ctx->PSSetShader(m_ps_mtsdf_render.Get(), nullptr, 0);
        ID3D11Buffer* cb = m_cb_mtsdf_draw.Get();
        ctx->VSSetConstantBuffers(0, 1, &cb);
        ctx->PSSetConstantBuffers(0, 1, &cb);
        ID3D11ShaderResourceView* atlas_srv = m_mtsdf_atlas_srv.Get();
        ID3D11SamplerState*       samp      = m_samp_linear_clamp.Get();
        ctx->PSSetShaderResources(0, 1, &atlas_srv);
        ctx->PSSetSamplers(0, 1, &samp);
    };

    std::vector<GlyphVertexGPU> verts;
    auto draw_pass_range = [&](uint32_t pass_mode, float dx, float dy, bool inc_col, size_t b0, size_t b1) {
        build_quad_verts_range(b0, b1, dx, dy, inc_col, verts);
        if (verts.empty()) return;
        size_t bytes = verts.size() * sizeof(GlyphVertexGPU);
        if (!ensure_glyph_vb_locked(bytes)) return;
        D3D11_MAPPED_SUBRESOURCE mv{};
        if (FAILED(ctx->Map(m_glyph_vb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mv))) return;
        std::memcpy(mv.pData, verts.data(), bytes);
        ctx->Unmap(m_glyph_vb.Get(), 0);

        cbd.pass_params[0] = static_cast<float>(pass_mode);
        if (!update_cb(ctx, m_cb_mtsdf_draw.Get(), &cbd, sizeof(cbd))) return;

        UINT stride = sizeof(GlyphVertexGPU);
        UINT offset = 0;
        ID3D11Buffer* vb = m_glyph_vb.Get();
        ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
        ctx->Draw(static_cast<UINT>(verts.size()), 0);
    };

    struct PassDesc { uint32_t mode; float dx; float dy; };
    std::vector<PassDesc> passes;
    passes.reserve(3);
    if (req.shadow_opacity > 1e-3f) {
        passes.push_back({ 0u, req.shadow_dx * zoom, req.shadow_dy * zoom });
    }
    if (req.glow_radius > 0.1f && req.glow_intensity > 1e-3f) {
        passes.push_back({ 1u, 0.0f, 0.0f });
    }
    passes.push_back({ 2u, 0.0f, 0.0f });

    if (batches.size() == 1) {
        bake_batch_range(batches[0].first, batches[0].second);
        bind_mtsdf_draw_pipeline();
        for (const auto& ps : passes) {
            draw_pass_range(ps.mode, ps.dx, ps.dy, true, batches[0].first, batches[0].second);
        }
    } else {
        for (const auto& ps : passes) {
            for (const auto& br : batches) {
                bake_batch_range(br.first, br.second);
                bind_mtsdf_draw_pipeline();
                draw_pass_range(ps.mode, ps.dx, ps.dy, true, br.first, br.second);
            }
        }
    }

    return true;
}

bool VectorGpuRenderer::render(ID3D11Texture2D* target_tex, const VectorRequest& req) {
    if (!target_tex) return false;

    D3D11_TEXTURE2D_DESC target_desc{};
    target_tex->GetDesc(&target_desc);
    if (target_desc.Width == 0 || target_desc.Height == 0 ||
        target_desc.Width > kMaxCanvasDim || target_desc.Height > kMaxCanvasDim ||
        target_desc.ArraySize != 1) {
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

    D3D11StateGuard guard(ctx.Get());

    // Execute deferred hazard unbind + Flush() after cache purge (NEVER ClearState()!)
    if (m_pending_flush.exchange(false, std::memory_order_acq_rel)) {
        guard.flush_vram_reclaim();
    }

    bool ok = false;
    if (req.op == VectorOp::MtsdfText) {
        ok = render_mtsdf_text_locked(ctx.Get(), guard, target_desc.Width, target_desc.Height, req.text);
    } else if (req.op == VectorOp::ParametricShape) {
        VectorScene sc;
        build_parametric_shape_scene(req.shape, static_cast<float>(req.object_time), sc);
        PathModifierParams mods = req.shape.mods;
        mods.wiggle_phase = static_cast<float>(req.object_time) * req.shape.wiggle_speed;
        TessellatedMesh2D mesh;
        tessellate_vector_scene(sc, static_cast<int>(target_desc.Width), static_cast<int>(target_desc.Height),
                                mods, req.shape.pos_x, req.shape.pos_y, req.shape.scale, req.shape.rotate_deg,
                                1.0f, 1.0f, mesh);
        ok = render_vector_mesh_locked(ctx.Get(), target_desc.Width, target_desc.Height, mesh);
    } else {
        VectorScene sc;
        const auto& sl = req.svg_lottie;
        double eval_t = sl.use_manual_t ? static_cast<double>(sl.manual_time) : req.object_time;
        bool loaded = false;

        if (!sl.file_path.empty()) {
            std::wstring ext = get_lower_ext_w(sl.file_path);
            if (ext == L".json" || ext == L".lottie") {
                auto doc = load_or_get_lottie_cpu(sl.file_path);
                if (doc) loaded = evaluate_lottie_scene(*doc, eval_t, sl.speed, sl.loop_mode, sc);
            } else {
                loaded = load_or_get_svg_cpu(sl.file_path, sc);
                if (!loaded) {
                    auto doc = load_or_get_lottie_cpu(sl.file_path);
                    if (doc) loaded = evaluate_lottie_scene(*doc, eval_t, sl.speed, sl.loop_mode, sc);
                }
            }
        }
        if (!loaded) {
            build_preset_scene(sl.preset, static_cast<float>(eval_t * sl.speed), sc);
        }

        PathModifierParams mods = sl.mods;
        mods.wiggle_phase = static_cast<float>(eval_t * sl.speed * 2.0);
        TessellatedMesh2D mesh;
        tessellate_vector_scene(sc, static_cast<int>(target_desc.Width), static_cast<int>(target_desc.Height),
                                mods, sl.pos_x, sl.pos_y, sl.scale, sl.rotate_deg,
                                sl.hdr_boost, sl.opacity, mesh);
        ok = render_vector_mesh_locked(ctx.Get(), target_desc.Width, target_desc.Height, mesh);
    }

    guard.unbind_hazards();
    if (!ok) return false;

    // Resolve 4xMSAA HDR FP16 directly into AviUtl2 Target Texture (Runtime Format Validated!)
    if (target_desc.Format == DXGI_FORMAT_R16G16B16A16_FLOAT && target_desc.SampleDesc.Count == 1) {
        if (m_msaa_samples > 1) {
            ctx->ResolveSubresource(target_tex, 0, m_msaa_color.Get(), 0, DXGI_FORMAT_R16G16B16A16_FLOAT);
        } else {
            ctx->CopySubresourceRegion(target_tex, 0, 0, 0, 0, m_msaa_color.Get(), 0, nullptr);
        }
    } else if (target_desc.BindFlags & D3D11_BIND_RENDER_TARGET) {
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
            ctx->CopySubresourceRegion(m_resolved_color.Get(), 0, 0, 0, 0, m_msaa_color.Get(), 0, nullptr);
        }

        D3D11_RENDER_TARGET_VIEW_DESC rtvd{};
        rtvd.Format        = resolve_typed_rtv_format(target_desc.Format);
        rtvd.ViewDimension = (target_desc.SampleDesc.Count > 1) ? D3D11_RTV_DIMENSION_TEXTURE2DMS : D3D11_RTV_DIMENSION_TEXTURE2D;
        ComPtr<ID3D11RenderTargetView> dst_rtv;
        if (FAILED(m_device->CreateRenderTargetView(target_tex, &rtvd, dst_rtv.GetAddressOf()))) return false;

        ID3D11RenderTargetView* rtv_arr[1] = { dst_rtv.Get() };
        ctx->OMSetRenderTargets(1, rtv_arr, nullptr);
        D3D11_VIEWPORT vp{ 0.0f, 0.0f, static_cast<float>(target_desc.Width), static_cast<float>(target_desc.Height), 0.0f, 1.0f };
        ctx->RSSetViewports(1, &vp);
        ctx->RSSetState(m_rs_msaa.Get());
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

void VectorGpuRenderer::clear_cache() {
    {
        std::lock_guard<std::mutex> lk(m_cpu_mtx);
        m_svg_cache.clear();
        m_lottie_cache.clear();
    }
    m_typo.clear_cache();
    {
        std::lock_guard<std::mutex> lk(m_gpu_mtx);
        m_atlas_map.clear();
        m_slot_owner.fill(0);
        release_rt_resources_locked();
        m_pending_flush.store(true, std::memory_order_release);
    }
}

void VectorGpuRenderer::shutdown() {
    {
        std::lock_guard<std::mutex> lk(m_cpu_mtx);
        m_svg_cache.clear();
        m_lottie_cache.clear();
    }
    m_typo.shutdown();
    {
        std::lock_guard<std::mutex> lk(m_gpu_mtx);
        release_device_resources_locked();
    }
}

uint64_t VectorGpuRenderer::vram_used_bytes() const noexcept {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    return m_rt_bytes + m_atlas_bytes + m_vec_vb_cap + m_vec_ib_cap + m_glyph_vb_cap;
}

int VectorGpuRenderer::msaa_sample_count() const noexcept {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    return static_cast<int>(m_msaa_samples);
}

int VectorGpuRenderer::cached_glyph_count() const noexcept {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    return static_cast<int>(m_atlas_map.size());
}

int VectorGpuRenderer::cached_file_count() const noexcept {
    std::lock_guard<std::mutex> lk(m_cpu_mtx);
    return static_cast<int>(m_svg_cache.size() + m_lottie_cache.size());
}

bool VectorGpuRenderer::dwrite_available() noexcept {
    m_typo.ensure_initialized();
    return m_typo.dwrite_available();
}

bool VectorGpuRenderer::varfont_available() noexcept {
    m_typo.ensure_initialized();
    return m_typo.varfont_available();
}

bool VectorGpuRenderer::colr_available() noexcept {
    m_typo.ensure_initialized();
    return m_typo.colr_available();
}

}
