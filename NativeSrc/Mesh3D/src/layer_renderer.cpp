#include "gpu_renderer.hpp"
#include "camera_view.hpp"
#include "layer_projected.hpp"
#include <d3d11_1.h>
#include "../../PublicSDK/gfxcore_render.hpp"
#include "scene_output.hpp"
#include "layer_blend.hpp"
#include "layer_clip.hpp"
#include "../../PublicSDK/d3d11_state_guard.hpp"
#include "layer_vs_dxbc.hpp"
#include "layer_ps_dxbc.hpp"
#include "layer_direct_dxbc.hpp"
#include "layer_collect_dxbc.hpp"

namespace mesh3d {
using namespace DirectX;
using Microsoft::WRL::ComPtr;
bool collect_layer(FILTER_PROC_VIDEO*,ID3D11Texture2D*,const OBJECT_IMAGE_PARAM&,int,CAMERA_MODE,ID3D11Texture2D*,unsigned,OBJECT_HANDLE,bool);
extern "C" bool Mesh3D_FinishStandardV1(FILTER_PROC_VIDEO*) noexcept;

namespace {
struct Constants {
    XMFLOAT4X4 view, projection;
    float width, height, alpha;
    unsigned blend;
    XMFLOAT4 maskX, maskY;
};
static_assert(sizeof(Constants)==176);

// Returning false terminates the *entire* remaining video chain. Verify the
// position on every call so inserting a new filter after this one is safe.
bool terminal(EDIT_SECTION* edit,const OBJECT_INFO& obj,int& mode,int64_t script_owner=0) {
    if (!edit || !edit->get_effect_list || !edit->get_effect_type_flag ||
        !edit->get_effect_enable || !edit->get_effect_item_value || !edit->find_effect ||
        !obj.handle || !obj.effect_handle || obj.is_filter_object() || obj.num>1 || obj.effect_layer!=obj.layer) return false;
    auto output=edit->find_effect(obj.handle,L"標準描画");
    if (!output || !edit->get_effect_enable(output)) return false;
    mode=parse_layer_blend(edit->get_effect_item_value(output,L"合成モード"));
    if (mode<0) return false;
    EFFECT_HANDLE list[128]{};
    const int count=edit->get_effect_list(obj.handle,list,128);
    if (count<=0 || count>=128) return false;
    // obj.effect creates a temporary filter, with its own effect ID, outside
    // the persistent object chain. Resolve the caller only on this object.
    EFFECT_HANDLE caller=obj.effect_handle;
    if (script_owner && edit->get_effect_id(caller)!=script_owner) {
        if (!edit->get_effect_name || !obj.effect_id || edit->get_effect_id(caller)!=obj.effect_id)
            return false;
        const auto name=edit->get_effect_name(caller);
        if (!name) return false;
        constexpr std::wstring_view dispatchers[]={
            L"GfxCore::Dispatch",L"Mesh3D::Dispatch",L"ColorIO::Dispatch",L"CompKit::Dispatch",
            L"PerfOpt::Dispatch",L"SmartFX::Dispatch",L"ParticleFX::Dispatch",L"TextVec::Dispatch"
        };
        if (std::find(std::begin(dispatchers),std::end(dispatchers),std::wstring_view(name))==
            std::end(dispatchers)) return false;
        caller=nullptr;
        for (int i=0;i<count;++i) {
            auto item=list[i];
            if (!item || item==obj.effect_handle) return false;
            if (edit->get_effect_id(item)!=script_owner) continue;
            int kind=0, flags=0;
            if (caller || item==output || !edit->get_effect_enable(item) ||
                !edit->get_effect_type_flag(item,&kind,&flags) || !(flags&EDIT_HANDLE::EFFECT_FLAG_VIDEO) ||
                (kind!=EDIT_HANDLE::EFFECT_TYPE_FILTER && kind!=EDIT_HANDLE::EFFECT_TYPE_INPUT)) return false;
            caller=item;
        }
        if (!caller) return false;
    }
    bool found=false;
    for (int k=0;k<count;++k) {
        if (list[k]==caller) {found=true;continue;}
        if (!found || !list[k] || list[k]==output || !edit->get_effect_enable(list[k])) continue;
        int type=0, flags=0;
        if (!edit->get_effect_type_flag(list[k],&type,&flags) ||
            (flags&EDIT_HANDLE::EFFECT_FLAG_VIDEO)) return false;
    }
    return found;
}

// For a single flat upstream picture the raw media plus its output transform
// suffice. Never ask for layer:N+ (it could re-enter effect rendering), and
// never infer coverage from the already composited framebuffer alpha.
bool read_flat_mask(FILTER_PROC_VIDEO* video,GpuRenderer::LayerMask& mask,OBJECT_HANDLE media,
                    OBJECT_HANDLE bridge) {
    const auto& obj=*video->object;
    const auto& e=*video->edit;
    using Flag=OBJECT_FLAG_TYPE;
    if (!video->get_image_object || !e.get_object_flag || !e.get_effect_name ||
        !e.get_object_layer_frame || obj.layer<=0 ||
        (!bridge && (!video->copy_image_resource || !video->get_image_resource_texture2d)) ||
        obj.is_camera_target() || (!media && (obj.is_group_target() || obj.effect_layer!=obj.layer)) ||
        obj.layer>last_clip_layer || e.get_object_flag(media ? media : obj.handle,Flag::CLIPPING_OBJECT)) return false;
    // A validated top bridge has no ancestors. Do not reconstruct a mask
    // under an animated group or when the controller itself is clipped.
    if (media) {
        XMMATRIX group;
        if (!bridge || e.get_object_flag(bridge,Flag::CLIPPING_OBJECT) ||
            e.get_object_flag(bridge,Flag::CLIPPING_UPPER_OBJECT) ||
            !video->get_group_matrix || !video->get_group_matrix(&group) || !XMMatrixIsIdentity(group)) return false;
    }
    const auto* info=e.info;
    const bool bounded=info && info->scene_id==video->scene->id && info->layer_max>=obj.layer;
    auto active=[&](int layer) -> OBJECT_HANDLE {
        if (bounded && e.get_layer_enable && !e.get_layer_enable(layer)) return nullptr;
        return video->get_image_object(layer,0);
    };
    auto previous=[&](int& layer) -> OBJECT_HANDLE {
        while (layer>0)
            if (auto h=active(--layer)) return h;
        return nullptr;
    };
    int above=obj.layer;
    auto upper=previous(above);
    if (!upper || e.get_object_layer_frame(upper).layer!=above ||
        e.get_object_flag(upper,Flag::CLIPPING_UPPER_OBJECT)) return false;
    const bool through_upper=e.get_object_flag(media ? media : obj.handle,Flag::CLIPPING_UPPER_OBJECT);
    const bool explicit_mask=e.get_object_flag(upper,Flag::CLIPPING_OBJECT);
    if (through_upper==explicit_mask) return false;
    int prior=above;
    if (auto h=previous(prior)) {
        if (e.get_object_flag(h,Flag::CLIPPING_OBJECT)) return false;
    } else if (prior) return false;
    // If this layer supplies coverage to the following one, keep its isolated
    // image for the host. The group callback can lack edit.info, including
    // during export. Limit that probe to the same span as needs_host_clip.
    if (!bounded && !bridge) return false;
    if (bounded && info->layer_max>last_clip_layer) return false;
    const int last=bounded ? info->layer_max : (std::min)(obj.layer+8,last_clip_layer);
    int lower=obj.layer;
    while (lower<last) {
        if (auto h=active(++lower)) {
            if (e.get_object_flag(h,Flag::CLIPPING_UPPER_OBJECT)) return false;
            break;
        }
    }
    if (above>0) {
        if (!e.find_object) return false;
        const int frame=obj.origin_frame;
        for (int layer=0; layer<above; ++layer) {
            auto h=e.find_object(layer,frame);
            if (!h || h==bridge) continue;
            auto range=e.get_object_layer_frame(h);
            if (range.start>frame || range.end<frame) continue;
            EFFECT_HANDLE first{};
            int type=0,flags=0;
            if (e.get_effect_list(h,&first,1)<1 || !first ||
                !e.get_effect_type_flag(first,&type,&flags) || type==EDIT_HANDLE::EFFECT_TYPE_CONTROL) return false;
        }
    }
    auto& p=mask.pose;
    if (!video->get_output_image_param(upper,0,&p,sizeof(p)) ||
        p.rx || p.ry || p.z || p.cz || !p.sx || !p.sy) return false;
    for (float v:{p.x,p.y,p.rz,p.cx,p.cy,p.sx,p.sy,p.alpha})
        if (!std::isfinite(v)) return false;
    // The group runs inside AviUtl's clipping pass, which retains the
    // processed alpha of the upper layer. Applying a raw mask here would
    // discard its filters and multiply coverage a second time.
    if (bridge) {
        int upperBlend=0;
        return scene_output::single_media(e,upper,upperBlend);
    }
    // Outside a group we can only obtain an unfiltered source texture.
    auto out=e.find_effect(upper,L"標準描画");
    if (!out || !e.get_effect_enable(out)) return false;
    EFFECT_HANDLE list[16]{};
    int count=e.get_effect_list(upper,list,16);
    if (count<=0 || count>=16) return false;
    bool input=false;
    for (int i=0;i<count;++i) {
        auto effect=list[i];
        if (!effect || effect==out || !e.get_effect_enable(effect)) continue;
        int type=0,flags=0;
        if (!e.get_effect_type_flag(effect,&type,&flags)) return false;
        if (!(flags&EDIT_HANDLE::EFFECT_FLAG_VIDEO)) continue;
        if (type!=EDIT_HANDLE::EFFECT_TYPE_INPUT || input) return false;
        auto n=e.get_effect_name(effect);
        if (!n || (std::wcscmp(n,L"図形") && std::wcscmp(n,L"画像ファイル") &&
                   std::wcscmp(n,L"動画ファイル"))) return false;
        input=true;
    }
    if (!input) return false;
    constexpr auto local=L"resource:GfxCore.Clip";
    wchar_t key[32]{};
    if (swprintf_s(key,L"layer:%d",above+1)<=0 || !video->copy_image_resource(local,key)) return false;
    mask.texture=video->get_image_resource_texture2d(local);
    return mask.texture!=nullptr;
}

// One render ID denotes a single read-only scene evaluation. Verify the
// bridge chain on the first callback, then validate the live effect ID on
// distinct siblings. No borrowed handle or child eligibility is cached.
bool active_bridge(const FILTER_PROC_VIDEO& video,OBJECT_HANDLE group) {
    const auto& o=*video.object;
    const auto& s=*video.scene;
    const auto& e=*video.edit;
    if (!group || !o.effect_handle) return false;
    if (!s.rendering_id || !o.effect_id || !e.get_effect_id || group!=o.handle ||
        e.get_effect_id(o.effect_handle)!=o.effect_id)
        return scene_output::is_bridge(e,group,o.effect_handle);
    struct Checked {
        int64_t render,effect;
        int scene,origin,frame,layer;
    };
    static thread_local Checked checked{};
    if (checked.render!=s.rendering_id || checked.effect!=o.effect_id ||
        checked.scene!=s.id || checked.origin!=s.origin_id || checked.frame!=o.origin_frame ||
        checked.layer==o.layer) {
        checked={};
        if (!scene_output::is_bridge(e,group,o.effect_handle)) return false;
    }
    checked={s.rendering_id,o.effect_id,s.id,s.origin_id,o.origin_frame,o.layer};
    return true;
}

// The effect belongs to the control, but OBJECT_INFO::id and layer describe
// the media being rendered. Validate both identities in this callback. In
// particular, never pass the group handle as the media output transform.
OBJECT_HANDLE group_target(FILTER_PROC_VIDEO* v,int& blend,OBJECT_HANDLE& group,bool& nested,bool& split) {
    const auto& o=*v->object;
    if (!v->edit || !v->get_group_control_object || !v->get_image_object ||
        !o.is_group_target() || o.is_filter_object() ||
        o.effect_layer!=0 || o.layer<=0 || !o.id) return nullptr;
    const auto& e=*v->edit;
    if (!e.get_object_id || !e.get_object_layer_frame) return nullptr;
    group=v->get_group_control_object(0);
    auto parent=v->get_group_control_object(1);
    nested=parent!=nullptr;
    if (nested) {
        // The SDK returns the nearest group first and supplies the product
        // of all transforms. Never bypass a second filter or an out-of-order
        // ancestor by treating it as a pure coordinate transform.
        if (!e.get_effect_list || !e.find_effect || !e.get_effect_enable || !e.get_object_flag) return nullptr;
        int below=o.layer;
        for (int depth=1;parent;++depth) {
            if (depth>=15 || !group) return nullptr;
            const int layer=e.get_object_layer_frame(group).layer;
            EFFECT_HANDLE items[2]{};
            if (layer<1 || layer>=below || e.get_effect_list(group,items,2)!=1 ||
                !items[0] || items[0]!=e.find_effect(group,scene_output::control) ||
                !e.get_effect_enable(items[0]) || e.get_object_flag(group,OBJECT_FLAG_TYPE::CLIPPING_OBJECT) ||
                e.get_object_flag(group,OBJECT_FLAG_TYPE::CLIPPING_UPPER_OBJECT)) return nullptr;
            below=layer;
            group=parent;
            parent=v->get_group_control_object(depth+1);
        }
    }
    auto h=v->get_image_object(o.layer,0.0);
    if (!h || h==group || e.get_object_id(h)!=o.id ||
        e.get_object_layer_frame(h).layer!=o.layer) return nullptr;
    // Only reuse the effect-chain classification for a locked file export.
    // Object poses, clipping, textures and frame-specific camera/group state
    // must still be sampled on every draw. No SDK handles cross callbacks.
    struct Classification {
        uint64_t epoch;
        int64_t effect, object;
        int scene, layer, blend;
        bool split;
    };
    static thread_local Classification slots[256]{};
    auto& slot=slots[unsigned(o.layer)%std::size(slots)];
    const auto epoch=!nested && group==o.handle && o.effect_id && o.effect_handle &&
        e.get_effect_id && e.get_effect_id(o.effect_handle)==o.effect_id ?
        scene_output::output_generation() : 0;
    if (epoch && slot.epoch==epoch && slot.object==o.id && slot.layer==o.layer &&
        slot.scene==v->scene->id && slot.effect==o.effect_id) {
        blend=slot.blend;
        split=slot.split;
    } else {
        if (!active_bridge(*v,group) || !scene_output::eligible_media(e,h,blend,&split)) return nullptr;
        if (epoch) slot={epoch,o.effect_id,o.id,v->scene->id,o.layer,blend,split};
    }
    if (split) {
        if (!v->param || o.num<1 || o.index<0 || o.index>=o.num) return nullptr;
    } else if (o.num>1) return nullptr;
    return h;
}

// Camera callbacks can arrive in object order (e.g. layers 2,4,3). Prove
// each skipped slot belongs to the same kind of media before reusing a
// backdrop. Keep only numbers, never host pointers, between callbacks.
struct PlaneRun {
    int64_t rendering=0;
    int scene=0,frame=0,low=0,high=0,last=-1;
    // Absolute layer bits, with only the words in [low,high] live.
    // Reset is O(1). Advancing a contiguous run touches just one word,
    // including when the run crosses a 64-layer boundary.
    static constexpr unsigned max_layers=last_clip_layer+1;
    uint64_t seen[max_layers/64]{};
    int64_t part_owner=0;
    int part_index=-1;
    int advance(FILTER_PROC_VIDEO* v,bool split) {
        const auto& o=*v->object;
        const auto& s=*v->scene;
        const auto& e=*v->edit;
        // Each part of a split layer has its own transform and image.
        // Only successive indices from this object may append at the same layer.
        const bool next=split && o.id==part_owner && part_index>=0 && o.index==part_index+1;
        part_owner=split ? o.id : 0;
        part_index=split ? o.index : -1;
        if (unsigned(o.layer)>=max_layers) { last=-1; return -1; }
        const int word=o.layer/64;
        const uint64_t bit=uint64_t{1}<<(o.layer%64);
        const int lo=(std::min)(low,o.layer),hi=(std::max)(high,o.layer);
        auto restart=[&]() {
            rendering=s.rendering_id;scene=s.id;frame=o.origin_frame;
            last=low=high=o.layer;seen[word]=bit;
            return -1;
        };
        if (last<0 || rendering!=s.rendering_id || scene!=s.id || frame!=o.origin_frame)
            return restart();
        if (next && o.layer==last) return last;
        if (o.layer>=low && o.layer<=high && (seen[word]&bit)) return restart();
        using Flag=OBJECT_FLAG_TYPE;
        // Only a newly skipped span needs validation. Revisiting the
        // interior on each append made an ordinary N-layer run quadratic.
        const int begin=o.layer<low ? o.layer+1 : high+1;
        const int end=o.layer<low ? low : o.layer;
        for (int i=begin;i<end;++i) {
            auto h=v->get_image_object(i,0.0);
            int mode=0;
            if (!h) {
                // No image alone does not rule out an adjustment or control.
                // Query the rendered frame, never the edit cursor. find_object
                // may also return the next object after this gap.
                if (!e.find_object || s.is_reference_frame() || s.id!=s.origin_id || o.origin_frame<0)
                    return restart();
                if (auto other=e.find_object(i,o.origin_frame)) {
                    const auto range=e.get_object_layer_frame(other);
                    if (range.layer!=i || range.start<=o.origin_frame || range.end<range.start)
                        return restart();
                }
                continue;
            }
            if (!e.get_object_flag || e.get_object_layer_frame(h).layer!=i ||
                !e.get_object_flag(h,Flag::ENABLE_GROUP) || !e.get_object_flag(h,Flag::ENABLE_CAMERA) ||
                e.get_object_flag(h,Flag::CLIPPING_OBJECT) || e.get_object_flag(h,Flag::CLIPPING_UPPER_OBJECT) ||
                !scene_output::single_media(e,h,mode) || mode) return restart();
        }
        int previous=last;
        if (word<low/64) std::fill(seen+word,seen+low/64,0ull);
        if (word>high/64) std::fill(seen+high/64+1,seen+word+1,0ull);
        low=lo; high=hi; last=o.layer; seen[word]|=bit;
        return previous;
    }
};
thread_local PlaneRun plane_run;

bool render_layer(FILTER_PROC_VIDEO* video,bool grouped=false,int64_t script_owner=0) {
    S3D_FILTER_TRY
    int blend=0;
    if (!g_gpu_renderer || !video || !video->object || !video->scene ||
        !video->get_output_image_param || !video->get_image_texture2d ||
        !video->get_framebuffer_texture2d || !video->get_camera_mode) return true;
    OBJECT_HANDLE target=nullptr,bridge=nullptr;
    bool nested=false,split=false;
    if (grouped) {
        target=group_target(video,blend,bridge,nested,split);
        if (!target) return true;
    } else if (!terminal(video->edit,*video->object,blend,script_owner)) return true;
    GpuRenderer::LayerMask mask{};
    const auto mode=video->get_camera_mode();
    OBJECT_HANDLE downstream=nullptr,camera=nullptr;
    auto* fb=video->get_framebuffer_texture2d();
    if (!fb) return true;
    // During export the edit section can lack a scene end. A dedicated
    // A8 pass warrants searching beyond the usual short lookahead. The
    // format alone cannot identify the consumer, so still validate both.
    bool isolated_alpha=false;
    if (grouped && !nested && !split && mode==CAMERA_MODE::OFF) {
        const auto* info=video->edit->info;
        if (!info || info->scene_id!=video->scene->id || info->layer_max<video->object->layer) {
            D3D11_TEXTURE2D_DESC desc;
            fb->GetDesc(&desc);
            isolated_alpha=desc.Format==DXGI_FORMAT_A8_UNORM;
        }
    }
    // A nested chain must check clipping above each control independently.
    // Never reconstruct an upper alpha from only a single split part.
    const bool clipped=needs_host_clip(video,target,nested ? nullptr : bridge,&mode,&downstream,&camera,isolated_alpha);
    if ((nested || split) && (clipped || downstream)) return true;
    if (clipped && mode!=CAMERA_MODE::OFF) return true;
    const bool explicit_source=clipped && flat_clip_source(video,target,bridge);
    if (clipped && !explicit_source && !read_flat_mask(video,mask,target,bridge)) return true;
    if (downstream) {
        int child_blend=0;
        if (clipped || !video->edit->get_object_flag(downstream,OBJECT_FLAG_TYPE::ENABLE_GROUP) ||
            !scene_output::single_media(*video->edit,downstream,child_blend)) return true;
    }
    auto* source=video->get_image_texture2d();
    if (!source || source==fb) return true;
    if (explicit_source) {
        D3D11_TEXTURE2D_DESC desc{};
        fb->GetDesc(&desc);
        if (desc.Format!=DXGI_FORMAT_A8_UNORM) return true;
    }
    const bool supplies_clip=explicit_source || downstream!=nullptr;
    OBJECT_IMAGE_PARAM p{};
    if (!video->get_output_image_param(target,0,&p,sizeof(p))) return true;
    if (auto* q=video->param) {
        p.x+=q->x; p.y+=q->y; p.z+=q->z;
        p.cx+=q->cx; p.cy+=q->cy; p.cz+=q->cz;
        p.rx+=q->rx; p.ry+=q->ry; p.rz+=q->rz;
        p.sx*=q->sx; p.sy*=q->sy; p.sz*=q->sz; p.alpha*=q->alpha;
    }
    for (float v:{p.x,p.y,p.z,p.cx,p.cy,p.cz,p.rx,p.ry,p.rz,p.sx,p.sy,p.sz,p.alpha})
        if (!std::isfinite(v)) return true;
    if (supplies_clip && (p.rx || p.ry || p.z || p.cz)) return true;
    // Some built-in entrance animations produce negative opacity or
    // zero width at the first key. Such flat source-over draws have
    // no area or coverage. Do not elide a mask-producing callback.
    if (grouped && !clipped && !downstream && !blend && mode==CAMERA_MODE::OFF &&
        (p.alpha<=0.f || !p.sx || !p.sy)) return false;
    if (!p.sx || !p.sy || p.alpha<=0) return true;
    p.alpha=std::min(p.alpha,1.f);
    if (mode!=CAMERA_MODE::OFF) {
        if (blend) plane_run.last=-1;
        const int previous=grouped && !blend ? plane_run.advance(video,split) : -1;
        if (!collect_layer(video,source,p,previous,mode,fb,unsigned(blend),camera,split)) return true;
    } else {
        XMMATRIX group=XMMatrixIdentity();
        if (video->object->is_group_target() && (!video->get_group_matrix ||
            !video->get_group_matrix(&group) || XMMatrixIsNaN(group) || XMMatrixIsInfinite(group))) return true;
        if (supplies_clip && !XMMatrixIsIdentity(group)) return true;
        if (!g_gpu_renderer->draw_layer(source,fb,p,group,nullptr,static_cast<unsigned>(blend),mask.texture?&mask:nullptr,true,supplies_clip)) return true;
    }
    if (!grouped && video->set_default_anchor) video->set_default_anchor(video->object->width,video->object->height);
    return false;
    S3D_FILTER_CATCH(true)
}
bool route_layer(FILTER_PROC_VIDEO* video) {
    if (!video || !video->object || video->object->effect_layer==video->object->layer)
        return render_layer(video); // Legacy beta projects with a per-object output.
    const bool drawn=aul2box::draw_standard(video,Mesh3D_FinishStandardV1);
    if (!drawn) plane_run.last=-1;
    static std::atomic_flag committed{},declined{};
    if (drawn && !committed.test_and_set()) log_info(L"GfxCore: group draw_standard committed");
    if (!drawn && !declined.test_and_set()) log_info(L"GfxCore: group draw_standard deferred to host");
    return !drawn;
}
void* items[]={nullptr};
} // namespace

// Native meshes and depth particles can write directly before the ordinary
// image adapter is reached. Apply the same ownership and clipping checks.
bool can_submit_geometry(FILTER_PROC_VIDEO* video) {
    // Existing input callbacks predate object editing handles on older hosts.
    if (!video || !video->object || !video->object->handle ||
        g_host_version.load(std::memory_order_relaxed)<2011800) return true;
    int mode=0;
    return terminal(video->edit,*video->object,mode) && !mode && !needs_host_clip(video);
}

// Host callback semantics: true continues, false means the final draw is done.
// Only the suite's own terminal callback may submit. Script invocations nested
// in another effect are not terminal even if they reference the same media.
extern "C" bool Mesh3D_FinishFrameV1(FILTER_PROC_VIDEO* video,LPCWSTR caller) noexcept {
    if (!caller || !video || !video->object || !video->edit ||
        g_host_version.load(std::memory_order_relaxed)<2011800 ||
        !video->edit->get_effect_name || !video->object->effect_handle) return true;
    auto name=video->edit->get_effect_name(video->object->effect_handle);
    if (!name || std::wcscmp(name,caller)) return true;
    return render_layer(video);
}

// Script2 can invoke a module on an intermediate resource. We accept only
// the effect that actually owns the terminating pixel pass on this object.
extern "C" bool Mesh3D_FinishScriptV1(FILTER_PROC_VIDEO* video,int64_t owner) noexcept {
    if (owner<=0 || !video || !video->object || !video->edit ||
        g_host_version.load(std::memory_order_relaxed)<2011800 ||
        !video->edit->get_effect_id || !video->object->effect_handle) return true;
    // When this exact object will reach our enclosing group, let it own
    // the draw. Submitting early could produce two draws or an empty mask.
    const auto& e=*video->edit;
    if (video->object->is_group_target() && video->get_group_control_object &&
        e.find_effect && video->object->handle) {
        for (int depth=0;depth<16;++depth) {
            auto group=video->get_group_control_object(depth);
            if (!group) break;
            auto out=e.find_effect(group,scene_output::output);
            if (!out || !scene_output::is_bridge(e,group,out)) continue;
            int unused=0;
            if (scene_output::eligible_media(e,video->object->handle,unused)) return true;
            break;
        }
    }
    return render_layer(video,false,owner);
}

// A real standard output callback or the shared group, never a renamed
// mid-chain filter. Ownership is verified again before any GPU submission.
extern "C" bool Mesh3D_FinishStandardV1(FILTER_PROC_VIDEO* video) noexcept {
    if (g_host_version.load(std::memory_order_relaxed)<scene_output::minimum_host ||
        !video || !video->object || !video->edit || !video->edit->find_effect ||
        !video->object->handle || !video->object->effect_handle) return true;
    if (video->object->effect_layer!=video->object->layer) return render_layer(video,true);
    if (video->object->effect_handle!=video->edit->find_effect(
        video->object->handle,scene_output::standard)) return true;
    return render_layer(video);
}

extern "C" int32_t Mesh3D_CompositeV1(const GfxCoreLayerV1* layer) noexcept {
    try {
        if (!g_gpu_renderer || !layer || layer->size!=sizeof(*layer) || layer->blend>12 ||
            !layer->source || !layer->destination || layer->source==layer->destination) return 0;
        auto pose=[](const GfxCorePoseV1& in, OBJECT_IMAGE_PARAM& p) {
            for (float v : {in.x,in.y,in.z,in.rx,in.ry,in.rz,in.sx,in.sy,in.sz,
                            in.cx,in.cy,in.cz,in.alpha})
                if (!std::isfinite(v)) return false;
            if (!in.sx || !in.sy || in.alpha<0 || in.alpha>1) return false;
            p={in.x,in.y,in.z,in.rx,in.ry,in.rz,in.sx,in.sy,in.sz,in.cx,in.cy,in.cz,in.alpha};
            return true;
        };
        OBJECT_IMAGE_PARAM p{};
        if (!pose(layer->pose,p)) return 0;
        GpuRenderer::LayerMask mask{};
        if (layer->mask) {
            mask.texture=layer->mask;
            if (!pose(layer->mask_pose,mask.pose) || mask.pose.rx || mask.pose.ry ||
                mask.pose.z || mask.pose.cz) return 0;
        }
        return g_gpu_renderer->draw_layer(layer->source,layer->destination,p,XMMatrixIdentity(),
            nullptr,layer->blend,mask.texture ? &mask : nullptr) ? 1 : 0;
    } catch (...) { return 0; }
}

// One top group for built-in media. Hidden to keep the effect menu uncluttered.
FILTER_PLUGIN_TABLE g_layer_output = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER | FILTER_PLUGIN_TABLE::FLAG_HIDEMENU,
    L"GfxCore Layer Output", L"GfxCore", L"GfxCore shared group output.",
    items, &route_layer, nullptr, nullptr, nullptr
};

struct GpuRenderer::LayerPipeline {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps, gather, simple;
    ComPtr<ID3D11Buffer> constants,gather_constants;
    ComPtr<ID3D11SamplerState> sampler,border;
    ComPtr<ID3D11RasterizerState> raster, clipped;
    ComPtr<ID3D11BlendState> over;
    ComPtr<ID3D11BlendState> direct[4];
    ComPtr<ID3D11DeviceContext1> immediate;
    ComPtr<ID3DDeviceContextState> isolated;
    // Only our private D3D11.1 state can retain these bindings. All views
    // of borrowed or pooled textures are unbound before returning to AviUtl.
    bool primed=false;
    UINT viewport_width=0, viewport_height=0;
    // Only plugin-owned constants may outlive the current callback. Hold
    // a small working set of reusable poses, never host textures or views.
    struct PoseSlot {
        ComPtr<ID3D11Buffer> buffer;
        Constants data{};
    } poses[8];
    unsigned pose_count=0, replace_pose=0;
    ID3D11Buffer* bound_cb=nullptr;
    ID3D11PixelShader* bound_ps=nullptr;
    ID3D11BlendState* bound_blend=nullptr;
    bool init(ID3D11Device* d) {
        device=d;
        // A private D3D11.1 context state avoids querying hundreds of
        // individual host slots on every layer. Never swap a deferred context.
        ComPtr<ID3D11Device1> d1;
        if (SUCCEEDED(device.As(&d1))) {
            const D3D_FEATURE_LEVEL level=d->GetFeatureLevel();
            const UINT flags=(d->GetCreationFlags() & D3D11_CREATE_DEVICE_SINGLETHREADED)
                ? UINT(D3D11_1_CREATE_DEVICE_CONTEXT_STATE_SINGLETHREADED) : 0u;
            if (SUCCEEDED(d1->CreateDeviceContextState(flags,&level,1,D3D11_SDK_VERSION,
                    __uuidof(ID3D11Device),nullptr,&isolated))) d1->GetImmediateContext1(&immediate);
        }
        D3D11_BUFFER_DESC bd{};
        bd.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        bd.ByteWidth=sizeof(Constants);
        bd.Usage=D3D11_USAGE_DYNAMIC;
        bd.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
        D3D11_SAMPLER_DESC sd{};
        sd.Filter=D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
        sd.AddressU=sd.AddressV=sd.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.MaxAnisotropy=1;
        sd.ComparisonFunc=D3D11_COMPARISON_NEVER;
        auto edges=sd;
        edges.AddressU=edges.AddressV=D3D11_TEXTURE_ADDRESS_BORDER;
        D3D11_RASTERIZER_DESC rd{};
        rd.FillMode=D3D11_FILL_SOLID;
        rd.CullMode=D3D11_CULL_NONE;
        rd.DepthClipEnable=TRUE;
        rd.MultisampleEnable=TRUE;
        auto crop=rd;
        crop.ScissorEnable=TRUE;
        D3D11_BLEND_DESC blend{};
        auto& t=blend.RenderTarget[0];
        t.BlendEnable=TRUE;
        t.SrcBlend=t.SrcBlendAlpha=D3D11_BLEND_ONE;
        t.DestBlend=t.DestBlendAlpha=D3D11_BLEND_INV_SRC_ALPHA;
        t.BlendOp=t.BlendOpAlpha=D3D11_BLEND_OP_ADD;
        t.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
        // Host framebuffer RGB already includes coverage. Source-over
        // alpha stays unchanged for all four fixed-function color equations.
        for (unsigned i=0;i<4;++i) {
            auto desc=blend;
            auto& rt=desc.RenderTarget[0];
            rt.DestBlend=D3D11_BLEND_ONE;
            if (i==1) rt.BlendOp=D3D11_BLEND_OP_REV_SUBTRACT;
            if (i==2) {
                rt.SrcBlend=D3D11_BLEND_DEST_COLOR;
                rt.DestBlend=D3D11_BLEND_INV_SRC_ALPHA;
            }
            if (i==3) rt.DestBlend=D3D11_BLEND_INV_SRC_COLOR;
            // Unsupported states simply stay on the shader path.
            d->CreateBlendState(&desc,&direct[i]);
        }
        return SUCCEEDED(d->CreateVertexShader(g_layer_vs_dxbc,sizeof(g_layer_vs_dxbc),nullptr,&vs)) &&
            SUCCEEDED(d->CreatePixelShader(g_layer_direct_dxbc,sizeof(g_layer_direct_dxbc),nullptr,&simple)) &&
            SUCCEEDED(d->CreatePixelShader(g_layer_ps_dxbc,sizeof(g_layer_ps_dxbc),nullptr,&ps)) &&
            SUCCEEDED(d->CreatePixelShader(g_layer_collect_dxbc,sizeof(g_layer_collect_dxbc),nullptr,&gather)) &&
            SUCCEEDED(d->CreateBuffer(&bd,nullptr,&constants)) &&
            SUCCEEDED(d->CreateSamplerState(&sd,&sampler)) &&
            SUCCEEDED(d->CreateSamplerState(&edges,&border)) &&
            SUCCEEDED(d->CreateRasterizerState(&rd,&raster)) &&
            SUCCEEDED(d->CreateRasterizerState(&crop,&clipped)) &&
            SUCCEEDED(d->CreateBlendState(&blend,&over));
    }
};

bool GpuRenderer::draw_layer(ID3D11Texture2D* src,ID3D11Texture2D* dst,
        const OBJECT_IMAGE_PARAM& p,const XMMATRIX& group,const Aul2ParticleView* camera,unsigned blend,const LayerMask* mask,bool host_output,bool supplies_clip,
        const RenderRequest* projected) {
    std::unique_lock<std::mutex> lock(m_gpu_mtx,std::defer_lock);
    if (!camera) lock.lock(); // Camera gathers already own the renderer lock.
    D3D11_TEXTURE2D_DESC input{};
    src->GetDesc(&input);
    if (!(input.BindFlags&D3D11_BIND_SHADER_RESOURCE) || input.ArraySize!=1 ||
        input.SampleDesc.Count!=1 || input.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT) return false;
    ComPtr<ID3D11Device> device;
    src->GetDevice(&device);
    if (!device) return false;
    if (!m_layer || m_layer->device!=device) {
        auto pipeline=std::make_shared<LayerPipeline>();
        if (!pipeline->init(device.Get())) return false;
        m_layer=std::move(pipeline);
    }
    auto& pipe=*m_layer;
    ComPtr<ID3D11DeviceContext> fallback;
    ID3D11DeviceContext* ctx=pipe.immediate.Get();
    if (!ctx) {
        device->GetImmediateContext(&fallback);
        ctx=fallback.Get();
    }
    ComPtr<ID3D11ShaderResourceView> srv;
    if (!ctx || FAILED(device->CreateShaderResourceView(src,nullptr,&srv))) return false;
    D3D11_TEXTURE2D_DESC out{};
    if (!camera) {
        if (!dst || dst==src) return false;
        dst->GetDesc(&out);
        // Color blend equations do not apply on the separate A8 coverage
        // pass. Preserve the original mode on the color framebuffer.
        if (supplies_clip && host_output && !mask && out.Format==DXGI_FORMAT_A8_UNORM) blend=0;
    }
    Constants cb{};
    auto* fixed=blend==0 ? pipe.over.Get() :
        host_output && blend<=4 ? pipe.direct[blend-1].Get() : nullptr;
    const bool needs_backdrop=fixed==nullptr;
    cb.blend=needs_backdrop ? blend | (host_output?0x40000000u:0u) : 0;
    cb.width=float(input.Width);
    cb.height=float(input.Height);
    ID3D11Buffer* active_cb=pipe.constants.Get();
    auto upload=[&] {
        // Repeated transforms (including separate colors or changing video)
        // need no map, GPU synchronization or re-upload. The comparison
        // includes image size, mask, projection, opacity and blend flags.
        LayerPipeline::PoseSlot* selected=nullptr;
        if (!camera && !projected) {
            for (unsigned i=0;i<pipe.pose_count;++i) {
                auto& slot=pipe.poses[i];
                if (slot.buffer && !std::memcmp(&slot.data,&cb,sizeof(cb))) {
                    active_cb=slot.buffer.Get();
                    return true;
                }
            }
            const unsigned i=pipe.replace_pose++%std::size(pipe.poses);
            auto& slot=pipe.poses[i];
            if (!slot.buffer) {
                D3D11_BUFFER_DESC desc{};
                pipe.constants->GetDesc(&desc);
                device->CreateBuffer(&desc,nullptr,&slot.buffer);
            }
            if (slot.buffer) {
                active_cb=slot.buffer.Get();
                selected=&slot;
            }
        }
        // Let the driver rename the buffer instead of synchronizing with
        // previously submitted layers. Fail before changing the framebuffer.
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(ctx->Map(active_cb,0,D3D11_MAP_WRITE_DISCARD,0,&mapped))) return false;
        std::memcpy(mapped.pData,&cb,sizeof(cb));
        ctx->Unmap(active_cb,0);
        if (selected) {
            selected->data=cb;
            pipe.pose_count=(std::max)(pipe.pose_count,unsigned(selected-pipe.poses)+1u);
        }
        return true;
    };
    const bool private_flat=!camera && pipe.immediate && pipe.isolated;
    const bool reuse=private_flat && pipe.primed;
    auto draw=[&](ID3D11ShaderResourceView* backdrop,ID3D11ShaderResourceView* clip) {
        if (!reuse) {
            ctx->IASetInputLayout(nullptr);
            ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            ctx->RSSetState(camera ? pipe.clipped.Get() : pipe.raster.Get());
            if (camera) ctx->RSSetScissorRects(1,&m_plane_clip);
            ctx->GSSetShader(nullptr,nullptr,0);
            ctx->HSSetShader(nullptr,nullptr,0);
            ctx->DSSetShader(nullptr,nullptr,0);
            ctx->VSSetShader(pipe.vs.Get(),nullptr,0);
            ctx->PSSetSamplers(0,1,camera?pipe.sampler.GetAddressOf():pipe.border.GetAddressOf());
        }
        if (!reuse || pipe.bound_cb!=active_cb) {
            ctx->VSSetConstantBuffers(0,1,&active_cb);
            if (camera) {
                ID3D11Buffer* buffers[]={active_cb,active_cb};
                ctx->PSSetConstantBuffers(0,2,buffers);
            } else ctx->PSSetConstantBuffers(0,1,&active_cb);
            if (private_flat) pipe.bound_cb=active_cb;
        }
        auto* shader=camera ? pipe.gather.Get() : (mask || needs_backdrop) ? pipe.ps.Get() : pipe.simple.Get();
        if (!reuse || pipe.bound_ps!=shader) ctx->PSSetShader(shader,nullptr,0);
        if (private_flat) pipe.bound_ps=shader;
        ID3D11ShaderResourceView* views[]={srv.Get(),backdrop,clip};
        const UINT count=clip ? 3u : backdrop ? 2u : 1u;
        ctx->PSSetShaderResources(0,count,views);
        ctx->Draw(6,0);
        ID3D11ShaderResourceView* none[3]{};
        ctx->PSSetShaderResources(0,count,none);
    };
    if (camera) {
        std::memcpy(&cb.view,camera->local_to_view,sizeof(cb.view));
        std::memcpy(&cb.projection,camera->projection,sizeof(cb.projection));
        cb.alpha=camera->alpha;
        // Camera inputs never use a flat clipping mask. Report the exact
        // raster scissor for per-triangle slot addressing in layer_collect.
        const LONG w=m_plane_clip.right-m_plane_clip.left;
        const LONG h=m_plane_clip.bottom-m_plane_clip.top;
        cb.maskX={float(w),float(h),0.f,0.f};
        ProjectedPlane plane{};
        // Match the fused pass even when a mesh earlier in the scene
        // requires a hardware gather. The scissor origin stays fixed
        // across list tiles, unlike the tile constant in b5.
        if (projected && (cb.view._12 || cb.view._13 || cb.view._21 || cb.view._23 ||
                          cb.view._11<0 || cb.view._22>0) &&
            project_plane(plane,cb.view,cb.projection,cb.width,cb.height,
                          camera->width,camera->height,m_plane_clip,*camera,*projected)) {
            cb.maskX.z=projected->media_split ? 1.f : 2.f;
            plane.u.w=float(m_plane_clip.left);
            plane.v.w=float(m_plane_clip.top);
        }
        // For world-parallel media, compute ray/plane depth from the
        // actual plane and lens, independent of tile size or triangulation.
        // Adjacent coplanar pieces must not change order due to rounding.
        if (cb.view._13==0 && cb.view._23==0) {
            cb.maskY={0.f,0.f,1.f,cb.view._43};
        } else if (projected && projected->group_matrix._13==0 && projected->group_matrix._23==0 &&
            camera->width>0 && camera->height>0 && cb.projection._11 && cb.projection._22) {
            const auto& v=camera->basis;
            const float d=projected->group_matrix._43+v[0][2]*v[0][3]+v[1][2]*v[1][3]+v[2][2]*v[2][3];
            const float u=v[0][2]/cb.projection._11,t=v[1][2]/cb.projection._22;
            if (std::isfinite(d) && (u || t))
                cb.maskY={-2*u/camera->width,2*t/camera->height,v[2][2]+u-t,d};
        }
        struct Gather { Constants base; XMFLOAT4 u,v,z; };
        static_assert(sizeof(Gather)==224);
        if (!pipe.gather_constants) {
            D3D11_BUFFER_DESC desc{};
            pipe.constants->GetDesc(&desc);
            desc.ByteWidth=sizeof(Gather);
            if (FAILED(device->CreateBuffer(&desc,nullptr,&pipe.gather_constants))) return false;
        }
        const Gather gather{cb,plane.u,plane.v,plane.z};
        active_cb=pipe.gather_constants.Get();
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(ctx->Map(active_cb,0,D3D11_MAP_WRITE_DISCARD,0,&mapped))) return false;
        std::memcpy(mapped.pData,&gather,sizeof(gather));
        ctx->Unmap(active_cb,0);
        draw(nullptr,nullptr);
        return true;
    }
    ComPtr<ID3D11Device> other;
    dst->GetDevice(&other);
    // AviUtl calls the source a second time on a separate A8 surface
    // for "clip to upper". Draw the same premultiplied alpha there with
    // the real source transform. No color conversion or CPU readback.
    const bool alpha_only=supplies_clip && host_output && blend==0 && !mask &&
                          out.Format==DXGI_FORMAT_A8_UNORM;
    if (device!=other || (!alpha_only && out.Format!=input.Format) || out.SampleDesc.Count!=1 ||
        out.ArraySize!=1 || !(out.BindFlags&D3D11_BIND_RENDER_TARGET)) return false;
    ComPtr<ID3D11RenderTargetView> rtv;
    if (FAILED(device->CreateRenderTargetView(dst,nullptr,&rtv))) return false;

    ComPtr<ID3D11ShaderResourceView> coverage;
    if (mask) {
        auto raw=mask->texture;
        if (!raw || raw==src || raw==dst) return false;
        D3D11_TEXTURE2D_DESC md{};
        raw->GetDesc(&md);
        ComPtr<ID3D11Device> maskDevice;
        raw->GetDevice(&maskDevice);
        if (maskDevice!=device || md.ArraySize!=1 || md.SampleDesc.Count!=1 || md.Format!=input.Format ||
            !(md.BindFlags&D3D11_BIND_SHADER_RESOURCE) ||
            FAILED(device->CreateShaderResourceView(raw,nullptr,&coverage))) return false;
        const auto& q=mask->pose;
        const float tx=.5f*out.Width+q.x,ty=.5f*out.Height+q.y;
        float sn,cs;
        XMScalarSinCos(&sn,&cs,XMConvertToRadians(q.rz));
        const float ax=cs/q.sx/md.Width, ay=sn/q.sx/md.Width;
        const float bx=-sn/q.sy/md.Height,by=cs/q.sy/md.Height;
        cb.maskX={ax,ay,.5f+q.cx/md.Width-ax*tx-ay*ty,std::clamp(q.alpha,0.f,1.f)};
        cb.maskY={bx,by,.5f+q.cy/md.Height-bx*tx-by*ty,1};
        if (XMVector4IsNaN(XMLoadFloat4(&cb.maskX)) || XMVector4IsInfinite(XMLoadFloat4(&cb.maskX)) ||
            XMVector4IsNaN(XMLoadFloat4(&cb.maskY)) || XMVector4IsInfinite(XMLoadFloat4(&cb.maskY))) return false;
    }
    const float w=float(out.Width),h=float(out.Height);
    if (projected) {
        // A backdrop-dependent operator must execute in the order supplied
        // by the host. Use the live camera, including the editor's orbit,
        // but do not insert this result into a source-over fragment list.
        const auto& req=*projected;
        if (!blend || blend>12 || !req.has_group_matrix || !req.scene_camera ||
            !host_output || mask || supplies_clip || !w || !h) return false;
        const bool editing=req.editor.focal_px>0;
        const float focal=editing ? req.editor.focal_px : req.focal_px;
        const float fov=focal>0 ? 2.f*atanf(.5f*h/focal) :
            XMConvertToRadians(std::clamp(req.cam_fov_deg,10.f,130.f));
        const auto* eye=req.cam_pos;
        const auto* aim=req.cam_target;
        const auto eyePos=XMVectorSet(eye[0],eye[1],eye[2],1);
        const auto targetPos=XMVectorSet(aim[0],aim[1],aim[2],1);
        const auto view=editing ? XMLoadFloat4x4(&req.editor.matrix) :
            camera::roll(camera::look_at(eyePos,targetPos),req.cam_roll_deg);
        const auto model=XMMatrixScaling(1.f/256,-1.f/256,-1.f/256)*XMLoadFloat4x4(&req.group_matrix);
        const auto pose=model*view;
        if (XMMatrixIsNaN(pose) || XMMatrixIsInfinite(pose) || !(fov>0 && fov<XM_PI)) return false;
        XMStoreFloat4x4(&cb.view,pose);
        XMStoreFloat4x4(&cb.projection,XMMatrixPerspectiveFovRH(fov,w/h,250.f,.08f));
        cb.blend|=0x80000000u;
        cb.alpha=req.opacity;
    } else {
        // Translate the rotated plane before the perspective divide. A
        // translated plane viewed edge-on can still cover many pixels.
        auto rotation=p.rz ? XMMatrixRotationZ(XMConvertToRadians(p.rz)) : XMMatrixIdentity();
        if (p.ry) rotation=rotation*XMMatrixRotationY(XMConvertToRadians(p.ry));
        if (p.rx) rotation=rotation*XMMatrixRotationX(XMConvertToRadians(p.rx));
        const auto world=XMMatrixTranslation(-p.cx,-p.cy,-p.cz)*XMMatrixScaling(p.sx,p.sy,p.sz)*
            rotation*XMMatrixTranslation(p.x,p.y,p.z)*group;
        if (XMMatrixIsNaN(world) || XMMatrixIsInfinite(world)) return false;
        // Host screen coordinates have a downward Y axis, with the origin at centre.
        XMStoreFloat4x4(&cb.view,world*XMMatrixScaling(1,-1,1)*XMMatrixTranslation(0,0,1024));
        XMStoreFloat4x4(&cb.projection,XMMatrixPerspectiveLH(w/1024,h/1024,1,1e7f));
        // A quarter-turn preserves pixel axes. Supersample oblique footprints
        // and minification, but don't soften a 1:1 or enlarged aligned sprite.
        const float focus=1.f+(p.z-p.cz*p.sz)/1024.f;
        if (p.rx || p.ry || (p.rz && std::remainder(p.rz,90.f)!=0) || !XMMatrixIsIdentity(group) ||
            std::min(std::abs(p.sx),std::abs(p.sy))<focus) cb.blend|=0x80000000u;
        cb.alpha=p.alpha;
    }
    // Nonlinear blend modes need the unmodified destination. Never bind a
    // host resource as both an RTV and an SRV, even when the host permits it.
    aul2box::SurfaceLease saved;
    ComPtr<ID3D11Texture2D> scratch;
    ComPtr<ID3D11ShaderResourceView> read;
    if (needs_backdrop) {
        if (out.MipLevels!=1 || blend>12) return false;
        if (saved.acquire(device.Get(),out.Width,out.Height,out.Format)) {
            scratch=saved->texture;
            read=saved->srv;
        } else {
            out.Usage=D3D11_USAGE_DEFAULT;
            out.BindFlags=D3D11_BIND_SHADER_RESOURCE;
            out.MiscFlags=out.CPUAccessFlags=0;
            if (FAILED(device->CreateTexture2D(&out,nullptr,&scratch)) ||
                FAILED(device->CreateShaderResourceView(scratch.Get(),nullptr,&read))) return false;
        }
        if (!scratch || !read || scratch.Get()==src || scratch.Get()==dst) return false;
    }
    if (!upload()) return false;
    auto composite=[&]() noexcept {
        if (needs_backdrop) {
            // host_layer_blend reads only Load(SV_Position). Leave the
            // rest of the pooled backdrop untouched on small moving sprites.
            const auto b=projected_bounds(cb.width,cb.height,cb.view,cb.projection,out.Width,out.Height);
            const D3D11_BOX box{UINT(b.left),UINT(b.top),0,UINT(b.right),UINT(b.bottom),1};
            ctx->CopySubresourceRegion(scratch.Get(),0,box.left,box.top,0,dst,0,&box);
        }
        if (!reuse || pipe.viewport_width!=out.Width || pipe.viewport_height!=out.Height) {
            const D3D11_VIEWPORT vp{0,0,w,h,0,1};
            ctx->RSSetViewports(1,&vp);
        }
        ctx->OMSetRenderTargets(1,rtv.GetAddressOf(),nullptr);
        if (!reuse || pipe.bound_blend!=fixed) ctx->OMSetBlendState(fixed,nullptr,0xffffffff);
        if (!reuse) ctx->OMSetDepthStencilState(nullptr,0);
        draw(read.Get(),coverage.Get());
    };
    if (private_flat) {
        ComPtr<ID3DDeviceContextState> host;
        pipe.immediate->SwapDeviceContextState(pipe.isolated.Get(),&host);
        if (!host) return false;
        composite();
        pipe.primed=true;
        pipe.viewport_width=out.Width;
        pipe.viewport_height=out.Height;
        pipe.bound_blend=fixed;
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        pipe.immediate->SwapDeviceContextState(host.Get(),nullptr);
    } else {
        aul2box_bus::D3D11StateGuard guard(ctx);
        guard.unbind_hazards();
        composite();
    }
    // A later depth resolve must never replay over this color operation.
    if (projected) {
        m_scene_pass={};
        m_pending={};
    }
    return true;
}
} // namespace mesh3d
