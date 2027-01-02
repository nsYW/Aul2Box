#include "common_gfxcore.hpp"
#include "lens_preview.hpp"
#include <commdlg.h>
#include <shlobj.h>
#include <filesystem>
#include <fstream>
#include <windowsx.h>

namespace gfxcore::lens {
namespace fs=std::filesystem;
namespace {
constexpr wchar_t title[]=L"GfxCore Lens Studio";
constexpr wchar_t effect[]=L"レンズフレア光源@Aul2Box_GFX";
constexpr wchar_t item[]=L"レンズファイル";
constexpr const wchar_t* names[]={L"Glow",L"Streak",L"Multi Iris",L"Shimmer",L"Ring",L"Hoop",
                                  L"Glint",L"Sparkle",L"Spike Ball",L"Caustic",L"Lens Orbs",L"Iris"};
const wchar_t* tr(const wchar_t* s) {
    if(g_config && g_config->get_language_text) {
        if(auto p=g_config->get_language_text(g_config,L"GfxCore Lens Studio",s)) return p;
    }
    return s;
}
enum Id {Search=100,Library,Open,Append,Apply,Save,Types,Add,Layers,Duplicate,Up,Down,Remove,Show,Solo,
         Tint,Outer,Property,Slider,Value,Set,Canvas,Info,NewStack,Folder,Reset,Legend};
struct Parameter {int key; const wchar_t* name; int lo,hi;};
constexpr Parameter props[]={
    {1,L"Brightness (%)",-500,1000},{2,L"Scale (%)",0,1000},{3,L"Axis distance (%)",-300,300},
    {4,L"Cross distance (%)",-300,300},{5,L"Offset X (%)",-100,100},{6,L"Offset Y (%)",-100,100},
    {7,L"Rotation (deg)",-360,360},{8,L"Stretch X (%)",1,400},{9,L"Stretch Y (%)",1,400},
    {10,L"Gamma",0,5},{11,L"Aperture blades",0,32},{19,L"Follow axis",0,1},
    {20,L"Arc (deg)",0,360},{21,L"Arc rotation",-360,360},{22,L"Arc softness",0,100},
    {23,L"Roundness",0,100},{24,L"Length (%)",1,500},{25,L"Width (%)",1,300},
    {26,L"Repetitions",1,256},{27,L"Random seed",0,10000},{28,L"Trigger brightness",-1000,1000},
    {29,L"Trigger scale",-500,500},{30,L"Trigger rotation",-360,360},{31,L"Range (+edge / -center)",-100,100}
};
std::string utf8(const std::wstring& path) {
    int n=WideCharToMultiByte(CP_UTF8,0,path.data(),int(path.size()),nullptr,0,nullptr,nullptr);
    std::string s(n,0);
    if(n) WideCharToMultiByte(CP_UTF8,0,path.data(),int(path.size()),s.data(),n,nullptr,nullptr);
    return s;
}
struct Editor {
    EDIT_SECTION* edit{};
    OBJECT_HANDLE selected{};
    HWND dlg{};
    HFONT font{};
    int scale=100;
    std::vector<fs::path> files;
    fs::path root,current;
    Stack rows{create(1),create(2)};
    Preview preview;
    int layer=0;
    float x=-94,y=-47;
    bool dirty=false,dragging=false,ready=false;
    COLORREF palette[16]{};
    ~Editor(){if(font) DeleteObject(font);}
    int px(int n) const {return MulDiv(n,scale,100);}
    HWND ctl(int id) const {return GetDlgItem(dlg,id);}
    LRESULT send(int id,UINT msg,WPARAM w=0,LPARAM l=0) const {return SendMessageW(ctl(id),msg,w,l);}
    void control(int id,const wchar_t* kind,const wchar_t* label,int l,int top,int w,int h,DWORD style=0) {
        auto handle=CreateWindowExW(0,kind,tr(label),WS_CHILD|WS_VISIBLE|style,px(l),px(top),px(w),px(h),
                                    dlg,reinterpret_cast<HMENU>(INT_PTR(id)),nullptr,nullptr);
        SendMessageW(handle,WM_SETFONT,reinterpret_cast<WPARAM>(font),TRUE);
    }
    void button(int id,const wchar_t* label,int l,int top,int w){
        control(id,L"BUTTON",label,l,top,w,29,WS_TABSTOP);
    }
    void text(int id,const wchar_t* s){SetWindowTextW(ctl(id),tr(s));}
    bool leave() const {
        return !dirty || MessageBoxW(dlg,tr(L"Discard unsaved changes?"),tr(title),MB_YESNO|MB_ICONWARNING)==IDYES;
    }
    void library() {
        wchar_t filter[256]{};
        GetWindowTextW(ctl(Search),filter,256);
        CharLowerBuffW(filter,DWORD(wcslen(filter)));
        send(Library,LB_RESETCONTENT);
        for(size_t i=0;i<files.size();++i) {
            std::wstring name=files[i].lexically_relative(root).replace_extension().native();
            std::wstring lower=name;
            CharLowerBuffW(lower.data(),DWORD(lower.size()));
            if(lower.find(filter)==lower.npos) continue;
            auto index=send(Library,LB_ADDSTRING,0,LPARAM(name.c_str()));
            if(index>=0) send(Library,LB_SETITEMDATA,WPARAM(index),LPARAM(i));
        }
        send(Library,LB_SETHORIZONTALEXTENT,px(620));
        auto count=std::to_wstring(send(Library,LB_GETCOUNT))+L" / "+std::to_wstring(files.size());
        SetWindowTextW(ctl(Info),count.c_str());
    }
    void scan() {
        files.clear();
        std::error_code ec;
        for(fs::recursive_directory_iterator it(root,fs::directory_options::skip_permission_denied,ec),end;
            !ec && it!=end && files.size()<10000;it.increment(ec)) {
            auto& file=it->path();
            if(it.depth()>6 || (GetFileAttributesW(file.c_str())&FILE_ATTRIBUTE_REPARSE_POINT)){
                it.disable_recursion_pending(); continue;
            }
            auto ext=file.extension();
            if(!_wcsicmp(ext.c_str(),L".ofp")||!_wcsicmp(ext.c_str(),L".aulf")) files.push_back(file);
        }
        std::sort(files.begin(),files.end());
        library();
    }
    void redraw(bool autoPosition=false) {
        ready=preview.render(rows,x,y);
        if(ready && autoPosition && std::none_of(preview.pixels.begin(),preview.pixels.end(),[](auto c){return c&0xffffff;})) {
            x=0;y=0;
            preview.render(rows,x,y);
            if(std::none_of(preview.pixels.begin(),preview.pixels.end(),[](auto c){return c&0xffffff;})) {
                x=239;preview.render(rows,x,y);
            }
        }
        InvalidateRect(ctl(Canvas),nullptr,FALSE);
    }
    void draw(const DRAWITEMSTRUCT& d) const {
        BITMAPINFO b{};
        b.bmiHeader={sizeof(BITMAPINFOHEADER),Preview::width,-Preview::height,1,32,BI_RGB,0,0,0,0,0};
        StretchDIBits(d.hDC,0,0,d.rcItem.right,d.rcItem.bottom,0,0,Preview::width,Preview::height,
                      preview.pixels.data(),&b,DIB_RGB_COLORS,SRCCOPY);
        if(!ready) {
            SetTextColor(d.hDC,RGB(255,255,255));
            SetBkMode(d.hDC,TRANSPARENT);
            RECT rect=d.rcItem;
            DrawTextW(d.hDC,tr(L"GPU preview unavailable"),-1,&rect,DT_CENTER|DT_VCENTER|DT_SINGLELINE);
        }
    }
    const Parameter& parameter() const {
        const int i=int(send(Property,CB_GETCURSEL));
        const LRESULT raw=i<0?0:send(Property,CB_GETITEMDATA,i);
        const size_t idx=(raw>=0&&static_cast<size_t>(raw)<std::size(props))?static_cast<size_t>(raw):0u;
        return props[idx];
    }
    void properties() {
        int prev=parameter().key;
        const int kind=int(rows[layer][0]);
        const bool iris=kind==4||kind==14||kind==15;
        const bool rays=kind==5||kind==8||kind==9||kind==11;
        send(Property,CB_RESETCONTENT);
        int selectedProp=0;
        for(int i=0;i<int(std::size(props));++i) {
            const int k=props[i].key;
            if((k==11||k==23)&&!iris) continue;
            if((k==24||k==26)&&!(rays||kind==2||kind==4||kind==14)) continue;
            if(k==25 && !(kind==2||kind==6||kind==7||kind==8||kind==9||kind==11||kind==12)) continue;
            if(k==27 && !(kind==4||kind==14||(rays&&kind!=8))) continue;
            auto index=send(Property,CB_ADDSTRING,0,LPARAM(tr(props[i].name)));
            if(index<0) continue;
            send(Property,CB_SETITEMDATA,WPARAM(index),i);
            if(k==prev) selectedProp=int(index);
        }
        send(Property,CB_SETCURSEL,selectedProp);
    }
    void value() {
        auto& prop=parameter();
        auto v=rows[layer][prop.key];
        if(prop.key==19) v=float(unsigned(std::max(0.f,std::floor(v+.5f)))&1u);
        wchar_t number[48]{};
        swprintf_s(number,L"%.6g",double(v));
        SetWindowTextW(ctl(Value),number);
        SetScrollPos(ctl(Slider),SB_CTL,int(std::clamp((v-prop.lo)/(prop.hi-prop.lo),0.f,1.f)*1000),TRUE);
    }
    void refresh(bool autoPosition=false) {
        send(Layers,LB_RESETCONTENT);
        int i=0;
        for(auto& row:rows) {
            auto kind=std::find(std::begin(kinds),std::end(kinds),int(row[0]))-std::begin(kinds);
            const size_t kidx=(kind>=0&&static_cast<size_t>(kind)<std::size(names))?static_cast<size_t>(kind):0u;
            std::wstring caption=std::to_wstring(++i)+L"    "+(row[15]==2?L"★ ":row[15]==0?L"○ ":L"● ")+tr(names[kidx]);
            send(Layers,LB_ADDSTRING,0,LPARAM(caption.c_str()));
        }
        send(Layers,LB_SETCURSEL,layer);
        std::wstring caption=tr(title);
        if(!current.empty()) caption+=L"    "+current.filename().native();
        SetWindowTextW(dlg,(caption+(dirty?L" *":L"")).c_str());
        properties();
        value();
        redraw(autoPosition);
    }
    void load(const fs::path& path,bool append) {
        auto& s=read(path.native());
        if(s.empty() || (append && rows.size()+s.size()>limit)) {
            MessageBoxW(dlg,tr(L"Invalid lens file or too many layers"),tr(title),MB_ICONWARNING); return;
        }
        if(append){
            layer=int(rows.size());
            rows.insert(rows.end(),s.begin(),s.end());
            dirty=true;
        } else {
            if(!leave()) return;
            rows=s; layer=0; dirty=false; current=path;
        }
        refresh(true);
    }
    bool save() {
        wchar_t name[2048]{};
        OPENFILENAMEW f{sizeof(OPENFILENAMEW)};
        f.hwndOwner=dlg; f.lpstrFile=name; f.nMaxFile=2048;
        f.lpstrFilter=L"Aul2Box Lens (*.aulf)\0*.aulf\0"; f.lpstrDefExt=L"aulf";
        f.Flags=OFN_OVERWRITEPROMPT|OFN_NOCHANGEDIR|OFN_PATHMUSTEXIST;
        if(!GetSaveFileNameW(&f)) return false;
        fs::path path(name);
        if(_wcsicmp(path.extension().c_str(),L".aulf")) {
            MessageBoxW(dlg,tr(L"Save with the .aulf extension"),tr(title),MB_ICONWARNING);return false;
        }
        std::ofstream output(path,std::ios::binary);
        output<<encode(rows);
        output.close();
        if(!output || read(name)!=rows){
            MessageBoxW(dlg,tr(L"Cannot save lens file"),tr(title),MB_ICONWARNING);return false;
        }
        current=path; dirty=false; refresh(); scan();
        return true;
    }
    void changeValue(float v) {
        if(!std::isfinite(v)||std::abs(v)>1000000) {value();return;}
        const int key=parameter().key;
        if(key==26||key==11||key==19||key==27) v=std::round(v);
        if(key==19) {
            const unsigned upper=unsigned(std::max(0.f,std::floor(rows[layer][19]+.5f)))&~1u;
            v=float(upper|(std::clamp(v,0.f,1.f)>=.5f?1u:0u));
        }
        if(key==10) v=std::clamp(v,.15f,5.f);
        if(rows[layer][key]==v){ value();return; }
        rows[layer][key]=v;
        dirty=true;
        value();redraw();
    }
    void command(int id,int code) {
        if(id==IDCANCEL){if(leave()) EndDialog(dlg,0);return;}
        if(id==Search&&code==EN_CHANGE){library();return;}
        if(id==Property&&code==CBN_SELCHANGE){value();return;}
        if(id==Library||id==Append) {
            if(id==Library&&code!=LBN_DBLCLK) return;
            auto index=send(Library,LB_GETCURSEL);
            if(index>=0) {
                size_t f=size_t(send(Library,LB_GETITEMDATA,index));
                if(f<files.size()) load(files[f],id==Append);
            }
            return;
        }
        if(id==Layers&&code==LBN_SELCHANGE) {
            int i=int(send(Layers,LB_GETCURSEL));
            if(i>=0 && i<int(rows.size())) {layer=i; properties();value();}
            return;
        }
        if(code!=BN_CLICKED) return;
        if(id==Open||id==Folder) {
            wchar_t name[2048]{};
            OPENFILENAMEW f{sizeof(OPENFILENAMEW)};
            f.hwndOwner=dlg; f.lpstrFile=name; f.nMaxFile=2048;
            f.lpstrFilter=L"Lens (*.ofp, *.aulf)\0*.ofp;*.aulf\0";
            f.Flags=OFN_FILEMUSTEXIST|OFN_NOCHANGEDIR;
            if(GetOpenFileNameW(&f)){
                if(id==Folder){root=fs::path(name).parent_path();scan();}
                else load(name,false);
            }
            return;
        }
        if(id==Save){save();return;}
        if(id==Apply){
            if((current.empty()||dirty) && !save()) return;
            if(!selected || !edit || !edit->set_object_item_value ||
               !edit->set_object_item_value(selected,effect,item,utf8(current.native()).c_str())) {
                MessageBoxW(dlg,tr(L"Select the Lens Flare object or use its Lens file picker."),tr(title),MB_ICONINFORMATION);
                return;
            }
            EndDialog(dlg,IDOK); return;
        }
        if(id==NewStack){
            if(leave()){rows={create(1)};current.clear();layer=0;dirty=false;refresh();}
            return;
        }
        if(id==Set||id==IDOK) {
            wchar_t tmp[64]{};
            GetWindowTextW(ctl(Value),tmp,64);
            wchar_t* end=nullptr;
            auto v=wcstod(tmp,&end);
            if(end!=tmp&&*end==0) changeValue(float(v));
            else value();
            return;
        }
        if(id==Add||id==Duplicate) {
            if(rows.size()>=limit) return;
            int kind=int(send(Types,CB_GETCURSEL));
            if(id==Add&&(kind<0||kind>=int(std::size(kinds)))) return;
            Row r=id==Add?create(kinds[kind]):rows[layer];
            rows.insert(rows.begin()+layer+1,r);++layer;
        } else if(id==Remove && rows.size()>1) {
            rows.erase(rows.begin()+layer);
            layer=std::min(layer,int(rows.size())-1);
        } else if(id==Up&&layer>0) {
            std::swap(rows[layer],rows[layer-1]);--layer;
        } else if(id==Down&&layer+1<int(rows.size())) {
            std::swap(rows[layer],rows[layer+1]);++layer;
        } else if(id==Show) rows[layer][15]=rows[layer][15]>0?0.f:1.f;
        else if(id==Solo) rows[layer][15]=rows[layer][15]==2?1.f:2.f;
        else if(id==Reset) rows[layer]=create(int(rows[layer][0]));
        else if(id==Tint||id==Outer) {
            float* col=rows[layer].data()+(id==Tint?12:16);
            CHOOSECOLORW cc{sizeof(CHOOSECOLORW)};
            cc.hwndOwner=dlg; cc.lpCustColors=palette; cc.Flags=CC_RGBINIT|CC_FULLOPEN;
            auto ch=[](float v){return int(std::lround(std::clamp(std::isfinite(v)?v:0.f,0.f,1.f)*255.f));};
            cc.rgbResult=RGB(ch(col[0]),ch(col[1]),ch(col[2]));
            if(!ChooseColorW(&cc)) return;
            col[0]=GetRValue(cc.rgbResult)/255.f;
            col[1]=GetGValue(cc.rgbResult)/255.f;
            col[2]=GetBValue(cc.rgbResult)/255.f;
        } else return;
        dirty=true;
        refresh();
    }
    void init(HWND window) {
        dlg=window;
        const int sw=GetSystemMetrics(SM_CXSCREEN),sh=GetSystemMetrics(SM_CYSCREEN);
        scale=std::clamp(std::min({(sw-16)*100/1040,(sh-100)*100/570,int(GetDpiForWindow(dlg)*100/96)}),60,200);
        RECT bounds{0,0,px(1040),px(570)};
        AdjustWindowRect(&bounds,DWORD(GetWindowLongPtrW(dlg,GWL_STYLE)),FALSE);
        const int w=bounds.right-bounds.left,h=bounds.bottom-bounds.top;
        SetWindowPos(dlg,nullptr,(sw-w)/2,(sh-h)/2,w,h,SWP_NOZORDER);
        font=CreateFontW(-px(15),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe UI");
        constexpr DWORD list=WS_TABSTOP|WS_BORDER|WS_VSCROLL|LBS_NOINTEGRALHEIGHT|LBS_NOTIFY;
        constexpr DWORD combo=WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL;
        control(-1,L"STATIC",L"Library  /  Double-click to open",14,15,268,23);
        control(Search,L"EDIT",L"",14,41,175,25,WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL);
        control(Info,L"STATIC",L"",195,43,90,23,SS_RIGHT);
        control(Library,L"LISTBOX",L"",14,74,270,390,list|WS_HSCROLL);
        button(Append,L"Append selection",14,473,270);
        button(Folder,L"Index file folder",14,516,158);button(Open,L"Open",178,516,106);
        control(Canvas,L"STATIC",L"",300,15,480,270,SS_OWNERDRAW|WS_DISABLED);
        control(Legend,L"STATIC",L"Drag the light to preview edge and center triggers",300,296,480,25);
        control(Property,L"COMBOBOX",L"",300,334,293,420,combo);
        control(Value,L"EDIT",L"",601,334,93,25,WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL);
        button(Set,L"Set",701,332,79);
        control(Slider,L"SCROLLBAR",L"",300,375,480,22,SBS_HORZ|WS_TABSTOP);
        SetScrollRange(ctl(Slider),SB_CTL,0,1000,FALSE);
        button(Tint,L"Core color",300,416,153);button(Outer,L"Outer color",462,416,153);
        button(Reset,L"Reset element",624,416,156);
        button(NewStack,L"New",300,516,108);button(Save,L"Save as",417,516,150);
        button(Apply,L"Apply to selection",576,516,204);
        control(-1,L"STATIC",L"Lens elements",796,15,228,23);
        control(Types,L"COMBOBOX",L"",796,41,155,350,combo);
        for(auto name:names) send(Types,CB_ADDSTRING,0,LPARAM(tr(name)));
        send(Types,CB_SETCURSEL);
        button(Add,L"Add",956,39,68);
        control(Layers,L"LISTBOX",L"",796,74,228,349,list);
        button(Show,L"Show / hide",796,433,112);button(Solo,L"Solo",914,433,110);
        button(Up,L"Up",796,473,112);button(Down,L"Down",914,473,110);
        button(Duplicate,L"Duplicate",796,516,112);button(Remove,L"Remove",914,516,110);
        wchar_t docs[MAX_PATH]{};
        if(SUCCEEDED(SHGetFolderPathW(nullptr,CSIDL_PERSONAL,nullptr,SHGFP_TYPE_CURRENT,docs))){
            root=fs::path(docs)/L"VideoCopilot"/L"Optical Flares"/L"Optical Flares Presets";
            scan();
        }
        init_preview(preview);
        if(edit && edit->get_selected_object && (!edit->get_selected_object_num||edit->get_selected_object_num()>0))
            selected=edit->get_selected_object(0);
        if(selected && edit->get_object_item_value) {
            auto name=wide(edit->get_object_item_value(selected,effect,item));
            if(!name.empty()&&!read(name).empty()){load(name,false);return;}
        }
        refresh();
    }
    INT_PTR handle(UINT msg,WPARAM w,LPARAM l) {
        switch(msg) {
        case WM_CLOSE:command(IDCANCEL,0);return TRUE;
        case WM_COMMAND:command(LOWORD(w),HIWORD(w));return TRUE;
        case WM_DRAWITEM:
            if(w==Canvas){draw(*reinterpret_cast<DRAWITEMSTRUCT*>(l));return TRUE;} break;
        case WM_LBUTTONDOWN:
        case WM_MOUSEMOVE: {
            int a=GET_X_LPARAM(l)-px(300),b=GET_Y_LPARAM(l)-px(15);
            if(msg==WM_LBUTTONDOWN && a>=0 && a<px(480) && b>=0 && b<px(270)) {
                dragging=true;SetCapture(dlg);
            }
            if(!dragging) break;
            x=float(MulDiv(a,100,scale)-240);y=float(MulDiv(b,100,scale)-135);
            redraw();return TRUE;
        }
        case WM_LBUTTONUP:if(dragging) ReleaseCapture();dragging=false;return TRUE;
        case WM_CAPTURECHANGED:dragging=false;break;
        case WM_HSCROLL:
            if(HWND(l)==ctl(Slider)) {
                int n=GetScrollPos(ctl(Slider),SB_CTL);
                switch(LOWORD(w)) {
                case SB_THUMBTRACK:case SB_THUMBPOSITION:n=HIWORD(w);break;
                case SB_LINELEFT:--n;break;
                case SB_LINERIGHT:++n;break;
                case SB_PAGELEFT:n-=50;break;
                case SB_PAGERIGHT:n+=50;break;
                default:return TRUE;
                }
                auto& p=parameter();
                changeValue(float(p.lo)+(p.hi-p.lo)*float(std::clamp(n,0,1000))*.001f);
                return TRUE;
            }
        }
        return FALSE;
    }
    static INT_PTR CALLBACK proc(HWND hwnd,UINT msg,WPARAM w,LPARAM l) noexcept {
        try {
            if(msg==WM_INITDIALOG) {
                SetWindowLongPtrW(hwnd,DWLP_USER,l);
                reinterpret_cast<Editor*>(l)->init(hwnd);
                return TRUE;
            }
            auto* self=reinterpret_cast<Editor*>(GetWindowLongPtrW(hwnd,DWLP_USER));
            if(self) return self->handle(msg,w,l);
        } catch(...) {EndDialog(hwnd,IDCANCEL);}
        return FALSE;
    }
};
}
void menu(EDIT_SECTION* edit) {
    try {
        Editor editor;
        editor.edit=edit;
        struct alignas(4) Template { DLGTEMPLATE dialog; WORD menuName,windowClass,caption; };
        Template t{};
        t.dialog.style=WS_POPUP|WS_CAPTION|WS_SYSMENU|DS_MODALFRAME|DS_CENTER;
        if(DialogBoxIndirectParamW(GetModuleHandleW(nullptr),&t.dialog,GetActiveWindow(),
                                   Editor::proc,LPARAM(&editor))==-1)
            log_error(L"Cannot open GfxCore Lens Studio");
    } catch(...) {log_error(L"GfxCore Lens Studio failed");}
}
} // namespace gfxcore::lens
