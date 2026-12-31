#include "scene_output.hpp"
#include "layer_clip.hpp"
#include "../../PublicSDK/gfxcore_render.hpp"

namespace mesh3d::scene_output {
namespace {
constexpr wchar_t class_name[]=L"Aul2Box.Mesh3D.SceneOutput.1";
constexpr UINT refresh=WM_APP+90;
constexpr UINT_PTR timer=1;
constexpr bool kAutoInsertTopGroup=false;
std::atomic<HWND> window{};
std::atomic<bool> pending{};
std::atomic<uint64_t> graph_epoch{1};
std::atomic<decltype(EDIT_HANDLE::get_edit_state)> edit_state{};
std::atomic<unsigned> generation{};

// Only ids survive an edit callback. Never keep a borrowed object/effect
// handle. Never claim a pre-existing control, even if its name matches.
struct Track {
    int64_t id{};
    int end=-1;
    bool relinquished{};
};
struct Manager {
    EDIT_HANDLE* editor{};
    unsigned project{};
    std::unordered_map<int,Track> tracks;
    bool busy{};
    bool armed{};
    unsigned retries{};
} state;

struct Request {
    EDIT_INFO snapshot{};
    Track* track{};
    int expected=-1;
    unsigned project{};
};

// The first object returned by find_object can be *after* the requested
// frame. A hole at the playhead is not an empty layer.
[[maybe_unused]] int desired_end(EDIT_SECTION& e,const EDIT_INFO& info,Track& track) {
    if (track.relinquished || !e.find_object || !e.get_object_layer_frame ||
        !e.get_object_id || !e.get_layer_lock || !e.get_layer_enable ||
        !e.get_object_flag || !e.find_effect || !e.get_effect_enable) return -1;
    auto top=e.find_object(0,0);
    if (track.id) {
        if (!top || e.get_object_id(top)!=track.id) {
            // Deletion, undo or a layer move is an explicit opt-out.
            track.relinquished=true;
            return -1;
        }
        auto range=e.get_object_layer_frame(top);
        if (range.start!=0 || range.end!=track.end || !e.get_object_section_num ||
            e.get_object_section_num(top)!=1 ||
            !is_bridge(e,top,e.find_effect(top,output))) {
            track.relinquished=true;
            return -1;
        }
        if (e.find_object(0,range.end+1) || !e.move_object_section ||
            (e.get_effect_lock && (e.get_effect_lock(e.find_effect(top,control)) ||
                                   e.get_effect_lock(e.find_effect(top,output))))) return -1;
    } else if (top) {
        // Remember a saved bridge without taking ownership. Deleting it
        // after reopening the project should keep the top layer free.
        if (e.find_effect(top,control) && e.find_effect(top,output)) track.relinquished=true;
        return -1;
    }
    if (info.layer_max<1 || info.layer_max>65535 || !e.get_layer_enable(0) ||
        e.get_layer_lock(0)) return -1;

    int end=-1;
    for (int layer=1;layer<=info.layer_max;++layer) {
        if (!e.get_layer_enable(layer)) continue;
        int frame=0;
        while (auto h=e.find_object(layer,frame)) {
            const auto r=e.get_object_layer_frame(h);
            if (r.layer!=layer || r.start<frame || r.end<r.start || r.end==INT_MAX) return -1;
            frame=r.end+1;
            if (r.end<=end || !e.get_object_flag(h,OBJECT_FLAG_TYPE::ENABLE_GROUP)) continue;
            int blend=0;
            if (eligible_media(e,h,blend)) {
                end=r.end;
                if (end==info.frame_max) return end==track.end ? -1 : end;
            }
        }
    }
    return end==track.end ? -1 : end;
}

[[maybe_unused]] void inspect(void* opaque,EDIT_SECTION* e) {
    auto& req=*static_cast<Request*>(opaque);
    if (e && req.project==generation.load())
        req.expected=desired_end(*e,req.snapshot,*req.track);
}

[[maybe_unused]] void apply(void* opaque,EDIT_SECTION* e) {
    if constexpr (!kAutoInsertTopGroup) {
        (void)opaque;
        (void)e;
        return;
    } else {
        auto& req=*static_cast<Request*>(opaque);
        if (!e || !e->info || req.project!=generation.load() ||
            e->info->scene_id!=req.snapshot.scene_id || req.expected<0 ||
            !e->create_object || !e->create_effect || !e->delete_object ||
            !e->get_effect_list || !e->get_object_section_num ||
            state.editor->get_edit_state()!=EDIT_HANDLE::EDIT_STATE_EDIT ||
            desired_end(*e,*e->info,*req.track)!=req.expected) return;
        auto& track=*req.track;
        if (track.id) {
            auto top=e->find_object(0,0);
            if (top && e->move_object_section(top,1,req.expected))
                track.end=e->get_object_layer_frame(top).end;
            if (track.end!=req.expected) track.relinquished=true;
            return;
        }
        // Both operations share one host undo entry. An incomplete bridge must
        // never be left in the user's scene, or retried on its own notifications.
        track.relinquished=true;
        auto group=e->create_object(control,0,0,req.expected+1);
        if (!group) {
            log_warn(L"GfxCore: unable to create the empty-top group");
            return;
        }
        auto effect=e->create_effect(group,output);
        const auto r=e->get_object_layer_frame(group);
        const auto id=e->get_object_id(group);
        if (!id || r.start!=0 || r.end!=req.expected || !is_bridge(*e,group,effect)) {
            e->delete_object(group);
            log_warn(L"GfxCore: group output unavailable, rolled back new control");
            return;
        }
        track={id,r.end,false};
        log_info(L"GfxCore: attached one output group on the empty top layer");
    }
}

void notify(void*) noexcept {
    graph_epoch.fetch_add(1,std::memory_order_release);
    auto hwnd=window.load();
    if (hwnd && !pending.exchange(true) && !PostMessageW(hwnd,refresh,0,0))
        pending.store(false);
}

bool update() {
    auto editor=state.editor;
    if (!editor || editor->get_edit_state()!=EDIT_HANDLE::EDIT_STATE_EDIT) return true;
    if (state.project!=generation.load()) {
        state.project=generation.load();
        state.tracks.clear();
    }
    Request req{};
    req.project=state.project;
    editor->get_edit_info(&req.snapshot,sizeof(req.snapshot));
    remember_clip_extent(req.snapshot);
    // Automatic Layer-1 Group Control insertion is disabled by default so adding
    // custom objects or media on Layer 2+ never spawns an unsolicited Group Control.
    if constexpr (!kAutoInsertTopGroup) {
        return true;
    } else {
        req.track=&state.tracks[req.snapshot.scene_id];
        if (req.track->relinquished) return true;
        if (!editor->call_read_section_param(&req,inspect)) return false;
        if (req.expected<0) return true;
        auto api=aul2box::render_api();
        if (!api || !api->draw_standard) return false;
        return editor->call_edit_section_param(&req,apply);
    }
}

// Startup and project dialogs run a nested message loop. A registered
// EDIT_HANDLE does not imply that its edit context has been constructed.
// get_host_app_window is explicitly available even during registration.
bool can_query_editor(const EDIT_HANDLE& editor) noexcept {
    HWND main=editor.get_host_app_window ? editor.get_host_app_window() : nullptr;
    if (editor.get_host_app_window && (!main || !IsWindow(main) || !IsWindowEnabled(main)))
        return false;
    // An unowned startup dialog may leave the main window enabled.
    HWND active=GetActiveWindow();
    wchar_t name[32]{};
    return !active || active==main || !GetClassNameW(active,name,32) || wcscmp(name,L"#32770")!=0;
}

// EDIT_HANDLE forbids edits on its notification thread. Dispatch changes
// through our own UI-thread window, after the event and outside the lock.
LRESULT CALLBACK proc(HWND hwnd,UINT msg,WPARAM w,LPARAM l) {
    if (msg==refresh && window.load()==hwnd) {
        pending.store(false);
        state.retries=0;
        state.armed=SetTimer(hwnd,timer,140,nullptr)!=0;
        return 0;
    }
    if (msg==WM_TIMER && w==timer) {
        if (window.load()!=hwnd || !state.armed) return 0;
        KillTimer(hwnd,timer);
        state.armed=false;
        if (state.busy) { notify(nullptr); return 0; }
        state.busy=true;
        try {
            if (state.editor && (!can_query_editor(*state.editor) || (!update() && state.retries++<4)))
                state.armed=SetTimer(hwnd,timer,350,nullptr)!=0;
        } catch (...) { log_warn(L"GfxCore: skipped scene output update"); }
        state.busy=false;
        return 0;
    }
    return DefWindowProcW(hwnd,msg,w,l);
}
} // namespace

// File export freezes the edit graph. Read its state directly so a delayed
// event can never extend an output cache into interactive editing.
uint64_t output_generation() noexcept {
    auto get=edit_state.load(std::memory_order_acquire);
    if (!get || get()!=EDIT_HANDLE::EDIT_STATE_SAVE) return 0;
    return graph_epoch.load(std::memory_order_acquire);
}

void project_changed() noexcept {
    clip_search_hint.store(0,std::memory_order_relaxed);
    generation.fetch_add(1);
    notify(nullptr);
}

void start(HOST_APP_TABLE* host) {
    if (window.load() || !host->create_edit_handle || !host->register_event_listener ||
        !host->register_project_load_handler) return;
    auto editor=host->create_edit_handle();
    if (!editor || !editor->get_edit_info || !editor->get_edit_state ||
        !editor->call_read_section_param || !editor->call_edit_section_param) return;
    WNDCLASSW cls{};
    cls.hInstance=g_dll_module;
    cls.lpfnWndProc=proc;
    cls.lpszClassName=class_name;
    if (!RegisterClassW(&cls)) return;
    HWND hwnd=CreateWindowExW(0,class_name,L"",0,0,0,0,0,HWND_MESSAGE,nullptr,g_dll_module,nullptr);
    if (!hwnd) {
        UnregisterClassW(class_name,g_dll_module);
        return;
    }
    state.editor=editor;
    window.store(hwnd);
    edit_state.store(editor->get_edit_state,std::memory_order_release);
    for (auto event:{EVENT_TYPE::UPDATE_OBJECT,EVENT_TYPE::CHANGE_EDIT_SCENE,EVENT_TYPE::CHANGE_EDIT_STATE})
        host->register_event_listener(event,nullptr,notify);
    // Only a real project load or edit notification may schedule work.
    // RegisterPlugin can be followed by a dialog before the editor exists.
}

void stop() noexcept {
    clip_search_hint.store(0,std::memory_order_relaxed);
    edit_state.store(nullptr,std::memory_order_release);
    graph_epoch.fetch_add(1,std::memory_order_release);
    if (auto hwnd=window.exchange(nullptr)) {
        KillTimer(hwnd,timer);
        DestroyWindow(hwnd);
        UnregisterClassW(class_name,g_dll_module);
    }
    pending.store(false);
    state={};
}
} // namespace mesh3d::scene_output
