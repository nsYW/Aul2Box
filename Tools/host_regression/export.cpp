// Test-only AviUtl2 SDK output client. Built outside the distributed plugins.
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <atomic>

#include <string>
#include <filesystem>
#include <memory>
#include "plugin2.h"
#include "output2.h"
#include "../../NativeSrc/PublicSDK/gfxcore_render_api.h"

namespace {
namespace fs = std::filesystem;
EDIT_HANDLE* edit = nullptr;
fs::path root;
OUTPUT_PLUGIN_TABLE output{};
std::atomic<int> finished{0};
std::atomic<int> phase{0};
bool scene_test=false;

FILE* open_file(const wchar_t* path,const wchar_t* mode) {
    FILE* f=nullptr;
    return _wfopen_s(&f,path,mode)==0 ? f : nullptr;
}

void log(const char* text, int n=0) {
    if (auto f=open_file((root/L"events.txt").c_str(),L"ab")) {
        std::fprintf(f,"%s %d\n",text,n);
        std::fclose(f);
    }
}

// Read only the public, versioned API. A visible control alone does not
// establish that any drawing was accepted, especially on export threads.
GfxCoreRenderStatsV1 stats() {
    GfxCoreRenderStatsV1 result{};
    result.size=sizeof(result);
    auto h=GetModuleHandleW(L"GfxCore.aux2");
    if (!h) return result;
    auto address=GetProcAddress(h,"GfxCore_GetRenderAPI");
    GfxCoreQueryRenderAPI query{};
    static_assert(sizeof(query)==sizeof(address));
    std::memcpy(&query,&address,sizeof(query));
    auto api=query ? query(1,sizeof(GfxCoreRenderAPIv1)) : nullptr;
    if (api && api->read_stats) api->read_stats(&result);
    return result;
}

void inspect(EDIT_SECTION* e) {
    for(int i=0;i<8;++i) {
        auto obj=e->find_object(i,0);
        if (!obj) continue;
        log("layer",i);
        log("group_target",e->get_object_flag(obj,OBJECT_FLAG_TYPE::ENABLE_GROUP));
        EFFECT_HANDLE items[32]{};
        auto count=e->get_effect_list(obj,items,32);
        for(int j=0;j<count && j<32;++j) {
            int kind=0,flags=0;
            e->get_effect_type_flag(items[j],&kind,&flags);
            char name[512]{};
            auto label=e->get_effect_name(items[j]);
            if (label) WideCharToMultiByte(CP_UTF8,0,label,-1,name,sizeof(name),nullptr,nullptr);
            log(name,kind*100+flags);
            log("enabled",e->get_effect_enable(items[j]));
        }
    }
}

bool capture(OUTPUT_INFO* o) {
    using File = std::unique_ptr<FILE,decltype(&std::fclose)>;
    log("video_frames",o->n);
    log("width",o->w); log("height",o->h);
    log("rate",o->rate); log("scale",o->scale);
    log("audio_rate",o->audio_rate); log("channels",o->audio_ch); log("samples",o->audio_n);
    if (!(o->flag & OUTPUT_INFO::FLAG_VIDEO) || !o->savefile || o->w<=0 || o->h<=0 || o->w%4 || o->n<=0)
        return false;
    File pixels(open_file(o->savefile,L"wb"),&std::fclose);
    if (!pixels) return false;
    const bool half=scene_test && GetEnvironmentVariableW(L"AUL2_QA_HF64",nullptr,0)!=0;
    const DWORD format=half ? MAKEFOURCC('H','F','6','4') : BI_RGB;
    const size_t size=size_t(o->w)*o->h*(half ? 8 : 3);
    log("hf64",half);
    auto initial=scene_test?stats():GfxCoreRenderStatsV1{};
    LARGE_INTEGER freq{},elapsed{};
    QueryPerformanceFrequency(&freq);
    for(int i=0;i<o->n;++i) {
        if(o->func_is_abort()) return false;
        LARGE_INTEGER t0{},t1{};
        if (scene_test) QueryPerformanceCounter(&t0);
        const void* p=o->func_get_video(i,format);
        if (scene_test) {
            QueryPerformanceCounter(&t1);
            elapsed.QuadPart+=t1.QuadPart-t0.QuadPart;
        }
        if(!p || std::fwrite(p,1,size,pixels.get())!=size) return false;
        if(i%30==0) { log("frame",i); o->func_rest_time_disp(i,o->n); }
    }
    if(std::fclose(pixels.release())) return false;
    if (scene_test) {
        auto final=stats();
        log("video_us",int(1000000.0*elapsed.QuadPart/freq.QuadPart));
        log("preview_commits",int(initial.standard_draws));
        log("standard",int(final.standard_draws-initial.standard_draws));
        log("native",int(final.native_draws-initial.native_draws));
        log("script",int(final.script_draws-initial.script_draws));
        log("fallback",int(final.fallbacks-initial.fallbacks));
    }
    if ((o->flag & OUTPUT_INFO::FLAG_AUDIO) && o->audio_n>0) {
        File audio(open_file((root/L"audio.pcm").c_str(),L"wb"),&std::fclose);
        if(!audio) return false;
        for(int i=0;i<o->audio_n;) {
            const int count=(std::min)(48000,o->audio_n-i);
            int got=0;
            const void* p=o->func_get_audio(i,count,&got,1);
            if(!p || got<=0 || got>count) return false;
            const auto bytes=size_t(got)*2*o->audio_ch;
            if(std::fwrite(p,1,bytes,audio.get())!=bytes) return false;
            i+=got;
        }
        if(std::fclose(audio.release())) return false;
    }
    log("complete",o->n);
    return true;
}

bool run(OUTPUT_INFO* info) {
    bool ok=false;
    try { ok=capture(info); } catch(...) { ok=false; }
    finished.store(ok?1:-1);
    return ok;
}

void CALLBACK tick(HWND,UINT,UINT_PTR timer,DWORD) {
    if(phase==0) {
        phase=-1;
        EDIT_INFO info{};
        edit->get_edit_info(&info,sizeof(info));
        log("last_frame",info.frame_max);
        if (scene_test) edit->call_read_section(inspect);
        if (!scene_test && (info.frame_max!=599 || info.width!=1920 || info.height!=1080)) {
            log("scene_failed"); return;
        }
        edit->enum_module_info(nullptr,[](void*,MODULE_INFO* m){
            if (m->type!=MODULE_INFO::TYPE_SCRIPT_TRACK || !m->name) return;
            char name[512]={};
            if (WideCharToMultiByte(CP_UTF8,0,m->name,-1,name,sizeof(name),nullptr,nullptr)>0) {
                if (auto f=open_file((root/L"tracks.txt").c_str(),L"ab")) {
                    std::fprintf(f,"%s\n",name); std::fclose(f);
                }
            }
        });
        log("snapshot",edit->save_project_file((root/L"normalized.aup2").c_str()));
        log("export_request");
        if(!edit->output_file((root/L"frames.bgr").c_str(),output.name,nullptr,nullptr)) {
            log("output_failed"); return;
        }
        log("started");
        phase=2;
    } else if(phase==2 && finished.load()!=0 && edit->get_edit_state()==EDIT_HANDLE::EDIT_STATE_EDIT) {
        KillTimer(nullptr,timer);
        log("closed_output",finished.load());
        // A saved snapshot is a copy. A private timeline insertion still marks the QA project dirty.
        if (GetEnvironmentVariableW(L"AUL2_PRIVATE_CLIPBOARD",nullptr,0) &&
            fs::is_regular_file(root/L"register.request") && fs::is_regular_file(root/L"normalized.aup2")) {
            USEROBJECTFLAGS flags{};
            if (std::wcsstr(GetCommandLineW(),(root/L"project.aup2").c_str()) &&
                GetUserObjectInformationW(GetProcessWindowStation(),UOI_FLAGS,&flags,sizeof(flags),nullptr) &&
                !(flags.dwFlags & WSF_VISIBLE)) {
                log("reset_test_scene",edit->create_project(1920,1080,60,1,48000,{},false));
            }
        }
        if (scene_test && fs::is_regular_file(root/L"normalized.aup2") &&
            std::wcsstr(GetCommandLineW(),(root/L"project.aup2").c_str()))
            log("reset_isolated_scene",edit->create_project(640,360,30,1,48000,{},false));
        PostMessageW(edit->get_host_app_window(),WM_CLOSE,0,0);
    }
}
}

extern "C" __declspec(dllexport) DWORD RequiredVersion() { return 2012300; }

extern "C" __declspec(dllexport) void RegisterPlugin(HOST_APP_TABLE* app) {
    wchar_t path[32768]={};
    if(!GetModuleFileNameW(nullptr,path,32768)) return;
    root=fs::path(path).parent_path();
    // Only activate in a newly prepared, dedicated portable host.
    if(!GetEnvironmentVariableW(L"AUL2_QA_PORTABLE",nullptr,0) ||
       !fs::is_regular_file(root/L"qa.marker") || !fs::is_directory(root/L"data") ||
       !fs::is_regular_file(root/L"project.aup2") || fs::exists(root/L"frames.bgr")) return;
    scene_test=GetEnvironmentVariableW(L"AUL2_QA_SCENE_OUTPUT",nullptr,0)!=0 &&
        std::wcsstr(GetCommandLineW(),(root/L"project.aup2").c_str());
    log("registered");
    output.flag=OUTPUT_PLUGIN_TABLE::FLAG_VIDEO|OUTPUT_PLUGIN_TABLE::FLAG_AUDIO;
    output.name=L"Aul2Box QA RGB";
    output.filefilter=L"Lossless BGR (*.bgr)\0*.bgr\0";
    output.information=L"Aul2Box export regression";
    output.func_output=run;
    app->register_output_plugin(&output);
    edit=app->create_edit_handle();
    log("edit_ready",edit && edit->output_file && edit->get_edit_info);
    if(!edit || !SetTimer(nullptr,0,scene_test?1950:4500,&tick)) log("init_failed");
}
