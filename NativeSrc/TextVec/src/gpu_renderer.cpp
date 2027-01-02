#include "gpu_renderer.hpp"
#include "../../PublicSDK/frame_graph.hpp"
#include "vector_tess.hpp"

#include <chrono>
#include <unordered_set>

#include "vec_tri_vs_dxbc.hpp"
#include "vec_tri_ps_dxbc.hpp"
#include "mtsdf_gen_dxbc.hpp"
#include "mtsdf_correct_dxbc.hpp"
#include "mtsdf_render_vs_dxbc.hpp"
#include "mtsdf_render_ps_dxbc.hpp"
#include "fullscreen_vs_dxbc.hpp"
#include "blit_ps_dxbc.hpp"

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

struct CBBlitMask {
    uint32_t blit_mode[4];
};
static_assert(sizeof(CBBlitMask) == 16 && (sizeof(CBBlitMask) % 16) == 0);

uint64_t fnv1a_bytes(const void* data, size_t len) noexcept {
    uint64_t h = 14695981039346656037ULL;
    const auto* p = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < len; ++i) {
        h ^= static_cast<uint64_t>(p[i]);
        h *= 1099511628211ULL;
    }
    return h;
}

uint32_t float_to_bits(float v) noexcept {
    if (!std::isfinite(v) || std::abs(v) < 1e-7f) v = 0.0f;
    uint32_t u = 0;
    std::memcpy(&u, &v, sizeof(u));
    return u;
}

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

VectorGpuRenderer::StaticMeshKey VectorGpuRenderer::build_static_mesh_key(
    uint64_t src_hash, const FileStamp& stamp, uint32_t width, uint32_t height,
    const PathModifierParams& mods, float pos_x, float pos_y, float scale,
    float rotate_deg, float hdr_boost, float opacity) noexcept
{
    StaticMeshKey k{};
    k.src_hash  = src_hash;
    k.stamp_hi  = stamp.mtime;
    k.stamp_lo  = stamp.size;
    k.width     = width;
    k.height    = height;
    k.precision = static_cast<uint32_t>(active_stroke_precision());
    k.fbits[0]  = float_to_bits(mods.trim_start);
    k.fbits[1]  = float_to_bits(mods.trim_end);
    k.fbits[2]  = float_to_bits(mods.trim_offset);
    k.fbits[3]  = float_to_bits(mods.stroke_scale);
    k.fbits[4]  = float_to_bits(mods.dash_len);
    k.fbits[5]  = float_to_bits(mods.dash_gap);
    k.fbits[6]  = float_to_bits(mods.dash_offset);
    k.fbits[7]  = float_to_bits(mods.path_offset);
    k.fbits[8]  = float_to_bits(pos_x);
    k.fbits[9]  = float_to_bits(pos_y);
    k.fbits[10] = float_to_bits(scale);
    k.fbits[11] = float_to_bits(rotate_deg);
    k.fbits[12] = float_to_bits(hdr_boost);
    k.fbits[13] = float_to_bits(opacity);
    return k;
}

bool VectorGpuRenderer::load_or_get_svg_cpu(const std::wstring& path, VectorScene& out_scene, FileStamp* out_stamp, uint64_t* out_key_hash) {
    out_scene = VectorScene{};
    if (path.empty()) return false;
    FileStamp st{};
    if (!stat_file_w(path, st)) return false;
    std::wstring key = canonical_path_key_w(path);
    if (out_stamp)    *out_stamp    = st;
    if (out_key_hash) *out_key_hash = fnv1a_bytes(key.data(), key.size() * sizeof(wchar_t));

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

bool VectorGpuRenderer::parse_or_get_svg_text_cpu(const std::string& svg_text, VectorScene& out_scene, uint64_t* out_key_hash) {
    out_scene = VectorScene{};
    if (svg_text.empty()) return false;
    uint64_t h = fnv1a_bytes(svg_text.data(), svg_text.size()) ^ (static_cast<uint64_t>(svg_text.size()) * 0x9E3779B97F4A7C15ULL);
    if (out_key_hash) *out_key_hash = h;

    {
        std::lock_guard<std::mutex> lk(m_cpu_mtx);
        auto it = m_svg_text_cache.find(h);
        if (it != m_svg_text_cache.end() && it->second.scene.valid && it->second.source == svg_text) {
            it->second.tick = ++m_cpu_tick;
            out_scene = it->second.scene;
            return true;
        }
    }

    VectorScene parsed;
    if (!parse_svg_text(svg_text, parsed) || !parsed.valid) return false;

    {
        std::lock_guard<std::mutex> lk(m_cpu_mtx);
        while (m_svg_text_cache.size() >= 32) {
            auto oldest = m_svg_text_cache.begin();
            for (auto it = m_svg_text_cache.begin(); it != m_svg_text_cache.end(); ++it) {
                if (it->second.tick < oldest->second.tick) oldest = it;
            }
            m_svg_text_cache.erase(oldest);
        }
        m_svg_text_cache[h] = CachedInlineSvg{ h, ++m_cpu_tick, svg_text, parsed };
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

    auto count_path_shapes = [](const VectorScene& sc) -> int {
        int n = 0;
        for (const auto& s : sc.shapes) {
            if (s.node_kind == ShapeNodeKind::Path) ++n;
        }
        return n;
    };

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
            info.shapes = count_path_shapes(sc);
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
        info.shapes = count_path_shapes(sc);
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

    if (FAILED(dev->CreateVertexShader(g_vec_tri_vs_dxbc,        sizeof(g_vec_tri_vs_dxbc),        nullptr, m_vs_vec.GetAddressOf()))) return fail();
    if (FAILED(dev->CreatePixelShader(g_vec_tri_ps_dxbc,         sizeof(g_vec_tri_ps_dxbc),        nullptr, m_ps_vec.GetAddressOf()))) return fail();
    if (FAILED(dev->CreateComputeShader(g_mtsdf_gen_cs_dxbc,     sizeof(g_mtsdf_gen_cs_dxbc),      nullptr, m_cs_mtsdf_gen.GetAddressOf()))) return fail();
    if (FAILED(dev->CreateComputeShader(g_mtsdf_correct_cs_dxbc, sizeof(g_mtsdf_correct_cs_dxbc),  nullptr, m_cs_mtsdf_correct.GetAddressOf()))) return fail();
    if (FAILED(dev->CreateVertexShader(g_mtsdf_render_vs_dxbc,   sizeof(g_mtsdf_render_vs_dxbc),   nullptr, m_vs_mtsdf_render.GetAddressOf()))) return fail();
    if (FAILED(dev->CreatePixelShader(g_mtsdf_render_ps_dxbc,    sizeof(g_mtsdf_render_ps_dxbc),   nullptr, m_ps_mtsdf_render.GetAddressOf()))) return fail();
    if (FAILED(dev->CreateVertexShader(g_fullscreen_vs_dxbc,     sizeof(g_fullscreen_vs_dxbc),     nullptr, m_vs_fullscreen.GetAddressOf()))) return fail();
    if (FAILED(dev->CreatePixelShader(g_blit_ps_dxbc,            sizeof(g_blit_ps_dxbc),           nullptr, m_ps_blit.GetAddressOf()))) return fail();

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
    if (!create_dynamic_cb(dev, sizeof(CBBlitMask),     m_cb_blit_mask))     return fail();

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
        ds.StencilEnable  = FALSE;
        if (FAILED(dev->CreateDepthStencilState(&ds, m_ds_none.GetAddressOf()))) return fail();

        // Stencil Write (Replace unconditionally with StencilRef -> Add/Sub)
        D3D11_DEPTH_STENCIL_DESC dsw{};
        dsw.DepthEnable                  = FALSE;
        dsw.DepthWriteMask               = D3D11_DEPTH_WRITE_MASK_ZERO;
        dsw.StencilEnable                = TRUE;
        dsw.StencilReadMask              = 0xFF;
        dsw.StencilWriteMask             = 0xFF;
        dsw.FrontFace.StencilFailOp      = D3D11_STENCIL_OP_KEEP;
        dsw.FrontFace.StencilDepthFailOp = D3D11_STENCIL_OP_KEEP;
        dsw.FrontFace.StencilPassOp      = D3D11_STENCIL_OP_REPLACE;
        dsw.FrontFace.StencilFunc        = D3D11_COMPARISON_ALWAYS;
        dsw.BackFace                     = dsw.FrontFace;
        if (FAILED(dev->CreateDepthStencilState(&dsw, m_ds_clip_write.GetAddressOf()))) return fail();

        // Stencil Intersect (Idempotent: if Stencil == cur_ref, INCR_SAT -> cur_ref + 1)
        D3D11_DEPTH_STENCIL_DESC dsi = dsw;
        dsi.FrontFace.StencilPassOp = D3D11_STENCIL_OP_INCR_SAT;
        dsi.FrontFace.StencilFunc   = D3D11_COMPARISON_EQUAL;
        dsi.BackFace                = dsi.FrontFace;
        if (FAILED(dev->CreateDepthStencilState(&dsi, m_ds_clip_intersect.GetAddressOf()))) return fail();

        // Stencil Test (Keep stencil, draw only where Stencil == cur_ref)
        D3D11_DEPTH_STENCIL_DESC dst = dsw;
        dst.StencilWriteMask        = 0x00;
        dst.FrontFace.StencilPassOp = D3D11_STENCIL_OP_KEEP;
        dst.FrontFace.StencilFunc   = D3D11_COMPARISON_EQUAL;
        dst.BackFace                = dst.FrontFace;
        if (FAILED(dev->CreateDepthStencilState(&dst, m_ds_clip_test.GetAddressOf()))) return fail();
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

        bd.RenderTarget[0].RenderTargetWriteMask = 0;
        if (FAILED(dev->CreateBlendState(&bd, m_bs_no_color.GetAddressOf()))) return fail();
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
        UINT qc = 0, qd = 0;
        if (SUCCEEDED(dev->CheckMultisampleQualityLevels(DXGI_FORMAT_R16G16B16A16_FLOAT, cand, &qc)) && qc > 0 &&
            SUCCEEDED(dev->CheckMultisampleQualityLevels(DXGI_FORMAT_D24_UNORM_S8_UINT,  cand, &qd)) && qd > 0) {
            m_msaa_samples = cand;
            break;
        }
    }

    m_device_ready = true;
    return true;
}

bool VectorGpuRenderer::ensure_render_targets_locked(uint32_t width, uint32_t height) {
    if (width == 0 || height == 0 || width > kMaxCanvasDim || height > kMaxCanvasDim) return false;
    if (m_rt_width == width && m_rt_height == height && m_msaa_color_rtv && m_msaa_dsv) {
        return true;
    }
    release_rt_resources_locked();

    auto fail_rt = [&]() -> bool {
        release_rt_resources_locked();
        return false;
    };

    D3D11_TEXTURE2D_DESC td{};
    td.Width            = width;
    td.Height           = height;
    td.MipLevels        = 1;
    td.ArraySize        = 1;
    td.Format           = DXGI_FORMAT_R16G16B16A16_FLOAT;
    td.SampleDesc.Count = m_msaa_samples;
    td.Usage            = D3D11_USAGE_DEFAULT;
    td.BindFlags        = D3D11_BIND_RENDER_TARGET;
    if (m_msaa_samples == 1) td.BindFlags |= D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(m_device->CreateTexture2D(&td, nullptr, m_msaa_color.GetAddressOf()))) return fail_rt();
    if (FAILED(m_device->CreateRenderTargetView(m_msaa_color.Get(), nullptr, m_msaa_color_rtv.GetAddressOf()))) return fail_rt();

    D3D11_TEXTURE2D_DESC dsd{};
    dsd.Width            = width;
    dsd.Height           = height;
    dsd.MipLevels        = 1;
    dsd.ArraySize        = 1;
    dsd.Format           = DXGI_FORMAT_D24_UNORM_S8_UINT;
    dsd.SampleDesc.Count = m_msaa_samples;
    dsd.Usage            = D3D11_USAGE_DEFAULT;
    dsd.BindFlags        = D3D11_BIND_DEPTH_STENCIL;
    if (FAILED(m_device->CreateTexture2D(&dsd, nullptr, m_msaa_ds.GetAddressOf()))) return fail_rt();
    if (FAILED(m_device->CreateDepthStencilView(m_msaa_ds.Get(), nullptr, m_msaa_dsv.GetAddressOf()))) return fail_rt();

    m_rt_width  = width;
    m_rt_height = height;
    m_rt_bytes  = static_cast<uint64_t>(width) * static_cast<uint64_t>(height) * static_cast<uint64_t>(m_msaa_samples) * 12ULL; // 8B FP16 + 4B D24S8
    return true;
}

// Each composite consumes its two resolves immediately, including nested masks.
// Only the multisampled content and matte have to survive while rendering children.
struct VectorGpuRenderer::ResolveScratch {
    aul2box::SurfaceLease lease;
    ID3D11Texture2D* texture = nullptr;
    ID3D11ShaderResourceView* srv = nullptr;

    ID3D11ShaderResourceView* resolve(VectorGpuRenderer& renderer, ID3D11DeviceContext* ctx,
                                      ID3D11Texture2D* source, size_t index) {
        constexpr auto format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        if (!srv) {
            auto* device = renderer.m_device.Get();
            const UINT width = renderer.m_rt_width, height = renderer.m_rt_height;
            auto& local = renderer.m_resolve_fallback[index];
            if (lease.acquire(device, width, height, format)) {
                if (local.texture) {
                    local = {};
                    const uint64_t bytes = uint64_t(width) * height * 8;
                    renderer.m_rt_bytes -= (std::min)(renderer.m_rt_bytes, bytes);
                }
                texture = lease->texture;
                srv = lease->srv;
            } else {
                if (!local.texture) {
                    D3D11_TEXTURE2D_DESC td{};
                    td.Width = width;
                    td.Height = height;
                    td.MipLevels = td.ArraySize = td.SampleDesc.Count = 1;
                    td.Format = format;
                    td.Usage = D3D11_USAGE_DEFAULT;
                    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                    ResolveFallback fresh;
                    if (FAILED(device->CreateTexture2D(&td, nullptr, fresh.texture.GetAddressOf())) ||
                        FAILED(device->CreateShaderResourceView(fresh.texture.Get(), nullptr, fresh.srv.GetAddressOf())))
                        return nullptr;
                    local = std::move(fresh);
                    renderer.m_rt_bytes += uint64_t(width) * height * 8;
                }
                texture = local.texture.Get();
                srv = local.srv.Get();
            }
        }
        ctx->ResolveSubresource(texture, 0, source, 0, format);
        return srv;
    }
};

bool VectorGpuRenderer::ensure_mask_layer_locked(size_t depth) {
    if (depth >= kMaxMaskDepth || m_rt_width == 0 || m_rt_height == 0) return false;
    auto& layer = m_mask_layers[depth];
    if (layer.rtv_content && layer.rtv_matte) {
        return true;
    }
    layer.reset();

    auto make_pair = [&](ComPtr<ID3D11Texture2D>& msaa, ComPtr<ID3D11RenderTargetView>& rtv,
                         ComPtr<ID3D11ShaderResourceView>& srv) -> bool {
        D3D11_TEXTURE2D_DESC td{};
        td.Width            = m_rt_width;
        td.Height           = m_rt_height;
        td.MipLevels        = 1;
        td.ArraySize        = 1;
        td.Format           = DXGI_FORMAT_R16G16B16A16_FLOAT;
        td.SampleDesc.Count = m_msaa_samples;
        td.Usage            = D3D11_USAGE_DEFAULT;
        td.BindFlags        = D3D11_BIND_RENDER_TARGET;
        if (m_msaa_samples == 1) td.BindFlags |= D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(m_device->CreateTexture2D(&td, nullptr, msaa.GetAddressOf()))) return false;
        if (FAILED(m_device->CreateRenderTargetView(msaa.Get(), nullptr, rtv.GetAddressOf()))) return false;

        if (m_msaa_samples == 1)
            return SUCCEEDED(m_device->CreateShaderResourceView(msaa.Get(), nullptr, srv.GetAddressOf()));
        return true;
    };

    if (!make_pair(layer.msaa_content, layer.rtv_content, layer.srv_content) ||
        !make_pair(layer.msaa_matte, layer.rtv_matte, layer.srv_matte)) {
        layer.reset();
        return false;
    }

    const uint64_t per_tex = static_cast<uint64_t>(m_rt_width) * static_cast<uint64_t>(m_rt_height) * 8ULL;
    layer.bytes = 2ULL * per_tex * m_msaa_samples;
    return true;
}

void VectorGpuRenderer::atlas_reset_lru_locked() {
    m_atlas_map.clear();
    m_slot_owner.fill(0);
    m_lru_prev.fill(-1);
    m_lru_next.fill(-1);
    m_lru_head = -1;
    m_lru_tail = -1;
    const uint32_t slots = (std::min)(m_atlas_slots, kMaxAtlasSlots);
    m_free_slots.clear();
    m_free_slots.reserve(slots);
    for (uint32_t i = slots; i-- > 0;) {
        m_free_slots.push_back(i);
    }
}

void VectorGpuRenderer::atlas_trim_to_cap_locked(uint32_t max_entries) {
    while (m_atlas_map.size() > max_entries && m_lru_tail >= 0) {
        const uint32_t s = static_cast<uint32_t>(m_lru_tail);
        lru_detach_locked(s);
        const uint64_t k = m_slot_owner[s];
        if (k != 0) m_atlas_map.erase(k);
        m_slot_owner[s] = 0;
        m_free_slots.push_back(s);
        m_atlas_evict_count.fetch_add(1, std::memory_order_relaxed);
    }
}

void VectorGpuRenderer::lru_detach_locked(uint32_t slot_idx) noexcept {
    const int32_t idx = static_cast<int32_t>(slot_idx);
    const int32_t p   = m_lru_prev[slot_idx];
    const int32_t n   = m_lru_next[slot_idx];
    if (p >= 0) m_lru_next[static_cast<size_t>(p)] = n;
    else if (m_lru_head == idx) m_lru_head = n;
    if (n >= 0) m_lru_prev[static_cast<size_t>(n)] = p;
    else if (m_lru_tail == idx) m_lru_tail = p;
    m_lru_prev[slot_idx] = -1;
    m_lru_next[slot_idx] = -1;
}

void VectorGpuRenderer::lru_push_front_locked(uint32_t slot_idx) noexcept {
    const int32_t idx = static_cast<int32_t>(slot_idx);
    m_lru_prev[slot_idx] = -1;
    m_lru_next[slot_idx] = m_lru_head;
    if (m_lru_head >= 0) {
        m_lru_prev[static_cast<size_t>(m_lru_head)] = idx;
    } else {
        m_lru_tail = idx;
    }
    m_lru_head = idx;
}

void VectorGpuRenderer::lru_touch_locked(uint32_t slot_idx) noexcept {
    if (m_lru_head == static_cast<int32_t>(slot_idx)) return;
    lru_detach_locked(slot_idx);
    lru_push_front_locked(slot_idx);
}

bool VectorGpuRenderer::ensure_mtsdf_atlas_locked() {
    const uint32_t desired_tile = active_mtsdf_tile_size();
    const uint32_t desired_grid = kMtsdfAtlasSize / desired_tile;
    const uint32_t desired_slots = (std::min)(desired_grid * desired_grid, kMaxAtlasSlots);

    const bool tile_changed = (m_atlas_tile_size != desired_tile);
    if (!tile_changed && m_mtsdf_atlas && m_mtsdf_atlas_uav && m_mtsdf_atlas_srv &&
        m_mtsdf_raw_tile && m_mtsdf_raw_uav && m_mtsdf_raw_srv) {
        return true;
    }

    if (tile_changed || !m_mtsdf_raw_tile || !m_mtsdf_raw_uav || !m_mtsdf_raw_srv) {
        m_mtsdf_raw_srv.Reset();
        m_mtsdf_raw_uav.Reset();
        m_mtsdf_raw_tile.Reset();

        D3D11_TEXTURE2D_DESC td{};
        td.Width            = desired_tile;
        td.Height           = desired_tile;
        td.MipLevels        = 1;
        td.ArraySize        = 1;
        td.Format           = DXGI_FORMAT_R16G16B16A16_FLOAT;
        td.SampleDesc.Count = 1;
        td.Usage            = D3D11_USAGE_DEFAULT;
        td.BindFlags        = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(m_device->CreateTexture2D(&td, nullptr, m_mtsdf_raw_tile.ReleaseAndGetAddressOf())) ||
            FAILED(m_device->CreateUnorderedAccessView(m_mtsdf_raw_tile.Get(), nullptr, m_mtsdf_raw_uav.ReleaseAndGetAddressOf())) ||
            FAILED(m_device->CreateShaderResourceView(m_mtsdf_raw_tile.Get(), nullptr, m_mtsdf_raw_srv.ReleaseAndGetAddressOf()))) {
            m_mtsdf_raw_srv.Reset();
            m_mtsdf_raw_uav.Reset();
            m_mtsdf_raw_tile.Reset();
            return false;
        }
    }

    const bool need_atlas_alloc = (!m_mtsdf_atlas || !m_mtsdf_atlas_uav || !m_mtsdf_atlas_srv);
    if (need_atlas_alloc) {
        // 2048x2048 Persistent LRU MTSDF Atlas (dynamic 32/48/64px tile resolution)
        D3D11_TEXTURE2D_DESC td{};
        td.Width            = kMtsdfAtlasSize;
        td.Height           = kMtsdfAtlasSize;
        td.MipLevels        = 1;
        td.ArraySize        = 1;
        td.Format           = DXGI_FORMAT_R16G16B16A16_FLOAT;
        td.SampleDesc.Count = 1;
        td.Usage            = D3D11_USAGE_DEFAULT;
        td.BindFlags        = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(m_device->CreateTexture2D(&td, nullptr, m_mtsdf_atlas.ReleaseAndGetAddressOf())) ||
            FAILED(m_device->CreateUnorderedAccessView(m_mtsdf_atlas.Get(), nullptr, m_mtsdf_atlas_uav.ReleaseAndGetAddressOf())) ||
            FAILED(m_device->CreateShaderResourceView(m_mtsdf_atlas.Get(), nullptr, m_mtsdf_atlas_srv.ReleaseAndGetAddressOf()))) {
            m_mtsdf_atlas_srv.Reset();
            m_mtsdf_atlas_uav.Reset();
            m_mtsdf_atlas.Reset();
            m_atlas_bytes = 0;
            return false;
        }
    }

    m_atlas_tile_size = desired_tile;
    m_atlas_grid      = desired_grid;
    m_atlas_slots     = desired_slots;
    m_atlas_bytes     = static_cast<uint64_t>(kMtsdfAtlasSize) * kMtsdfAtlasSize * 8ULL +
                        static_cast<uint64_t>(desired_tile) * desired_tile * 8ULL;
    atlas_reset_lru_locked();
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
    ComPtr<ID3D11Buffer> new_buf;
    if (FAILED(m_device->CreateBuffer(&bd, nullptr, new_buf.GetAddressOf()))) return false;

    D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
    sd.Format              = DXGI_FORMAT_UNKNOWN;
    sd.ViewDimension       = D3D11_SRV_DIMENSION_BUFFER;
    sd.Buffer.FirstElement = 0;
    sd.Buffer.NumElements  = static_cast<UINT>(cap);
    ComPtr<ID3D11ShaderResourceView> new_srv;
    if (FAILED(m_device->CreateShaderResourceView(new_buf.Get(), &sd, new_srv.GetAddressOf()))) return false;

    m_seg_buf = std::move(new_buf);
    m_seg_srv = std::move(new_srv);
    m_seg_cap = cap;
    return true;
}

void VectorGpuRenderer::release_rt_resources_locked() {
    m_msaa_color_rtv.Reset();
    m_msaa_color.Reset();
    m_msaa_dsv.Reset();
    m_msaa_ds.Reset();
    m_single_color_srv.Reset();
    for (auto& local : m_resolve_fallback) local = {};
    for (auto& ml : m_mask_layers) ml.reset();
    m_rt_width  = 0;
    m_rt_height = 0;
    m_rt_bytes  = 0;
}

void VectorGpuRenderer::release_static_mesh_cache_locked() {
    m_static_mesh_cache.clear();
    m_static_mesh_bytes = 0;
}

void VectorGpuRenderer::release_device_resources_locked() {
    // CRITICAL: NEVER touch ID3D11DeviceContext (or call ClearState/Flush) here!
    m_device_ready = false;

    m_gpu_timer.reset();
    release_static_mesh_cache_locked();
    release_rt_resources_locked();

    atlas_reset_lru_locked();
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
    m_bs_no_color.Reset();
    m_bs_opaque.Reset();
    m_bs_premul.Reset();
    m_ds_clip_test.Reset();
    m_ds_clip_intersect.Reset();
    m_ds_clip_write.Reset();
    m_ds_none.Reset();
    m_rs_msaa.Reset();

    m_cb_blit_mask.Reset();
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

bool VectorGpuRenderer::render_vector_mesh_buffers_locked(
    ID3D11DeviceContext*             ctx,
    D3D11StateGuard&,
    uint32_t                         width,
    uint32_t                         height,
    const std::vector<DrawBatchGPU>& batches,
    ID3D11Buffer*                    vb,
    ID3D11Buffer*                    ib,
    int&                             out_draws)
{
    const float clear_rgba[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    ctx->ClearRenderTargetView(m_msaa_color_rtv.Get(), clear_rgba);

    if (batches.empty() || !vb || !ib) {
        return true;
    }

    const D3D11_VIEWPORT vp{ 0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f, 1.0f };
    const float bf[4] = { 0, 0, 0, 0 };

    auto bind_vec_pipeline = [&](ID3D11RenderTargetView* cur_rtv, ID3D11DepthStencilState* cur_ds, UINT cur_ref, ID3D11BlendState* cur_bs) {
        ctx->OMSetRenderTargets(1, &cur_rtv, m_msaa_dsv.Get());
        ctx->RSSetViewports(1, &vp);
        ctx->RSSetState(m_rs_msaa.Get());
        ctx->OMSetDepthStencilState(cur_ds, cur_ref);
        ctx->OMSetBlendState(cur_bs, bf, 0xFFFFFFFFu);

        ctx->IASetInputLayout(m_il_vec.Get());
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        UINT stride = sizeof(VecVertexGPU);
        UINT offset = 0;
        ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
        ctx->IASetIndexBuffer(ib, DXGI_FORMAT_R32_UINT, 0);

        ctx->VSSetShader(m_vs_vec.Get(), nullptr, 0);
        ctx->PSSetShader(m_ps_vec.Get(), nullptr, 0);
        ID3D11Buffer* cb = m_cb_vec.Get();
        ctx->VSSetConstantBuffers(0, 1, &cb);
        ctx->PSSetConstantBuffers(0, 1, &cb);
    };

    struct ActiveMaskFrame {
        size_t   slot_idx = 0;
        MaskMode mode     = MaskMode::Alpha;
        bool     in_matte = false;
    };
    std::array<ActiveMaskFrame, kMaxMaskDepth> mask_stack{};
    size_t mask_depth = 0;
    ResolveScratch content, matte;

    ID3D11RenderTargetView*  active_rtv = m_msaa_color_rtv.Get();
    ID3D11DepthStencilState* active_ds  = m_ds_none.Get();
    UINT                     active_ref = 0u;
    ID3D11BlendState*        active_bs  = m_bs_premul.Get();

    bind_vec_pipeline(active_rtv, active_ds, active_ref, active_bs);

    auto bind_clip_cb = [&]() -> bool {
        CBVectorDraw cbd{};
        cbd.canvas_params[0] = 1.0f / static_cast<float>(width);
        cbd.canvas_params[1] = 1.0f / static_cast<float>(height);
        cbd.canvas_params[2] = 1.0f;
        cbd.canvas_params[3] = 1.0f;
        cbd.solid_color[0] = cbd.solid_color[1] = cbd.solid_color[2] = cbd.solid_color[3] = 1.0f;
        return update_cb(ctx, m_cb_vec.Get(), &cbd, sizeof(cbd));
    };

    for (const auto& batch : batches) {
        if (batch.cmd == BatchCmd::MaskBeginContent) {
            if (mask_depth >= kMaxMaskDepth || !ensure_mask_layer_locked(mask_depth)) return false;
            const size_t idx = mask_depth++;
            mask_stack[idx] = { idx, batch.mask_mode, false };
            active_rtv = m_mask_layers[idx].rtv_content.Get();
            ctx->ClearRenderTargetView(active_rtv, clear_rgba);
            ctx->OMSetRenderTargets(1, &active_rtv, m_msaa_dsv.Get());
            continue;
        }
        if (batch.cmd == BatchCmd::MaskBeginMatte) {
            if (mask_depth) {
                auto& top = mask_stack[mask_depth - 1];
                top.in_matte = true;
                active_rtv = m_mask_layers[top.slot_idx].rtv_matte.Get();
                ctx->ClearRenderTargetView(active_rtv, clear_rgba);
                ctx->OMSetRenderTargets(1, &active_rtv, m_msaa_dsv.Get());
            }
            continue;
        }
        if (batch.cmd == BatchCmd::MaskComposite) {
            if (mask_depth) {
                const ActiveMaskFrame top = mask_stack[--mask_depth];
                auto& layer = m_mask_layers[top.slot_idx];

                // This pass writes only the active RTV. Each preceding mask draw
                // has already unbound its two PS inputs before returning here.
                ctx->OMSetRenderTargets(0, nullptr, nullptr);
                ID3D11ShaderResourceView* srvs[2] = { layer.srv_content.Get(), layer.srv_matte.Get() };
                if (m_msaa_samples > 1) {
                    srvs[0] = content.resolve(*this, ctx, layer.msaa_content.Get(), 0);
                    srvs[1] = matte.resolve(*this, ctx, layer.msaa_matte.Get(), 1);
                    if (!srvs[0] || !srvs[1]) return false;
                }

                if (!mask_depth) {
                    active_rtv = m_msaa_color_rtv.Get();
                } else {
                    const auto& parent = mask_stack[mask_depth - 1];
                    active_rtv = parent.in_matte ? m_mask_layers[parent.slot_idx].rtv_matte.Get()
                                                 : m_mask_layers[parent.slot_idx].rtv_content.Get();
                }

                CBBlitMask cbm{};
                cbm.blit_mode[0] = static_cast<uint32_t>(top.mode);
                if (!update_cb(ctx, m_cb_blit_mask.Get(), &cbm, sizeof(cbm))) return false;
                {
                    ctx->OMSetRenderTargets(1, &active_rtv, nullptr);
                    ctx->RSSetViewports(1, &vp);
                    ctx->RSSetState(m_rs_msaa.Get());
                    ctx->OMSetDepthStencilState(m_ds_none.Get(), 0);
                    ctx->OMSetBlendState(m_bs_premul.Get(), bf, 0xFFFFFFFFu);

                    ctx->IASetInputLayout(nullptr);
                    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                    ctx->VSSetShader(m_vs_fullscreen.Get(), nullptr, 0);
                    ctx->PSSetShader(m_ps_blit.Get(), nullptr, 0);
                    ID3D11Buffer* cbm_arr[1] = { m_cb_blit_mask.Get() };
                    ctx->PSSetConstantBuffers(0, 1, cbm_arr);
                    ID3D11SamplerState*       smps[1] = { m_samp_linear_clamp.Get() };
                    ctx->PSSetShaderResources(0, 2, srvs);
                    ctx->PSSetSamplers(0, 1, smps);
                    ctx->Draw(3, 0);
                    ++out_draws;
                }

                ID3D11ShaderResourceView* null_srvs[2] = { nullptr, nullptr };
                ctx->PSSetShaderResources(0, 2, null_srvs);
                active_ds  = m_ds_none.Get();
                active_ref = 0u;
                active_bs  = m_bs_premul.Get();
                bind_vec_pipeline(active_rtv, active_ds, active_ref, active_bs);
            }
            continue;
        }

        if (batch.cmd == BatchCmd::ClipClear) {
            ctx->ClearDepthStencilView(m_msaa_dsv.Get(), D3D11_CLEAR_STENCIL, 1.0f, batch.clip_init_val);
            continue;
        }
        if (batch.cmd == BatchCmd::ClipWriteAdd || batch.cmd == BatchCmd::ClipWriteSub || batch.cmd == BatchCmd::ClipWriteIntersect) {
            if (batch.index_count < 3) continue;
            if (!bind_clip_cb()) return false;
            ID3D11DepthStencilState* ds_state = (batch.cmd == BatchCmd::ClipWriteIntersect)
                ? m_ds_clip_intersect.Get() : m_ds_clip_write.Get();
            ctx->OMSetDepthStencilState(ds_state, batch.clip_ref_val);
            ctx->OMSetBlendState(m_bs_no_color.Get(), bf, 0xFFFFFFFFu);
            ctx->DrawIndexed(batch.index_count, batch.index_offset, 0);
            ++out_draws;
            ctx->OMSetBlendState(active_bs, bf, 0xFFFFFFFFu);
            ctx->OMSetDepthStencilState(active_ds, active_ref);
            continue;
        }
        if (batch.cmd == BatchCmd::ClipEnable) {
            active_ds  = m_ds_clip_test.Get();
            active_ref = batch.clip_ref_val;
            ctx->OMSetDepthStencilState(active_ds, active_ref);
            continue;
        }
        if (batch.cmd == BatchCmd::ClipDisable) {
            active_ds  = m_ds_none.Get();
            active_ref = 0u;
            ctx->OMSetDepthStencilState(active_ds, active_ref);
            continue;
        }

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

        if (!update_cb(ctx, m_cb_vec.Get(), &cbd, sizeof(cbd))) return false;
        ctx->DrawIndexed(batch.index_count, batch.index_offset, 0);
        ++out_draws;
    }

    return true;
}

bool VectorGpuRenderer::render_vector_mesh_locked(
    ID3D11DeviceContext*     ctx,
    D3D11StateGuard&         guard,
    uint32_t                 width,
    uint32_t                 height,
    const TessellatedMesh2D& mesh,
    int&                     out_draws)
{
    if (mesh.vertices.empty() || mesh.indices.empty() || mesh.batches.empty()) {
        const float clear_rgba[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        ctx->ClearRenderTargetView(m_msaa_color_rtv.Get(), clear_rgba);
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

    return render_vector_mesh_buffers_locked(ctx, guard, width, height, mesh.batches, m_vec_vb.Get(), m_vec_ib.Get(), out_draws);
}

bool VectorGpuRenderer::bake_mtsdf_glyph_locked(
    ID3D11DeviceContext*              ctx,
    D3D11StateGuard&                  guard,
    const MtsdfGlyphGeometry&         geom,
    std::array<bool, kMaxAtlasSlots>& pinned,
    uint32_t                          effective_cap,
    AtlasSlot&                        out_slot)
{
    auto it = m_atlas_map.find(geom.key);
    if (it != m_atlas_map.end()) {
        const uint32_t sidx = it->second.slot_idx;
        if (sidx < m_atlas_slots) {
            lru_touch_locked(sidx);
            pinned[sidx] = true;
        }
        out_slot = it->second;
        return true;
    }

    if (geom.segments.empty()) return false;
    if (!ensure_seg_buf_locked(geom.segments.size())) return false;

    uint32_t slot_idx = 0;
    bool got_slot = false;
    if (m_atlas_map.size() < effective_cap) {
        while (!m_free_slots.empty()) {
            uint32_t cand = m_free_slots.back();
            m_free_slots.pop_back();
            if (cand < m_atlas_slots && m_slot_owner[cand] == 0 && !pinned[cand]) {
                slot_idx = cand;
                got_slot = true;
                break;
            }
        }
    }
    if (!got_slot) {
        // O(1) amortized LRU eviction from tail, skipping slots pinned in the active draw batch
        int32_t cur = m_lru_tail;
        while (cur >= 0) {
            const uint32_t c = static_cast<uint32_t>(cur);
            if (!pinned[c]) {
                slot_idx = c;
                got_slot = true;
                break;
            }
            cur = m_lru_prev[c];
        }
        if (!got_slot) return false;

        const uint64_t evict_key = m_slot_owner[slot_idx];
        lru_detach_locked(slot_idx);
        if (evict_key != 0) {
            m_atlas_map.erase(evict_key);
        }
        m_slot_owner[slot_idx] = 0;
        m_atlas_evict_count.fetch_add(1, std::memory_order_relaxed);
    }

    auto recycle_on_fail = [&]() -> bool {
        m_slot_owner[slot_idx] = 0;
        m_free_slots.push_back(slot_idx);
        return false;
    };

    {
        D3D11_MAPPED_SUBRESOURCE map{};
        if (FAILED(ctx->Map(m_seg_buf.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &map))) return recycle_on_fail();
        std::memcpy(map.pData, geom.segments.data(), geom.segments.size() * sizeof(MtsdfSegmentGPU));
        ctx->Unmap(m_seg_buf.Get(), 0);
    }

    const uint32_t tile_sz  = m_atlas_tile_size;
    const float    px_range = active_mtsdf_px_range(tile_sz);
    const uint32_t groups   = (tile_sz + 7u) / 8u;

    // PASS A: Analytical 4-Channel MTSDF Compute Generator -> tile_sz x tile_sz m_mtsdf_raw_tile
    {
        CBMtsdfGen cbg{};
        cbg.glyph_bounds[0] = geom.bbox_min_x;
        cbg.glyph_bounds[1] = geom.bbox_min_y;
        cbg.glyph_bounds[2] = geom.scale_x;
        cbg.glyph_bounds[3] = geom.scale_y;
        cbg.mtsdf_params[0] = px_range;
        cbg.mtsdf_params[1] = static_cast<float>(tile_sz);
        cbg.mtsdf_params[2] = static_cast<float>(geom.segments.size());
        cbg.mtsdf_params[3] = geom.winding_sign;
        cbg.tile_info[0]    = 0u;
        if (!update_cb(ctx, m_cb_mtsdf_gen.Get(), &cbg, sizeof(cbg))) return recycle_on_fail();

        ID3D11Buffer* cb = m_cb_mtsdf_gen.Get();
        ID3D11ShaderResourceView* srv = m_seg_srv.Get();
        ID3D11UnorderedAccessView* uav = m_mtsdf_raw_uav.Get();

        ctx->CSSetShader(m_cs_mtsdf_gen.Get(), nullptr, 0);
        ctx->CSSetConstantBuffers(0, 1, &cb);
        ctx->CSSetShaderResources(0, 1, &srv);
        ctx->CSSetUnorderedAccessViews(0, 1, &uav, nullptr);
        ctx->Dispatch(groups, groups, 1u);
        guard.unbind_compute_io();
    }

    const uint32_t gx = slot_idx % m_atlas_grid;
    const uint32_t gy = slot_idx / m_atlas_grid;
    const uint32_t dst_x = gx * tile_sz;
    const uint32_t dst_y = gy * tile_sz;

    // PASS B: Artifact Error Correction -> 2048x2048 Persistent LRU Atlas Slot
    {
        CBMtsdfCorrect cbc{};
        cbc.atlas_dst[0] = dst_x;
        cbc.atlas_dst[1] = dst_y;
        cbc.atlas_dst[2] = tile_sz;
        cbc.corr_cfg[0]  = px_range;
        cbc.corr_cfg[1]  = 1.05f;
        if (!update_cb(ctx, m_cb_mtsdf_correct.Get(), &cbc, sizeof(cbc))) return recycle_on_fail();

        ID3D11Buffer* cb = m_cb_mtsdf_correct.Get();
        ID3D11ShaderResourceView* srv = m_mtsdf_raw_srv.Get();
        ID3D11UnorderedAccessView* uav = m_mtsdf_atlas_uav.Get();

        ctx->CSSetShader(m_cs_mtsdf_correct.Get(), nullptr, 0);
        ctx->CSSetConstantBuffers(0, 1, &cb);
        ctx->CSSetShaderResources(0, 1, &srv);
        ctx->CSSetUnorderedAccessViews(0, 1, &uav, nullptr);
        ctx->Dispatch(groups, groups, 1u);
        guard.unbind_compute_io();
    }

    const float inv_atlas = 1.0f / static_cast<float>(kMtsdfAtlasSize);
    AtlasSlot slot{};
    slot.key      = geom.key;
    slot.slot_idx = slot_idx;
    slot.u0 = (static_cast<float>(dst_x) + 0.5f) * inv_atlas;
    slot.v0 = (static_cast<float>(dst_y) + 0.5f) * inv_atlas;
    slot.u1 = (static_cast<float>(dst_x + tile_sz) - 0.5f) * inv_atlas;
    slot.v1 = (static_cast<float>(dst_y + tile_sz) - 0.5f) * inv_atlas;

    m_slot_owner[slot_idx] = geom.key;
    m_atlas_map[geom.key]  = slot;
    lru_push_front_locked(slot_idx);
    pinned[slot_idx] = true;
    m_atlas_bake_count.fetch_add(1, std::memory_order_relaxed);
    out_slot = slot;
    return true;
}

bool VectorGpuRenderer::render_mtsdf_text_locked(
    ID3D11DeviceContext*    ctx,
    D3D11StateGuard&        guard,
    uint32_t                width,
    uint32_t                height,
    const MtsdfTextRequest& req,
    int&                    out_draws)
{
    if (!ensure_mtsdf_atlas_locked()) return false;

    const uint32_t effective_cap = (std::max)(1u, (std::min)(m_atlas_slots, static_cast<uint32_t>(active_glyph_cache_max())));
    atlas_trim_to_cap_locked(effective_cap);

    const float max_w = (req.box_width  > 8.0f) ? req.box_width  : (static_cast<float>(width)  * 0.92f);
    const float max_h = (req.box_height > 8.0f) ? req.box_height : (static_cast<float>(height) * 0.92f);

    ShapedTextLayout shaped;
    m_typo.shape_text(req, max_w, shaped, max_h);

    const float clear_rgba[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    ctx->ClearRenderTargetView(m_msaa_color_rtv.Get(), clear_rgba);

    if (shaped.glyphs.empty()) return true;

    // Partition glyphs into batches of <= effective_cap unique glyphs so mid-batch baking
    // never evicts an active glyph and multi-pass rendering never re-bakes a batch!
    std::vector<std::pair<size_t, size_t>> batches;
    {
        std::unordered_set<uint64_t> batch_keys;
        batch_keys.reserve((std::min)(shaped.glyphs.size(), static_cast<size_t>(effective_cap)));
        size_t batch_start = 0;
        for (size_t i = 0; i < shaped.glyphs.size(); ++i) {
            const auto& pg = shaped.glyphs[i];
            if (pg.geom && !pg.geom->segments.empty()) {
                if (batch_keys.find(pg.geom->key) == batch_keys.end()) {
                    if (batch_keys.size() >= effective_cap) {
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

    std::vector<AtlasSlot>           slots(shaped.glyphs.size());
    std::vector<bool>                slot_ok(shaped.glyphs.size(), false);
    std::array<bool, kMaxAtlasSlots> pinned{};

    auto bake_batch_range = [&](size_t b0, size_t b1) {
        guard.unbind_hazards();
        pinned.fill(false);
        for (size_t i = b0; i < b1; ++i) {
            slot_ok[i] = false;
            const auto& pg = shaped.glyphs[i];
            if (pg.geom && !pg.geom->segments.empty()) {
                slot_ok[i] = bake_mtsdf_glyph_locked(ctx, guard, *pg.geom, pinned, effective_cap, slots[i]);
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
            if (pg.anim_alpha <= 1e-4f) continue;

            const auto& g = *pg.geom;
            const auto& sl = slots[i];

            auto xform_local = [&](float lx, float ly) -> Vec2 {
                Vec2 p{ lx, ly };
                if (pg.has_local_xform) p = pg.local_xform.apply(p);
                return { pg.origin_x + p.x, pg.origin_y + p.y };
            };
            Vec2 q00 = xform_local(g.bbox_min_x * pg.em_scale, g.bbox_min_y * pg.em_scale);
            Vec2 q10 = xform_local(g.bbox_max_x * pg.em_scale, g.bbox_min_y * pg.em_scale);
            Vec2 q11 = xform_local(g.bbox_max_x * pg.em_scale, g.bbox_max_y * pg.em_scale);
            Vec2 q01 = xform_local(g.bbox_min_x * pg.em_scale, g.bbox_max_y * pg.em_scale);

            if (std::abs(pg.anim_dx) > 1e-4f || std::abs(pg.anim_dy) > 1e-4f ||
                std::abs(pg.anim_scale - 1.0f) > 1e-4f || std::abs(pg.anim_rot_deg) > 1e-4f) {
                Vec2 gc = (q00 + q11) * 0.5f;
                Mat2D am = Mat2D::translate(gc.x + pg.anim_dx, gc.y + pg.anim_dy) *
                           Mat2D::rotate_deg(pg.anim_rot_deg) *
                           Mat2D::scale(pg.anim_scale, pg.anim_scale) *
                           Mat2D::translate(-gc.x, -gc.y);
                q00 = am.apply(q00);
                q10 = am.apply(q10);
                q11 = am.apply(q11);
                q01 = am.apply(q01);
            }

            Vec2 p00 = text_xform.apply(q00) + Vec2(dx, dy);
            Vec2 p10 = text_xform.apply(q10) + Vec2(dx, dy);
            Vec2 p11 = text_xform.apply(q11) + Vec2(dx, dy);
            Vec2 p01 = text_xform.apply(q01) + Vec2(dx, dy);

            const float use_t = pg.is_color_layer ? 1.0f : 0.0f;
            const float a_mul = clamp_f(pg.anim_alpha, 0.0f, 1.0f);
            auto make_v = [&](Vec2 p, float u, float v, float gu, float gv, const float ct[4]) -> GlyphVertexGPU {
                GlyphVertexGPU gvtx{};
                gvtx.pos[0]      = p.x; gvtx.pos[1] = p.y;
                gvtx.uv[0]       = u;   gvtx.uv[1]  = v;
                gvtx.glyph_uv[0] = gu;  gvtx.glyph_uv[1] = gv;
                gvtx.tint[0]     = ct[0];
                gvtx.tint[1]     = ct[1];
                gvtx.tint[2]     = ct[2];
                gvtx.tint[3]     = ct[3] * a_mul;
                gvtx.use_tint    = use_t;
                return gvtx;
            };

            const float* c00 = pg.has_corner_tints ? pg.tint00 : pg.tint;
            const float* c10 = pg.has_corner_tints ? pg.tint10 : pg.tint;
            const float* c11 = pg.has_corner_tints ? pg.tint11 : pg.tint;
            const float* c01 = pg.has_corner_tints ? pg.tint01 : pg.tint;

            GlyphVertexGPU v00 = make_v(p00, sl.u0, sl.v0, 0.0f, 0.0f, c00);
            GlyphVertexGPU v10 = make_v(p10, sl.u1, sl.v0, 1.0f, 0.0f, c10);
            GlyphVertexGPU v11 = make_v(p11, sl.u1, sl.v1, 1.0f, 1.0f, c11);
            GlyphVertexGPU v01 = make_v(p01, sl.u0, sl.v1, 0.0f, 1.0f, c01);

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

    const float ref_range_px = (std::max)(clamp_f(req.font_size, 8.0f, 1024.0f) / 6.0f, 4.0f);
    const float px_to_norm   = 0.5f / ref_range_px;

    CBMtsdfDraw cbd{};
    cbd.screen_info[0]    = 1.0f / static_cast<float>(width);
    cbd.screen_info[1]    = 1.0f / static_cast<float>(height);
    cbd.screen_info[2]    = static_cast<float>(kMtsdfAtlasSize);
    cbd.screen_info[3]    = active_mtsdf_px_range(m_atlas_tile_size);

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
    auto draw_pass_range = [&](uint32_t pass_mode, float dx, float dy, bool inc_col, size_t b0, size_t b1) -> bool {
        build_quad_verts_range(b0, b1, dx, dy, inc_col, verts);
        if (verts.empty()) return true;
        size_t bytes = verts.size() * sizeof(GlyphVertexGPU);
        if (!ensure_glyph_vb_locked(bytes)) return false;
        D3D11_MAPPED_SUBRESOURCE mv{};
        if (FAILED(ctx->Map(m_glyph_vb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mv))) return false;
        std::memcpy(mv.pData, verts.data(), bytes);
        ctx->Unmap(m_glyph_vb.Get(), 0);

        cbd.pass_params[0] = static_cast<float>(pass_mode);
        if (!update_cb(ctx, m_cb_mtsdf_draw.Get(), &cbd, sizeof(cbd))) return false;

        UINT stride = sizeof(GlyphVertexGPU);
        UINT offset = 0;
        ID3D11Buffer* vb = m_glyph_vb.Get();
        ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
        ctx->Draw(static_cast<UINT>(verts.size()), 0);
        ++out_draws;
        return true;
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

    // Outer loop over batches guarantees EVERY batch is baked strictly ONCE (zero 3x pass thrashing!).
    for (const auto& br : batches) {
        bake_batch_range(br.first, br.second);
        bind_mtsdf_draw_pipeline();
        for (const auto& ps : passes) {
            if (!draw_pass_range(ps.mode, ps.dx, ps.dy, true, br.first, br.second)) return false;
        }
    }

    return true;
}

bool VectorGpuRenderer::render(ID3D11Texture2D* target_tex, const VectorRequest& req) {
    if (!g_cfg_enabled.load(std::memory_order_relaxed)) return false;
    if (!target_tex) return false;
    const auto t_cpu_start = std::chrono::high_resolution_clock::now();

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

    ResolveScratch final_color;
    D3D11StateGuard guard(ctx.Get());

    // Execute deferred hazard unbind + Flush() after cache purge / eviction (NEVER ClearState()!)
    if (m_pending_flush.exchange(false, std::memory_order_acq_rel)) {
        guard.flush_vram_reclaim();
    }

    int draw_calls = 0;
    bool ok = false;
    {
        aul2box_bus::ScopedGpuTimer gpu_timer(m_gpu_timer, dev.Get(), ctx.Get());

        if (req.op == VectorOp::MtsdfText) {
            ok = render_mtsdf_text_locked(ctx.Get(), guard, target_desc.Width, target_desc.Height, req.text, draw_calls);
        } else if (req.op == VectorOp::ParametricShape) {
            VectorScene sc;
            build_parametric_shape_scene(req.shape, static_cast<float>(req.object_time), sc);
            PathModifierParams mods = req.shape.mods;
            mods.wiggle_phase = static_cast<float>(req.object_time) * req.shape.wiggle_speed;
            TessellatedMesh2D mesh;
            tessellate_vector_scene(sc, static_cast<int>(target_desc.Width), static_cast<int>(target_desc.Height),
                                    mods, req.shape.pos_x, req.shape.pos_y, req.shape.scale, req.shape.rotate_deg,
                                    1.0f, 1.0f, mesh);
            ok = render_vector_mesh_locked(ctx.Get(), guard, target_desc.Width, target_desc.Height, mesh, draw_calls);
        } else {
            const auto& sl = req.svg_lottie;
            const double eval_t = sl.use_manual_t ? static_cast<double>(sl.manual_time) : req.object_time;

            VectorScene sc;
            bool loaded       = false;
            bool is_static_svg = false;
            uint64_t src_hash = 0;
            FileStamp src_stamp{};

            if (!sl.svg_text.empty()) {
                loaded = parse_or_get_svg_text_cpu(sl.svg_text, sc, &src_hash);
                if (loaded) is_static_svg = (std::abs(sl.mods.wiggle_amp) < 1e-4f);
            } else if (!sl.file_path.empty()) {
                std::wstring ext = get_lower_ext_w(sl.file_path);
                if (ext == L".json" || ext == L".lottie") {
                    auto doc = load_or_get_lottie_cpu(sl.file_path);
                    if (doc) loaded = evaluate_lottie_scene(*doc, eval_t, sl.speed, sl.loop_mode, sc);
                } else {
                    loaded = load_or_get_svg_cpu(sl.file_path, sc, &src_stamp, &src_hash);
                    if (loaded) {
                        is_static_svg = (std::abs(sl.mods.wiggle_amp) < 1e-4f);
                    } else {
                        auto doc = load_or_get_lottie_cpu(sl.file_path);
                        if (doc) loaded = evaluate_lottie_scene(*doc, eval_t, sl.speed, sl.loop_mode, sc);
                    }
                }
            }
            if (!loaded) {
                build_preset_scene(sl.preset, static_cast<float>(eval_t * sl.speed), sc);
            }

            if (is_static_svg) {
                StaticMeshKey key = build_static_mesh_key(
                    src_hash, src_stamp, target_desc.Width, target_desc.Height,
                    sl.mods, sl.pos_x, sl.pos_y, sl.scale, sl.rotate_deg, sl.hdr_boost, sl.opacity);

                auto it = m_static_mesh_cache.find(key);
                if (it != m_static_mesh_cache.end()) {
                    it->second.tick = ++m_static_mesh_tick;
                    m_svg_cache_hits.fetch_add(1, std::memory_order_relaxed);
                    ok = render_vector_mesh_buffers_locked(
                        ctx.Get(), guard, target_desc.Width, target_desc.Height,
                        it->second.batches, it->second.vb.Get(), it->second.ib.Get(), draw_calls);
                } else {
                    m_svg_tess_count.fetch_add(1, std::memory_order_relaxed);
                    TessellatedMesh2D mesh;
                    tessellate_vector_scene(sc, static_cast<int>(target_desc.Width), static_cast<int>(target_desc.Height),
                                            sl.mods, sl.pos_x, sl.pos_y, sl.scale, sl.rotate_deg,
                                            sl.hdr_boost, sl.opacity, mesh);

                    if (!mesh.vertices.empty() && !mesh.indices.empty() && !mesh.batches.empty()) {
                        D3D11_BUFFER_DESC vbd{};
                        vbd.ByteWidth = static_cast<UINT>(mesh.vertices.size() * sizeof(VecVertexGPU));
                        vbd.Usage     = D3D11_USAGE_IMMUTABLE;
                        vbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
                        D3D11_SUBRESOURCE_DATA vsd{ mesh.vertices.data(), 0, 0 };

                        D3D11_BUFFER_DESC ibd{};
                        ibd.ByteWidth = static_cast<UINT>(mesh.indices.size() * sizeof(uint32_t));
                        ibd.Usage     = D3D11_USAGE_IMMUTABLE;
                        ibd.BindFlags = D3D11_BIND_INDEX_BUFFER;
                        D3D11_SUBRESOURCE_DATA isd{ mesh.indices.data(), 0, 0 };

                        ComPtr<ID3D11Buffer> ivb, iib;
                        if (SUCCEEDED(m_device->CreateBuffer(&vbd, &vsd, ivb.GetAddressOf())) &&
                            SUCCEEDED(m_device->CreateBuffer(&ibd, &isd, iib.GetAddressOf()))) {
                            while (m_static_mesh_cache.size() >= kMaxStaticMeshes) {
                                auto oldest = m_static_mesh_cache.begin();
                                for (auto cit = m_static_mesh_cache.begin(); cit != m_static_mesh_cache.end(); ++cit) {
                                    if (cit->second.tick < oldest->second.tick) oldest = cit;
                                }
                                m_static_mesh_bytes -= (std::min)(m_static_mesh_bytes, oldest->second.gpu_bytes);
                                m_static_mesh_cache.erase(oldest);
                            }
                            CachedStaticMesh cm{};
                            cm.tick      = ++m_static_mesh_tick;
                            cm.gpu_bytes = static_cast<uint64_t>(vbd.ByteWidth) + static_cast<uint64_t>(ibd.ByteWidth);
                            cm.batches   = std::move(mesh.batches);
                            cm.vb        = std::move(ivb);
                            cm.ib        = std::move(iib);
                            m_static_mesh_bytes += cm.gpu_bytes;
                            auto ins = m_static_mesh_cache.emplace(key, std::move(cm));
                            ok = render_vector_mesh_buffers_locked(
                                ctx.Get(), guard, target_desc.Width, target_desc.Height,
                                ins.first->second.batches, ins.first->second.vb.Get(), ins.first->second.ib.Get(), draw_calls);
                        } else {
                            ok = render_vector_mesh_locked(ctx.Get(), guard, target_desc.Width, target_desc.Height, mesh, draw_calls);
                        }
                    } else {
                        ok = render_vector_mesh_locked(ctx.Get(), guard, target_desc.Width, target_desc.Height, mesh, draw_calls);
                    }
                }
            } else {
                PathModifierParams mods = sl.mods;
                mods.wiggle_phase = static_cast<float>(eval_t * sl.speed * 2.0);
                TessellatedMesh2D mesh;
                tessellate_vector_scene(sc, static_cast<int>(target_desc.Width), static_cast<int>(target_desc.Height),
                                        mods, sl.pos_x, sl.pos_y, sl.scale, sl.rotate_deg,
                                        sl.hdr_boost, sl.opacity, mesh);
                ok = render_vector_mesh_locked(ctx.Get(), guard, target_desc.Width, target_desc.Height, mesh, draw_calls);
            }
        }

        guard.unbind_hazards();

        if (ok) {
            // Resolve 4xMSAA HDR FP16 directly into AviUtl2 Target Texture (Runtime Format Validated!)
            if (target_desc.Format == DXGI_FORMAT_R16G16B16A16_FLOAT && target_desc.SampleDesc.Count == 1) {
                if (m_msaa_samples > 1) {
                    ctx->ResolveSubresource(target_tex, 0, m_msaa_color.Get(), 0, DXGI_FORMAT_R16G16B16A16_FLOAT);
                } else {
                    ctx->CopySubresourceRegion(target_tex, 0, 0, 0, 0, m_msaa_color.Get(), 0, nullptr);
                }
            } else if (target_desc.BindFlags & D3D11_BIND_RENDER_TARGET) {
                ID3D11ShaderResourceView* readable = nullptr;
                if (m_msaa_samples > 1) {
                    readable = final_color.resolve(*this, ctx.Get(), m_msaa_color.Get(), 0);
                } else {
                    if (!m_single_color_srv)
                        m_device->CreateShaderResourceView(m_msaa_color.Get(), nullptr, m_single_color_srv.GetAddressOf());
                    readable = m_single_color_srv.Get();
                }
                ok = readable != nullptr;
                if (ok) {
                    D3D11_RENDER_TARGET_VIEW_DESC rtvd{};
                    rtvd.Format        = resolve_typed_rtv_format(target_desc.Format);
                    rtvd.ViewDimension = (target_desc.SampleDesc.Count > 1) ? D3D11_RTV_DIMENSION_TEXTURE2DMS : D3D11_RTV_DIMENSION_TEXTURE2D;
                    ComPtr<ID3D11RenderTargetView> dst_rtv;
                    if (FAILED(m_device->CreateRenderTargetView(target_tex, &rtvd, dst_rtv.GetAddressOf()))) {
                        ok = false;
                    } else {
                        CBBlitMask cbm{};
                        cbm.blit_mode[0] = 0u;
                        if (!update_cb(ctx.Get(), m_cb_blit_mask.Get(), &cbm, sizeof(cbm))) {
                            ok = false;
                        } else {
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
                            ID3D11Buffer* cbm_arr[1] = { m_cb_blit_mask.Get() };
                            ctx->PSSetConstantBuffers(0, 1, cbm_arr);
                            ID3D11ShaderResourceView* src_srv[1] = { readable };
                            ID3D11SamplerState*       src_smp[1] = { m_samp_linear_clamp.Get() };
                            ctx->PSSetShaderResources(0, 1, src_srv);
                            ctx->PSSetSamplers(0, 1, src_smp);
                            ctx->Draw(3, 0);
                            ++draw_calls;
                        }
                    }
                }
            } else {
                ok = false;
            }
        }
    }

    const auto t_cpu_end = std::chrono::high_resolution_clock::now();
    const double cpu_us  = std::chrono::duration<double, std::micro>(t_cpu_end - t_cpu_start).count();
    uint64_t mask_bytes = 0;
    for (const auto& ml : m_mask_layers) mask_bytes += ml.bytes;
    const uint64_t seg_bytes = static_cast<uint64_t>(m_seg_cap) * sizeof(MtsdfSegmentGPU);
    const double vram_kb = static_cast<double>(m_rt_bytes + mask_bytes + m_atlas_bytes +
                                               m_static_mesh_bytes + m_vec_vb_cap + m_vec_ib_cap +
                                               m_glyph_vb_cap + seg_bytes) / 1024.0;
    aul2box_bus::report_gpu_metrics("TextVec", cpu_us, m_gpu_timer.last_ms(), vram_kb, draw_calls, 0);

    return ok;
}

uint64_t VectorGpuRenderer::evict_memory(bool hard) {
    uint64_t freed = 0;
    {
        std::lock_guard<std::mutex> lk(m_cpu_mtx);
        freed += static_cast<uint64_t>(m_svg_cache.size() + m_svg_text_cache.size() + m_lottie_cache.size()) * 65536ULL;
        m_svg_cache.clear();
        m_svg_text_cache.clear();
        m_lottie_cache.clear();
    }
    m_typo.clear_cache();
    m_stroke_split.clear_cache();

    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    freed += m_static_mesh_bytes;
    release_static_mesh_cache_locked();

    if (hard) {
        for (const auto& ml : m_mask_layers) freed += ml.bytes;
        freed += m_rt_bytes + m_atlas_bytes + m_vec_vb_cap + m_vec_ib_cap + m_glyph_vb_cap +
                 static_cast<uint64_t>(m_seg_cap) * sizeof(MtsdfSegmentGPU);
        release_rt_resources_locked();
        atlas_reset_lru_locked();
        m_mtsdf_atlas_srv.Reset();
        m_mtsdf_atlas_uav.Reset();
        m_mtsdf_atlas.Reset();
        m_mtsdf_raw_srv.Reset();
        m_mtsdf_raw_uav.Reset();
        m_mtsdf_raw_tile.Reset();
        m_atlas_bytes = 0;
        m_vec_vb.Reset();   m_vec_vb_cap   = 0;
        m_vec_ib.Reset();   m_vec_ib_cap   = 0;
        m_glyph_vb.Reset(); m_glyph_vb_cap = 0;
        m_seg_srv.Reset();  m_seg_buf.Reset(); m_seg_cap = 0;
        m_pending_flush.store(true, std::memory_order_release);
    } else {
        // Soft pressure: release mask stack + trim oldest 50% of LRU atlas entries
        for (auto& ml : m_mask_layers) {
            freed += ml.bytes;
            ml.reset();
        }
        for (auto& local : m_resolve_fallback) {
            if (!local.texture) continue;
            const uint64_t bytes = uint64_t(m_rt_width) * m_rt_height * 8;
            freed += bytes;
            m_rt_bytes -= (std::min)(m_rt_bytes, bytes);
            local = {};
        }
        size_t trim = m_atlas_map.size() / 2;
        while (trim > 0 && m_lru_tail >= 0) {
            const uint32_t s = static_cast<uint32_t>(m_lru_tail);
            lru_detach_locked(s);
            const uint64_t k = m_slot_owner[s];
            if (k != 0) m_atlas_map.erase(k);
            m_slot_owner[s] = 0;
            m_free_slots.push_back(s);
            --trim;
        }
        m_pending_flush.store(true, std::memory_order_release);
    }
    return freed;
}

void VectorGpuRenderer::clear_cache() {
    {
        std::lock_guard<std::mutex> lk(m_cpu_mtx);
        m_svg_cache.clear();
        m_svg_text_cache.clear();
        m_lottie_cache.clear();
    }
    m_typo.clear_cache();
    m_stroke_split.clear_cache();
    {
        std::lock_guard<std::mutex> lk(m_gpu_mtx);
        release_static_mesh_cache_locked();
        atlas_reset_lru_locked();
        release_rt_resources_locked();
        m_pending_flush.store(true, std::memory_order_release);
    }
}

void VectorGpuRenderer::apply_settings() {
    m_typo.enforce_cache_limit();
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    const uint32_t desired_tile = active_mtsdf_tile_size();
    if (m_atlas_tile_size != desired_tile) {
        m_mtsdf_raw_srv.Reset();
        m_mtsdf_raw_uav.Reset();
        m_mtsdf_raw_tile.Reset();
        m_atlas_tile_size = desired_tile;
        m_atlas_grid      = kMtsdfAtlasSize / desired_tile;
        m_atlas_slots     = (std::min)(m_atlas_grid * m_atlas_grid, kMaxAtlasSlots);
        m_atlas_bytes     = m_mtsdf_atlas ? (static_cast<uint64_t>(kMtsdfAtlasSize) * kMtsdfAtlasSize * 8ULL) : 0ULL;
        atlas_reset_lru_locked();
        m_pending_flush.store(true, std::memory_order_release);
    } else {
        const uint32_t effective_cap = (std::max)(1u, (std::min)(m_atlas_slots, static_cast<uint32_t>(active_glyph_cache_max())));
        atlas_trim_to_cap_locked(effective_cap);
    }
}

void VectorGpuRenderer::shutdown() {
    {
        std::lock_guard<std::mutex> lk(m_cpu_mtx);
        m_svg_cache.clear();
        m_svg_text_cache.clear();
        m_lottie_cache.clear();
    }
    m_typo.shutdown();
    m_stroke_split.shutdown();
    {
        std::lock_guard<std::mutex> lk(m_gpu_mtx);
        release_device_resources_locked();
    }
}

uint64_t VectorGpuRenderer::vram_used_bytes() const noexcept {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    uint64_t mask_bytes = 0;
    for (const auto& ml : m_mask_layers) mask_bytes += ml.bytes;
    return m_rt_bytes + mask_bytes + m_atlas_bytes + m_static_mesh_bytes +
           m_vec_vb_cap + m_vec_ib_cap + m_glyph_vb_cap +
           static_cast<uint64_t>(m_seg_cap) * sizeof(MtsdfSegmentGPU);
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
    return static_cast<int>(m_svg_cache.size() + m_svg_text_cache.size() + m_lottie_cache.size());
}

int VectorGpuRenderer::atlas_bake_count() const noexcept {
    return m_atlas_bake_count.load(std::memory_order_relaxed);
}

int VectorGpuRenderer::atlas_evict_count() const noexcept {
    return m_atlas_evict_count.load(std::memory_order_relaxed);
}

int VectorGpuRenderer::svg_tess_count() const noexcept {
    return m_svg_tess_count.load(std::memory_order_relaxed);
}

int VectorGpuRenderer::svg_cache_hits() const noexcept {
    return m_svg_cache_hits.load(std::memory_order_relaxed);
}

double VectorGpuRenderer::last_gpu_ms() const noexcept {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    return m_gpu_timer.last_ms();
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

bool VectorGpuRenderer::colrv1_available() noexcept {
    m_typo.ensure_initialized();
    return m_typo.colrv1_available();
}

std::shared_ptr<const StrokeSplitData> VectorGpuRenderer::split_text_strokes_cpu(
    const std::wstring& text,
    const std::wstring& font_name,
    float               font_size,
    float               weight,
    bool                italic,
    int                 split_mode)
{
    return m_stroke_split.get_or_split(m_typo, text, font_name, font_size, weight, italic, split_mode);
}

bool VectorGpuRenderer::render_stroke_units_cpu(
    uint8_t*                   dst_rgba,
    int                        w,
    int                        h,
    const std::wstring&        text,
    const std::wstring&        font_name,
    float                      font_size,
    float                      weight,
    bool                       italic,
    int                        split_mode,
    uint8_t                    base_r,
    uint8_t                    base_g,
    uint8_t                    base_b,
    const StrokeUnitTransform* xforms,
    size_t                     xform_count,
    float                      origin_x,
    float                      origin_y)
{
    auto data = m_stroke_split.get_or_split(m_typo, text, font_name, font_size, weight, italic, split_mode);
    if (!data) return false;
    return StrokeSplitEngine::render_units(dst_rgba, w, h, *data, base_r, base_g, base_b,
                                           xforms, xform_count, origin_x, origin_y);
}

int VectorGpuRenderer::cached_stroke_split_count() const noexcept {
    return m_stroke_split.cached_count();
}

}
