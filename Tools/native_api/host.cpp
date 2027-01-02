// Isolated Script2 test process. Load the SDK entry points exactly once per process.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <climits>
#include <type_traits>
#include "../../NativeSrc/PublicSDK/tests/d3d11_test_device.hpp"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include "logger2.h"
#include "config2.h"
#include "cache2.h"
#include "module2.h"
#include "filter2.h"
#include "plugin2.h"

namespace {
void require(bool condition, const char* text) {
    if (!condition) {
        std::fprintf(stderr, "FAIL %s, win32=%lu\n", text, GetLastError());
        std::exit(1);
    }
}
void isolate_clipboard() {
    const auto old=GetProcessWindowStation();
    SetLastError(0);
    const auto name=L"Aul2BoxTest_"+std::to_wstring(GetCurrentProcessId())+L"_"+std::to_wstring(GetTickCount64());
    auto station=CreateWindowStationW(name.c_str(),0,WINSTA_ALL_ACCESS,nullptr);
    if (!station) {
        SetLastError(0);
        station=CreateWindowStationW(nullptr,0,WINSTA_ALL_ACCESS,nullptr);
    }
    const auto error=GetLastError();
    USEROBJECTFLAGS flags{};
    require(station && station!=old && error!=ERROR_ALREADY_EXISTS &&
        GetUserObjectInformationW(station,UOI_FLAGS,&flags,sizeof(flags),nullptr) &&
        !(flags.dwFlags & WSF_VISIBLE) && SetProcessWindowStation(station),"private window station");
    wchar_t current[128]{},prior[128]{};
    require(GetUserObjectInformationW(station,UOI_NAME,current,sizeof(current),nullptr) &&
        GetUserObjectInformationW(old,UOI_NAME,prior,sizeof(prior),nullptr) &&
        _wcsicmp(current,prior)!=0 && _wcsicmp(current,L"WinSta0")!=0,"different clipboard station");
    const auto desk=CreateDesktopW(L"Aul2BoxNativeTest",nullptr,nullptr,0,GENERIC_ALL,nullptr);
    require(desk && SetThreadDesktop(desk) && GetProcessWindowStation()==station &&
        GetThreadDesktop(GetCurrentThreadId())==desk,"private desktop");
    require(CountClipboardFormats()==0,"empty private clipboard");
}

int portable_export() {
    namespace fs=std::filesystem;
    require(fs::is_regular_file(L"qa.marker") && fs::is_directory(L"data") &&
        fs::is_regular_file(L"project.aup2") && fs::is_regular_file(L"data/Plugin/QAExport.aux2") &&
        !fs::exists(L"frames.bgr") && GetEnvironmentVariableW(L"AUL2_QA_PORTABLE",nullptr,0),
        "dedicated QA portable instance");
    isolate_clipboard();
    wchar_t station[128]{};
    require(GetUserObjectInformationW(GetProcessWindowStation(),UOI_NAME,station,sizeof(station),nullptr),"station");
    std::wstring desktop=std::wstring(station)+L"\\Aul2BoxNativeTest";
    auto exe=fs::absolute(L"aviutl2.exe").wstring();
    std::wstring cmd=L"\""+exe+L"\" \""+fs::absolute(L"project.aup2").wstring()+L"\"";
    STARTUPINFOW start{};
    start.cb=sizeof(start);
    start.dwFlags=STARTF_USESHOWWINDOW;
    start.wShowWindow=SW_HIDE;
    start.lpDesktop=desktop.data();
    PROCESS_INFORMATION proc{};
    require(SetEnvironmentVariableW(L"AUL2_PRIVATE_CLIPBOARD",L"1"),"private station flag");
    require(CreateProcessW(exe.c_str(),cmd.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&start,&proc),
            "start private AviUtl2");
    CloseHandle(proc.hThread);
    auto wait=WaitForSingleObject(proc.hProcess,180000);
    if (wait==WAIT_TIMEOUT) {
        TerminateProcess(proc.hProcess,1);
        WaitForSingleObject(proc.hProcess,10000);
    }
    DWORD exit_code=1;
    require(GetExitCodeProcess(proc.hProcess,&exit_code),"AviUtl2 exit code");
    CloseHandle(proc.hProcess);
    require(OpenClipboard(nullptr) && EmptyClipboard() && CloseClipboard(),"clear private test clipboard");
    return wait==WAIT_OBJECT_0 ? int(exit_code) : 1;
}

struct lua_State;
using L=lua_State*;
using Callback=int(*)(L);
constexpr int globals=-10002;
L vm;
#define LUA_API(X) \
    X(L,L_newstate,()) X(void,L_openlibs,(L)) X(void,close,(L)) \
    X(int,L_loadbuffer,(L,const char*,size_t,const char*)) X(int,pcall,(L,int,int,int)) \
    X(int,setmetatable,(L,int)) X(int,gettop,(L)) X(void,settop,(L,int)) X(int,type,(L,int)) \
    X(double,tonumber,(L,int)) X(int,toboolean,(L,int)) X(const char*,tolstring,(L,int,size_t*)) \
    X(void*,touserdata,(L,int)) X(size_t,objlen,(L,int)) X(void,rawgeti,(L,int,int)) \
    X(void,getfield,(L,int,const char*)) X(void,setfield,(L,int,const char*)) \
    X(void,rawseti,(L,int,int)) X(void,createtable,(L,int,int)) X(void*,newuserdata,(L,size_t)) \
    X(void,pushvalue,(L,int)) X(void,pushlstring,(L,const char*,size_t)) X(void,pushnumber,(L,double)) X(void,pushboolean,(L,int)) X(void,pushstring,(L,const char*)) \
    X(void,pushlightuserdata,(L,void*)) X(void,pushcclosure,(L,Callback,int)) X(int,checkstack,(L,int))
#define DECL(ret,name,args) ret (*name) args;
LUA_API(DECL)
#undef DECL
void open_lua(HMODULE lib) {
#define LOAD(ret,name,args) name=reinterpret_cast<decltype(name)>(GetProcAddress(lib, \
    #name[0]=='L' ? "lua" #name : "lua_" #name)); require(name!=nullptr,#name);
    LUA_API(LOAD)
#undef LOAD
    vm=L_newstate();
    require(vm!=nullptr,"luaL_newstate");
    L_openlibs(vm);
}
int argc0;
std::string last_error;
SCRIPT_MODULE_TABLE* module;
int invocations=0;
std::string last_name;
std::string utf8(const wchar_t* name) {
    char text[512]{};
    require(WideCharToMultiByte(CP_UTF8,0,name,-1,text,sizeof(text),nullptr,nullptr)>0,"UTF-8");
    return text;
}
bool present(int i) { return i>=0 && i<argc0; }
double number(int slot) {
    return type(vm,slot)==1 ? toboolean(vm,slot) : tonumber(vm,slot);
}
bool boolean(int slot) {
    return type(vm,slot)==3 ? tonumber(vm,slot)!=0 : toboolean(vm,slot)!=0;
}
int integer(int slot) {
    double v=number(slot);
    return v>=INT_MIN && v<=INT_MAX ? static_cast<int>(v) : 0;
}
const char* text(int slot) { return type(vm,slot)==4 ? tolstring(vm,slot,nullptr) : ""; }
template<class T, class K>
T item(int i, K key, T (*read)(int), T absent) {
    if (!present(i) || type(vm,i+1)!=5) return absent;
    if constexpr (std::is_integral_v<K>) rawgeti(vm,i+1,key+1);
    else getfield(vm,i+1,key);
    T value=read(-1);
    settop(vm,-2);
    return value;
}
void push(int x) { pushnumber(vm,x); }
void push(double x) { pushnumber(vm,x); }
void push(const char* x) { pushstring(vm,x?x:""); }
void push(bool x) { pushboolean(vm,x); }
template<class T>
void result(const char** keys,T* values,int n) {
    require(n>=0 && n<=16777216 && (!n || values),"result length");
    createtable(vm,keys?0:n,keys?n:0);
    for (int i=0;i<n;i++) {
        push(values[i]);
        if (keys) setfield(vm,-2,keys[i]);
        else rawseti(vm,-2,i+1);
    }
}
struct Wrapped {
    META_METHOD_FUNCTION* meta;
    void* data;
};
SCRIPT_MODULE_PARAM parameters();
int invoke_meta(L s) {
    auto f=static_cast<META_METHOD_FUNCTION*>(touserdata(s,globals-1));
    auto object=static_cast<Wrapped*>(touserdata(s,1));
    require(object && object->data && f,"metamethod");
    int saved=argc0;
    argc0=gettop(s);
    auto p=parameters();
    p.userdata=object->data;
    f->func(&p);
    if (std::strcmp(f->method,"__gc")==0) object->data=nullptr;
    const int count=gettop(s)-argc0;
    argc0=saved;
    return count;
}
SCRIPT_MODULE_PARAM parameters() {
    SCRIPT_MODULE_PARAM p{};
    p.get_param_num=[](){ return argc0; };
    p.get_param_type=[](int i){return present(i)?static_cast<PARAM_TYPE>(type(vm,i+1)):PARAM_TYPE::NONE;};
    p.get_param_int=[](int i){return present(i)?integer(i+1):0;};
    p.get_param_double=[](int i){return present(i)?number(i+1):0.;};
    p.get_param_boolean=[](int i){return present(i)&&boolean(i+1);};
    p.get_param_string=[](int i){return present(i)?text(i+1):"";};
    p.get_param_data=[](int i){return present(i)?touserdata(vm,i+1):nullptr;};
    p.get_param_array_num=[](int i){return present(i)&&type(vm,i+1)==5?int(objlen(vm,i+1)):0;};
#define TYPED(suffix,T,reader,absent) \
    p.get_param_table_##suffix=[](int i,const char* key){return item<T>(i,key,reader,absent);}; \
    p.push_result_table_##suffix=[](const char** names,T* values,int n){result(names,values,n);}; \
    p.push_result_array_##suffix=[](T* values,int n){result(nullptr,values,n);}; \
    p.push_result_##suffix=[](T x){push(x);};
    TYPED(int,int,integer,0)
    TYPED(double,double,number,0.)
    TYPED(string,const char*,text,"")
    TYPED(boolean,bool,boolean,false)
#undef TYPED
    p.get_param_array_int=[](int i,int k){return item(i,k,integer,0);};
    p.get_param_array_double=[](int i,int k){return item(i,k,number,0.);};
    p.get_param_array_string=[](int i,int k){return item(i,k,text,"");};
    p.push_result_data=[](void* pointer){pushlightuserdata(vm,pointer);};
    p.set_error=[](const char* message){last_error=message?message:"error";};
    p.push_result_meta_table=[](META_METHOD_FUNCTION* meta,void* data){
        require(meta && data,"empty native object");
        auto object=static_cast<Wrapped*>(newuserdata(vm,sizeof(Wrapped)));
        *object={meta,data};
        createtable(vm,0,4);
        for (auto f=meta;f->method && f->func;f++) {
            pushlightuserdata(vm,f);
            pushcclosure(vm,invoke_meta,1);
            setfield(vm,-2,f->method);
        }
        setmetatable(vm,-2);
    };
    p.get_param_meta_table=[](int i,META_METHOD_FUNCTION* meta)->void*{
        if (!present(i)||type(vm,i+1)!=7||objlen(vm,i+1)!=sizeof(Wrapped)) return nullptr;
        auto object=static_cast<Wrapped*>(touserdata(vm,i+1));
        return object->meta==meta?object->data:nullptr;
    };
    return p;
}
int invoke(L state) {
    auto f=static_cast<SCRIPT_MODULE_FUNCTION*>(touserdata(state,globals-1));
    argc0=gettop(state);
    require(checkstack(state,argc0+128)!=0,"Lua stack");
    getfield(state,globals,"verify_args");
    for (int i=1;i<=argc0;i++) pushvalue(state,i);
    if (pcall(state,argc0,0,0)) require(false,text(-1));
    last_error.clear();
    last_name=utf8(f->name);
    ++invocations;
    auto p=parameters();
    f->func(&p);
    return gettop(state)-argc0;
}
FILTER_PLUGIN_TABLE *dispatcher=nullptr, *model=nullptr;
aul2::test::D3D11TestDevice gpu;
Microsoft::WRL::ComPtr<ID3D11Texture2D> texture,staging;
int render(L state) {
    constexpr int size=64;
    const bool capture=integer(1)==0;
    require(capture ? model!=nullptr : dispatcher && dispatcher->items && dispatcher->items[0] && integer(1)>0,"dispatch token");
    if (!texture) {
        require(gpu.create(false),"D3D11 device");
        Microsoft::WRL::ComPtr<IDXGIDevice> device;
        Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
        DXGI_ADAPTER_DESC desc{};
        require(SUCCEEDED(gpu.device.As(&device)) && SUCCEEDED(device->GetAdapter(&adapter)) &&
                SUCCEEDED(adapter->GetDesc(&desc)),"adapter");
        std::ofstream("adapter.txt") << (gpu.software?"software ":"hardware ") << utf8(desc.Description);
        D3D11_TEXTURE2D_DESC td{};
        td.Width=td.Height=size;
        td.MipLevels=td.ArraySize=td.SampleDesc.Count=1;
        td.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
        td.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_UNORDERED_ACCESS|D3D11_BIND_RENDER_TARGET;
        require(SUCCEEDED(gpu.device->CreateTexture2D(&td,nullptr,&texture)),"input texture");
        td.Usage=D3D11_USAGE_STAGING;
        td.BindFlags=0;
        td.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        require(SUCCEEDED(gpu.device->CreateTexture2D(&td,nullptr,&staging)),"staging texture");
    }
    const int frame=integer(2);
    std::vector<unsigned short> pixels(size*size*4);
    constexpr int stride=size*8;
    for (int y=0;y<size;y++) for (int x=0;x<size;x++) {
        auto dst=pixels.data()+4*(y*size+x);
        const int u=(x+size-frame%size)%size;
        if (u<4 || y<4) continue;
        dst[0]=0x3400+u*28;
        dst[1]=0x3400+y*24;
        dst[2]=0x3400+(u^y)*31;
        dst[3]=0x3c00;
    }
    gpu.context->UpdateSubresource(texture.Get(),0,nullptr,pixels.data(),stride,0);
    SCENE_INFO scene{};
    scene.width=scene.height=size;
    scene.rate=60;
    scene.scale=1;
    OBJECT_INFO ob{};
    ob.width=ob.height=size;
    ob.effect_id=42;
    ob.frame=frame;
    FILTER_PROC_VIDEO fpv{};
    fpv.scene=&scene;
    fpv.object=&ob;
    fpv.get_image_texture2d=[](){return texture.Get();};
    if (capture) {
        fpv.get_camera_mode=[](){return CAMERA_MODE::ON;};
        fpv.get_camera_control_object=[](){return reinterpret_cast<OBJECT_HANDLE>(1);};
        fpv.exec_effect=[](LPCWSTR name,EFFECT_ITEM_PARAM*,int,LPCWSTR){
            require(std::wcscmp(name,L"Mesh3DView@Aul2Box_Shader")==0,"camera query");
            getfield(vm,globals,"capture");
            if (pcall(vm,0,0,0)) require(false,text(-1));
            return true;
        };
        require(model->func_proc_video(&fpv),"model view");
    } else {
        static_cast<FILTER_ITEM_TRACK*>(dispatcher->items[0])->value=integer(1);
        require(dispatcher->func_proc_video(&fpv),"dispatch video");
    }
    gpu.context->CopyResource(staging.Get(),texture.Get());
    D3D11_MAPPED_SUBRESOURCE data{};
    require(SUCCEEDED(gpu.context->Map(staging.Get(),0,D3D11_MAP_READ,0,&data)),"map GPU frame");
    bool changed=false;
    for (int y=0;y<size;y++) {
        auto src=static_cast<const char*>(data.pData)+y*data.RowPitch;
        auto dst=pixels.data()+size*4*y;
        changed |= std::memcmp(dst,src,stride)!=0;
        std::memcpy(dst,src,stride);
    }
    gpu.context->Unmap(staging.Get(),0);
    for (auto v:pixels) require((v&0x7c00)!=0x7c00,"nonfinite GPU pixel");
    pushlstring(state,reinterpret_cast<const char*>(pixels.data()),size*stride);
    push(changed);
    return 2;
}

EDIT_HANDLE edit{};
EDIT_SECTION section{};
int registrations=0, media_layer=-1, media_frame=-1, media_length=-1;
void setup_audio(HOST_APP_TABLE& host) {
    host.create_edit_handle=[](){return &edit;};
    edit.call_edit_section_param=[](void* param,void(*fn)(void*,EDIT_SECTION*)){
        fn(param,&section);
        return true;
    };
    section.create_object_from_media_file=[](LPCWSTR path,int layer,int frame,int length)->OBJECT_HANDLE{
        require(std::filesystem::equivalent(path,L"input.wav"),"media file");
        media_layer=layer;media_frame=frame;media_length=length;
        ++registrations;
        return reinterpret_cast<OBJECT_HANDLE>(1);
    };
}
int pump(L state) {
    MSG msg{};
    while (PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    require(media_layer==integer(1) && media_frame==integer(2) && media_length==integer(3),"media arguments");
    push(registrations);
    return 1;
}
void install() {
    pushcclosure(vm,render,0);setfield(vm,globals,"render");
    pushcclosure(vm,pump,0);setfield(vm,globals,"pump");
    createtable(vm,0,240);
    for (auto f=module->functions; f->name && f->func; f++) {
        pushlightuserdata(vm,f);
        pushcclosure(vm,invoke,1);
        setfield(vm,-2,utf8(f->name).c_str());
    }
    setfield(vm,globals,"native");
    pushcclosure(vm,[](L s){
        push(invocations);push(last_name.c_str());push(last_error.c_str());return 3;
    },0);
    setfield(vm,globals,"receipt");
    pushcclosure(vm,[](L s){
        const int n=integer(1);
        require(n>0 && n<=67108864,"invalid test buffer");
        std::memset(newuserdata(s,n),0,n);
        return 1;
    },0);
    setfield(vm,globals,"allocate");
}
}
int wmain(int argc,wchar_t** argv) {
    if (argc==2 && std::wcscmp(argv[1],L"--export")==0) return portable_export();
    require(argc==5,"host.exe luaJIT.dll module script.lua key");
    SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOGPFAULTERRORBOX);
    const bool core=std::wstring(argv[4])==L"core";
    if (core) isolate_clipboard();
    HMODULE jit=LoadLibraryW(argv[1]);
    require(jit!=nullptr,"LuaJIT");
    open_lua(jit);
    HMODULE dll=LoadLibraryW(argv[2]);
    require(dll!=nullptr,"module");
    auto init=reinterpret_cast<bool (*)(DWORD)>(GetProcAddress(dll,"InitializePlugin"));
    auto done=reinterpret_cast<void (*)()>(GetProcAddress(dll,"UninitializePlugin"));
    auto table=reinterpret_cast<SCRIPT_MODULE_TABLE* (*)()>(GetProcAddress(dll,"GetScriptModuleTable"));
    auto reg=reinterpret_cast<void (*)(HOST_APP_TABLE*)>(GetProcAddress(dll,"RegisterPlugin"));
    require(init && done && (core?table!=nullptr:reg!=nullptr),"plugin lifecycle");
    LOG_HANDLE log{}; CONFIG_HANDLE config{}; CACHE_HANDLE cache{};
    HOST_APP_TABLE host{};
    if (!core) {
        auto setup=[&](const char* name,auto* handle){
            auto fn=reinterpret_cast<void (*)(decltype(handle))>(GetProcAddress(dll,name));
            if (fn) fn(handle);
        };
        setup("InitializeLogger",&log);setup("InitializeConfig",&config);setup("InitializeCache",&cache);
    }
    require(init(2012300),"initialize");
    if (core) module=table();
    else {
        host.set_plugin_information=[](LPCWSTR){};
        host.register_filter_plugin=[](FILTER_PLUGIN_TABLE* f){
            if (f && f->name && std::wcsstr(f->name,L"::Dispatch")) dispatcher=f;
            if (f && f->name && std::wcscmp(f->name,L"Mesh3D PBR Model")==0) model=f;
        };
        if (std::wstring(argv[4])==L"audio") setup_audio(host);
        host.register_script_module=[](SCRIPT_MODULE_TABLE* mod){module=mod;};
        host.register_script_module_name=[](SCRIPT_MODULE_TABLE* mod,LPCWSTR){module=mod;};
        host.register_clear_cache_handler=[](void (*)(EDIT_SECTION*)){};
        reg(&host);
    }
    require(module && module->functions,"registered module");
    install();
    std::ifstream file(std::filesystem::path(argv[3]),std::ios::binary);
    require(file.good(),"fixture script");
    std::string code((std::istreambuf_iterator<char>(file)),{});
    int rc=L_loadbuffer(vm,code.data(),code.size(),"api_cases");
    if (!rc) rc=pcall(vm,0,0,0);
    if (rc) std::fprintf(stderr,"Lua: %s\n",text(-1));
    if (core) require(OpenClipboard(nullptr) && EmptyClipboard() && CloseClipboard(),"clear private clipboard");
    close(vm);
    done();
    return rc;
}
