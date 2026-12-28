#ifndef GFXCORE_RENDER_API_H
#define GFXCORE_RENDER_API_H
/* C ABI, Windows x64. Use the loaded GfxCore.aux2. Borrowed pointers are
   valid only during a synchronous render call, on the device owner thread.
   Re-query on reload. No registration or mutation of project objects. */
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif
struct FILTER_PROC_VIDEO;
struct ID3D11Texture2D;

typedef struct GfxCorePoseV1 {
    float x, y, z, rx, ry, rz, sx, sy, sz, cx, cy, cz, alpha;
} GfxCorePoseV1;

typedef struct GfxCoreLayerV1 {
    uint32_t size, blend; /* host modes 0..12, FP16 premultiplied textures */
    struct ID3D11Texture2D *source, *destination, *mask;
    GfxCorePoseV1 pose, mask_pose;
} GfxCoreLayerV1;

typedef struct GfxCorePassV1 {
    uint32_t size, sampler; /* 0 none, 1 border, 2 clamp, 3 wrap, 4 mirror, 5 point */
    const char *name;
    struct ID3D11Texture2D *destination;
    struct ID3D11Texture2D *const *sources;
    const float *constants;
    uint32_t source_count, constant_count;
    uint32_t groups_x, groups_y; /* both zero for pixel, both positive for compute */
} GfxCorePassV1;

typedef struct GfxCoreRenderStatsV1 {
    uint32_t size, reserved;
    uint64_t native_draws, script_draws, standard_draws, fallbacks;
    uint64_t texture_draws, shader_passes;
} GfxCoreRenderStatsV1;

typedef struct GfxCoreRenderAPIv1 {
    uint32_t version, size;
    /* 1 = committed, skip standard drawing. 0 = leave the chain intact.
       native and script require a matching, terminal effect. standard accepts
       the Standard Drawing slot or the verified top group on plain media. */
    int32_t (*finish_native)(struct FILTER_PROC_VIDEO *, const wchar_t *name);
    int32_t (*finish_script)(struct FILTER_PROC_VIDEO *, int64_t effect_id);
    int32_t (*draw_standard)(struct FILTER_PROC_VIDEO *);
    /* Independent of the AviUtl object chain. 1 = written, 0 = declined. */
    int32_t (*composite)(const GfxCoreLayerV1 *);
    int32_t (*run_shader)(const GfxCorePassV1 *);
    /* Null at end. Returned name belongs to the loaded provider. */
    const char *(*shader_name)(uint32_t index, uint32_t *is_compute);
    int32_t (*read_stats)(GfxCoreRenderStatsV1 *);
} GfxCoreRenderAPIv1;
typedef const GfxCoreRenderAPIv1 *(*GfxCoreQueryRenderAPI)(uint32_t version, uint32_t size);
const GfxCoreRenderAPIv1 *GfxCore_GetRenderAPI(uint32_t version, uint32_t size);
#ifdef __cplusplus
}
#endif
#endif
