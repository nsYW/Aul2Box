#include "common_audio.hpp"
#include "../../PublicSDK/frame_graph.hpp"
#include "spectrum_hdr_dxbc.hpp"

namespace saudio {
namespace {
using Microsoft::WRL::ComPtr;

struct SpectrumParams {
    float boost, pulse;
    UINT mode, padding;
};
static_assert(sizeof(SpectrumParams) == 16);

struct SpectrumPipeline {
    ID3D11Device* device = nullptr;
    ComPtr<ID3D11ComputeShader> shader;
    ComPtr<ID3D11Buffer> constants;

    bool prepare(ID3D11Device* dev) noexcept {
        if (device == dev) return true;
        D3D11_BUFFER_DESC cb{};
        cb.ByteWidth = sizeof(SpectrumParams);
        cb.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        cb.Usage = D3D11_USAGE_DYNAMIC;
        cb.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        SpectrumPipeline next;
        if (FAILED(dev->CreateComputeShader(g_spectrum_hdr_cs_dxbc, sizeof(g_spectrum_hdr_cs_dxbc),
                                            nullptr, next.shader.GetAddressOf())) ||
            FAILED(dev->CreateBuffer(&cb, nullptr, next.constants.GetAddressOf()))) return false;
        next.device = dev;
        *this = std::move(next);
        return true;
    }
};

std::mutex spectrum_mutex;
SpectrumPipeline* pipeline = nullptr; // released by UninitializePlugin, outside DllMain
bool spectrum_enabled = false;

DXGI_FORMAT typed_format(DXGI_FORMAT format) noexcept {
    switch (format) {
    case DXGI_FORMAT_R16G16B16A16_TYPELESS:
    case DXGI_FORMAT_R16G16B16A16_FLOAT: return DXGI_FORMAT_R16G16B16A16_FLOAT;
    case DXGI_FORMAT_R32G32B32A32_TYPELESS:
    case DXGI_FORMAT_R32G32B32A32_FLOAT: return DXGI_FORMAT_R32G32B32A32_FLOAT;
    case DXGI_FORMAT_R8G8B8A8_TYPELESS:
    case DXGI_FORMAT_R8G8B8A8_UNORM: return DXGI_FORMAT_R8G8B8A8_UNORM;
    case DXGI_FORMAT_R10G10B10A2_TYPELESS:
    case DXGI_FORMAT_R10G10B10A2_UNORM: return DXGI_FORMAT_R10G10B10A2_UNORM;
    case DXGI_FORMAT_R16G16B16A16_UNORM: return format;
    default: return DXGI_FORMAT_UNKNOWN;
    }
}

bool belongs_to(ID3D11DeviceChild* child, ID3D11Device* dev) noexcept {
    ComPtr<ID3D11Device> owner;
    child->GetDevice(owner.GetAddressOf());
    return owner.Get() == dev;
}

bool valid_view(ID3D11Resource* resource, ID3D11Device* dev, UINT w, UINT h) noexcept {
    if (!resource || !belongs_to(resource, dev)) return false;
    D3D11_RESOURCE_DIMENSION kind{};
    resource->GetType(&kind);
    if (kind != D3D11_RESOURCE_DIMENSION_TEXTURE2D) return false;
    D3D11_TEXTURE2D_DESC desc{};
    static_cast<ID3D11Texture2D*>(resource)->GetDesc(&desc);
    return desc.Width == w && desc.Height == h && desc.SampleDesc.Count == 1;
}

bool dispatch(ID3D11Device* dev, ID3D11DeviceContext* ctx, ID3D11ShaderResourceView* input,
              ID3D11UnorderedAccessView* output, UINT w, UINT h, const SpectrumParams& params) {
    if (!input || !output || params.mode > 1 || !std::isfinite(params.boost) || !std::isfinite(params.pulse))
        return false;
    std::unique_lock<std::mutex> lock(spectrum_mutex, std::try_to_lock);
    if (!lock || !spectrum_enabled) return false;
    if (!pipeline) pipeline = new SpectrumPipeline;
    if (!pipeline->prepare(dev)) return false;
    auto* cb = pipeline->constants.Get();
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(ctx->Map(cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return false;
    std::memcpy(mapped.pData, &params, sizeof(params));
    ctx->Unmap(cb, 0);

    ctx->CSSetShader(pipeline->shader.Get(), nullptr, 0);
    ctx->CSSetConstantBuffers(0, 1, &cb);
    ctx->CSSetShaderResources(0, 1, &input);
    ctx->CSSetUnorderedAccessViews(0, 1, &output, nullptr);
    ctx->Dispatch((w + 15u) / 16u, (h + 15u) / 16u, 1);
    output = nullptr;
    input = nullptr;
    cb = nullptr;
    ctx->CSSetUnorderedAccessViews(0, 1, &output, nullptr);
    ctx->CSSetShaderResources(0, 1, &input);
    ctx->CSSetConstantBuffers(0, 1, &cb);
    ctx->CSSetShader(nullptr, nullptr, 0);
    return true;
}
} // namespace

void set_spectrum_enabled(bool enabled) {
    std::lock_guard<std::mutex> lock(spectrum_mutex);
    spectrum_enabled = enabled;
    if (!enabled) {
        delete pipeline;
        pipeline = nullptr;
    }
}

// GfxCore owns the immediate context guard around the entire sequence.
extern "C" bool AudioKit_SpectrumPassV1(ID3D11Device* dev, ID3D11DeviceContext* ctx,
    ID3D11ShaderResourceView* input, ID3D11UnorderedAccessView* output, UINT w, UINT h,
    float boost, float pulse, UINT mode) noexcept {
    try {
        if (!saudio::is_audiokit_enabled()) return false;
        if (!dev || !ctx || !input || !output || !w || !h ||
            ctx->GetType() != D3D11_DEVICE_CONTEXT_IMMEDIATE || !belongs_to(ctx, dev)) return false;
        D3D11_SHADER_RESOURCE_VIEW_DESC src{};
        D3D11_UNORDERED_ACCESS_VIEW_DESC dst{};
        input->GetDesc(&src);
        output->GetDesc(&dst);
        if (src.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2D || src.Texture2D.MostDetailedMip ||
            dst.ViewDimension != D3D11_UAV_DIMENSION_TEXTURE2D || dst.Texture2D.MipSlice ||
            typed_format(src.Format) == DXGI_FORMAT_UNKNOWN || typed_format(dst.Format) == DXGI_FORMAT_UNKNOWN)
            return false;
        ComPtr<ID3D11Resource> a, b;
        input->GetResource(a.GetAddressOf());
        output->GetResource(b.GetAddressOf());
        if (a.Get() == b.Get() || !valid_view(a.Get(), dev, w, h) || !valid_view(b.Get(), dev, w, h))
            return false;
        return dispatch(dev, ctx, input, output, w, h, { boost, pulse, mode, 0 });
    } catch (...) { return false; }
}

extern "C" bool AudioKit_SpectrumV1(ID3D11Device* dev, ID3D11DeviceContext* ctx,
    ID3D11Texture2D* image, float boost, float pulse, UINT mode) noexcept {
    try {
        if (!dev || !ctx || !image || ctx->GetType() != D3D11_DEVICE_CONTEXT_IMMEDIATE ||
            !belongs_to(ctx, dev) || !belongs_to(image, dev)) return false;
        D3D11_TEXTURE2D_DESC desc{};
        image->GetDesc(&desc);
        const DXGI_FORMAT format = typed_format(desc.Format);
        if (format == DXGI_FORMAT_UNKNOWN || desc.Usage != D3D11_USAGE_DEFAULT ||
            desc.ArraySize != 1 || desc.SampleDesc.Count != 1 || desc.MipLevels != 1) return false;
        aul2box::SurfaceLease result;
        if (!result.acquire(dev, desc.Width, desc.Height, format)) return false;
        aul2box::FrameGraph graph(dev, ctx, image, desc, format, aul2box::TexturePass::ReadOnly);
        if (!dispatch(dev, ctx, graph.input, result->uav, desc.Width, desc.Height, { boost, pulse, mode, 0 }))
            return false;
        ctx->CopySubresourceRegion(image, 0, 0, 0, 0, result->texture, 0, nullptr);
        return true;
    } catch (...) { return false; }
}
} // namespace saudio
