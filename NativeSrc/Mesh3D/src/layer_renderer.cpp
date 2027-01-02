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
#include "script_camera_vs_dxbc.hpp"
#include "script_camera_collect_dxbc.hpp"
#include "script_camera_blend_dxbc.hpp"

namespace mesh3d {
using namespace DirectX;
using Microsoft::WRL::ComPtr;
bool collect_layer(FILTER_PROC_VIDEO*,ID3D11Texture2D*,const OBJECT_IMAGE_PARAM&,int,CAMERA_MODE,ID3D11Texture2D*,unsigned,OBJECT_HANDLE,bool,bool,const ScriptBatch*,unsigned,bool,bool);
extern "C" bool Mesh3D_FinishStandardV1(FILTER_PROC_VIDEO*) noexcept;

namespace {
struct Constants {
    XMFLOAT4X4 view, projection;
    float width, height, alpha;
    unsigned blend;
    XMFLOAT4 maskX, maskY,depth_eq;
};
static_assert(sizeof(Constants)==192);

// Two coplanar footprints may have overlapping bounding boxes but no
// common interior (e.g. adjacent triangles). Project *all* vertices onto
// each separating axis. This remains conservative for nonconvex quads.
template<class Vertex>
bool separated_on_edge(const Vertex* a,const Vertex* b,unsigned stride) {
    for (unsigned i=0; i<stride; ++i) {
        const auto& p=a[i];
        const auto& q=a[(i+1)%stride];
        const double x=double(q.y)-p.y,y=double(p.x)-q.x;
        if (!x && !y) continue;
        double lo=0,hi=0,left=DBL_MAX,right=-DBL_MAX;
        auto dot=[&](const Vertex& v) { return x*(double(v.x)-p.x)+y*(double(v.y)-p.y); };
        for (unsigned j=0;j<stride;++j) {
            const double u=dot(a[j]),v=dot(b[j]);
            lo=std::min(lo,u); hi=std::max(hi,u);
            left=std::min(left,v); right=std::max(right,v);
        }
        if (hi<=left || right<=lo) return true;
    }
    return false;
}

template<class Vertex>
bool ordered_cards(const ScriptBatch& batch,const Vertex* vertices) {
    const unsigned stride=batch.triangles ? 3 : 4;
    const unsigned count=batch.count/stride;
    struct Rect { float x0,y0,x1,y1; };
    Rect bounds[512];
    if (count>std::size(bounds)) return false;
    for (unsigned i=0;i<count;++i) {
        auto& r=bounds[i];
        for (unsigned j=0;j<stride;++j) {
            const unsigned k=i*stride+j;
            const auto& v=vertices[k];
            if (!std::isfinite(v.x) || !std::isfinite(v.y)) return false;
            if (!j) r={v.x,v.y,v.x,v.y};
            else {
                r.x0=std::min(r.x0,v.x); r.x1=std::max(r.x1,v.x);
                r.y0=std::min(r.y0,v.y); r.y1=std::max(r.y1,v.y);
            }
        }
        for (unsigned j=0;j<i;++j) {
            const auto& b=bounds[j];
            if (r.x0>=b.x1 || b.x0>=r.x1 || r.y0>=b.y1 || b.y0>=r.y1) continue;
            const auto a=vertices+i*stride,c=vertices+j*stride;
            // Repeated identical primitives give identical contributions
            // from the immutable backdrop, regardless of their order.
            if (std::memcmp(a,c,stride*sizeof(Vertex))==0) continue;
            if (!separated_on_edge(a,c,stride) && !separated_on_edge(c,a,stride)) return false;
        }
    }
    return true;
}

bool ordered_cards(const ScriptBatch& batch) {
    return batch.color ? ordered_cards(batch,static_cast<const VERTEX_COLOR*>(batch.data)) :
                         ordered_cards(batch,static_cast<const VERTEX_TEXTURE*>(batch.data));
}

// Only cache explicit draw() ownership during a locked export. A terminal
// pass must still check the remainder of the live chain on every callback.
bool terminal(EDIT_SECTION* edit,const OBJECT_INFO& obj,int& mode,int64_t script_owner=0,bool explicit_draw=false) {
    if (!edit || !edit->get_effect_list || !edit->get_effect_type_flag ||
        !edit->get_effect_enable || !edit->get_effect_item_value || !edit->find_effect ||
        !obj.handle || !obj.effect_handle || obj.is_filter_object() || obj.num>1 || obj.effect_layer!=obj.layer) return false;
    struct Ownership {
        uint64_t epoch;
        int64_t object, owner;
        int layer, blend;
    };
    static thread_local Ownership draws[64]{};
    auto& cached=draws[unsigned(obj.layer)%std::size(draws)];
    const auto epoch=explicit_draw && script_owner && obj.id && edit->get_object_id &&
        edit->get_object_id(obj.handle)==obj.id ? scene_output::output_generation() : 0;
    if (epoch && cached.epoch==epoch && cached.object==obj.id && cached.owner==script_owner &&
        cached.layer==obj.layer && obj.effect_id && edit->get_effect_id &&
        edit->get_effect_id(obj.effect_handle)==obj.effect_id && edit->get_effect_name) {
        const auto name=edit->get_effect_name(obj.effect_handle);
        if (name && std::wstring_view(name)==L"GfxCore::Dispatch") {
            mode=cached.blend;
            return true;
        }
    }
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
    if (script_owner && !edit->get_effect_id) return false;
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
        if (list[k]==caller) {
            // Script2 draw/drawpoly explicitly suppress later filters. The
            // zero-argument effect() remains the host's continuation.
            if (script_owner && explicit_draw) {
                if (!edit->get_effect_enable(caller)) return false;
                if (epoch) cached={epoch,obj.id,script_owner,obj.layer,mode};
                return true;
            }
            found=true;
            continue;
        }
        if (!found || !list[k] || list[k]==output || !edit->get_effect_enable(list[k])) continue;
        int type=0, flags=0;
        if (!edit->get_effect_type_flag(list[k],&type,&flags) ||
            (flags&EDIT_HANDLE::EFFECT_FLAG_VIDEO)) return false;
    }
    return found;
}

// A shared group can run inside both AviUtl's color and A8 passes.
// The XY image plane must stay at z=0, without perspective distortion.
bool planar_clip_transform(FXMMATRIX group) noexcept {
    if (XMMatrixIsNaN(group) || XMMatrixIsInfinite(group)) return false;
    XMFLOAT4X4 m;
    XMStoreFloat4x4(&m,group);
    return !m._13 && !m._23 && !m._43 && !m._14 && !m._24 && !m._34 && m._44==1 &&
           double(m._11)*m._22!=double(m._12)*m._21;
}

// For a single flat upstream picture the raw media plus its output transform
// suffice. Never ask for layer:N+ (it could re-enter effect rendering), and
// never infer coverage from the already composited framebuffer alpha.
bool read_flat_mask(FILTER_PROC_VIDEO* video,GpuRenderer::LayerMask& mask,OBJECT_HANDLE media,
                    OBJECT_HANDLE bridge,bool nested,bool& explicit_source,
                    OBJECT_HANDLE& downstream,bool isolated_alpha) {
    const auto& obj=*video->object;
    const auto& e=*video->edit;
    using Flag=OBJECT_FLAG_TYPE;
    if (!video->get_image_object || !e.get_object_flag || !e.get_effect_name ||
        !e.get_object_layer_frame || obj.layer<=0 ||
        (!bridge && (!video->copy_image_resource || !video->get_image_resource_texture2d)) ||
        obj.is_camera_target() || (!media && (obj.is_group_target() || obj.effect_layer!=obj.layer)) ||
        obj.layer>last_clip_layer || downstream) return false;
    const auto target=media ? media : obj.handle;
    explicit_source=e.get_object_flag(target,Flag::CLIPPING_OBJECT);
    const bool through_upper=e.get_object_flag(target,Flag::CLIPPING_UPPER_OBJECT);
    if (explicit_source && (!media || !bridge || through_upper)) return false;
    // An active group retains the host's own processed clipping pass.
    // Never combine its alpha with a second raw source mask.
    if (media) {
        XMMATRIX group;
        if (!bridge || e.get_object_flag(bridge,Flag::CLIPPING_OBJECT) ||
            e.get_object_flag(bridge,Flag::CLIPPING_UPPER_OBJECT) ||
            !video->get_group_matrix || !video->get_group_matrix(&group) ||
            !(nested ? planar_clip_transform(group) : XMMatrixIsIdentity(group))) return false;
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
    if (!upper || e.get_object_layer_frame(upper).layer!=above) return false;
    auto pose=[&](OBJECT_HANDLE h,OBJECT_IMAGE_PARAM& p) {
        // A shared group supplies the already projected A8 pass. Only the
        // independent raw-mask sampler needs an invertible 2D transform.
        if (!video->get_output_image_param(h,0,&p,sizeof(p)) || !p.sx || !p.sy ||
            (!bridge && (p.rx || p.ry || p.z || p.cz))) return false;
        for (float v:{p.x,p.y,p.z,p.rx,p.ry,p.rz,p.cx,p.cy,p.cz,p.sx,p.sy,p.sz,p.alpha})
            if (!std::isfinite(v)) return false;
        return true;
    };
    int top=above;
    auto accept=[&](OBJECT_HANDLE h,int layer) {
        OBJECT_IMAGE_PARAM p{};
        return bridge && media && layer>0 && e.get_object_layer_frame(h).layer==layer &&
               e.get_object_flag(h,Flag::ENABLE_GROUP) && scene_output::clip_member(e,h) && pose(h,p);
    };
    if (!clip_chain(e,upper,top,through_upper,previous,accept)) return false;
    if ((top!=above || explicit_source) && !e.get_object_flag(upper,Flag::ENABLE_GROUP)) return false;
    // A clip-to-upper target may itself supply a subsequent A8 pass.
    // Only the validated bridge can draw in that pass.
    if (!bounded && !bridge) return false;
    if (bounded && info->layer_max>last_clip_layer) return false;
    const int last=(std::min)(clip_search_end(*video,bounded,isolated_alpha && through_upper),last_clip_layer);
    int lower=obj.layer;
    while (lower<last) {
        if (auto h=active(++lower)) {
            if (reads_previous(e,h)) return false;
            if (e.get_object_flag(h,Flag::CLIPPING_UPPER_OBJECT)) {
                if (!bridge || !media || !through_upper || e.get_object_flag(h,Flag::CLIPPING_OBJECT)) return false;
                downstream=h;
            }
            break;
        }
    }
    if (above>0) {
        if (!e.find_object) return false;
        // group_target validated every group in nearest-first order.
        // The nearest one must enclose the upper media too. Do not admit
        // another controller or a clipping stack above one of our groups.
        int ancestor=-1;
        if (nested) {
            if (!e.get_object_flag(upper,Flag::ENABLE_GROUP)) return false;
            ancestor=inner_clip_groups(video,bridge,top)-1;
            if (ancestor<0) return false;
        }
        const int frame=obj.origin_frame;
        for (int layer=0; layer<above; ++layer) {
            auto h=e.find_object(layer,frame);
            if (!h || h==bridge) continue;
            auto range=e.get_object_layer_frame(h);
            if (range.start>frame || range.end<frame) continue;
            if (ancestor>=0 && h==video->get_group_control_object(ancestor)) {
                --ancestor;
                continue;
            }
            EFFECT_HANDLE first{};
            int type=0,flags=0;
            if (e.get_effect_list(h,&first,1)<1 || !first ||
                !e.get_effect_type_flag(first,&type,&flags)) return false;
            // A camera above the pair does not own this flat callback.
            if (type==EDIT_HANDLE::EFFECT_TYPE_CONTROL &&
                (!bridge || !e.find_effect || e.find_effect(h,L"カメラ制御")!=first ||
                 e.get_object_flag(h,Flag::CLIPPING_OBJECT) ||
                 e.get_object_flag(h,Flag::CLIPPING_UPPER_OBJECT))) return false;
        }
        if (ancestor>=0) return false;
    }
    if (!pose(upper,mask.pose)) return false;
    // The group runs inside AviUtl's clipping pass, which retains the
    // processed alpha of the upper layer. Applying a raw mask here would
    // discard its filters and multiply coverage a second time.
    if (bridge) return scene_output::clip_member(e,upper);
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

bool axial_camera(FILTER_PROC_VIDEO* v,OBJECT_HANDLE lens) {
    const auto& e=*v->edit;
    if (!lens || !e.get_object_track_value || v->get_camera_mode()!=CAMERA_MODE::ON) return false;
    const double frame=double(v->object->frame_s)+v->object->frame;
    auto same=[&](LPCWSTR coord,LPCWSTR target) {
        double a=0,b=0;
        return e.get_object_track_value(lens,L"カメラ制御",coord,frame,&a) &&
               e.get_object_track_value(lens,L"カメラ制御",target,frame,&b) &&
               std::isfinite(a) && a==b;
    };
    return same(L"X",L"目標X") && same(L"Y",L"目標Y");
}

// AviUtl projects the camera contribution before applying a dedicated
// A8 mask or a flat-to-camera clip. The bridge can supply that projected
// image directly. A pair of camera cards must also share depth ordering.
bool camera_clip_image(FILTER_PROC_VIDEO* v,OBJECT_HANDLE media,OBJECT_HANDLE bridge,
                       bool nested,OBJECT_HANDLE& camera,bool& tilted_pair,bool& queue_only) {
    if (!media || !bridge || !v->get_camera_control_object || !v->get_image_object ||
        !v->object->is_camera_target() || !v->edit->get_object_flag) return false;
    const auto& e=*v->edit;
    using Flag=OBJECT_FLAG_TYPE;
    auto marked=[&](OBJECT_HANDLE h) {
        return e.get_object_flag(h,Flag::CLIPPING_OBJECT) ||
               e.get_object_flag(h,Flag::CLIPPING_UPPER_OBJECT);
    };
    auto lens=v->get_camera_control_object();
    if (!lens || marked(lens) || marked(bridge) || e.get_object_flag(media,Flag::CLIPPING_OBJECT))
        return false;
    const int layer=v->object->layer;
    const int control=e.get_object_layer_frame(lens).layer;
    if (control<1 || layer<=control || layer>last_clip_layer ||
        (nested && inner_clip_groups(v,bridge,layer)<1)) return false;
    // Restrict this path to a single adjacent link. Reject chains,
    // previous-object readers and unverified siblings.
    auto upper=v->get_image_object(layer-1,0);
    auto lower=layer<last_clip_layer ? v->get_image_object(layer+1,0) : nullptr;
    if (lower && reads_previous(e,lower)) return false;
    const bool through=e.get_object_flag(media,Flag::CLIPPING_UPPER_OBJECT);
    const bool source=lower && e.get_object_flag(lower,Flag::CLIPPING_UPPER_OBJECT);
    bool offset=false;
    auto planar=[&](OBJECT_HANDLE h) {
        OBJECT_IMAGE_PARAM p{};
        if (!h || !v->get_output_image_param(h,0,&p,sizeof(p)) || p.rx || p.ry ||
            !std::isfinite(p.z) || p.cz || !p.sx || !p.sy) return false;
        offset |= p.z!=0;
        return true;
    };
    XMMATRIX matrix;
    if (!planar(media) || !planar(source ? lower : upper) || !v->get_group_matrix ||
        !v->get_group_matrix(&matrix) || !planar_clip_transform(matrix)) return false;
    // An offset card needs both original transforms in the same depth pass.
    const bool pair=source ? e.get_object_flag(lower,Flag::ENABLE_CAMERA) :
        through && e.get_object_flag(upper,Flag::ENABLE_CAMERA);
    if (offset && !pair) return false;
    if (pair) {
        int upper_blend=0,lower_blend=0;
        if (v->get_camera_mode()!=CAMERA_MODE::ON || !e.get_object_track_value ||
            !e.get_object_flag(source ? lower : upper,Flag::ENABLE_GROUP) ||
            !scene_output::single_media(e,source ? media : upper,upper_blend) || upper_blend ||
            !scene_output::single_media(e,source ? lower : media,lower_blend)) return false;
        tilted_pair=!axial_camera(v,lens);
        // Both callbacks must agree before the first card is written.
        // Only the clipped card may read the sorted backdrop.
        if (lower_blend && !(nested && tilted_pair)) return false;
        queue_only=(offset && !(nested && tilted_pair)) || (!source && !through);
    }
    if (source) {
        if (through || (upper && marked(upper)) || e.get_object_flag(lower,Flag::CLIPPING_OBJECT) ||
            !scene_output::clip_member(e,lower)) return false;
    } else {
        if (!upper || layer-1<=control || e.get_object_flag(upper,Flag::CLIPPING_UPPER_OBJECT) ||
            !scene_output::clip_member(e,upper)) return false;
        const bool dedicated=e.get_object_flag(upper,Flag::CLIPPING_OBJECT);
        if (dedicated==through) return false;
    }
    camera=lens;
    return true;
}

// The host queues separate shadows outside group callbacks. Once another
// plane is submitted to the private depth buffer it cannot be ordered
// against that queue. Inspect the live camera range before the first draw.
bool camera_has_media_shadow(FILTER_PROC_VIDEO& v,OBJECT_HANDLE camera,bool& cutout) {
    const auto& e=*v.edit;
    const auto& s=*v.scene;
    const auto& o=*v.object;
    if (!camera || !e.find_effect || !e.get_effect_item_value || !e.get_object_id ||
        !e.get_effect_enable || !e.get_effect_list || !e.get_effect_name) return false;
    const auto id=e.get_object_id(camera);
    struct Check {
        int64_t render,camera,effect;
        int scene,origin,frame,last;
        bool shadow,cutout;
    };
    static thread_local Check memo{};
    if (id && s.rendering_id && o.effect_id && memo.render==s.rendering_id &&
        memo.camera==id && memo.effect==o.effect_id && memo.scene==s.id &&
        memo.origin==s.origin_id && memo.frame==o.origin_frame && o.layer<=memo.last) {
        cutout=memo.cutout;
        return memo.shadow;
    }
    const auto epoch=scene_output::output_generation();
    int first=0, layers=0;
    struct CamRange {
        uint64_t epoch;
        int64_t camera;
        int scene, first, layers;
    };
    static thread_local CamRange cam_memo{};
    if (epoch && id && cam_memo.epoch==epoch && cam_memo.camera==id && cam_memo.scene==s.id) {
        first=cam_memo.first;
        layers=cam_memo.layers;
        if (first<1 || first>o.layer) return false;
    } else {
        const auto lens=e.find_effect(camera,L"カメラ制御");
        first=e.get_object_layer_frame(camera).layer+1;
        if (!lens || first<1 || first>o.layer) return false;
        const auto count=e.get_effect_item_value(lens,L"対象レイヤー数");
        if (count) {
            const auto end=count+std::strlen(count);
            auto parsed=std::from_chars(count,end,layers);
            if (parsed.ec!=std::errc{} || parsed.ptr!=end || layers<0) layers=0;
        }
        if (epoch && id) cam_memo={epoch,id,s.id,first,layers};
    }
    const bool bounded=e.info && e.info->scene_id==s.id && e.info->layer_max>=o.layer;
    int last=layers && layers<=65536-first ? first+layers-1 :
        (std::min)(last_clip_layer,clip_search_end(v,bounded));
    if (bounded) last=(std::min)(last,int(e.info->layer_max));
    bool shadow=false;
    OBJECT_HANDLE pair[2]{};
    int64_t pair_ids[2]{};
    unsigned media_count=0;

    // Static per-object flags, drop-shadow presence, and media eligibility
    // cannot change during a locked export. Cache only integer IDs and flags.
    struct ObjMeta {
        uint64_t epoch;
        int64_t id;
        int scene;
        uint8_t flags; // bit0=cam, bit1=grp, bit2=clip_any, bit3=sep_shadow, bit4=elig_checked, bit5=elig_ok
        int8_t blend;
    };
    static thread_local ObjMeta obj_cache[64]{};
    auto get_meta=[&](OBJECT_HANDLE h, int64_t oid) -> ObjMeta* {
        if (!epoch || !oid) return nullptr;
        auto& slot=obj_cache[uint64_t(oid) & 63u];
        if (slot.epoch==epoch && slot.id==oid && slot.scene==s.id) return &slot;
        const bool cam=e.get_object_flag(h,OBJECT_FLAG_TYPE::ENABLE_CAMERA);
        uint8_t fl=cam ? 1u : 0u;
        if (cam) {
            if (e.get_object_flag(h,OBJECT_FLAG_TYPE::ENABLE_GROUP)) fl|=2u;
            if (e.get_object_flag(h,OBJECT_FLAG_TYPE::CLIPPING_OBJECT) ||
                e.get_object_flag(h,OBJECT_FLAG_TYPE::CLIPPING_UPPER_OBJECT)) fl|=4u;
            if (e.find_effect(h,L"ドロップシャドウ")) {
                EFFECT_HANDLE effects[128];
                const int n=e.get_effect_list(h,effects,128);
                for (int j=0;j<n && j<128;++j) {
                    auto fx=effects[j];
                    const auto name=e.get_effect_name(fx);
                    if (!name || std::wstring_view(name)!=L"ドロップシャドウ" || !e.get_effect_enable(fx)) continue;
                    const auto value=e.get_effect_item_value(fx,L"影を別オブジェクトで描画");
                    if (value && !std::strcmp(value,"1")) { fl|=8u; break; }
                }
            }
        }
        slot={epoch,oid,s.id,fl,-1};
        return &slot;
    };

    for (int i=first;i<=last && !shadow;++i) {
        if (bounded && e.get_layer_enable && !e.get_layer_enable(i)) continue;
        auto h=v.get_image_object(i,0);
        if (!h) continue;
        const int64_t oid=epoch ? e.get_object_id(h) : 0;
        if (auto* m=get_meta(h,oid)) {
            if (!(m->flags&1u)) continue;
            if (media_count<2) { pair[media_count]=h; pair_ids[media_count]=oid; }
            ++media_count;
            if (m->flags&8u) { shadow=true; break; }
            continue;
        }
        if (!e.get_object_flag(h,OBJECT_FLAG_TYPE::ENABLE_CAMERA)) continue;
        if (media_count<2) { pair[media_count]=h; pair_ids[media_count]=oid; }
        ++media_count;
        if (!e.find_effect(h,L"ドロップシャドウ")) continue;
        EFFECT_HANDLE effects[128];
        const int n=e.get_effect_list(h,effects,128);
        for (int j=0;j<n && j<128;++j) {
            auto fx=effects[j];
            const auto name=e.get_effect_name(fx);
            if (!name || std::wstring_view(name)!=L"ドロップシャドウ" || !e.get_effect_enable(fx)) continue;
            const auto value=e.get_effect_item_value(fx,L"影を別オブジェクトで描画");
            if (value && !std::strcmp(value,"1")) { shadow=true; break; }
        }
    }
    // A depth-writing cutout uses coverage owned by the camera. Match
    // its per-sample depth at crossings as well as coplanar cutout edges.
    // Only share the SDK queue for a complete, isolated pair. Keep
    // translucent-only and mixed 3D scenes on our fragment lists.
    if (!shadow && !cutout && media_count==2 && v.get_output_image_param && v.draw_image && v.set_blend_mode) {
        OBJECT_IMAGE_PARAM p[2]{};
        int blends[2]{};
        auto eligible=[&](int i) {
            if (auto* m=get_meta(pair[i],pair_ids[i])) {
                if (!(m->flags&2u) || (m->flags&4u)) return false;
                if (!(m->flags&16u)) {
                    int b=-1;
                    const bool ok=scene_output::eligible_media(e,pair[i],b) && b>=0 && b<=12;
                    m->flags|=16u|(ok ? 32u : 0u);
                    m->blend=int8_t(ok ? b : -1);
                }
                if (!(m->flags&32u)) return false;
                blends[i]=m->blend;
                return v.get_output_image_param(pair[i],0,&p[i],sizeof(p[i])) && !p[i].cz &&
                       std::isfinite(p[i].z) && std::isfinite(p[i].rx) && std::isfinite(p[i].ry);
            }
            return e.get_object_flag(pair[i],OBJECT_FLAG_TYPE::ENABLE_GROUP) &&
                !e.get_object_flag(pair[i],OBJECT_FLAG_TYPE::CLIPPING_OBJECT) &&
                !e.get_object_flag(pair[i],OBJECT_FLAG_TYPE::CLIPPING_UPPER_OBJECT) &&
                scene_output::eligible_media(e,pair[i],blends[i]) && blends[i]>=0 && blends[i]<=12 &&
                v.get_output_image_param(pair[i],0,&p[i],sizeof(p[i])) && !p[i].cz &&
                std::isfinite(p[i].z) && std::isfinite(p[i].rx) && std::isfinite(p[i].ry);
        };
        if (eligible(0) && eligible(1) && (p[0].alpha>=1.f || p[1].alpha>=1.f)) {
            const bool tilted=p[0].rx || p[0].ry || p[1].rx || p[1].ry;
            cutout=tilted ? !blends[0] && !blends[1] && (bounded || (layers>0 && layers<=65536-first)) :
                            p[0].z==p[1].z;
        }
    }
    memo={s.rendering_id,id,o.effect_id,s.id,s.origin_id,o.origin_frame,last,shadow,cutout};
    return shadow;
}

bool parallel_camera_parts(FILTER_PROC_VIDEO& video,OBJECT_HANDLE bridge,bool& cutout) {
    auto group=video.get_group_control_object(0);
    if (!group || video.get_group_control_object(1)!=bridge) return false;
    XMMATRIX matrix;
    if (!video.get_group_matrix || !video.get_group_matrix(&matrix) || !planar_clip_transform(matrix))
        return false;
    // All pieces in one scene evaluation share the group's live depth
    // ordering. Avoid re-enumerating the group for every tile. Never
    // retain SDK-owned pointers past this callback.
    struct Check {
        int64_t render,group,effect;
        int scene,origin,frame;
        bool valid,cutout;
    };
    static thread_local Check memo{};
    const auto& o=*video.object;
    const auto& s=*video.scene;
    const auto id=video.edit->get_object_id(group);
    if (!id || !s.rendering_id || !o.effect_id) return scene_output::parallel_group_planes(video,group,cutout);
    if (memo.render!=s.rendering_id || memo.group!=id || memo.effect!=o.effect_id ||
        memo.scene!=s.id || memo.origin!=s.origin_id || memo.frame!=o.origin_frame) {
        const bool valid=scene_output::parallel_group_planes(video,group,cutout);
        memo={s.rendering_id,id,o.effect_id,s.id,s.origin_id,o.origin_frame,valid,cutout};
    }
    cutout=memo.cutout;
    return memo.valid;
}

// The effect belongs to the control, but OBJECT_INFO::id and layer describe
// the media being rendered. Validate both identities in this callback. In
// particular, never pass the group handle as the media output transform.
OBJECT_HANDLE group_target(FILTER_PROC_VIDEO* v,int& blend,OBJECT_HANDLE& group,bool& nested,scene_output::ImagePath& path) {
    const auto& o=*v->object;
    if (!v->edit || !v->get_group_control_object || !v->get_image_object ||
        !o.is_group_target() || o.is_filter_object() ||
        o.effect_layer!=0 || o.layer<=0 || !o.id) return nullptr;
    const auto& e=*v->edit;
    if (!e.get_object_id || !e.get_object_layer_frame) return nullptr;
    group=v->get_group_control_object(0);
    auto parent=v->get_group_control_object(1);
    nested=parent!=nullptr;
    bool group_split=false,group_shadow=false;
    if (nested) {
        // The SDK returns the nearest group first and supplies the product
        // of all transforms. Check every inner group, even when it only
        // supplies a transform. Its image filters must precede this output.
        if (!e.get_object_flag) return nullptr;
        int below=o.layer;
        for (int depth=1;parent;++depth) {
            if (depth>o.layer || !group) return nullptr;
            const int layer=e.get_object_layer_frame(group).layer;
            if (layer<1 || layer>=below || !scene_output::image_group(e,group,&group_split,&group_shadow) ||
                e.get_object_flag(group,OBJECT_FLAG_TYPE::CLIPPING_OBJECT) ||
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
        scene_output::ImagePath path;
    };
    static thread_local Classification slots[256]{};
    auto& slot=slots[unsigned(o.layer)%std::size(slots)];
    const auto epoch=!nested && group==o.handle && o.effect_id && o.effect_handle &&
        e.get_effect_id && e.get_effect_id(o.effect_handle)==o.effect_id ?
        scene_output::output_generation() : 0;
    if (epoch && slot.epoch==epoch && slot.object==o.id && slot.layer==o.layer &&
        slot.scene==v->scene->id && slot.effect==o.effect_id) {
        blend=slot.blend;
        path=slot.path;
    } else {
        if (!active_bridge(*v,group) || !scene_output::eligible_media(e,h,blend,&path)) return nullptr;
        if (epoch) slot={epoch,o.effect_id,o.id,v->scene->id,o.layer,blend,path};
    }
    if (group_split) {
        path.group_split=path.split=true;
        path.group_shadow=group_shadow;
    }
    if (path.split) {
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

struct CameraDraw {
    unsigned blend;
    bool force, continuation, camera_order;
    const ScriptBatch* batch;
    unsigned billboard;
};
bool render_layer(FILTER_PROC_VIDEO* video,bool grouped=false,int64_t script_owner=0,OBJECT_IMAGE_PARAM* poly=nullptr,
                  XMFLOAT4X4* script_group=nullptr,unsigned* script_blend=nullptr,const CameraDraw* draw=nullptr) {
    S3D_FILTER_TRY
    if (!g_cfg_enabled.load(std::memory_order_relaxed)) return true;
    int blend=0;
    if (!g_gpu_renderer || !video || !video->object || !video->scene ||
        !video->get_output_image_param || !video->get_image_texture2d ||
        !video->get_framebuffer_texture2d || !video->get_camera_mode) return true;
    OBJECT_HANDLE target=nullptr,bridge=nullptr;
    bool nested=false;
    scene_output::ImagePath path;
    if (grouped) {
        target=group_target(video,blend,bridge,nested,path);
        if (!target) return true;
    } else if (!terminal(video->edit,*video->object,blend,script_owner,poly || draw)) return true;
    GpuRenderer::LayerMask mask{};
    const auto mode=video->get_camera_mode();
    if (poly && (mode!=CAMERA_MODE::OFF || !video->param)) return true;
    if (draw) {
        if (mode==CAMERA_MODE::OFF || !video->param || poly) return true;
        if (!blend || draw->force) blend=int(draw->blend);
        if (blend>12) return true;
    }
    const bool split=path.split;
    if (path.flat_only && (nested || mode!=CAMERA_MODE::OFF || video->object->is_camera_target())) return true;
    bool cutout=false;
    if (path.group_split && mode!=CAMERA_MODE::OFF &&
        (blend || !parallel_camera_parts(*video,bridge,cutout))) return true;
    OBJECT_HANDLE downstream=nullptr,camera=nullptr;
    auto* fb=video->get_framebuffer_texture2d();
    if (!fb) return true;
    // During export the edit section can lack a scene end. A dedicated
    // A8 pass warrants searching beyond the usual short lookahead. The
    // format alone cannot identify the consumer, so still validate both.
    bool isolated_alpha=false;
    if (grouped && mode==CAMERA_MODE::OFF) {
        const auto* info=video->edit->info;
        if (!info || info->scene_id!=video->scene->id || info->layer_max<video->object->layer) {
            D3D11_TEXTURE2D_DESC desc;
            fb->GetDesc(&desc);
            isolated_alpha=desc.Format==DXGI_FORMAT_A8_UNORM;
        }
    }
    // A nested chain must check clipping above each control independently.
    // Never reconstruct an upper alpha from only a single split part.
    bool clipped=needs_host_clip(video,target,bridge,&mode,&downstream,&camera,isolated_alpha,nested);
    if (path.flat_only && (clipped || downstream)) return true;
    bool tilted_pair=false, queue_only=false;
    const bool camera_mask=clipped && mode!=CAMERA_MODE::OFF;
    if (camera_mask) {
        if (!camera_clip_image(video,target,bridge,nested,camera,tilted_pair,queue_only)) return true;
        if (queue_only && (!grouped || split || blend || !video->draw_image)) return true;
        clipped=false;
    }
    // Separate host shadows have already entered the camera queue when
    // the group's output callback runs. Submit the matching object there
    // too. draw_image's arguments are relative to the current pose, which
    // includes the current part and its enclosing group. Never reapply p.
    const bool shadow_queue=mode!=CAMERA_MODE::OFF &&
        (path.group_shadow || path.media_shadow || (grouped && !camera_mask && !path.group_split && camera_has_media_shadow(*video,camera,cutout)));
    // A new nested control can reorder an oblique parallel upper
    // clip in the host queue on the cut frame. Keep both cards on the
    // same private depth list throughout the shot. Dedicated masks
    // and shadow participants still need that queue.
    const bool local_pair=tilted_pair && nested && !queue_only;
    const bool queue_clip=camera_mask && grouped && !split && !blend && video->draw_image && !local_pair;
    if (shadow_queue || cutout || queue_clip) {
        plane_run.last=-1;
        if (!grouped || clipped || downstream || !video->draw_image ||
            (blend && (!cutout || !video->set_blend_mode))) return true;
        if (blend) video->set_blend_mode(static_cast<BLEND_MODE>(blend));
        const bool sent=video->draw_image(nullptr,0,0,0,0,0,0,1,1,1,1);
        if (blend) video->set_blend_mode(BLEND_MODE::NONE);
        if (sent) return false;
        if (shadow_queue || queue_only) return true;
    }
    bool explicit_source=clipped && flat_clip_source(video,target,bridge);
    if (explicit_source && nested && inner_clip_groups(video,bridge,video->object->layer)<1) return true;
    if (clipped && !explicit_source &&
        !read_flat_mask(video,mask,target,bridge,nested,explicit_source,downstream,isolated_alpha)) return true;
    if (downstream) {
        if (explicit_source || !video->edit->get_object_flag(downstream,OBJECT_FLAG_TYPE::ENABLE_GROUP) ||
            !scene_output::clip_member(*video->edit,downstream)) return true;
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
    if (supplies_clip && !bridge && (p.rx || p.ry || p.z || p.cz)) return true;
    // Some built-in entrance animations produce negative opacity or
    // zero width at the first key. Such flat source-over draws have
    // no area or coverage. Do not elide a mask-producing callback.
    if (grouped && !clipped && !downstream && !blend && mode==CAMERA_MODE::OFF &&
        (p.alpha<=0.f || !p.sx || !p.sy)) return false;
    // A fully faded, nested source contributes zero to a host-owned
    // source-over target, including the separately initialized A8 pass.
    // Keep degenerate geometry and nonstandard blends on the host.
    if (grouped && nested && bridge && !blend && mode==CAMERA_MODE::OFF &&
        p.alpha==0.f && p.sx && p.sy && (clipped || supplies_clip)) return false;
    if (!p.sx || !p.sy || p.alpha<=0) return true;
    p.alpha=std::min(p.alpha,1.f);
    if (mode!=CAMERA_MODE::OFF) {
        // The SDK can switch winners inside a common plane. Only request
        // that raster order explicitly. Ordinary scripts keep stable ties.
        if (draw && draw->camera_order && draw->batch && blend && !draw->continuation && !draw->billboard &&
            !draw->batch->cull && !draw->batch->sampler && video->draw_poly && video->set_blend_mode) {
            const auto& b=*draw->batch;
            const auto z=[&](unsigned i) { return b.color ? static_cast<const VERTEX_COLOR*>(b.data)[i].z :
                static_cast<const VERTEX_TEXTURE*>(b.data)[i].z; };
            bool tie=b.count>(b.triangles ? 3u : 4u);
            for (unsigned i=1; tie && i<b.count; ++i) tie=z(i)==z(0);
            if (tie) {
                const auto kind=b.color ? (b.triangles ? VERTEX_TYPE::TRIANGLE_COLOR : VERTEX_TYPE::QUAD_COLOR) :
                    (b.triangles ? VERTEX_TYPE::TRIANGLE_TEXTURE : VERTEX_TYPE::QUAD_TEXTURE);
                video->set_blend_mode(static_cast<BLEND_MODE>(blend));
                bool sent=video->draw_poly(kind,b.data,int(b.count),nullptr);
                video->set_blend_mode(BLEND_MODE::NONE);
                if (sent) { plane_run.last=-1; return false; }
            }
        }
        // Only continue the same layer after the owning Script2 object
        // has actually drawn. ScenePass still checks the render and target.
        const int previous=grouped ? plane_run.advance(video,split)
                           : draw && draw->continuation ? video->object->layer : -1;
        if (blend) plane_run.last=-1;
        if (!collect_layer(video,source,p,previous,mode,fb,unsigned(blend),camera,split,
                           nested,draw ? draw->batch : nullptr,draw ? draw->billboard : 0,draw!=nullptr,tilted_pair)) return true;
    } else {
        XMMATRIX group=XMMatrixIdentity();
        if (video->object->is_group_target() && (!video->get_group_matrix ||
            !video->get_group_matrix(&group) || XMMatrixIsNaN(group) || XMMatrixIsInfinite(group))) return true;
        if (supplies_clip && !(nested ? planar_clip_transform(group) : XMMatrixIsIdentity(group))) return true;
        // Match the SDK's subpixel grid at oblique edges. This resource
        // already has the group pose, so the submission is relative identity.
        // A rejected submission leaves the D3D path available.
        if (grouped && !poly && !split && !blend && !mask.texture && video->draw_image &&
            !p.rx && !p.ry && !p.z && !p.cz && planar_clip_transform(group) &&
            (std::remainder(p.rz,90.f)!=0 || nested) &&
            video->draw_image(nullptr,0,0,0,0,0,0,1,1,1,1)) return false;
        // The script caller uses its original vertices and source. Validate
        // all drawing conditions before releasing the pose, with no writes.
        if (poly) {
            if (supplies_clip || clipped) return true;
            if (script_group && script_blend) {
                XMStoreFloat4x4(script_group,group);
                if (script_group->_14 || script_group->_24 || script_group->_34 || script_group->_44!=1) return true;
                *script_blend=unsigned(blend);
            } else if (blend || !XMMatrixIsIdentity(group)) return true;
            *poly=p;
            return false;
        }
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
bool can_submit_geometry(FILTER_PROC_VIDEO* video, int64_t script_owner) {
    // Existing input callbacks predate object editing handles on older hosts.
    if (!video || !video->object || !video->object->handle ||
        g_host_version.load(std::memory_order_relaxed)<2011800) return true;
    int mode=0;
    return terminal(video->edit,*video->object,mode,script_owner) && !mode && !needs_host_clip(video);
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
static bool submit_script(FILTER_PROC_VIDEO* video,int64_t owner,OBJECT_IMAGE_PARAM* poly,
                          XMFLOAT4X4* group_matrix=nullptr,unsigned* output_blend=nullptr,
                          const CameraDraw* draw=nullptr) noexcept {
    if (owner<=0 || !video || !video->object || !video->edit ||
        g_host_version.load(std::memory_order_relaxed)<2011800 ||
        !video->edit->get_effect_id || !video->object->effect_handle) return true;
    // When this exact object will reach our enclosing group, let it own
    // the draw. Submitting early could produce two draws or an empty mask.
    const auto& e=*video->edit;
    if (video->object->is_group_target() && video->get_group_control_object &&
        e.find_effect && video->object->handle) {
        int below=video->object->layer;
        if (below<1 || below>last_clip_layer || !e.get_object_layer_frame) return true;
        for (int depth=0;depth<video->object->layer;++depth) {
            auto group=video->get_group_control_object(depth);
            if (!group) break;
            const int layer=e.get_object_layer_frame(group).layer;
            if (layer<0 || layer>=below) return true;
            below=layer;
            auto out=e.find_effect(group,scene_output::output);
            if (!out || !scene_output::is_bridge(e,group,out)) continue;
            int unused=0;
            if (scene_output::eligible_media(e,video->object->handle,unused)) return true;
            break;
        }
    }
    return render_layer(video,false,owner,poly,group_matrix,output_blend,draw);
}

extern "C" bool Mesh3D_FinishScriptV1(FILTER_PROC_VIDEO* video,int64_t owner) noexcept {
    return submit_script(video,owner,nullptr);
}

// The same ownership checks as draw(), but only return the pose. No draw,
// object state or anchor changes until the caller commits its geometry.
extern "C" bool Mesh3D_ScriptPoseV1(FILTER_PROC_VIDEO* video,int64_t owner,OBJECT_IMAGE_PARAM* pose) noexcept {
    return pose && !submit_script(video,owner,pose);
}

extern "C" bool Mesh3D_ScriptPoseV2(FILTER_PROC_VIDEO* video,int64_t owner,OBJECT_IMAGE_PARAM* pose,
                                    XMFLOAT4X4* group,unsigned* blend) noexcept {
    return pose && group && blend && !submit_script(video,owner,pose,group,blend);
}

extern "C" bool Mesh3D_DrawScriptCameraV1(FILTER_PROC_VIDEO* video,int64_t owner,unsigned blend,unsigned flags,
                                             const void* data,unsigned count,unsigned sampler) noexcept {
    static_assert(sizeof(VERTEX_COLOR)==28 && sizeof(VERTEX_TEXTURE)==24);
    const ScriptBatch batch{data,count,sampler,(flags&4)!=0,(flags&8)!=0,(flags&16)!=0};
    if (blend>12 || flags>255 || sampler>5) return false;
    if (data) {
        if (!count || count%(batch.triangles ? 3 : 4) || count>(batch.triangles ? 65535u : 16384u)) return false;
    } else if (count || (flags&156u) || sampler>1) return false;
    const CameraDraw draw{blend,(flags&1)!=0,(flags&2)!=0,(flags&128)!=0,data ? &batch : nullptr,(flags>>5)&3u};
    return !submit_script(video,owner,nullptr,nullptr,nullptr,&draw);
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
    struct ScriptPipeline {
        ComPtr<ID3D11VertexShader> vs;
        ComPtr<ID3D11PixelShader> ps,blend_ps;
        ComPtr<ID3D11InputLayout> layouts[2];
        ComPtr<ID3D11Buffer> vertices,indices;
        ComPtr<ID3D11SamplerState> samplers[6];
        ComPtr<ID3D11RasterizerState> backface;
        // An effect often draws the same vertices across frames with
        // different textures and blend constants. Keep a bounded copy of
        // just the last small batch, never the caller's memory or SRV.
        std::array<unsigned char,1024> recent{};
        UINT bytes=0, cursor=0, recent_size=0, recent_offset=0;

        bool prepare(ID3D11Device* d,const ScriptBatch& batch,UINT needed) {
            if (!vs && FAILED(d->CreateVertexShader(g_script_camera_vs_dxbc,sizeof(g_script_camera_vs_dxbc),
                    nullptr,&vs))) return false;
            if (!ps && FAILED(d->CreatePixelShader(g_script_camera_collect_dxbc,sizeof(g_script_camera_collect_dxbc),
                    nullptr,&ps))) return false;
            auto& layout=layouts[batch.color];
            if (!layout) {
                const auto attr=batch.color ? DXGI_FORMAT_R32G32B32A32_FLOAT : DXGI_FORMAT_R32G32B32_FLOAT;
                const D3D11_INPUT_ELEMENT_DESC elems[]={
                    {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0},
                    {"TEXCOORD",0,attr,0,12,D3D11_INPUT_PER_VERTEX_DATA,0}};
                if (FAILED(d->CreateInputLayout(elems,2,g_script_camera_vs_dxbc,sizeof(g_script_camera_vs_dxbc),
                        &layout))) return false;
            }
            if (needed>bytes) {
                D3D11_BUFFER_DESC bd{};
                bd.BindFlags=D3D11_BIND_VERTEX_BUFFER;
                bd.Usage=D3D11_USAGE_DYNAMIC;
                bd.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
                bd.ByteWidth=65536;
                while (bd.ByteWidth<needed) bd.ByteWidth*=2;
                ComPtr<ID3D11Buffer> replacement;
                if (FAILED(d->CreateBuffer(&bd,nullptr,&replacement))) return false;
                vertices=std::move(replacement);
                bytes=bd.ByteWidth;
                cursor=recent_size=0;
            }
            if (!batch.triangles && !indices) {
                std::array<uint16_t,4096*6> list;
                constexpr unsigned corners[]={0,1,3,3,1,2};
                for (unsigned i=0;i<list.size();++i) list[i]=uint16_t(4*(i/6)+corners[i%6]);
                D3D11_BUFFER_DESC bd{};
                bd.BindFlags=D3D11_BIND_INDEX_BUFFER;
                bd.ByteWidth=sizeof(list);
                bd.Usage=D3D11_USAGE_IMMUTABLE;
                const D3D11_SUBRESOURCE_DATA data{list.data(),0,0};
                if (FAILED(d->CreateBuffer(&bd,&data,&indices))) return false;
            }
            if (!samplers[batch.sampler]) {
                constexpr D3D11_TEXTURE_ADDRESS_MODE modes[] = {
                    D3D11_TEXTURE_ADDRESS_CLAMP,D3D11_TEXTURE_ADDRESS_BORDER,
                    D3D11_TEXTURE_ADDRESS_CLAMP,D3D11_TEXTURE_ADDRESS_WRAP,
                    D3D11_TEXTURE_ADDRESS_MIRROR,D3D11_TEXTURE_ADDRESS_BORDER};
                D3D11_SAMPLER_DESC sd{};
                sd.Filter=batch.sampler==5 ? D3D11_FILTER_MIN_MAG_MIP_POINT : D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
                sd.AddressU=sd.AddressV=sd.AddressW=modes[batch.sampler];
                sd.MaxAnisotropy=1;
                sd.ComparisonFunc=D3D11_COMPARISON_NEVER;
                if (FAILED(d->CreateSamplerState(&sd,&samplers[batch.sampler]))) return false;
            }
            if (batch.cull && !backface) {
                D3D11_RASTERIZER_DESC rd{};
                rd.FillMode=D3D11_FILL_SOLID;
                rd.CullMode=D3D11_CULL_BACK;
                rd.DepthClipEnable=rd.MultisampleEnable=TRUE;
                if (FAILED(d->CreateRasterizerState(&rd,&backface))) return false;
            }
            return true;
        }

        bool draw(ID3D11Device* d,ID3D11DeviceContext* ctx,const ScriptBatch& batch,
                  ID3D11Buffer* params,ID3D11ShaderResourceView* image,ID3D11RasterizerState* raster,
                  ID3D11ShaderResourceView* background=nullptr,const Constants* order=nullptr,
                  UINT width=0,UINT height=0) {
            const UINT stride=batch.color ? sizeof(VERTEX_COLOR) : sizeof(VERTEX_TEXTURE);
            const UINT size=batch.count*stride;
            if (!size || !batch.data) return false;
            if (!prepare(d,batch,size)) return false;
            if (background && !blend_ps && FAILED(d->CreatePixelShader(g_script_camera_blend_dxbc,
                    sizeof(g_script_camera_blend_dxbc),nullptr,&blend_ps))) return false;
            UINT offset=recent_offset;
            if (size!=recent_size || std::memcmp(recent.data(),batch.data,size)!=0) {
                // Never overwrite a referenced range. Renaming is needed
                // only on wrapping the stream or replacing its buffer.
                offset=size<=bytes-cursor ? cursor : 0;
                D3D11_MAPPED_SUBRESOURCE mapped{};
                const auto write=offset ? D3D11_MAP_WRITE_NO_OVERWRITE : D3D11_MAP_WRITE_DISCARD;
                if (FAILED(ctx->Map(vertices.Get(),0,write,0,&mapped))) return false;
                std::memcpy(static_cast<unsigned char*>(mapped.pData)+offset,batch.data,size);
                ctx->Unmap(vertices.Get(),0);
                cursor=(offset+size+15u)&~15u;
                recent_size=size<=recent.size() ? size : 0;
                if (recent_size) std::memcpy(recent.data(),batch.data,size);
                recent_offset=offset;
            }
            ctx->RSSetState(batch.cull ? backface.Get() : raster);
            ctx->IASetInputLayout(layouts[batch.color].Get());
            ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            ctx->IASetVertexBuffers(0,1,vertices.GetAddressOf(),&stride,&offset);
            ctx->VSSetConstantBuffers(0,1,&params);
            ctx->PSSetConstantBuffers(0,1,&params);
            ctx->VSSetShader(vs.Get(),nullptr,0);
            ctx->PSSetShader(background ? blend_ps.Get() : ps.Get(),nullptr,0);
            ctx->PSSetSamplers(0,1,samplers[batch.sampler].GetAddressOf());
            ID3D11ShaderResourceView* sources[]={image,background};
            ctx->PSSetShaderResources(0,2,sources);
            if (!batch.triangles) ctx->IASetIndexBuffer(indices.Get(),DXGI_FORMAT_R16_UINT,0);
            auto emit=[&](UINT first,UINT count) {
                if (batch.triangles) ctx->Draw(count,first);
                else ctx->DrawIndexed(count,first,0);
            };
            if (order) ordered_runs(batch,order->view,order->projection,width,height,emit);
            else emit(0,batch.triangles ? batch.count : batch.count/4*6);
            ID3D11ShaderResourceView* none[2]{};
            ctx->PSSetShaderResources(0,2,none);
            return true;
        }
    } script;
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
    if (!src) return false;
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
    if (!ctx) return false;
    const bool needs_source_srv = !(projected && projected->script_batch && projected->script_batch->color);
    ComPtr<ID3D11ShaderResourceView> srv;
    auto ensure_source_srv = [&]() -> bool {
        return !needs_source_srv || srv || SUCCEEDED(device->CreateShaderResourceView(src,nullptr,&srv));
    };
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
    bool needs_backdrop=fixed==nullptr;
    cb.blend=needs_backdrop ? blend | (host_output?0x40000000u:0u) : 0;
    cb.width=float(input.Width);
    cb.height=float(input.Height);
    ID3D11Buffer* active_cb=pipe.constants.Get();
    auto upload=[&] {
        // Repeated transforms (including separate colors or changing video)
        // need no map, GPU synchronization or re-upload. The comparison
        // includes image size, mask, projection, opacity and blend flags.
        LayerPipeline::PoseSlot* selected=nullptr;
        if (!camera) {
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
    auto upload_plane=[&](const ProjectedPlane& plane) {
        struct Gather { Constants base; ProjectedPlane plane; };
        static_assert(sizeof(Gather)==352);
        if (!pipe.gather_constants) {
            D3D11_BUFFER_DESC desc{};
            pipe.constants->GetDesc(&desc);
            desc.ByteWidth=sizeof(Gather);
            if (FAILED(device->CreateBuffer(&desc,nullptr,&pipe.gather_constants))) return false;
        }
        const Gather gather{cb,plane};
        active_cb=pipe.gather_constants.Get();
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(ctx->Map(active_cb,0,D3D11_MAP_WRITE_DISCARD,0,&mapped))) return false;
        std::memcpy(mapped.pData,&gather,sizeof(gather));
        ctx->Unmap(active_cb,0);
        return true;
    };
    const bool private_flat=!camera && pipe.immediate && pipe.isolated;
    const auto* custom=projected && !camera ? projected->script_batch : nullptr;
    const bool reuse=private_flat && pipe.primed && !custom;
    bool blend_depth=false;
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
            if (camera) {
                ID3D11SamplerState* samplers[]={pipe.sampler.Get(),pipe.border.Get()};
                ctx->PSSetSamplers(0,2,samplers);
            } else ctx->PSSetSamplers(0,1,pipe.border.GetAddressOf());
        }
        if (!reuse || pipe.bound_cb!=active_cb) {
            ctx->VSSetConstantBuffers(0,1,&active_cb);
            if (camera || (cb.blend&0x08000000u)) {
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
        if (blend_depth) {
            ID3D11ShaderResourceView* depths[]={m_lists.srv[0].Get(),m_lists.srv[1].Get(),m_backdrop_srv.Get()};
            ctx->PSSetShaderResources(3,3,depths);
        }
        ctx->Draw(camera && cb.maskX.z>=2.f ? 3 : 6,0);
        ID3D11ShaderResourceView* none[3]{};
        ctx->PSSetShaderResources(0,count,none);
        if (blend_depth) ctx->PSSetShaderResources(3,3,none);
    };
    if (camera) {
        std::memcpy(&cb.view,camera->local_to_view,sizeof(cb.view));
        std::memcpy(&cb.projection,camera->projection,sizeof(cb.projection));
        cb.alpha=camera->alpha;
        if (projected)
            cb.depth_eq=media_equation(projected->media_support_plane,camera->basis,cb.projection,
                                       float(camera->width),float(camera->height));
        if (projected && projected->script_batch) {
            const auto& batch=*projected->script_batch;
            cb.blend=(batch.color ? 0x04000000u : 0u) | projected->media_blend;
            // A special blend starts its own empty list. Consecutive MSAA
            // slots can carry submission order independently of allocation.
            const bool primitive_order=projected->media_blend && m_msaa_samples>=2 &&
                                       batch.count/(batch.triangles ? 3u : 2u)>32;
            if (primitive_order) cb.blend|=0x02000000u;
            {
                const auto& b=m_plane_clip;
                cb.maskX={float(b.left),float(b.top),float(b.right),float(b.bottom)};
                // maskY holds scissor bounds in direct blends. Only the
                // point sampler in the gather path passes viewport dimensions.
                if (batch.sampler==5 && !batch.color) {
                    cb.blend|=0x01000000u;
                    cb.maskY={camera->width,camera->height,0,0};
                }
            }
            if (!ensure_source_srv() || !upload()) return false;
            if (projected->media_blend) ctx->PSSetShaderResources(2,1,m_backdrop_srv.GetAddressOf());
            const bool ok=pipe.script.draw(device.Get(),ctx,batch,active_cb,srv.Get(),pipe.raster.Get(),
                                           nullptr,!primitive_order && (projected->media_blend || ordered_script_batch(batch)) ?
                                           &cb : nullptr,m_rt_width,m_rt_height);
            if (projected->media_blend) {
                ID3D11ShaderResourceView* empty=nullptr;
                ctx->PSSetShaderResources(2,1,&empty);
            }
            return ok;
        }
        // Camera inputs never use a flat clipping mask. Report the exact
        // raster scissor for per-triangle slot addressing in layer_collect.
        const LONG w=m_plane_clip.right-m_plane_clip.left;
        const LONG h=m_plane_clip.bottom-m_plane_clip.top;
        cb.maskX={float(w),float(h),0.f,0.f};
        ProjectedPlane plane{};
        // Match the fused pass even when a mesh earlier in the scene
        // requires a hardware gather. The scissor origin stays fixed
        // across list tiles, unlike the tile constant in b5.
        if (projected && !projected->media_split &&
            project_rectangle(plane.u,plane.v,cb.view,cb.projection,cb.width,cb.height,
                              camera->width,camera->height,camera->alpha)) {
            cb.maskX.z=3.f;
            cb.blend|=0x20000000u;
        } else if (projected && (cb.view._12 || cb.view._13 || cb.view._21 || cb.view._23 ||
                          cb.view._11<0 || cb.view._22>0) &&
            project_plane(plane,cb.view,cb.projection,cb.width,cb.height,
                          camera->width,camera->height,m_plane_clip,*camera,*projected)) {
            cb.maskX.z=projected->media_split ? 1.f : 2.f;
            if (!projected->media_split) cb.blend|=0x20000000u;
            plane.u.w=float(m_plane_clip.left);
            plane.v.w=float(m_plane_clip.top);
        }
        // Screen-aligned rectangles use their direct translation in both passes.
        if (!cb.view._13 && !cb.view._23)
            cb.depth_eq={0.f,0.f,1.f,cb.view._43};
        if (!ensure_source_srv() || !upload_plane(plane)) return false;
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
    bool has_custom_bounds=false;
    D3D11_RECT custom_bounds{};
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
        const bool sorted_blend=custom && req.media_blend;
        const auto view=editing ? XMLoadFloat4x4(&req.editor.matrix) :
            sorted_blend && !custom->color && req.use_explicit_cam ? camera::texture_view(eye,aim,req.cam_roll_deg) :
            camera::roll(camera::look_at(eyePos,targetPos),req.cam_roll_deg);
        const auto model=XMMatrixScaling(1.f/256,-1.f/256,-1.f/256)*XMLoadFloat4x4(&req.group_matrix);
        const auto pose=model*view;
        if (XMMatrixIsNaN(pose) || XMMatrixIsInfinite(pose) || !(fov>0 && fov<XM_PI)) return false;
        XMStoreFloat4x4(&cb.view,pose);
        XMStoreFloat4x4(&cb.projection,XMMatrixPerspectiveFovRH(fov,w/h,250.f,.08f));
        if (sorted_blend && focal>0) {
            cb.projection._11=2.f*focal/w;
            cb.projection._22=2.f*focal/h;
        }
        XMFLOAT4X4 basis;
        XMStoreFloat4x4(&basis,XMMatrixTranspose(view));
        cb.depth_eq=media_equation(req.media_support_plane,basis.m,cb.projection,w,h);
        if (!custom && !cb.view._13 && !cb.view._23)
            cb.depth_eq={0.f,0.f,1.f,cb.view._43};
        cb.blend|=0x80000000u;
        cb.alpha=req.opacity;
        if (custom) {
            // With a proven common plane the output merger visits the
            // primitives in submission order. Varying depths still need
            // the sorted gather unless the projections are disjoint.
            if (req.media_blend) {
                if (!disjoint_script_faces(*custom,cb.view,cb.projection,out.Width,out.Height,&custom_bounds)) return false;
                has_custom_bounds=true;
            } else if (!cb.depth_eq.w && custom->count>(custom->triangles ? 3u : 4u) &&
                       (cb.view._13!=0 || cb.view._23!=0) && !ordered_cards(*custom)) return false;
            needs_backdrop=true;
            fixed=pipe.over.Get();
            cb.blend|=blend|(custom->color ? 0x04000000u : 0u);
        }
        // A backdrop-dependent blend must not join the source-over list.
        // It can still read the nearest depth writer in this exact run.
        // Fused standalone media share coverage across every MSAA sample.
        // The host may resume a camera pass on another worker. Its
        // thread-local layer run is then empty. Accept adjacent media
        // under the same stamp, camera and framebuffer, matching
        // render_locked(). Only a validated run may bridge a layer gap.
        const bool adjacent=int64_t(req.scene_layer)==int64_t(m_scene_pass.high)+1 ||
                            int64_t(req.scene_layer)==int64_t(m_scene_pass.low)-1;
        if (m_scene_pass.direct_planes && m_scene_pass.standalone_media &&
            (m_scene_pass.follows_plane(req) || adjacent) && m_scene_pass.continues(req,dst,editing) &&
            m_lists.only_fused && m_lists.srv[0] && m_lists.srv[1] && m_msaa_samples &&
            device.Get()==m_device.Get() && out.Width==m_rt_width && out.Height==m_rt_height &&
            focal>0 && m_lists.plane_samples && m_lists.plane_samples<=64) {
            const auto& b=m_lists.plane_union;
            cb.maskX={w,float(m_msaa_samples),256.f*1024.f/focal,float(m_lists.plane_samples)};
            cb.maskY={float(b.left),float(b.top),float(b.right),float(b.bottom)};
            cb.blend|=0x10000000u;
            if (req.media_prior==req.scene_layer && m_scene_pass.follows_plane(req) && m_backdrop_srv)
                cb.blend|=0x02000000u;
            blend_depth=true;
            // Even additive blending sees the opaque background before
            // the depth-ordered transparent border contributions.
            if (fixed && !custom) {
                fixed=nullptr;
                needs_backdrop=true;
                cb.blend|=0x40000000u|blend;
            }
        }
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
    if (!ensure_source_srv()) return false;
    ComPtr<ID3D11RenderTargetView> rtv;
    if (FAILED(device->CreateRenderTargetView(dst,nullptr,&rtv))) return false;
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
    // Without a valid supporting plane retain the snapped-triangle
    // interpolation used by the original gather (e.g. billboards).
    bool has_plane_bounds=false;
    D3D11_RECT plane_bounds{};
    if (!custom && blend_depth && !cb.depth_eq.w && projected->media_group_projection && !projected->media_split) {
        plane_bounds=projected_bounds(cb.width,cb.height,cb.view,cb.projection,out.Width,out.Height);
        has_plane_bounds=true;
        ProjectedPlane plane{};
        if (project_plane(plane,cb.view,cb.projection,cb.width,cb.height,w,h,plane_bounds,Aul2ParticleView{},*projected)) {
            cb.blend|=0x08000000u;
            plane.u.w=float(plane_bounds.left);
            plane.v.w=float(plane_bounds.top);
            if (!upload_plane(plane)) return false;
        }
    }
    if (!(cb.blend&0x08000000u) && !upload()) return false;
    bool committed=true;
    auto composite=[&]() noexcept {
        if (custom) {
            const auto b=has_custom_bounds ? custom_bounds : script_bounds(*custom,cb.view,cb.projection,out.Width,out.Height);
            if (b.left<b.right && b.top<b.bottom) {
                const D3D11_BOX box{UINT(b.left),UINT(b.top),0,UINT(b.right),UINT(b.bottom),1};
                ctx->CopySubresourceRegion(scratch.Get(),0,box.left,box.top,0,dst,0,&box);
            }
        } else if (needs_backdrop) {
            // host_layer_blend reads only Load(SV_Position). Leave the
            // rest of the pooled backdrop untouched on small moving sprites.
            const auto b=has_plane_bounds ? plane_bounds : projected_bounds(cb.width,cb.height,cb.view,cb.projection,out.Width,out.Height);
            if (b.left<b.right && b.top<b.bottom) {
                const D3D11_BOX box{UINT(b.left),UINT(b.top),0,UINT(b.right),UINT(b.bottom),1};
                ctx->CopySubresourceRegion(scratch.Get(),0,box.left,box.top,0,dst,0,&box);
            }
        }
        if (!reuse || pipe.viewport_width!=out.Width || pipe.viewport_height!=out.Height) {
            const D3D11_VIEWPORT vp{0,0,w,h,0,1};
            ctx->RSSetViewports(1,&vp);
        }
        ctx->OMSetRenderTargets(1,rtv.GetAddressOf(),nullptr);
        if (!reuse || pipe.bound_blend!=fixed) ctx->OMSetBlendState(fixed,nullptr,0xffffffff);
        if (!reuse) ctx->OMSetDepthStencilState(nullptr,0);
        if (custom) {
            ctx->GSSetShader(nullptr,nullptr,0);
            ctx->HSSetShader(nullptr,nullptr,0);
            ctx->DSSetShader(nullptr,nullptr,0);
            if (blend_depth) {
                ID3D11ShaderResourceView* depths[]={m_lists.srv[0].Get(),m_lists.srv[1].Get(),m_backdrop_srv.Get()};
                ctx->PSSetShaderResources(3,3,depths);
            }
            committed=pipe.script.draw(device.Get(),ctx,*custom,active_cb,srv.Get(),pipe.raster.Get(),read.Get());
            if (blend_depth) {
                ID3D11ShaderResourceView* none[3]{};
                ctx->PSSetShaderResources(3,3,none);
            }
        } else draw(read.Get(),coverage.Get());
    };
    if (private_flat) {
        ComPtr<ID3DDeviceContextState> host;
        pipe.immediate->SwapDeviceContextState(pipe.isolated.Get(),&host);
        if (!host) return false;
        composite();
        pipe.primed=!custom;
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
    if (!committed) return false;
    // A later depth resolve must never replay over this color operation.
    if (projected) {
        m_scene_pass={};
        m_pending={};
    }
    return true;
}
} // namespace mesh3d
