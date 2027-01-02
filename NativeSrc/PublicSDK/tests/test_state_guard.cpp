#include <initializer_list>
#include "d3d11_state_guard.hpp"
#include "host_texture_views.hpp"
#include <cstdio>
using Microsoft::WRL::ComPtr;
int main(){
 ComPtr<ID3D11Device> dev; ComPtr<ID3D11DeviceContext> ctx;
 if(FAILED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&dev,nullptr,&ctx)))return 1;
 D3D11_TEXTURE2D_DESC d={};
 d.Width=8;d.Height=8;d.MipLevels=1;d.ArraySize=1;d.SampleDesc.Count=1;
 d.Format=DXGI_FORMAT_R32_FLOAT;d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_UNORDERED_ACCESS;
 ComPtr<ID3D11Texture2D> tex;ComPtr<ID3D11ShaderResourceView> srv;ComPtr<ID3D11UnorderedAccessView> uav;
 if(FAILED(dev->CreateTexture2D(&d,nullptr,&tex))||FAILED(dev->CreateShaderResourceView(tex.Get(),nullptr,&srv))||FAILED(dev->CreateUnorderedAccessView(tex.Get(),nullptr,&uav)))return 2;
 for (UINT i: {0u,15u,16u,31u,127u}) {
  ctx->PSSetShaderResources(i,1,srv.GetAddressOf());
  {aul2box_bus::D3D11StateGuard g(ctx.Get());ctx->CSSetUnorderedAccessViews(0,1,uav.GetAddressOf(),nullptr);}
  ComPtr<ID3D11ShaderResourceView> restored;
  ctx->PSGetShaderResources(i,1,&restored);
  printf("PS SRV slot %u restored=%d\n",i,(int)(restored==srv));
  if(restored!=srv) return 3;
  ID3D11ShaderResourceView* none=nullptr;ctx->PSSetShaderResources(i,1,&none);
 }
 ctx->OMSetRenderTargetsAndUnorderedAccessViews(0,nullptr,nullptr,3,1,uav.GetAddressOf(),nullptr);
 { aul2box_bus::D3D11StateGuard guard(ctx.Get()); }
 ComPtr<ID3D11UnorderedAccessView> saved;
 ctx->OMGetRenderTargetsAndUnorderedAccessViews(0,nullptr,nullptr,3,1,&saved);
 if (saved!=uav) return 4;
 ID3D11UnorderedAccessView* null_uav=nullptr;
 ctx->OMSetRenderTargetsAndUnorderedAccessViews(0,nullptr,nullptr,3,1,&null_uav,nullptr);

 // Verify RTV-only restoration path (no OM UAVs bound)
 D3D11_TEXTURE2D_DESC rd={};
 rd.Width=8;rd.Height=8;rd.MipLevels=1;rd.ArraySize=1;rd.SampleDesc.Count=1;
 rd.Format=DXGI_FORMAT_R8G8B8A8_UNORM;rd.BindFlags=D3D11_BIND_RENDER_TARGET;
 ComPtr<ID3D11Texture2D> rtex;ComPtr<ID3D11RenderTargetView> rtv;
 if(FAILED(dev->CreateTexture2D(&rd,nullptr,&rtex))||FAILED(dev->CreateRenderTargetView(rtex.Get(),nullptr,&rtv))) return 5;
 ctx->OMSetRenderTargets(1,rtv.GetAddressOf(),nullptr);
 {
  aul2box_bus::D3D11StateGuard guard(ctx.Get());
  guard.unbind_compute_io();
 }
 ComPtr<ID3D11RenderTargetView> saved_rtv;
 ctx->OMGetRenderTargets(1,&saved_rtv,nullptr);
 if(saved_rtv!=rtv) return 6;
 ctx->OMSetRenderTargets(0,nullptr,nullptr);

 // Verify CS UAV capture/unbind/restore
 ctx->CSSetUnorderedAccessViews(0,1,uav.GetAddressOf(),nullptr);
 {
  aul2box_bus::D3D11StateGuard guard(ctx.Get());
  ComPtr<ID3D11UnorderedAccessView> inside;
  ctx->CSGetUnorderedAccessViews(0,1,&inside);
  if(inside!=nullptr) return 7;
 }
 ComPtr<ID3D11UnorderedAccessView> restored_cs_uav;
 ctx->CSGetUnorderedAccessViews(0,1,&restored_cs_uav);
 if(restored_cs_uav!=uav) return 8;
 ctx->CSSetUnorderedAccessViews(0,1,&null_uav,nullptr);

 // Verify null context guard & HostTextureViews null guards
 {
  aul2box_bus::D3D11StateGuard null_guard(nullptr);
  null_guard.unbind_hazards();
  null_guard.unbind_compute_io();
  null_guard.flush_vram_reclaim();
 }
 {
  aul2box::HostTextureViews hv(nullptr,nullptr,d,d.Format);
  if(hv.input || hv.output) return 9;
 }
 return 0;
}
