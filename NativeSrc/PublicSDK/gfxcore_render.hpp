#pragma once
#include "gfxcore_render_api.h"
#include "aul2box_bus.hpp"

namespace aul2box {
inline const GfxCoreRenderAPIv1* render_api() noexcept {
    auto query=aul2box_bus::resolve_symbol<GfxCoreQueryRenderAPI>(
        aul2box_bus::kModGfxCore,"GfxCore_GetRenderAPI");
    auto api=query ? query(1,sizeof(GfxCoreRenderAPIv1)) : nullptr;
    return api && api->version==1 && api->size==sizeof(*api) ? api : nullptr;
}

// When Mesh3D owns the standard callback it can lend its entry point for
// this call. Avoid a second module lookup back into the current renderer.
// No entry point is registered or kept across host reloads.
using StandardFinish = bool (*)(FILTER_PROC_VIDEO*) noexcept;
using StandardRoute = int32_t (*)(FILTER_PROC_VIDEO*, StandardFinish) noexcept;
inline bool draw_standard(FILTER_PROC_VIDEO* video,StandardFinish finish) noexcept {
    if (!video || !finish) return false;
    auto module=aul2box_bus::live_provider(aul2box_bus::kModGfxCore);
    if (!module) return false;
    if (auto route=reinterpret_cast<StandardRoute>(::GetProcAddress(module,"GfxCore_DrawStandardV1")))
        return route(video,finish)!=0;
    // Only an older binary lacking the new export may use the legacy route.
    auto api=render_api();
    return api && api->draw_standard && api->draw_standard(video);
}
} // namespace aul2box
