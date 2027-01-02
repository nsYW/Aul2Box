#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../src/lens_preset.hpp"
#include <filesystem>
#include <iostream>
#include <fstream>
#ifdef LENS_GPU_TEST
#include "../src/lens_preview.hpp"
#include "lens_stack_cinema_dxbc.hpp"
struct BuiltinShader { const char* name; const uint32_t* code; size_t bytes; bool compute; };
#include "script_shaders.inc"
#endif
using namespace gfxcore::lens;
int wmain(int argc,wchar_t** argv) {
    Stack example;
    for(int kind:kinds) example.push_back(create(kind));
    if(decode(encode(example))!=example || !decode("AULENS 1\n0 2").empty()||
       !ofp("OFP\x03").empty()||!decode("AULENS 1\nnan").empty()) return 1;
    // Regression: malformed OFP containing NaN in dynamic trigger fields (borderOff=72 / innerRad=73) must be rejected without UB.
    {
        std::string bad_ofp="OFP\x03";
        auto put_u16=[&](uint16_t v){ bad_ofp.push_back(char(v&0xff)); bad_ofp.push_back(char(v>>8)); };
        auto put_tag=[&](uint16_t id,const std::string& payload){ put_u16(id); put_u16(uint16_t(payload.size())); bad_ofp.append(payload); };
        auto put_u32=[&](uint16_t id,uint32_t v){
            std::string b(4,0); std::memcpy(b.data(),&v,4); put_tag(id,b);
        };
        auto put_field_f=[&](uint32_t fid,float val){
            put_u32(50,fid); put_u32(51,0);
            std::string v(32,0); std::memcpy(v.data(),&val,4); put_tag(52,v);
            put_tag(2000,std::string(1,0));
        };
        auto put_field_b=[&](uint32_t fid,uint8_t val){
            put_u32(50,fid); put_u32(51,0);
            std::string v(32,0); v[0]=char(val); put_tag(52,v);
            put_tag(2000,std::string(1,0));
        };
        put_tag(3000,std::string(1,0));
        put_tag(4000,std::string(1,0));
        put_u32(1,1);
        put_tag(2,std::string(24,0));
        put_tag(3,std::string(1,0));
        put_tag(4,std::string(1,0));
        put_field_b(106,1);
        put_field_f(72,std::numeric_limits<float>::quiet_NaN());
        put_tag(1000,std::string(1,0));
        if(!ofp(bad_ofp).empty()) return 1;
    }
    example[0][15]=0; example[2][15]=2;
    if(visible(example).size()!=1||visible(example).front()!=example[2]) return 2;
    int count=0,records=0,hidden=0,bad=0;
#ifdef LENS_GPU_TEST
    Preview preview;
    if(!preview.init(bytecode_0,sizeof(bytecode_0),g_lens_stack_cinema_ps_dxbc,sizeof(g_lens_stack_cinema_ps_dxbc))) return 4;
    int black=0;
    unsigned named=0,matched=0,exact=0,withGlass=0,glassMatched=0,changed=0;
    for(auto& row:example) {
        row[15]=1;
        if(!preview.render({row},-60,0) ||
           std::none_of(preview.pixels.begin(),preview.pixels.end(),[](uint32_t px){return px&0xffffff;})) return 7;
    }
    if(!preview.render(Stack(50,create(1)),0,0)) return 8;
    auto combined=preview.pixels;
    if(!preview.render({create(1)},0,0)||combined==preview.pixels) return 9;
    // Verify smooth dynamic border/center triggers, radial chromatic dispersion, spectrum mode, and white-hot core roll-off.
    {
        auto lumAt=[&](int px,int py) {
            uint32_t c=preview.pixels[size_t(py)*Preview::width+size_t(px)];
            return ((c>>16)&255)+((c>>8)&255)+(c&255);
        };
        auto totalLuma=[&]() {
            uint64_t s=0;
            for(uint32_t c:preview.pixels) s+=((c>>16)&255)+((c>>8)&255)+(c&255);
            return s;
        };
        // 1) Smooth border trigger: peak at edge (x=240), smooth ramp from x=190..240, zero at center (x=0).
        Row edgeFlash=create(1);
        edgeFlash[1]=0; edgeFlash[28]=200; edgeFlash[31]=25;
        if(!preview.render({edgeFlash},0,0) || totalLuma()!=0) return 14;
        if(!preview.render({edgeFlash},210,0)) return 14;
        uint64_t lMid=totalLuma();
        if(!preview.render({edgeFlash},240,0)) return 14;
        uint64_t lEdge=totalLuma();
        if(!(lMid>0 && lEdge>lMid)) return 14;
        // 2) Smooth center trigger dropout: bright off-center, smoothly dims at center without subtracting light.
        Row centerDrop=create(1);
        centerDrop[1]=100; centerDrop[28]=-150; centerDrop[31]=-40;
        if(!preview.render({centerDrop},0,0) || totalLuma()!=0) return 15;
        if(!preview.render({centerDrop},180,0) || totalLuma()==0) return 15;
        // 3) True radial chromatic dispersion on white Ring: off-axis pixels show R != B separation.
        Row ring=create(6);
        ring[1]=160; ring[2]=120;
        if(!preview.render({ring},-120,0)) return 16;
        bool hasDispersion=false;
        for(uint32_t c:preview.pixels) {
            int r=(c>>16)&255,b=c&255;
            if(std::abs(r-b)>=4) { hasDispersion=true; break; }
        }
        if(!hasDispersion) return 16;
        // 4) Spectrum mode (c2.w bit 1) turns white Ring into multi-hue spectrum.
        Row specRing=ring;
        specRing[19]=2.f;
        if(!preview.render({specRing},0,0)) return 17;
        bool hasSpectrum=false;
        for(uint32_t c:preview.pixels) {
            int r=(c>>16)&255,g=(c>>8)&255,b=c&255;
            if(std::max({r,g,b})-std::min({r,g,b})>=20) { hasSpectrum=true; break; }
        }
        if(!hasSpectrum) return 17;
        // 5) Optical white-hot core highlight roll-off vs saturated blue halo.
        Row blueCore=create(1);
        blueCore[1]=1800; blueCore[2]=120;
        blueCore[12]=0.05f; blueCore[13]=0.22f; blueCore[14]=1.0f;
        blueCore[16]=0.05f; blueCore[17]=0.22f; blueCore[18]=1.0f;
        if(!preview.render({blueCore},0,0)) return 18;
        uint32_t centerPx=preview.pixels[size_t(Preview::height/2)*Preview::width+size_t(Preview::width/2)];
        uint32_t haloPx=preview.pixels[size_t(Preview::height/2)*Preview::width+size_t(Preview::width/2+38)];
        int cR=(centerPx>>16)&255,cB=centerPx&255;
        int hR=(haloPx>>16)&255,hB=haloPx&255;
        if(!(cR>150 && cB>220 && hB>hR+25 && lumAt(Preview::width/2,Preview::height/2)>lumAt(Preview::width/2+38,Preview::height/2))) return 18;
        // 6) Regression: sharp partial arc (arc=180, softness=0) must not NaN smoothstep, and arc=0 renders zero luma.
        Row sharpArc=create(6);
        sharpArc[1]=180; sharpArc[2]=120; sharpArc[20]=180.f; sharpArc[22]=0.f;
        if(!preview.render({sharpArc},0,0) || totalLuma()==0) return 19;
        Row zeroArc=sharpArc;
        zeroArc[20]=0.f; zeroArc[22]=0.f;
        if(!preview.render({zeroArc},0,0) || totalLuma()!=0) return 19;
    }
#endif
    if(argc>1) for(auto& file:std::filesystem::recursive_directory_iterator(argv[1])) {
        if(_wcsicmp(file.path().extension().c_str(),L".ofp")) continue;
        ++count;
        auto& s=read(file.path().wstring());
        std::ifstream stream(file.path(),std::ios::binary);
        std::string bytes{std::istreambuf_iterator<char>{stream},{}};
        if(s.empty()||decode(encode(s))!=s||!ofp(bytes.substr(0,bytes.size()-1)).empty()||!ofp(bytes+"!").empty()) {
            ++bad; std::wcerr<<file.path()<<L'\n';
        }
        records+=int(s.size());
        if(visible(s).empty()) ++hidden;
#ifdef LENS_GPU_TEST
        bool mapped=false,hasGlass=false,foundGlass=false;
        for(auto& row:s) {
            named+=!row.element.empty();
            exact+=exact_slot(row.element,false)!=0;
            if(slot(row.element,false)) {++matched; mapped=true;}
            hasGlass|=!row.glass.empty();
            foundGlass|=slot(row.glass,true)!=0;
        }
        withGlass+=hasGlass;
        glassMatched+=foundGlass;
        std::vector<uint32_t> plain;
        if(mapped || foundGlass) {
            auto copy=s;
            for(auto& row:copy) { row.element.clear(); row.glass.clear(); }
            if(!preview.render(copy,-94,-47)) return 10;
            plain=preview.pixels;
        }
        if(!preview.render(s,-94,-47)) return 5;
        if(!plain.empty() && plain!=preview.pixels) ++changed;
        auto dark=[&]{return std::none_of(preview.pixels.begin(),preview.pixels.end(),[](uint32_t px){return px&0xffffff;});};
        if(dark() && (!preview.render(s,0,0)||dark()) && (!preview.render(s,239,0)||dark())) {
            ++black; std::wcerr<<L"black "<<file.path().filename()<<L'\n';
        }
#endif
    }
#ifdef LENS_GPU_TEST
    std::cout<<"black="<<black<<" elements="<<matched<<"/"<<named<<" exact="<<exact<<" glass="<<glassMatched<<"/"<<withGlass
             <<" texture differences="<<changed<<" catalog="<<catalog().size()<<" loaded="
             <<std::count(preview.images.status.begin(),preview.images.status.end(),1)<<'\n';
    if(matched>20 && !changed) return 11;
    ComPtr<ID3D11PixelShader> mask;
    for(auto& shader:shaders) if(std::string_view(shader.name)=="aul2_lens_visibility")
        preview.dev->CreatePixelShader(shader.code,shader.bytes,nullptr,&mask);
    if(!mask) return 12;
    auto occlude=[&](float z,float bias) {
        auto* ctx=preview.ctx.Get();
        const float clear[4]={z,0,0,1};
        ctx->ClearRenderTargetView(preview.out[0].Get(),clear);
        float args[1024]={.5f,.5f,.1f,.1f,4,1,0,1,2,bias,1,0};
        ctx->UpdateSubresource(preview.cb.Get(),0,nullptr,args,0,0);
        ctx->PSSetShader(mask.Get(),nullptr,0);
        ctx->PSSetShaderResources(0,1,preview.in[0].GetAddressOf());
        ctx->OMSetRenderTargets(1,preview.out[2].GetAddressOf(),nullptr);
        ctx->Draw(3,0);
        ID3D11ShaderResourceView* none=nullptr;
        ctx->PSSetShaderResources(0,1,&none);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        ctx->CopyResource(preview.download.Get(),preview.tex[2].Get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if(FAILED(ctx->Map(preview.download.Get(),0,D3D11_MAP_READ,0,&mapped))) return -1;
        int value=*static_cast<unsigned char*>(mapped.pData);
        ctx->Unmap(preview.download.Get(),0);
        return value;
    };
    if(occlude(1,0)!=0 || occlude(2,0)!=255 || occlude(3,0)!=255 || occlude(1.875f,.25f)!=255 || occlude(0,0)!=255) return 13;
    if(black) return 6;
#endif
    std::cout<<"OFP="<<count<<" records="<<records<<" hidden="<<hidden<<" errors="<<bad<<"\n";
    return bad?3:0;
}
