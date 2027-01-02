#pragma once
#include <d3d11.h>
#include <wrl/client.h>

namespace aul2box {

enum class TexturePass { ReadOnly, Filter, SeparateReadWrite, WriteOnly };

// Views borrow the host's current frame only. A single dispatch must never
// bind that same subresource for both reading and writing.
struct HostTextureViews {
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> input;
    Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> output;

    HostTextureViews(ID3D11Device* device, ID3D11Texture2D* texture,
                     const D3D11_TEXTURE2D_DESC& desc, DXGI_FORMAT format,
                     TexturePass pass = TexturePass::Filter) noexcept {
        if (!device || !texture || desc.Usage != D3D11_USAGE_DEFAULT || desc.SampleDesc.Count != 1 ||
            desc.ArraySize != 1 || desc.MipLevels != 1) return;
        if (desc.Format != format) {
            switch (desc.Format) {
            case DXGI_FORMAT_R8G8B8A8_TYPELESS:
            case DXGI_FORMAT_R10G10B10A2_TYPELESS:
            case DXGI_FORMAT_R16G16B16A16_TYPELESS:
            case DXGI_FORMAT_R32G32B32A32_TYPELESS:
                break;
            default: return;
            }
        }
        if (pass!=TexturePass::WriteOnly && (desc.BindFlags & D3D11_BIND_SHADER_RESOURCE)) {
            D3D11_SHADER_RESOURCE_VIEW_DESC view{};
            view.Format = format;
            view.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
            view.Texture2D.MipLevels = 1;
            device->CreateShaderResourceView(texture, &view, input.GetAddressOf());
        }
        if (pass == TexturePass::ReadOnly || (input && pass == TexturePass::Filter)) return;
        if (desc.BindFlags & D3D11_BIND_UNORDERED_ACCESS) {
            D3D11_UNORDERED_ACCESS_VIEW_DESC view{};
            view.Format = format;
            view.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2D;
            device->CreateUnorderedAccessView(texture, &view, output.GetAddressOf());
        }
    }
};

} // namespace aul2box
