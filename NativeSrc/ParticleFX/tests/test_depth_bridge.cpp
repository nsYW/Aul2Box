#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <d3d11.h>
#include <wrl/client.h>
#include <cstdint>
#include <cstring>
#include <mutex>

#include "../../PublicSDK/aul2box_bus.hpp"

namespace {

std::mutex                                          g_mtx;
Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>    g_depth_srv;
uint32_t                                            g_width  = 0;
uint32_t                                            g_height = 0;
float                                               g_near_z = 0.5f;
float                                               g_far_z  = 12.0f;
uint64_t                                            g_frame  = 0;

} // namespace

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID ) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
    }
    return TRUE;
}

extern "C" void TestBridge_SetDepthSRV(
    ID3D11ShaderResourceView* srv,
    uint32_t width,
    uint32_t height,
    float near_z,
    float far_z,
    uint64_t frame_id) {
    std::lock_guard<std::mutex> lk(g_mtx);
    g_depth_srv = srv;
    g_width     = width;
    g_height    = height;
    g_near_z    = near_z;
    g_far_z     = far_z;
    g_frame     = frame_id;
}

extern "C" ID3D11ShaderResourceView* SmartFX_GetLastDepthSRV() {
    std::lock_guard<std::mutex> lk(g_mtx);
    if (ID3D11ShaderResourceView* p = g_depth_srv.Get()) {
        p->AddRef();
        return p;
    }
    return nullptr;
}

extern "C" bool Aul2Box_GetAovMeta(uint32_t channel_id, Aul2AovMeta* out_meta) {
    if (!out_meta || out_meta->struct_size < sizeof(Aul2AovMeta)) return false;
    if (channel_id != aul2box_bus::kAovChannelDepth) return false;
    std::lock_guard<std::mutex> lk(g_mtx);
    if (!g_depth_srv) return false;
    std::memset(out_meta, 0, sizeof(Aul2AovMeta));
    out_meta->struct_size = static_cast<uint32_t>(sizeof(Aul2AovMeta));
    out_meta->frame_id    = g_frame;
    out_meta->width       = g_width;
    out_meta->height      = g_height;
    out_meta->flags       = aul2box_bus::kAovFlagValid | aul2box_bus::kAovFlagHasDepth;
    out_meta->depth_near  = g_near_z;
    out_meta->depth_far   = g_far_z;
    return true;
}
