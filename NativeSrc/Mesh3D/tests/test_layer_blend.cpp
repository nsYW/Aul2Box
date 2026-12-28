// Run from the repository root or pass an absolute path to layer_blend.hlsli.
// Only the test harness uses the runtime shader compiler.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../src/layer_blend.hpp"
#include "../../PublicSDK/tests/d3d11_test_device.hpp"
#include <DirectXPackedVector.h>
#include <d3dcompiler.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {
using Microsoft::WRL::ComPtr;
using namespace DirectX::PackedVector;
using Pixel = std::array<HALF,4>;
constexpr UINT width = 4096, modes = 13;

// Reference computes on unassociated colors with explicit alpha divisions.
double channel(int op, double s, double d, double luma_delta) {
    switch (op) {
        case 0: return s;
        case 1: return d+s;
        case 2: return d-s;
        case 3: return d*s;
        case 4: return 1-(1-d)*(1-s);
        case 5: return d<.5 ? 2*d*s : 1-2*(1-d)*(1-s);
        case 6: return std::max(d,s);
        case 7: return std::min(d,s);
        case 8: return d+luma_delta;
        case 9: return s-luma_delta;
        case 10: return std::max(0.,std::max(0.,s)+std::max(0.,d)-1);
        case 11: return std::clamp(d+2*s-1,0.,2.);
        default: return std::abs(d-s);
    }
}

Pixel pattern(UINT color, UINT coverage) {
    constexpr float values[] = {-.25f,0,.125f,.375f,.5f,.75f,1,1.5f};
    constexpr float alpha[] = {0,1.f/16384,.125f,.375f,.5f,.75f,.875f,1};
    const float a = alpha[coverage];
    if (!a && color==7)
        return {XMConvertFloatToHalf(.5f),XMConvertFloatToHalf(.25f),XMConvertFloatToHalf(1.f),0};
    return {XMConvertFloatToHalf(a*values[color]),XMConvertFloatToHalf(a*values[(color+5)%8]),
            XMConvertFloatToHalf(a*values[(color+3)%8]),XMConvertFloatToHalf(a)};
}

bool compare(const Pixel& src, const Pixel& dst, const Pixel& out, int op) {
    const double a=XMConvertHalfToFloat(src[3]), b=XMConvertHalfToFloat(dst[3]);
    if (!a || !b) {
        if (XMConvertFloatToHalf(float(a+b))!=out[3]) return false;
        for (int i=0;i<3;++i) {
            const double value=XMConvertHalfToFloat(src[i])+(1-a)*XMConvertHalfToFloat(dst[i]);
            const auto expected=XMConvertFloatToHalf(float(value));
            if (XMConvertHalfToFloat(out[i])!=XMConvertHalfToFloat(expected) &&
                std::abs(int(expected)-int(out[i]))>1) return false;
        }
        return true;
    }
    double s[3]{},d[3]{},delta=0;
    constexpr double y[] = {.299,.587,.114};
    for (int i=0;i<3;++i) {
        s[i]=XMConvertHalfToFloat(src[i])/a;
        d[i]=XMConvertHalfToFloat(dst[i])/b;
        delta+=(s[i]-d[i])*y[i];
    }
    // A typed FP16 UAV store can truncate instead of rounding to nearest.
    // For a=b=2^-14 the exact alpha is just below half value 0x0800.
    const auto expected_alpha=XMConvertFloatToHalf(float(a+b-a*b));
    if (std::abs(int(expected_alpha)-int(out[3]))>1 || ((a==1 || b==1) && out[3]!=expected_alpha)) return false;
    for (int i=0;i<3;++i) {
        const double expected = a*(1-b)*s[i]+(1-a)*b*d[i]+a*b*channel(op,s[i],d[i],delta);
        auto half=XMConvertFloatToHalf(float(expected));
        if (half==out[i]) continue;
        const float actual = XMConvertHalfToFloat(out[i]);
        // A floating-point MAD on either side of a half-precision midpoint
        // can round to the adjacent representable value.
        if (!std::isfinite(actual) || (std::abs(expected-actual)>2e-7 && std::abs(int(half)-int(out[i]))>1))
            return false;
    }
    return true;
}

bool run(ID3DBlob* bytecode, bool warp) {
    aul2::test::D3D11TestDevice test;
    if (!test.create(warp)) return false;
    auto* dev=test.device.Get();
    auto* ctx=test.context.Get();
    std::vector<Pixel> in(width*2);
    for (UINT x=0;x<width;++x) {
        in[x]=pattern(x%8,x/64%8);
        in[x+width]=pattern(x/8%8,x/512);
    }
    ComPtr<ID3D11ComputeShader> cs;
    if (FAILED(dev->CreateComputeShader(bytecode->GetBufferPointer(),bytecode->GetBufferSize(),nullptr,&cs))) return false;
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width=width;desc.Height=2;
    desc.ArraySize=desc.MipLevels=desc.SampleDesc.Count=1;
    desc.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
    desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA initial{in.data(),UINT(width*sizeof(Pixel)),0};
    ComPtr<ID3D11Texture2D> image,result,readback;
    ComPtr<ID3D11ShaderResourceView> srv;
    ComPtr<ID3D11UnorderedAccessView> uav;
    if (FAILED(dev->CreateTexture2D(&desc,&initial,&image)) ||
        FAILED(dev->CreateShaderResourceView(image.Get(),nullptr,&srv))) return false;
    desc.Height=modes;
    desc.BindFlags=D3D11_BIND_UNORDERED_ACCESS;
    if (FAILED(dev->CreateTexture2D(&desc,nullptr,&result)) ||
        FAILED(dev->CreateUnorderedAccessView(result.Get(),nullptr,&uav))) return false;
    desc.BindFlags=0;
    desc.Usage=D3D11_USAGE_STAGING;
    desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    if (FAILED(dev->CreateTexture2D(&desc,nullptr,&readback))) return false;
    ctx->CSSetShader(cs.Get(),nullptr,0);
    ctx->CSSetShaderResources(0,1,srv.GetAddressOf());
    ctx->CSSetUnorderedAccessViews(0,1,uav.GetAddressOf(),nullptr);
    ctx->Dispatch(width/64,modes,1);
    ctx->ClearState();
    ctx->CopyResource(readback.Get(),result.Get());
    D3D11_MAPPED_SUBRESOURCE map{};
    if (FAILED(ctx->Map(readback.Get(),0,D3D11_MAP_READ,0,&map))) return false;
    unsigned failures=0;
    for (UINT mode=0;mode<modes;++mode) {
        const auto* row=reinterpret_cast<const Pixel*>(static_cast<const BYTE*>(map.pData)+mode*map.RowPitch);
        for (UINT x=0;x<width;++x) {
            if (!compare(in[x],in[x+width],row[x],int(mode)) && ++failures<6)
                std::printf("  mismatch mode=%u x=%u\n",mode,x);
        }
    }
    ctx->Unmap(readback.Get(),0);
    std::printf("  %u FP16 pixels, %u failures\n",width*modes,failures);
    return failures==0;
}
}

int wmain(int argc, wchar_t** argv) {
    using mesh3d::parse_layer_blend;
    constexpr const char* names[]={"通常","加算","減算","乗算","スクリーン","オーバーレイ","比較(明)",
        "比較(暗)","輝度","色差","陰影","明暗","差分"};
    constexpr const char* script[]={"none","add","sub","mul","screen","overlay","light","dark",
        "brightness","chroma","shadow","light_dark","diff"};
    for (int i=0;i<int(modes);++i) {
        if (parse_layer_blend(names[i])!=i || parse_layer_blend(script[i])!=i ||
            parse_layer_blend(std::to_string(i).c_str())!=i) return 1;
    }
    if (parse_layer_blend(nullptr)!=-1 || parse_layer_blend("")!=0) return 1;
    for (auto invalid:{"-1","13","4x","alpha_max","alpha_add2","rgba_add","unknown"})
        if (parse_layer_blend(invalid)!=-1) return 1;
    std::ifstream file(argc>1 ? argv[1] : L"NativeSrc/Mesh3D/shaders/layer_blend.hlsli",std::ios::binary);
    if (!file) return 1;
    std::string text(std::istreambuf_iterator<char>{file},{});
    text+=R"(
        Texture2D<float4> image:register(t0);
        RWTexture2D<float4> outputImage:register(u0);
        [numthreads(64,1,1)] void test_cs(uint3 id:SV_DispatchThreadID) {
            outputImage[id.xy]=layer_blend(image[uint2(id.x,0)],image[uint2(id.x,1)],id.y);
        })";
    ComPtr<ID3DBlob> bytecode, errors;
    if (FAILED(D3DCompile(text.data(),text.size(),nullptr,nullptr,nullptr,"test_cs","cs_5_0",
                         D3DCOMPILE_WARNINGS_ARE_ERRORS,0,&bytecode,&errors))) {
        if (errors) std::fputs(static_cast<const char*>(errors->GetBufferPointer()),stderr);
        return 1;
    }
    return run(bytecode.Get(),false) && run(bytecode.Get(),true) ? 0 : 1;
}
