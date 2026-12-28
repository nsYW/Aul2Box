#pragma once
#include "gfxcore_render.hpp"
#include "aul2_dispatch.hpp"

// This adapter belongs to the suite. It never changes another plugin's table
// or a project. A false video result already means the callback drew directly.
// Dispatchers invoked inside obj.effect() must not present intermediate images.
namespace aul2box {
using FinishFrame = bool (*)(FILTER_PROC_VIDEO*, LPCWSTR) noexcept;

template<FILTER_PLUGIN_TABLE& Table>
inline FILTER_PLUGIN_TABLE* automatic_output(DWORD version) noexcept {
    if (version<2011800 || !(Table.flag & FILTER_PLUGIN_TABLE::FLAG_VIDEO) ||
        !Table.func_proc_video) return &Table;
    static FILTER_PLUGIN_TABLE registered = [] {
        auto result=Table;
        result.func_proc_video=[](FILTER_PROC_VIDEO* video) {
            if (!Table.func_proc_video(video)) return false;
            if (!video || !video->object || video->object->is_filter_object() ||
                !video->object->effect_handle || !video->edit) return true;
            if (const auto* api=render_api())
                return !api->finish_native(video,Table.name);
            // The minimal package may have Mesh3D without GfxCore.
            const auto finish=aul2box_bus::resolve_symbol<FinishFrame>(
                aul2box_bus::kModMesh3D,"Mesh3D_FinishFrameV1");
            return !finish || finish(video,Table.name);
        };
        return result;
    }();
    return &registered;
}
// Only the suite's eight dispatch tables use the token / token_str item pair.
// Decimal token alone remains an intermediate. A terminal Lua command sends
// token@effect_id. Older parsers read its unchanged leading decimal token.
inline bool read_final_owner(const wchar_t* s,uint32_t& token,int64_t& owner) noexcept {
    if (!s || *s<L'1' || *s>L'9') return false;
    uint64_t value=0;
    while (*s>=L'0' && *s<=L'9') {
        value=value*10+(*s++-L'0');
        if (value>2147483647u) return false;
    }
    if (*s++!=L'@' || *s<L'1' || *s>L'9') return false;
    token=static_cast<uint32_t>(value);
    value=0;
    while (*s>=L'0' && *s<=L'9') {
        value=value*10+(*s++-L'0');
        if (value>9007199254740991ULL) return false;
    }
    owner=static_cast<int64_t>(value);
    return !*s;
}

template<FILTER_PLUGIN_TABLE& Table>
inline FILTER_PLUGIN_TABLE* automatic_dispatch(DWORD version) noexcept {
    if (version<2011800 || !Table.func_proc_video || !Table.items ||
        !Table.items[0] || !Table.items[1]) return &Table;
    static FILTER_PLUGIN_TABLE registered=[] {
        auto result=Table;
        result.func_proc_video=[](FILTER_PROC_VIDEO* video) {
            uint32_t token=0;
            int64_t owner=0;
            if (!video || !video->object || !video->set_image_data ||
                !read_final_owner(static_cast<FILTER_ITEM_STRING*>(Table.items[1])->value,token,owner))
                return Table.func_proc_video(video);
            aul2_dispatch::LocalSubmission submission(token);
            if (!Table.func_proc_video(video)) return false;
            if (submission.status!=aul2_dispatch::submitted) return true;
            const auto* api=render_api();
            if (!api || !api->finish_script(video,owner)) return true;
            // obj.effect may return to a caller that still draws the object.
            const PIXEL_RGBA clear{};
            video->set_image_data(&clear,1,1);
            return false;
        };
        return result;
    }();
    return &registered;
}
} // namespace aul2box
