#include "gpu_renderer.hpp"
#include "../../PublicSDK/rgb_item.hpp"

namespace mesh3d {
using namespace DirectX;
namespace {

using Hide = FILTER_ITEM_HIDE_RULE;
using Op   = Hide::OPERATOR;

FILTER_ITEM_SELECT::ITEM types[] = {
    { L"Directional", 1 }, { L"Point", 2 }, { L"Spot", 3 }, { L"Rectangle", 4 }, { nullptr, 0 }
};
constexpr auto images = L"Images (*.png;*.jpg;*.bmp;*.tif)\0*.png;*.jpg;*.jpeg;*.bmp;*.tif;*.tiff\0All Files\0*.*\0";

struct LightGizmoData {
    float pos[3] = { 512.f, -512.f, -512.f };
    float aim[3] = { 0.f, 0.f, 0.f };
    int   version = 1;
};

struct LightItems {
    FILTER_ITEM_SELECT kind    = { L"Light Type", 1, types };
    aul2box::RgbItem  tint    = { L"Light Color", 0xfff4e4 };
    FILTER_ITEM_TRACK  power   = { L"Light Power", 5, 0, 300, .05 };
    FILTER_ITEM_TRACK  x       = { L"Light X", 512, -32768, 32768, .1 };
    FILTER_ITEM_TRACK  y       = { L"Light Y", -512, -32768, 32768, .1 };
    FILTER_ITEM_TRACK  z       = { L"Light Z", -512, -32768, 32768, .1 };
    FILTER_ITEM_TRACK  tx      = { L"Aim X", 0, -32768, 32768, .1 };
    FILTER_ITEM_TRACK  ty      = { L"Aim Y", 0, -32768, 32768, .1 };
    FILTER_ITEM_TRACK  tz      = { L"Aim Z", 0, -32768, 32768, .1 };
    FILTER_ITEM_TRACK  reach   = { L"Light Range", 3072, 1, 65536, 1 };
    FILTER_ITEM_TRACK  cone    = { L"Half Cone", 35, .5, 89, .1 };
    FILTER_ITEM_TRACK  feather = { L"Cone Feather", 10, 0, 89, .1 };
    FILTER_ITEM_TRACK  width   = { L"Emitter Width", 256, 1, 8192, 1 };
    FILTER_ITEM_TRACK  height  = { L"Emitter Height", 128, 1, 8192, 1 };
    FILTER_ITEM_CHECK  occlude = { L"Light Shadows", true };
    FILTER_ITEM_DATA<LightGizmoData> gizmo = { L"Mesh3DLightGizmo" };
};

struct MaterialItems {
    FILTER_ITEM_TRACK layer_id     = { L"Target Layer", 0, 0, 9999, 1 };
    FILTER_ITEM_TRACK part_id      = { L"Material Index", 0, 0, 65535, 1 };
    aul2box::RgbItem base         = { L"Surface Color", 0xe0e0e0 };
    aul2box::RgbItem glow         = { L"Emission Color", 0xffa040 };
    FILTER_ITEM_TRACK metal        = { L"Surface Metal", .1, 0, 1, .01 };
    FILTER_ITEM_TRACK rough        = { L"Surface Roughness", .3, .045, 1, .005 };
    FILTER_ITEM_TRACK coat         = { L"Surface Coat", 0, 0, 1, .01 };
    FILTER_ITEM_TRACK emission     = { L"Emission Power", 0, 0, 64, .01 };
    FILTER_ITEM_TRACK transmission = { L"Transmission", 0, 0, 1, .01 };
    FILTER_ITEM_TRACK ior          = { L"Glass IOR", 1.5, 1, 2.5, .01 };
    FILTER_ITEM_FILE  color_map    = { L"Base Color Map", L"", images };
    FILTER_ITEM_FILE  normal_map   = { L"Normal Map", L"", images };
    FILTER_ITEM_FILE  orm          = { L"ORM Map", L"", images };
};

// Dedicated item instances so legacy hidden nodes and unified Mesh3D Scene never collide.
LightItems    g_legacy_light;
MaterialItems g_legacy_mat;

Hide leg_hideRange  { g_legacy_light.reach.name,   g_legacy_light.kind.name, Op::EQUAL,     1 };
Hide leg_hideAimX   { g_legacy_light.tx.name,      g_legacy_light.kind.name, Op::EQUAL,     2 };
Hide leg_hideAimY   { g_legacy_light.ty.name,      g_legacy_light.kind.name, Op::EQUAL,     2 };
Hide leg_hideAimZ   { g_legacy_light.tz.name,      g_legacy_light.kind.name, Op::EQUAL,     2 };
Hide leg_hideCone   { g_legacy_light.cone.name,    g_legacy_light.kind.name, Op::NOT_EQUAL, 3 };
Hide leg_hideFeather{ g_legacy_light.feather.name, g_legacy_light.kind.name, Op::NOT_EQUAL, 3 };
Hide leg_hideWidth  { g_legacy_light.width.name,   g_legacy_light.kind.name, Op::NOT_EQUAL, 4 };
Hide leg_hideHeight { g_legacy_light.height.name,  g_legacy_light.kind.name, Op::NOT_EQUAL, 4 };

void* light_items[] = {
    &g_legacy_light.kind, &g_legacy_light.tint, &g_legacy_light.power,
    &g_legacy_light.x, &g_legacy_light.y, &g_legacy_light.z,
    &g_legacy_light.tx, &g_legacy_light.ty, &g_legacy_light.tz,
    &g_legacy_light.reach, &g_legacy_light.cone, &g_legacy_light.feather,
    &g_legacy_light.width, &g_legacy_light.height, &g_legacy_light.occlude,
    &g_legacy_light.gizmo,
    &leg_hideRange, &leg_hideAimX, &leg_hideAimY, &leg_hideAimZ,
    &leg_hideCone, &leg_hideFeather, &leg_hideWidth, &leg_hideHeight,
    nullptr
};

void* material_items[] = {
    &g_legacy_mat.layer_id, &g_legacy_mat.part_id, &g_legacy_mat.base,
    &g_legacy_mat.metal, &g_legacy_mat.rough, &g_legacy_mat.coat,
    &g_legacy_mat.glow, &g_legacy_mat.emission, &g_legacy_mat.transmission, &g_legacy_mat.ior,
    &g_legacy_mat.color_map, &g_legacy_mat.normal_map, &g_legacy_mat.orm,
    nullptr
};

// Unified Mesh3D Scene controls:
// Indices 0..5 keep exact legacy item order & names so existing .aup2 projects and tests match 1:1.
FILTER_ITEM_TRACK environment = { L"Scene Environment", .5, 0, 8, .01 };
FILTER_ITEM_CHECK shadows     = { L"Scene Shadows", true };
FILTER_ITEM_TRACK reflection  = { L"Dynamic Reflections", .85, 0, 1, .01 };
FILTER_ITEM_TRACK gi          = { L"Diffuse GI", 1, 0, 4, .01 };
FILTER_ITEM_TRACK ray_dist    = { L"Trace Distance (px)", 4096, 1, 65536, 1 };
FILTER_ITEM_TRACK quality     = { L"Rays Per Pixel", 4, 1, 16, 1 };

FILTER_ITEM_CHECK sc_resolve_on = { L"Resolve Scene Pass", true };
FILTER_ITEM_CHECK sc_light_on   = { L"Enable Scene Light", false };
FILTER_ITEM_CHECK sc_mat_on     = { L"Enable Material Override", false };
FILTER_ITEM_GROUP sc_grp_light  = { L"Scene Light", true };
LightItems        g_scene_light_items;
FILTER_ITEM_GROUP sc_grp_mat    = { L"Scene Material", true };
MaterialItems     g_scene_mat_items;
FILTER_ITEM_GROUP sc_grp_end    = { L"", true };

Hide sc_hideEnv   { environment.name, sc_resolve_on.name, Op::EQUAL, 0 };
Hide sc_hideShd   { shadows.name,     sc_resolve_on.name, Op::EQUAL, 0 };
Hide sc_hideRefl  { reflection.name,  sc_resolve_on.name, Op::EQUAL, 0 };
Hide sc_hideGi    { gi.name,          sc_resolve_on.name, Op::EQUAL, 0 };
Hide sc_hideDist  { ray_dist.name,    sc_resolve_on.name, Op::EQUAL, 0 };
Hide sc_hideQual  { quality.name,     sc_resolve_on.name, Op::EQUAL, 0 };

Hide sc_hideLightGrp  { sc_grp_light.name,               sc_light_on.name, Op::EQUAL, 0 };
Hide sc_hideLKind     { g_scene_light_items.kind.name,   sc_light_on.name, Op::EQUAL, 0 };
Hide sc_hideLTint     { g_scene_light_items.tint.name,   sc_light_on.name, Op::EQUAL, 0 };
Hide sc_hideLPow      { g_scene_light_items.power.name,  sc_light_on.name, Op::EQUAL, 0 };
Hide sc_hideLX        { g_scene_light_items.x.name,      sc_light_on.name, Op::EQUAL, 0 };
Hide sc_hideLY        { g_scene_light_items.y.name,      sc_light_on.name, Op::EQUAL, 0 };
Hide sc_hideLZ        { g_scene_light_items.z.name,      sc_light_on.name, Op::EQUAL, 0 };
Hide sc_hideLTX       { g_scene_light_items.tx.name,     sc_light_on.name, Op::EQUAL, 0 };
Hide sc_hideLTY       { g_scene_light_items.ty.name,     sc_light_on.name, Op::EQUAL, 0 };
Hide sc_hideLTZ       { g_scene_light_items.tz.name,     sc_light_on.name, Op::EQUAL, 0 };
Hide sc_hideLReach    { g_scene_light_items.reach.name,  sc_light_on.name, Op::EQUAL, 0 };
Hide sc_hideLCone     { g_scene_light_items.cone.name,   sc_light_on.name, Op::EQUAL, 0 };
Hide sc_hideLFeath    { g_scene_light_items.feather.name,sc_light_on.name, Op::EQUAL, 0 };
Hide sc_hideLWidth    { g_scene_light_items.width.name,  sc_light_on.name, Op::EQUAL, 0 };
Hide sc_hideLHeight   { g_scene_light_items.height.name, sc_light_on.name, Op::EQUAL, 0 };
Hide sc_hideLOcc      { g_scene_light_items.occlude.name,sc_light_on.name, Op::EQUAL, 0 };

Hide sc_hideRange   { g_scene_light_items.reach.name,   g_scene_light_items.kind.name, Op::EQUAL,     1 };
Hide sc_hideAimX    { g_scene_light_items.tx.name,      g_scene_light_items.kind.name, Op::EQUAL,     2 };
Hide sc_hideAimY    { g_scene_light_items.ty.name,      g_scene_light_items.kind.name, Op::EQUAL,     2 };
Hide sc_hideAimZ    { g_scene_light_items.tz.name,      g_scene_light_items.kind.name, Op::EQUAL,     2 };
Hide sc_hideCone    { g_scene_light_items.cone.name,    g_scene_light_items.kind.name, Op::NOT_EQUAL, 3 };
Hide sc_hideFeather { g_scene_light_items.feather.name, g_scene_light_items.kind.name, Op::NOT_EQUAL, 3 };
Hide sc_hideWidth   { g_scene_light_items.width.name,   g_scene_light_items.kind.name, Op::NOT_EQUAL, 4 };
Hide sc_hideHeight  { g_scene_light_items.height.name,  g_scene_light_items.kind.name, Op::NOT_EQUAL, 4 };

Hide sc_hideMatGrp   { sc_grp_mat.name,                     sc_mat_on.name, Op::EQUAL, 0 };
Hide sc_hideMLayer   { g_scene_mat_items.layer_id.name,     sc_mat_on.name, Op::EQUAL, 0 };
Hide sc_hideMPart    { g_scene_mat_items.part_id.name,      sc_mat_on.name, Op::EQUAL, 0 };
Hide sc_hideMBase    { g_scene_mat_items.base.name,         sc_mat_on.name, Op::EQUAL, 0 };
Hide sc_hideMMetal   { g_scene_mat_items.metal.name,        sc_mat_on.name, Op::EQUAL, 0 };
Hide sc_hideMRough   { g_scene_mat_items.rough.name,        sc_mat_on.name, Op::EQUAL, 0 };
Hide sc_hideMCoat    { g_scene_mat_items.coat.name,         sc_mat_on.name, Op::EQUAL, 0 };
Hide sc_hideMGlow    { g_scene_mat_items.glow.name,         sc_mat_on.name, Op::EQUAL, 0 };
Hide sc_hideMEmit    { g_scene_mat_items.emission.name,     sc_mat_on.name, Op::EQUAL, 0 };
Hide sc_hideMTrans   { g_scene_mat_items.transmission.name, sc_mat_on.name, Op::EQUAL, 0 };
Hide sc_hideMIor     { g_scene_mat_items.ior.name,          sc_mat_on.name, Op::EQUAL, 0 };
Hide sc_hideMCMap    { g_scene_mat_items.color_map.name,    sc_mat_on.name, Op::EQUAL, 0 };
Hide sc_hideMNMap    { g_scene_mat_items.normal_map.name,   sc_mat_on.name, Op::EQUAL, 0 };
Hide sc_hideMOrm     { g_scene_mat_items.orm.name,          sc_mat_on.name, Op::EQUAL, 0 };

void* scene_items[] = {
    &environment, &shadows, &reflection, &gi, &ray_dist, &quality,
    &sc_resolve_on, &sc_light_on, &sc_mat_on,
    &sc_grp_light,
    &g_scene_light_items.kind, &g_scene_light_items.tint, &g_scene_light_items.power,
    &g_scene_light_items.x, &g_scene_light_items.y, &g_scene_light_items.z,
    &g_scene_light_items.tx, &g_scene_light_items.ty, &g_scene_light_items.tz,
    &g_scene_light_items.reach, &g_scene_light_items.cone, &g_scene_light_items.feather,
    &g_scene_light_items.width, &g_scene_light_items.height, &g_scene_light_items.occlude,
    &sc_grp_mat,
    &g_scene_mat_items.layer_id, &g_scene_mat_items.part_id, &g_scene_mat_items.base,
    &g_scene_mat_items.metal, &g_scene_mat_items.rough, &g_scene_mat_items.coat,
    &g_scene_mat_items.glow, &g_scene_mat_items.emission, &g_scene_mat_items.transmission, &g_scene_mat_items.ior,
    &g_scene_mat_items.color_map, &g_scene_mat_items.normal_map, &g_scene_mat_items.orm,
    &sc_grp_end,
    &g_scene_light_items.gizmo,
    &sc_hideEnv, &sc_hideShd, &sc_hideRefl, &sc_hideGi, &sc_hideDist, &sc_hideQual,
    &sc_hideLightGrp, &sc_hideLKind, &sc_hideLTint, &sc_hideLPow,
    &sc_hideLX, &sc_hideLY, &sc_hideLZ, &sc_hideLTX, &sc_hideLTY, &sc_hideLTZ,
    &sc_hideLReach, &sc_hideLCone, &sc_hideLFeath, &sc_hideLWidth, &sc_hideLHeight, &sc_hideLOcc,
    &sc_hideRange, &sc_hideAimX, &sc_hideAimY, &sc_hideAimZ,
    &sc_hideCone, &sc_hideFeather, &sc_hideWidth, &sc_hideHeight,
    &sc_hideMatGrp, &sc_hideMLayer, &sc_hideMPart, &sc_hideMBase,
    &sc_hideMMetal, &sc_hideMRough, &sc_hideMCoat, &sc_hideMGlow, &sc_hideMEmit,
    &sc_hideMTrans, &sc_hideMIor, &sc_hideMCMap, &sc_hideMNMap, &sc_hideMOrm,
    nullptr
};

void handle_light_gizmo_drag(LightItems& li, ANCHOR_SECTION* anchor) noexcept {
    if (!anchor || !anchor->set_filter_item_track_value) return;
    if (anchor->index == 0) {
        const float lx = clamp_f(anchor->x, -32768.f, 32768.f);
        const float ly = clamp_f(anchor->y, -32768.f, 32768.f);
        const float lz = clamp_f(anchor->z, -32768.f, 32768.f);
        if (li.gizmo.value) {
            li.gizmo.value->pos[0] = lx;
            li.gizmo.value->pos[1] = ly;
            li.gizmo.value->pos[2] = lz;
        }
        anchor->set_filter_item_track_value(&li.x, 0, lx);
        anchor->set_filter_item_track_value(&li.y, 0, ly);
        anchor->set_filter_item_track_value(&li.z, 0, lz);
    } else if (anchor->index == 1) {
        const float ax = clamp_f(anchor->x, -32768.f, 32768.f);
        const float ay = clamp_f(anchor->y, -32768.f, 32768.f);
        const float az = clamp_f(anchor->z, -32768.f, 32768.f);
        if (li.gizmo.value) {
            li.gizmo.value->aim[0] = ax;
            li.gizmo.value->aim[1] = ay;
            li.gizmo.value->aim[2] = az;
        }
        anchor->set_filter_item_track_value(&li.tx, 0, ax);
        anchor->set_filter_item_track_value(&li.ty, 0, ay);
        anchor->set_filter_item_track_value(&li.tz, 0, az);
    }
}

void on_legacy_light_gizmo_drag(ANCHOR_SECTION* anchor) { handle_light_gizmo_drag(g_legacy_light, anchor); }
void on_scene_light_gizmo_drag(ANCHOR_SECTION* anchor)  { handle_light_gizmo_drag(g_scene_light_items, anchor); }

void publish_light_gizmo(FILTER_PROC_VIDEO* video, LightItems& li, void (*drag_cb)(ANCHOR_SECTION*)) noexcept {
    const DWORD ver = g_host_version.load(std::memory_order_relaxed);
    if (ver < kVerAnchorHandle || !video || !video->anchor || !video->anchor->set_anchor_move_point) {
        return;
    }
    const int type = clamp_i(li.kind.value, 1, 4);
    const float lx = float(li.x.value), ly = float(li.y.value), lz = float(li.z.value);
    const float ax = float(li.tx.value), ay = float(li.ty.value), az = float(li.tz.value);
    if (li.gizmo.value) {
        li.gizmo.value->pos[0] = lx; li.gizmo.value->pos[1] = ly; li.gizmo.value->pos[2] = lz;
        li.gizmo.value->aim[0] = ax; li.gizmo.value->aim[1] = ay; li.gizmo.value->aim[2] = az;
    }
    const PIXEL_RGBA col{ li.tint.value.r, li.tint.value.g, li.tint.value.b, 255 };
    video->anchor->set_anchor_move_point(0, lx, ly, lz, 0, drag_cb);
    if (type != 2) {
        video->anchor->set_anchor_move_point(1, ax, ay, az, ANCHOR_HANDLE::FLAG_SMALL_POINT, drag_cb);
        if (video->anchor->set_anchor_line_color) {
            video->anchor->set_anchor_line_color(lx, ly, lz, ax, ay, az, 0, col);
            if (type == 3) {
                const auto p = XMVectorSet(lx, ly, lz, 0.f);
                const auto a = XMVectorSet(ax, ay, az, 0.f);
                const auto diff = a - p;
                const float dist = XMVectorGetX(XMVector3Length(diff));
                if (dist > 1.f) {
                    const auto fwd = diff / dist;
                    const auto up = std::abs(XMVectorGetY(fwd)) > .98f ? XMVectorSet(0, 0, 1, 0) : XMVectorSet(0, 1, 0, 0);
                    const auto right = XMVector3Normalize(XMVector3Cross(fwd, up));
                    const auto ortho = XMVector3Cross(right, fwd);
                    const float guide_len = (std::min)(dist, 420.f);
                    const float rad = guide_len * std::tan(XMConvertToRadians(clamp_f(float(li.cone.value), 1.f, 80.f)));
                    const PIXEL_RGBA cone_col{ li.tint.value.r, li.tint.value.g, li.tint.value.b, 160 };
                    const float cs[4] = { 1.f, -1.f, 0.f, 0.f };
                    const float sn[4] = { 0.f, 0.f, 1.f, -1.f };
                    for (int k = 0; k < 4; ++k) {
                        XMFLOAT3 tip{};
                        XMStoreFloat3(&tip, p + fwd * guide_len + (right * cs[k] + ortho * sn[k]) * rad);
                        video->anchor->set_anchor_line_color(lx, ly, lz, tip.x, tip.y, tip.z, 0, cone_col);
                    }
                }
            }
        }
    } else if (video->anchor->set_anchor_line_color) {
        constexpr float arm = 48.f;
        video->anchor->set_anchor_line_color(lx - arm, ly, lz, lx + arm, ly, lz, 0, col);
        video->anchor->set_anchor_line_color(lx, ly - arm, lz, lx, ly + arm, lz, 0, col);
        video->anchor->set_anchor_line_color(lx, ly, lz - arm, lx, ly, lz + arm, 0, col);
    }
}

unsigned build_lights(const LightItems& li, int layer, SceneLight (&lights)[4], GpuRenderer::PublishedSceneLight& meta) {
    const int type = clamp_i(li.kind.value, 1, 4);
    const float lx = clamp_f(safe_finite_f(li.x.value, 512.f), -32768.f, 32768.f);
    const float ly = clamp_f(safe_finite_f(li.y.value, -512.f), -32768.f, 32768.f);
    const float lz = clamp_f(safe_finite_f(li.z.value, -512.f), -32768.f, 32768.f);
    const float ax = clamp_f(safe_finite_f(li.tx.value, 0.f), -32768.f, 32768.f);
    const float ay = clamp_f(safe_finite_f(li.ty.value, 0.f), -32768.f, 32768.f);
    const float az = clamp_f(safe_finite_f(li.tz.value, 0.f), -32768.f, 32768.f);
    const float power   = clamp_f(safe_finite_f(li.power.value, 5.f), 0.f, 300.f);
    const float reach   = clamp_f(safe_finite_f(li.reach.value, 3072.f), 1.f, 65536.f);
    const float cone    = clamp_f(safe_finite_f(li.cone.value, 35.f), 0.5f, 89.f);
    const float feather = clamp_f(safe_finite_f(li.feather.value, 10.f), 0.f, 89.f);
    const float width   = clamp_f(safe_finite_f(li.width.value, 256.f), 1.f, 8192.f);
    const float height  = clamp_f(safe_finite_f(li.height.value, 128.f), 1.f, 8192.f);

    const auto pos = XMVectorSet(lx, -ly, -lz, 0) / 256;
    const auto aim = XMVectorSet(ax, -ay, -az, 0) / 256;
    const auto diff = aim - pos;
    const auto dir = XMVectorGetX(XMVector3LengthSq(diff)) <= 1e-10f ? XMVectorSet(0, -1, 0, 0) : XMVector3Normalize(diff);
    const auto up  = std::abs(XMVectorGetY(dir)) > .99f ? XMVectorSet(0, 0, 1, 0) : XMVectorSet(0, 1, 0, 0);
    const auto right = XMVector3Normalize(XMVector3Cross(dir, up));
    constexpr float half_node = 1.f / (512.f * 1.7320508075688772f);
    const auto u = right * (width * half_node);
    const auto v = XMVector3Cross(right, dir) * (height * half_node);
    const auto rgb = XMColorSRGBToRGB(XMVectorSet(li.tint.value.r, li.tint.value.g, li.tint.value.b, 255) / 255);
    const unsigned count = type == 4 ? 4u : 1u;
    const auto store = [](float* a, FXMVECTOR vec, float w) {
        XMFLOAT3 t; XMStoreFloat3(&t, vec);
        a[0] = t.x; a[1] = t.y; a[2] = t.z; a[3] = w;
    };
    const float inner_deg = (std::max)(0.f, cone - feather);
    for (unsigned i = 0; i < count; ++i) {
        auto point = pos;
        if (type == 4) point += ((i & 1) ? u : -u) + ((i & 2) ? v : -v);
        store(lights[i].pos_or_dir_type, type == 1 ? -dir : point, float(type));
        store(lights[i].color_range, rgb * (power / float(count)), reach / 256.f);
        store(lights[i].spot_dir_inner, dir, cosf(XMConvertToRadians(inner_deg)));
        lights[i].spot_outer_flags[0] = cosf(XMConvertToRadians(cone));
        lights[i].spot_outer_flags[1] = li.occlude.value ? 1.f : 0.f;
    }
    meta = {};
    meta.layer   = layer;
    meta.kind    = type;
    meta.pos[0]  = lx; meta.pos[1] = ly; meta.pos[2] = lz;
    meta.aim[0]  = ax; meta.aim[1] = ay; meta.aim[2] = az;
    meta.rgb[0]  = float(li.tint.value.r) / 255.f;
    meta.rgb[1]  = float(li.tint.value.g) / 255.f;
    meta.rgb[2]  = float(li.tint.value.b) / 255.f;
    meta.power   = power;
    meta.reach   = reach;
    meta.outer   = cone;
    meta.feather = feather;
    meta.area    = (type == 4) ? (width * height) : 0.f;
    return count;
}

std::shared_ptr<SceneMaterial> build_material(const MaterialItems& mi) {
    auto mat = std::make_shared<SceneMaterial>();
    mat->layer        = int(mi.layer_id.value);
    mat->part         = int(mi.part_id.value);
    mat->metal        = float(mi.metal.value);
    mat->rough        = float(mi.rough.value);
    mat->coat         = float(mi.coat.value);
    mat->transmission = float(mi.transmission.value);
    mat->ior          = float(mi.ior.value);
    const auto color = [](float* out, const FILTER_ITEM_COLOR& field, float intensity) {
        XMFLOAT3 value;
        const auto c = field.value;
        XMStoreFloat3(&value, XMColorSRGBToRGB(XMVectorSet(c.r, c.g, c.b, 255) / 255) * intensity);
        out[0] = value.x; out[1] = value.y; out[2] = value.z;
    };
    color(mat->albedo, mi.base, 1);
    color(mat->emission, mi.glow, float(mi.emission.value));
    if (mi.color_map.value)  mat->paths[0] = mi.color_map.value;
    if (mi.normal_map.value) mat->paths[1] = mi.normal_map.value;
    if (mi.orm.value)        mat->paths[2] = mi.orm.value;
    return mat;
}

bool control(FILTER_PROC_VIDEO* video, int mode) {
    S3D_FILTER_TRY
    if (!g_cfg_enabled.load(std::memory_order_relaxed)) return false;
    if (mode == 1 && video) {
        publish_light_gizmo(video, g_legacy_light, &on_legacy_light_gizmo_drag);
    } else if (mode == 0 && video && sc_light_on.value) {
        publish_light_gizmo(video, g_scene_light_items, &on_scene_light_gizmo_drag);
    }
    if (!video || !video->scene || !video->object || !video->get_framebuffer_texture2d ||
        !video->get_camera_control_object || !g_gpu_renderer) return false;
    aul2box_bus::RenderScope scope(video, g_host_version.load());
    auto* fb = video->get_framebuffer_texture2d();
    auto camera = reinterpret_cast<uintptr_t>(video->get_camera_control_object());
    if (!fb || !camera) return false;
    const int layer = video->object->layer;

    if (mode == 0) {
        SceneLight lights[4]{};
        GpuRenderer::PublishedSceneLight meta{};
        unsigned light_count = 0;
        if (sc_light_on.value) {
            light_count = build_lights(g_scene_light_items, layer, lights, meta);
        }
        std::shared_ptr<SceneMaterial> mat;
        if (sc_mat_on.value) {
            mat = build_material(g_scene_mat_items);
        }
        SceneOptions opt{};
        const SceneOptions* resolve_ptr = nullptr;
        if (sc_resolve_on.value) {
            opt.environment = clamp_f(safe_finite_f(environment.value, 0.5f), 0.f, 8.f);
            opt.shadows     = shadows.value;
            opt.reflection  = clamp_f(safe_finite_f(reflection.value, 0.85f), 0.f, 1.f);
            opt.bounce      = clamp_f(safe_finite_f(gi.value, 1.f), 0.f, 4.f);
            opt.distance    = clamp_f(safe_finite_f(ray_dist.value, 4096.f), 1.f, 65536.f) / 256.f;
            opt.samples     = static_cast<unsigned>(clamp_i(static_cast<int>(std::lround(safe_finite(quality.value, 4.0))), 1, 16));
            resolve_ptr     = &opt;
        }
        g_gpu_renderer->apply_scene_node(
            fb, camera, layer,
            light_count ? lights : nullptr, light_count, light_count ? &meta : nullptr,
            std::move(mat), resolve_ptr);
        return false;
    }

    if (mode == 2) {
        g_gpu_renderer->add_material(fb, camera, layer, build_material(g_legacy_mat));
        return false;
    }

    SceneLight lights[4]{};
    GpuRenderer::PublishedSceneLight meta{};
    const unsigned count = build_lights(g_legacy_light, layer, lights, meta);
    g_gpu_renderer->add_lights(fb, camera, layer, lights, count, &meta);
    return false;
    S3D_FILTER_CATCH(false)
}

bool material_proc(FILTER_PROC_VIDEO* v) { return control(v, 2); }
bool light_proc(FILTER_PROC_VIDEO* v)    { return control(v, 1); }
bool scene_proc(FILTER_PROC_VIDEO* v)    { return control(v, 0); }
constexpr int flags = FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_INPUT;

} // namespace

FILTER_PLUGIN_TABLE g_scene_material = {
    flags, L"Mesh3D Scene Material", L"GfxCore",
    L"Legacy material node (merged into Mesh3D Scene).",
    material_items, &material_proc, nullptr, nullptr, nullptr
};
FILTER_PLUGIN_TABLE g_scene_light = {
    flags, L"Mesh3D Scene Light", L"GfxCore",
    L"Legacy light node (merged into Mesh3D Scene).",
    light_items, &light_proc, nullptr, nullptr, nullptr
};
FILTER_PLUGIN_TABLE g_scene_output = {
    flags, L"Mesh3D Scene", L"GfxCore",
    L"Unified Mesh3D Scene: raytraced shadows/reflections/GI, interactive 3D light, and material override.",
    scene_items, &scene_proc, nullptr, nullptr, nullptr
};
} // namespace mesh3d
