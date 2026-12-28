#pragma once

#include <cstdint>
#include <windows.h>
#include "filter2.h"
#include "plugin2.h"

namespace mesh3d {

inline constexpr int last_clip_layer = 65535;

// A dedicated clip object may receive a separate alpha-only framebuffer.
// Do not assume this is the case from the flags alone. The draw callback
// must also prove that the destination is A8 and the group is untransformed.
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
                            OBJECT_HANDLE* verified_camera=nullptr, bool isolated_alpha=false) {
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
    const int end = bounded ? info->layer_max : (isolated_alpha ? last_clip_layer : obj.layer + 8);
    for (int lower = obj.layer + 1; lower <= end && lower <= last_clip_layer; ++lower) {
        if (bounded && edit.get_layer_enable && !edit.get_layer_enable(lower)) continue;
        auto next = video->get_image_object(lower, 0.0);
        if (!next) continue;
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
    // group_target already verified this is the only, top-level control.
    if (bridge) return bridge!=obj.handle && bridge!=media && marked(bridge);
    if (obj.is_group_target()) {
        if (!video->get_group_control_object) return true;
        for (int i = 0; i < 16; ++i) {
            auto group = video->get_group_control_object(i);
            if (!group) return i == 0;
            if (clipped_control(group)) return true;
        }
        return true; // Do not assume there are no more ancestors.
    }
    return false;
}

} // namespace mesh3d
