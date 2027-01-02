#pragma once
#include <Windows.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iomanip>
#include <limits>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

// OFP is read-only. Texture names are catalog labels, never file paths.
namespace gfxcore::lens {
struct Row : std::array<float,32> {
    std::string element,glass;
    bool operator==(const Row&) const = default;
};
inline bool label(std::string_view s) {
    return s.size()<=28 && s.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_- ()")==s.npos;
}
using Stack = std::vector<Row>;
constexpr size_t limit=256, batch=24;
constexpr int kinds[]={1,2,4,5,6,7,8,9,11,12,14,15};
inline bool known(int id) { return std::find(std::begin(kinds),std::end(kinds),id)!=std::end(kinds); }
inline Row create(int kind) {
    return {{float(kind),100,100,0, 0,0,0,0, 100,100,1,6, 1,1,1,1,
            1,1,1,0, 360,0,25,0, 100,30,12,1, 0,0,0,25},{},{}};
}
inline bool valid(const Row& r) {
    for(float v:r) if(!std::isfinite(v)||std::abs(v)>1.e6f) return false;
    return known(int(r[0])) && r[0]==float(int(r[0])) && r[15]>=0 && r[15]<=2;
}
inline Stack visible(const Stack& src) {
    Stack out;
    const bool solo=std::any_of(src.begin(),src.end(),[](const Row& r){return r[15]==2;});
    for(const Row& r:src) if(r[15]==(solo?2:1)) out.push_back(r);
    return out;
}
inline std::string encode(const Stack& s) {
    std::ostringstream f;
    f.imbue(std::locale::classic());
    const bool textures=std::any_of(s.begin(),s.end(),[](const auto& r){return !r.element.empty() || !r.glass.empty();});
    f<<(textures?"AULENS 2\n":"AULENS 1\n")<<std::setprecision(9);
    for(auto& r:s) {
        for(auto v:r) f<<v<<' ';
        if(textures) f<<std::quoted(r.element)<<' '<<std::quoted(r.glass);
        f<<'\n';
    }
    return f.str();
}
inline Stack decode(std::string_view data) {
    const bool textures=data.starts_with("AULENS 2\n");
    if(!textures && !data.starts_with("AULENS 1\n")) return {};
    std::istringstream f{std::string(data.substr(9))};
    f.imbue(std::locale::classic());
    Stack s;
    while((f>>std::ws) && !f.eof()) {
        Row r{};
        for(float& v:r) if(!(f>>v)) return {};
        if(textures && (!(f>>std::quoted(r.element)>>std::quoted(r.glass)) || !label(r.element) || !label(r.glass))) return {};
        if(!valid(r)||s.size()>=limit) return {};
        s.push_back(r);
    }
    return s;
}
struct Fields {
    std::array<std::string_view,128> values{};
    std::string texture;
    float get(int k,float fallback=0,size_t offset=0) const {
        if(k<0||k>=128||values[k].size()<offset+4) return fallback;
        float x;
        std::memcpy(&x,values[k].data()+offset,4);
        return x;
    }
    unsigned byte(int k,size_t offset=0) const {
        return (k<0||k>=128||values[k].size()<=offset)?0:static_cast<unsigned char>(values[k][offset]);
    }
    float channel(int k,size_t offset) const {
        return values[k].empty()?1.f:float(byte(k,offset))/255.f;
    }
    Row project(int kind,const Fields& g,bool hide,bool solo) const {
        Row r=create(kind);
        if(kind==4 || kind==14 || kind==15) r.element=texture;
        r.glass=g.texture;
        const float gBrt=g.get(112,100)*.01f;
        r[1]=get(0,100)*gBrt;
        r[2]=get(1,100);
        r[3]=get(2); r[4]=get(2,0,4);
        r[5]=get(3)+g.get(3); r[6]=get(3,0,4)+g.get(3,0,4);
        r[7]=get(5);
        for(int i=0;i<2;++i) r[8+i]=get(85,100,i*4)*g.get(1,100,i*4)*.01f;
        r[10]=get(29,get(92,1));
        r[11]=byte(11)==0?0:get(12,6);
        const unsigned colorMode=byte(7);
        for(int i=0;i<3;++i) {
            const float c=colorMode==0?g.channel(4,i):channel(4,i);
            r[12+i]=c;
            r[16+i]=colorMode>=2?channel(102,i):c;
        }
        r[15]=hide?0.f:solo?2.f:1.f;
        unsigned flags=(byte(6)==0?0u:1u)|(colorMode==2?2u:0u);
        r[20]=get(49,360); r[21]=get(60); r[22]=get(50);
        if(r[20]==0) r[20]=360;
        r[23]=get(17);
        r[24]=get(52,get(68,100));
        r[25]=get(56,get(67,30));
        r[26]=get(14,get(69,get(32,12)));
        r[27]=get(18,1);
        if(byte(106)) {
            const unsigned trigType=byte(71);
            const float dBrt=get(75)*gBrt;
            const float dScl=get(76);
            const float dRot=get(78);
            const float borderOff=get(72);
            const float rawInner=get(73,25);
            const float rawOuter=get(80,25);
            if(!std::isfinite(borderOff)||!std::isfinite(rawInner)||!std::isfinite(rawOuter)) {
                r[31]=std::numeric_limits<float>::quiet_NaN();
                return r;
            }
            const float innerRad=std::max(0.f,rawInner);
            const float outerBand=std::max(0.f,rawOuter);
            if(byte(81)) flags|=4u;
            if(byte(74)==2) flags|=8u;
            const int qOff=int(std::round(std::clamp(borderOff,-60.f,60.f)));
            const unsigned encOff=qOff==0?0u:(qOff>0?unsigned(qOff):unsigned(64-qOff));
            flags|=(encOff<<4);
            if(trigType==0) {
                r[28]=dBrt; r[29]=dScl; r[30]=dRot;
                r[31]=std::max(1.f,.5f*(innerRad+outerBand));
            } else if(trigType==1) {
                r[28]=dBrt; r[29]=dScl; r[30]=dRot;
                r[31]=-std::max(1.f,innerRad+std::max(0.f,borderOff));
            } else {
                // Outer / distance-from-center trigger: base + d*(1 - T_center) == (base + d) + (-d)*T_center.
                r[1]+=dBrt; r[2]+=dScl; r[7]+=dRot;
                r[28]=-dBrt; r[29]=-dScl; r[30]=-dRot;
                r[31]=-std::max(1.f,innerRad+std::max(0.f,borderOff));
            }
        }
        r[19]=float(flags);
        return r;
    }
};
struct Reader {
    std::string_view data;
    static unsigned word(const char* p) {
        const auto* b=reinterpret_cast<const unsigned char*>(p);
        return b[0]+256u*b[1];
    }
    bool take(unsigned id,unsigned size,std::string_view& value) {
        if(data.size()<4+size || word(data.data())!=id || word(data.data()+2)!=size) return false;
        value=data.substr(4,size); data.remove_prefix(4+size);
        return true;
    }
    bool marker(unsigned id) {
        std::string_view v;
        return take(id,1,v);
    }
    int integer(unsigned id) {
        std::string_view v;
        if(!take(id,4,v)||word(v.data()+2)) return -1;
        return int(word(v.data()));
    }
    bool fields(Fields& f,unsigned end) {
        while(!marker(end)) {
            const int id=integer(50),type=integer(51);
            std::string_view v;
            if(id<0||id>=128||type<0||type>6||!take(52,32,v)||!marker(2000)) return false;
            if(type!=6) f.values[id]=v;
            if(id==19 && type==5) {
                auto name=v.substr(4);
                name=name.substr(0,name.find('\0'));
                if(name.ends_with(" (U)")) name.remove_suffix(4);
                if(name!="None" && label(name)) f.texture=name;
            }
        }
        return true;
    }
};
inline Stack ofp(std::string_view data) {
    if(!data.starts_with("OFP\x03")) return {};
    Reader p{data.substr(4)};
    Fields globals;
    if(!p.marker(3000)||!p.fields(globals,4000)) return {};
    Stack s;
    while(!p.data.empty()) {
        const int kind=p.integer(1);
        std::string_view name,hidden,solo;
        Fields f;
        if(!known(kind)||s.size()>=limit||(!p.take(2,64,name)&&!p.take(2,24,name))||
           !p.take(3,1,hidden)||!p.take(4,1,solo)||!p.fields(f,1000)) return {};
        auto r=f.project(kind,globals,hidden[0]!=0,solo[0]!=0);
        if(!valid(r)) return {};
        s.push_back(r);
    }
    return s;
}
inline std::wstring wide(const char* text) {
    if(!text) return {};
    const int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text,-1,nullptr,0);
    if(n<2||n>32760) return {};
    std::wstring path(n,0);
    if(!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text,-1,path.data(),n)) return {};
    path.pop_back();
    return path;
}
inline bool is_cloud_reparse_point(const wchar_t* path) noexcept {
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW(path, &fd);
    if (h == INVALID_HANDLE_VALUE) return false;
    FindClose(h);
    return (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 &&
           (fd.dwReserved0 & 0xFFFF0FFFu) == 0x9000001Au;
}
inline const Stack& read(std::wstring path) {
    struct Cache {std::wstring path; FILETIME time{}; DWORD size{}; Stack rows;};
    thread_local Cache cache;
    static const Stack empty;
    std::replace(path.begin(),path.end(),L'/',L'\\');
    if(path.size()<8||!((path[0]>=L'A'&&path[0]<=L'Z')||(path[0]>=L'a'&&path[0]<=L'z'))||
       path[1]!=L':'||path[2]!=L'\\'||path.find_first_of(L":*?<>|\"",3)!=path.npos) return empty;
    auto dot=path.rfind(L'.');
    if(dot==path.npos) return empty;
    const bool of=_wcsicmp(path.c_str()+dot,L".ofp")==0;
    if(!of && _wcsicmp(path.c_str()+dot,L".aulf")!=0) return empty;
    const UINT drive=GetDriveTypeW(path.substr(0,3).c_str());
    if(drive!=DRIVE_FIXED && drive!=DRIVE_REMOVABLE) return empty;
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if(!GetFileAttributesExW(path.c_str(),GetFileExInfoStandard,&info)||
        (info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)||
        info.nFileSizeHigh||!info.nFileSizeLow||info.nFileSizeLow>2*1024*1024) return empty;
    const bool cloud=(info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)!=0 && is_cloud_reparse_point(path.c_str());
    if((info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT) && !cloud) return empty;
    if(cache.path==path && cache.size==info.nFileSizeLow && !CompareFileTime(&cache.time,&info.ftLastWriteTime))
        return cache.rows;
    std::string bytes(info.nFileSizeLow,0);
    auto handle=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
                            cloud ? FILE_ATTRIBUTE_NORMAL : FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if(handle==INVALID_HANDLE_VALUE) return empty;
    DWORD n=0;
    const BOOL ok=ReadFile(handle,bytes.data(),info.nFileSizeLow,&n,nullptr);
    CloseHandle(handle);
    if(!ok||n!=info.nFileSizeLow) return empty;
    cache={path,info.ftLastWriteTime,n,of?ofp(bytes):decode(bytes)};
    return cache.rows;
}
} // namespace gfxcore::lens
