#pragma once
#include "lens_preset.hpp"
#include <d3d11.h>
#include <wrl/client.h>
#include <shlobj.h>
#include <wincodec.h>
#include <filesystem>

namespace gfxcore::lens {
struct LocalImage {
    std::filesystem::path path;
    std::string name;
    bool glass;
};
inline const std::vector<LocalImage>& catalog() {
    // Enumerate only the user's installed library, never a name supplied by a preset.
    static const auto images=[] {
        std::vector<LocalImage> files;
        wchar_t docs[MAX_PATH]{};
        if(FAILED(SHGetFolderPathW(nullptr,CSIDL_PERSONAL,nullptr,SHGFP_TYPE_CURRENT,docs))) return files;
        auto root=std::filesystem::path(docs)/L"VideoCopilot"/L"Optical Flares"/L"Optical Flares Textures";
        for(bool glass:{false,true}) {
            auto dir=root/(glass?L"Glass":L"Elements");
            const DWORD dir_attr=GetFileAttributesW(dir.c_str());
            if(dir_attr==INVALID_FILE_ATTRIBUTES ||
               ((dir_attr&FILE_ATTRIBUTE_REPARSE_POINT) && !is_cloud_reparse_point(dir.c_str()))) continue;
            std::error_code ec;
            for(std::filesystem::directory_iterator it(dir,ec),end;!ec && it!=end && files.size()<128;it.increment(ec)) {
                const auto& file=it->path();
                if(_wcsicmp(file.extension().c_str(),L".png")) continue;
                const DWORD file_attr=GetFileAttributesW(file.c_str());
                if(file_attr==INVALID_FILE_ATTRIBUTES || (file_attr&FILE_ATTRIBUTE_DIRECTORY) ||
                   ((file_attr&FILE_ATTRIBUTE_REPARSE_POINT) && !is_cloud_reparse_point(file.c_str()))) continue;
                auto wname=file.stem().wstring();
                if(std::any_of(wname.begin(),wname.end(),[](wchar_t c){return c>127;})) continue;
                std::string name;
                for(wchar_t c:wname) name.push_back(static_cast<char>(c));
                if(label(name)) files.push_back({file,name,glass});
            }
        }
        return files;
    }();
    return images;
}
inline unsigned exact_slot(const std::string& name,bool glass) {
    if(name.empty()) return 0;
    unsigned index=0;
    for(const auto& item:catalog()) {
        ++index;
        if(item.glass==glass && !_stricmp(name.c_str(),item.name.c_str())) return index;
    }
    return 0;
}
inline unsigned slot(const std::string& name,bool glass) {
    if(name.empty()) return 0;
    if(unsigned id=exact_slot(name,glass)) return id;
    if(glass) return !_stricmp(name.c_str(),"small grime") ? exact_slot("Small_Grime",true) : 0;
    // Older labels sometimes describe the iris instead of naming a PNG.
    // Use visual approximations only when the exact texture isn't installed.
    // Keep the original name in the saved file, including any custom assets.
    static constexpr struct {const char *oldName,*substitute;} aliases[]={
        {"Pentagon","Iris_Petagon"},{"Textured Circle","Iris_Grainy"},{"Crecent Moon","Iris_Moon"},
        {"Specks","Iris_Specks"},{"8-Blade Spots","Iris_Octogon"},{"Grainy Lens","Iris_Grainy"},
        {"Sharp Disc","Iris_Disc"},{"Bright Spots","Iris_Spots"},{"Messy Grain","Iris_Messy"}
    };
    for(auto& alias:aliases) if(!_stricmp(name.c_str(),alias.oldName)) return exact_slot(alias.substitute,false);
    return 0;
}
inline std::array<float,32> gpu_row(const Row& row) {
    std::array<float,32> data=row;
    // Visibility was already applied in visible(). Keep the 32-float GPU ABI.
    data[15]=float(256*slot(row.glass,true)+slot(row.element,false));
    return data;
}
using Microsoft::WRL::ComPtr;
inline bool decode_png(IWICImagingFactory* factory,const LocalImage& image,UINT side,std::vector<BYTE>& pixels) {
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICBitmapScaler> scaler;
    ComPtr<IWICFormatConverter> convert;
    UINT w=0,h=0;
    if(FAILED(factory->CreateDecoderFromFilename(image.path.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnDemand,&decoder)) ||
       FAILED(decoder->GetFrame(0,&frame)) || FAILED(frame->GetSize(&w,&h)) || !w || !h || w>8192 || h>8192 ||
       FAILED(factory->CreateBitmapScaler(&scaler)) || FAILED(scaler->Initialize(frame.Get(),side,side,WICBitmapInterpolationModeFant)) ||
       FAILED(factory->CreateFormatConverter(&convert)) ||
       FAILED(convert->Initialize(scaler.Get(),GUID_WICPixelFormat32bppPRGBA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom)) ||
       FAILED(convert->CopyPixels(nullptr,side*4,UINT(pixels.size()),pixels.data()))) return false;
    for(size_t i=3;i<pixels.size();i+=4) pixels[i]=255;
    return true;
}
// Each device has one lazy array. Only referenced slices are decoded and uploaded.
// A failed/missing slice keeps the procedural iris. No frames are read back.
struct TextureBank {
    static constexpr UINT side=256;
    ComPtr<ID3D11Texture2D> tex;
    ComPtr<ID3D11ShaderResourceView> view;
    std::array<int,128> status{};
    bool load(ID3D11Device* dev,ID3D11DeviceContext* ctx,unsigned id) {
        const auto& files=catalog();
        if(!id || id>files.size()) return false;
        unsigned k=id-1;
        if(status[k]) return status[k]>0;
        if(!view) {
            D3D11_TEXTURE2D_DESC d{};
            d.Width=d.Height=side; d.MipLevels=1; d.ArraySize=UINT(files.size());
            d.Format=DXGI_FORMAT_R8G8B8A8_UNORM; d.SampleDesc.Count=1;
            d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
            D3D11_SHADER_RESOURCE_VIEW_DESC srv{};
            srv.Format=d.Format; srv.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
            srv.Texture2DArray.ArraySize=d.ArraySize; srv.Texture2DArray.MipLevels=1;
            if(FAILED(dev->CreateTexture2D(&d,nullptr,tex.ReleaseAndGetAddressOf())) ||
               FAILED(dev->CreateShaderResourceView(tex.Get(),&srv,&view))) return false;
        }
        std::vector<BYTE> pixels(side*side*4);
        struct Apartment {
            HRESULT hr=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
            ~Apartment(){if(SUCCEEDED(hr)) CoUninitialize();}
        } apt;
        ComPtr<IWICImagingFactory> factory;
        if(FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory))) ||
           !decode_png(factory.Get(),files[k],side,pixels)) {status[k]=-1;return false;}
        ctx->UpdateSubresource(tex.Get(),k,nullptr,pixels.data(),side*4,0);
        status[k]=1;
        return true;
    }
    ID3D11ShaderResourceView* prepare(ID3D11Device* dev,ID3D11DeviceContext* ctx,float* args,size_t values) {
        if(values<16) return nullptr;
        bool used=false;
        for(size_t i=31;i<values && i<16+32*batch;i+=32) {
            unsigned key=(args[i]>=0 && args[i]<=65535)?unsigned(args[i]):0;
            unsigned element=key%256,glass=key/256;
            if(element && !load(dev,ctx,element)) element=0;
            if(glass && !load(dev,ctx,glass)) glass=0;
            args[i]=float(element+glass*256);
            used|=args[i]>0;
        }
        return used?view.Get():nullptr;
    }
};
}
