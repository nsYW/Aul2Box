#pragma once
#include "lens_textures.hpp"
#include <d3d11.h>
#include <wrl/client.h>
namespace gfxcore::lens {
// Private device, never mutate host render state from a menu callback.
struct Preview {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    static constexpr int width=480,height=270;
    Ptr<ID3D11Device> dev;
    Ptr<ID3D11DeviceContext> ctx;
    Ptr<ID3D11VertexShader> vs;
    Ptr<ID3D11PixelShader> ps;
    Ptr<ID3D11Buffer> cb;
    Ptr<ID3D11Texture2D> tex[3],download;
    Ptr<ID3D11RenderTargetView> out[3];
    Ptr<ID3D11ShaderResourceView> in[2];
    TextureBank images;
    std::vector<uint32_t> pixels=std::vector<uint32_t>(width*height);
    bool init(const void* vert,size_t nv,const void* frag,size_t nf) {
        D3D_FEATURE_LEVEL level=D3D_FEATURE_LEVEL_11_0;
        for(auto driver:{D3D_DRIVER_TYPE_HARDWARE,D3D_DRIVER_TYPE_WARP})
            if(SUCCEEDED(D3D11CreateDevice(nullptr,driver,nullptr,0,&level,1,D3D11_SDK_VERSION,
                                            &dev,nullptr,&ctx))) break;
        if(!dev || FAILED(dev->CreateVertexShader(vert,nv,nullptr,&vs)) ||
           FAILED(dev->CreatePixelShader(frag,nf,nullptr,&ps))) return false;
        D3D11_BUFFER_DESC b{};
        b.ByteWidth=4096; b.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        if(FAILED(dev->CreateBuffer(&b,nullptr,&cb))) return false;
        D3D11_TEXTURE2D_DESC d{};
        d.Width=width; d.Height=height; d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
        d.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
        for(int i=0;i<3;++i) {
            d.Format=i<2?DXGI_FORMAT_R16G16B16A16_FLOAT:DXGI_FORMAT_B8G8R8A8_UNORM;
            if(FAILED(dev->CreateTexture2D(&d,nullptr,&tex[i]))||
               FAILED(dev->CreateRenderTargetView(tex[i].Get(),nullptr,&out[i]))||
               (i<2 && FAILED(dev->CreateShaderResourceView(tex[i].Get(),nullptr,&in[i])))) return false;
        }
        d.Usage=D3D11_USAGE_STAGING; d.BindFlags=0; d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        if(FAILED(dev->CreateTexture2D(&d,nullptr,&download))) return false;
        D3D11_VIEWPORT view{0,0,width,height,0,1};
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->RSSetViewports(1,&view);
        ctx->VSSetShader(vs.Get(),nullptr,0);
        ctx->PSSetShader(ps.Get(),nullptr,0);
        ctx->PSSetConstantBuffers(0,1,cb.GetAddressOf());
        return true;
    }
    bool render(const Stack& s,float x,float y) {
        if(!download) return false;
        const auto active=visible(s);
        if(active.empty()){std::fill(pixels.begin(),pixels.end(),0u);return true;}
        for(size_t start=0;start<active.size();start+=batch) {
            size_t count=std::min(batch,active.size()-start);
            const bool last=start+count==active.size();
            float args[1024]={width,height,x,y,0,0,.8f,.75f,1,1,1,float(count),
                              float(start!=0),float(last),0,0};
            for(size_t j=0;j<count;++j) {
                auto packed=gpu_row(active[start+j]);
                std::copy_n(packed.data(),32,args+16+32*j);
            }
            auto* atlas=images.prepare(dev.Get(),ctx.Get(),args,16+count*32);
            ctx->PSSetShaderResources(1,1,&atlas);
            ctx->UpdateSubresource(cb.Get(),0,nullptr,args,0,0);
            auto index=(start/batch)%2;
            auto* target=out[last?2:index].Get();
            ctx->OMSetRenderTargets(1,&target,nullptr);
            if(start) ctx->PSSetShaderResources(0,1,in[1-index].GetAddressOf());
            ctx->Draw(3,0);
            ID3D11ShaderResourceView* none=nullptr;
            ctx->PSSetShaderResources(0,1,&none);
            ctx->PSSetShaderResources(1,1,&none);
        }
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        ctx->CopyResource(download.Get(),tex[2].Get());
        D3D11_MAPPED_SUBRESOURCE m{};
        if(FAILED(ctx->Map(download.Get(),0,D3D11_MAP_READ,0,&m))) return false;
        for(UINT j=0;j<height;++j)
            std::memcpy(pixels.data()+j*width,static_cast<const BYTE*>(m.pData)+j*m.RowPitch,width*4);
        ctx->Unmap(download.Get(),0);
        return true;
    }
};
bool init_preview(Preview& p);
} // namespace gfxcore::lens
