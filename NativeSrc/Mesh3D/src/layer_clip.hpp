#pragma once

#include <atomic>
#include <cstdint>
#include <windows.h>
#include "filter2.h"
#include "plugin2.h"

namespace mesh3d {

inline constexpr int last_clip_layer = 65535;

// Export callbacks can lack edit.info. Publish only a search hint from
// the UI thread, never a borrowed handle or an answer about an object.
// A different scene cannot shorten the default probe or the A8 pass.
inline std::atomic<uint64_t> clip_search_hint{};

inline void remember_clip_extent(const EDIT_INFO& info) noexcept {
    if (info.layer_max<0 || info.layer_max>last_clip_layer) return;
    clip_search_hint.store((uint64_t(uint32_t(info.scene_id))<<32)|uint32_t(info.layer_max),
                           std::memory_order_relaxed);
}

inline int clip_search_end(const FILTER_PROC_VIDEO& video,bool bounded,bool isolated_alpha=false) noexcept {
    if (bounded) return video.edit->info->layer_max;
    if (isolated_alpha) return last_clip_layer;
    const auto hint=clip_search_hint.load(std::memory_order_relaxed);
    const int lower=video.object->layer+8;
    return video.scene && uint32_t(hint>>32)==uint32_t(video.scene->id) && int(uint32_t(hint))>lower
        ? int(uint32_t(hint)) : lower;
}

// Previous Object consumes the host's last media image, not the already
// blended framebuffer. Drawing its producer directly would bypass that
// capture. Inspect only the first live image in the existing clipping
// search, never a future media item from find_object.
inline bool reads_previous(const EDIT_SECTION& e,OBJECT_HANDLE next) {
    if (!next || !e.find_effect || !e.get_effect_enable) return false;
    const auto previous=e.find_effect(next,L"直前オブジェクト");
    return previous && e.get_effect_enable(previous);
}

// Walk only contiguous masks of the same kind. A "clip to upper" run
// must end on a normal picture. A dedicated run need not have a picture
// above it. Do not infer that combining both flags has the same semantics.
// 'previous' skips empty/disabled layers in the *rendered* frame. 'accept'
// verifies each additional source's transform and group participation.
template<class Previous,class Accept>
inline bool clip_chain(const EDIT_SECTION& edit,OBJECT_HANDLE first,int& top,bool through_upper,
                       Previous previous,Accept accept) {
    using Flag=OBJECT_FLAG_TYPE;
    if (!first || !edit.get_object_flag || top<0 || top>last_clip_layer) return false;
    const bool mask=edit.get_object_flag(first,Flag::CLIPPING_OBJECT);
    bool link=edit.get_object_flag(first,Flag::CLIPPING_UPPER_OBJECT);
    if (through_upper==mask || (mask && link)) return false;
    for (;;) {
        int above=top;
        auto h=previous(above);
        if (!h) return !above && !link;
        if (above<0 || above>=top) return false;
        const bool dedicated=edit.get_object_flag(h,Flag::CLIPPING_OBJECT);
        if (!link && !dedicated) return through_upper || !edit.get_object_flag(h,Flag::CLIPPING_UPPER_OBJECT);
        if (through_upper==dedicated || !accept(h,above)) return false;
        link=edit.get_object_flag(h,Flag::CLIPPING_UPPER_OBJECT);
        if (dedicated && link) return false;
        top=above;
    }
}

// A flagged media item bypasses the ordinary ancestor search. Before
// consuming its mask callback, independently rule out another mask above
// any controlling group. Reuse a known empty gap across adjacent groups.
// The returned count includes only controls between bridge and media.
inline int inner_clip_groups(FILTER_PROC_VIDEO* video,OBJECT_HANDLE bridge,int media_layer) {
    if (!video || !video->edit || !bridge || !video->get_image_object || !video->get_group_control_object ||
        !video->edit->get_object_layer_frame || !video->edit->get_object_flag) return -1;
    const auto& edit=*video->edit;
    const bool bounded=edit.info && video->scene && edit.info->scene_id==video->scene->id &&
                       edit.info->layer_max>=media_layer;
    int next=media_layer, previous=media_layer;
    // Each ancestor occupies a different row above the media.
    for (int i=0;i<media_layer && i<last_clip_layer;++i) {
        auto h=video->get_group_control_object(i);
        if (!h) return -1;
        if (h==bridge) return i;
        const int layer=edit.get_object_layer_frame(h).layer;
        if (layer<1 || layer>=next || edit.get_object_flag(h,OBJECT_FLAG_TYPE::CLIPPING_OBJECT) ||
            edit.get_object_flag(h,OBJECT_FLAG_TYPE::CLIPPING_UPPER_OBJECT)) return -1;
        next=layer;
        if (layer>previous) continue;
        previous=layer;
        while (previous>0) {
            --previous;
            if (bounded && edit.get_layer_enable && !edit.get_layer_enable(previous)) continue;
            if (auto upper=video->get_image_object(previous,0)) {
                if (edit.get_object_flag(upper,OBJECT_FLAG_TYPE::CLIPPING_OBJECT)) return -1;
                break;
            }
        }
    }
    return -1;
}

// A dedicated clip object may receive a separate alpha-only framebuffer.
// Do not assume this is the case from the flags alone. The draw callback
// must also prove that the destination is A8 and the group preserves XY.
inline bool flat_clip_source(FILTER_PROC_VIDEO* video,OBJECT_HANDLE media,OBJECT_HANDLE bridge) {
    if (!media || !bridge || !video || !video->object || !video->edit ||
        !video->get_image_object || video->object->is_camera_target() ||
        video->object->layer<1 || video->object->layer>last_clip_layer ||
        !video->edit->get_object_flag) return false;
    using Flag=OBJECT_FLAG_TYPE;
    const auto& e=*video->edit;
    if (!e.get_object_flag(media,Flag::CLIPPING_OBJECT) ||
        e.get_object_flag(media,Flag::CLIPPING_UPPER_OBJECT) ||
        e.get_object_flag(bridge,Flag::CLIPPING_OBJECT) ||
        e.get_object_flag(bridge,Flag::CLIPPING_UPPER_OBJECT)) return false;
    const bool bounded=e.info && video->scene && e.info->scene_id==video->scene->id &&
                       e.info->layer_max>=video->object->layer;
    int layer=video->object->layer;
    while (layer>0) {
        --layer;
        if (bounded && e.get_layer_enable && !e.get_layer_enable(layer)) continue;
        auto above=video->get_image_object(layer,0);
        if (above) return !e.get_object_flag(above,Flag::CLIPPING_OBJECT) &&
                          !e.get_object_flag(above,Flag::CLIPPING_UPPER_OBJECT);
    }
    return true;
}

// The public video callback exposes neither the composed clipping mask nor
// the isolated alpha of an upper media object. Do not consume the output
// callback when AviUtl needs that intermediate image. The framebuffer alpha
// includes unrelated layers and cannot stand in for either mask.
// Call only on hosts with OBJECT_INFO::handle and the camera/group API.
inline bool needs_host_clip(FILTER_PROC_VIDEO* video, OBJECT_HANDLE media=nullptr, OBJECT_HANDLE bridge=nullptr,
                            const CAMERA_MODE* camera=nullptr, OBJECT_HANDLE* downstream=nullptr,
                            OBJECT_HANDLE* verified_camera=nullptr, bool isolated_alpha=false,
                            bool nested=false) {
    if (verified_camera) *verified_camera=nullptr;
    if (downstream) *downstream=nullptr;
    if (!video || !video->object || !video->edit || !video->get_image_object) return true;
    const auto& obj = *video->object;
    const auto& edit = *video->edit;
    if (!obj.handle || obj.is_filter_object() || obj.layer < 0 || obj.layer > last_clip_layer ||
        !edit.get_object_flag) return true;

    using Flag = OBJECT_FLAG_TYPE;
    auto marked = [&](OBJECT_HANDLE handle) {
        return edit.get_object_flag(handle, Flag::CLIPPING_OBJECT) ||
               edit.get_object_flag(handle, Flag::CLIPPING_UPPER_OBJECT);
    };
    if (marked(obj.handle)) return true;
    // A group effect's own handle can differ from the object being drawn.
    if (obj.effect_layer != obj.layer) {
        auto target = media ? media : video->get_image_object(obj.layer, 0.0);
        if (!target || (target!=obj.handle && marked(target))) return true;
    }

    // Only use bounds for the rendered scene. The cursor frame and the first
    // object *after* it are both wrong for seeks, exports and subscenes.
    const auto* info = edit.info;
    const bool bounded = info && video->scene && info->scene_id == video->scene->id &&
                         info->layer_max >= obj.layer;
    // Layer zero is known even when the host omits EDIT_INFO. An ancestor
    // inside a gap already checked by this invocation has the same upper
    // neighbour. Never retain these bounds across frames or scenes.
    int clear_from = obj.layer + 1, clear_to = obj.layer;
    auto upper_mask = [&](int layer) {
        if (layer >= clear_from && layer <= clear_to) return false;
        clear_to = layer;
        while (layer > 0) {
            --layer;
            if (bounded && edit.get_layer_enable && !edit.get_layer_enable(layer)) continue;
            auto upper = video->get_image_object(layer, 0.0);
            if (upper) {
                clear_from = layer + 1;
                return edit.get_object_flag(upper, Flag::CLIPPING_OBJECT);
            }
        }
        clear_from = 0;
        return false;
    };
    if (upper_mask(obj.layer)) return true;

    // An ordinary upper object can supply alpha to the next media item.
    // With no edit bounds, only an isolated A8 pass merits a full search.
    // Ordinary unbounded color passes must not probe 65k empty slots.
    const int end=clip_search_end(*video,bounded,isolated_alpha);
    for (int lower = obj.layer + 1; lower <= end && lower <= last_clip_layer; ++lower) {
        if (bounded && edit.get_layer_enable && !edit.get_layer_enable(lower)) continue;
        auto next = video->get_image_object(lower, 0.0);
        if (!next) continue;
        if (reads_previous(edit,next)) return true;
        if (edit.get_object_flag(next, Flag::CLIPPING_UPPER_OBJECT)) {
            // A verified top group runs both for the picture and inside
            // the host's isolated mask pass. Let its caller validate both
            // media chains; never take an independent callback this way.
            if (!downstream || !media || !bridge || !camera || *camera!=CAMERA_MODE::OFF ||
                edit.get_object_flag(next,Flag::CLIPPING_OBJECT)) return true;
            *downstream=next;
        }
        break;
    }

    // A clipping stack immediately above a control applies to all of that
    // control's children, even if an ordinary sibling separates this child
    // from the mask. Check each active ancestor without retaining handles.
    auto clipped_control = [&](OBJECT_HANDLE parent) {
        if (!parent || !edit.get_object_layer_frame || marked(parent)) return true;
        const int layer = edit.get_object_layer_frame(parent).layer;
        return layer < 0 || layer >= obj.layer || upper_mask(layer);
    };
    const bool active=camera ? *camera!=CAMERA_MODE::OFF :
        video->get_camera_mode && video->get_camera_mode()!=CAMERA_MODE::OFF;
    if (obj.is_camera_target() || active) {
        auto cam=video->get_camera_control_object ? video->get_camera_control_object() : nullptr;
        if (clipped_control(cam)) return true;
        if (verified_camera) *verified_camera=cam;
    }
    // A validated outer bridge may still enclose other active controls.
    // Keep the ancestor checks even when accepting a separate A8 callback.
    if (bridge && !nested) return bridge!=obj.handle && bridge!=media && marked(bridge);
    if (obj.is_group_target()) {
        if (!video->get_group_control_object) return true;
        int below=obj.layer;
        for (int i = 0; i <= obj.layer; ++i) {
            auto group = video->get_group_control_object(i);
            if (!group) return i == 0;
            if (!edit.get_object_layer_frame || marked(group)) return true;
            const int row=edit.get_object_layer_frame(group).layer;
            if (row<0 || row>=below || upper_mask(row)) return true;
            below=row;
        }
        return true; // Do not assume there are no more ancestors.
    }
    return false;
}

} // namespace mesh3d
