// Dedicated test instance only. Standard AviUtl 1.x filter SDK callbacks.
#define NOMINMAX
#include <aviutl/FilterPlugin.hpp>
#include <shlobj.h>
#include <vector>
#include <cstdio>
#include <string>
#include <cstdarg>

namespace {
using namespace AviUtl;
FilterPluginDLL table{};
FilterPlugin *plugin=nullptr;
EditHandle* edit=nullptr;
UINT_PTR timer=0;
int step=0;
bool single_frame=false;
void record(const char *fmt,...) {
    FILE* f=nullptr;
    if (fopen_s(&f,"probe.log","ab")!=0) return;
    va_list args;
    va_start(args,fmt);
    std::vfprintf(f,fmt,args);
    va_end(args);
    std::fputc('\n',f); std::fclose(f);
}
void done() {
    KillTimer(nullptr,timer);

    if (plugin->exfunc->is_editing(edit)) plugin->exfunc->edit_close(edit);
    PostMessage(plugin->hwnd_parent,WM_CLOSE,0,0);
}
void CALLBACK tick(HWND,UINT,UINT_PTR,DWORD) {
    auto* ex=plugin->exfunc;
    if (step==0) {
        step=-1;
        char file[MAX_PATH]{};
        GetFullPathNameA("base.avi",MAX_PATH,file,nullptr);
        record("open %s",file);
        if (!ex->edit_open(edit,file,ExFunc::EditOpenFlag::None)) {done();return;}
        FileInfo fi{};
        if (GetFileAttributesA("check-pcm.marker")!=INVALID_FILE_ATTRIBUTES) {
            const int frames=ex->get_frame_n(edit);
            if (!ex->get_file_info(edit,&fi) || fi.audio_rate!=48000 || fi.audio_ch!=2 ||
                fi.video_scale<=0 || fi.video_rate!=60LL*fi.video_scale || frames<1 || frames>600) {
                record("invalid PCM fixture");done();return;
            }
            // Inspect the unfiltered input BEFORE an EXO can call the legacy DLL.
            // This regression fixture always uses 48 kHz stereo at 60 fps.
            std::vector<int16_t> samples(2*48000);
            for(int i=0;i<frames;++i) {
                int n=ex->get_audio(edit,i,samples.data());
                record("samples %d %d",i,n);
                if (n!=800) {record("incomplete PCM");done();return;}
            }
        }
        // ExEdit treats a single-frame AVI as a still and skips effects.
        // Give the importer a second frame, then trim before output.
        single_frame=ex->get_frame_n(edit)==1;
        if (single_frame) {
            if (!ex->edit_open(edit,file,ExFunc::EditOpenFlag::Add)){done();return;}
        }
        step=1;
    } else if (step==1) {
        step=-1;
        SysInfo info{};
        ex->get_sys_info(edit,&info);
        HWND timeline=nullptr;
        for (int i=0; i<info.filter_n; i++) {
            auto *p=ex->get_filterp(i);
            if (!p || !p->name) continue;
            if (p->dll_hinst==GetModuleHandleA("exedit.auf")) {
                record("found %s %p %p %d",p->name,p->hwnd,p->hwnd_parent,ex->is_filter_active(p));
                if (!timeline) timeline=p->hwnd;
            }
        }
        record("timeline %p frames %d", timeline,ex->get_frame_n(edit));
        if (!timeline || !ex->is_editing(edit)) {done();return;}
        char path[MAX_PATH]={};
        GetFullPathNameA("timeline.exo",MAX_PATH,path,nullptr);
        HGLOBAL mem=GlobalAlloc(GHND,sizeof(DROPFILES)+MAX_PATH+2);
        if (!mem) {done();return;}
        auto* drop=static_cast<DROPFILES*>(GlobalLock(mem));
        if (!drop) {GlobalFree(mem);done();return;}
        drop->pFiles=sizeof(DROPFILES);
        drop->pt={65,50};
        strcpy_s(reinterpret_cast<char*>(drop+1),MAX_PATH,path);
        GlobalUnlock(mem);
        SendMessage(timeline,WM_DROPFILES,reinterpret_cast<WPARAM>(mem),0);
        record("dropped");
        step=2;
    } else if (step==2) {
        step=-1;
        if (single_frame) ex->set_frame_n(edit,1);
        int w=0,h=0;
        const int frames=ex->get_frame_n(edit);
        ex->get_frame_size(edit,&w,&h);
        record("output %d %d %d",w,h,frames);
        if (w<=0||h<=0||w%4||w>1920||h>1080||frames<1||frames>600) {done();return;}
        FILE *f=nullptr;
        if (fopen_s(&f,"output.bgr","wb")!=0) {done();return;}
        int i=0;
        std::vector<PixelBGR> pixels(size_t(w)*h);
        for(;i<frames;++i){
            int x=0,y=0;
            if(!ex->get_pixel_filtered(edit,i,nullptr,&x,&y) || x!=w || y!=h){
                record("query failed %d %d",x,y);break;
            }
            if(!ex->get_pixel_filtered(edit,i,pixels.data(),&x,&y) || x!=w || y!=h){record("failed %d",i);break;}
            if(fwrite(pixels.data(),sizeof(PixelBGR),pixels.size(),f)!=pixels.size())break;
            record("frame %d",i);
        }
        if (fclose(f)==0 && i==frames) record("finished");
        done();
    }
}
BOOL window(HWND,UINT msg,WPARAM,LPARAM,EditHandle* e,FilterPlugin* p) {

    if (msg>=WM_USER && e && !timer &&
        GetEnvironmentVariableA("AUL2_V1_QA",nullptr,0) &&
        GetFileAttributesA("qa.marker")!=INVALID_FILE_ATTRIBUTES &&
        GetFileAttributesA("output.bgr")==INVALID_FILE_ATTRIBUTES) {
        edit=e; plugin=p;
        timer=SetTimer(nullptr,0,650,tick);
        record("ready %p %p %p",e,p,p->hwnd_parent);
    }
    return FALSE;
}
}
extern "C" __declspec(dllexport) AviUtl::FilterPluginDLL* __stdcall GetFilterTable() {
    using F=AviUtl::FilterPluginDLL::Flag;
    table.flag=F::AlwaysActive;
    table.func_init=[](AviUtl::FilterPlugin*)->BOOL{return TRUE;};
    table.func_proc=[](AviUtl::FilterPlugin*,AviUtl::FilterProcInfo*)->BOOL{return FALSE;};
    table.name="LegacyQA";
    table.func_WndProc=window;
    return &table;
}
