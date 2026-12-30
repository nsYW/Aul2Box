#include "gpu_renderer.hpp"

namespace mesh3d {
using namespace DirectX;
namespace {
FILTER_ITEM_SELECT::ITEM types[]={{L"Directional",1},{L"Point",2},{L"Spot",3},{L"Rectangle",4},{nullptr,0}};
FILTER_ITEM_SELECT kind={L"Light Type",1,types};
FILTER_ITEM_COLOR tint={L"Light Color",0xfff4e4};
FILTER_ITEM_TRACK power={L"Light Power",5,0,300,.05};
FILTER_ITEM_TRACK x={L"Light X",512,-32768,32768,.1},y={L"Light Y",-512,-32768,32768,.1},z={L"Light Z",-512,-32768,32768,.1};
FILTER_ITEM_TRACK tx={L"Aim X",0,-32768,32768,.1},ty={L"Aim Y",0,-32768,32768,.1},tz={L"Aim Z",0,-32768,32768,.1};
FILTER_ITEM_TRACK reach={L"Light Range",3072,1,65536,1}, cone={L"Half Cone",35,.5,89,.1}, feather={L"Cone Feather",10,0,89,.1};
FILTER_ITEM_TRACK width={L"Emitter Width",256,1,8192,1},height={L"Emitter Height",128,1,8192,1};
FILTER_ITEM_CHECK occlude={L"Light Shadows",true};
struct LightGizmoData {
    float pos[3] = { 512.f, -512.f, -512.f };
    float aim[3] = { 0.f, 0.f, 0.f };
    int   version = 1;
};
FILTER_ITEM_DATA<LightGizmoData> light_gizmo = { L"Mesh3DLightGizmo" };
using Hide=FILTER_ITEM_HIDE_RULE;
using Op=Hide::OPERATOR;
Hide hideRange{reach.name,kind.name,Op::EQUAL,1};
Hide hideAimX{tx.name,kind.name,Op::EQUAL,2},hideAimY{ty.name,kind.name,Op::EQUAL,2},hideAimZ{tz.name,kind.name,Op::EQUAL,2};
Hide hideCone{cone.name,kind.name,Op::NOT_EQUAL,3},hideFeather{feather.name,kind.name,Op::NOT_EQUAL,3};
Hide hideWidth{width.name,kind.name,Op::NOT_EQUAL,4},hideHeight{height.name,kind.name,Op::NOT_EQUAL,4};
void* light_items[]={&kind,&tint,&power,&x,&y,&z,&tx,&ty,&tz,&reach,&cone,&feather,&width,&height,&occlude,&light_gizmo,
    &hideRange,&hideAimX,&hideAimY,&hideAimZ,&hideCone,&hideFeather,&hideWidth,&hideHeight,nullptr};

void on_light_gizmo_drag(ANCHOR_SECTION* anchor) {
    if (!anchor || !anchor->set_filter_item_track_value) return;
    if (anchor->index == 0) {
        const float lx = clamp_f(anchor->x, -32768.f, 32768.f);
        const float ly = clamp_f(anchor->y, -32768.f, 32768.f);
        const float lz = clamp_f(anchor->z, -32768.f, 32768.f);
        if (light_gizmo.value) {
            light_gizmo.value->pos[0] = lx;
            light_gizmo.value->pos[1] = ly;
            light_gizmo.value->pos[2] = lz;
        }
        anchor->set_filter_item_track_value(&x, 0, lx);
        anchor->set_filter_item_track_value(&y, 0, ly);
        anchor->set_filter_item_track_value(&z, 0, lz);
    } else if (anchor->index == 1) {
        const float ax = clamp_f(anchor->x, -32768.f, 32768.f);
        const float ay = clamp_f(anchor->y, -32768.f, 32768.f);
        const float az = clamp_f(anchor->z, -32768.f, 32768.f);
        if (light_gizmo.value) {
            light_gizmo.value->aim[0] = ax;
            light_gizmo.value->aim[1] = ay;
            light_gizmo.value->aim[2] = az;
        }
        anchor->set_filter_item_track_value(&tx, 0, ax);
        anchor->set_filter_item_track_value(&ty, 0, ay);
        anchor->set_filter_item_track_value(&tz, 0, az);
    }
}

void publish_light_gizmo(FILTER_PROC_VIDEO* video, int type) noexcept {
    const DWORD ver = g_host_version.load(std::memory_order_relaxed);
    if (ver < kVerAnchorHandle || !video || !video->anchor || !video->anchor->set_anchor_move_point) {
        return;
    }
    const float lx = float(x.value), ly = float(y.value), lz = float(z.value);
    const float ax = float(tx.value), ay = float(ty.value), az = float(tz.value);
    if (light_gizmo.value) {
        light_gizmo.value->pos[0] = lx; light_gizmo.value->pos[1] = ly; light_gizmo.value->pos[2] = lz;
        light_gizmo.value->aim[0] = ax; light_gizmo.value->aim[1] = ay; light_gizmo.value->aim[2] = az;
    }
    const PIXEL_RGBA col{ tint.value.r, tint.value.g, tint.value.b, 255 };
    video->anchor->set_anchor_move_point(0, lx, ly, lz, 0, &on_light_gizmo_drag);
    if (type != 2) {
        video->anchor->set_anchor_move_point(1, ax, ay, az, ANCHOR_HANDLE::FLAG_SMALL_POINT, &on_light_gizmo_drag);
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
                    const float rad = guide_len * std::tan(XMConvertToRadians(clamp_f(float(cone.value), 1.f, 80.f)));
                    const PIXEL_RGBA cone_col{ tint.value.r, tint.value.g, tint.value.b, 160 };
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
FILTER_ITEM_TRACK environment={L"Scene Environment",.5,0,8,.01};
FILTER_ITEM_CHECK shadows={L"Scene Shadows",true};
FILTER_ITEM_TRACK reflection={L"Dynamic Reflections",.85,0,1,.01},gi={L"Diffuse GI",1,0,4,.01};
FILTER_ITEM_TRACK ray_dist={L"Trace Distance (px)",4096,1,65536,1},quality={L"Rays Per Pixel",4,1,16,1};
void* scene_items[]={&environment,&shadows,&reflection,&gi,&ray_dist,&quality,nullptr};

FILTER_ITEM_TRACK layer_id={L"Target Layer",0,0,9999,1};
FILTER_ITEM_TRACK part_id={L"Material Index",0,0,65535,1};
FILTER_ITEM_COLOR base={L"Surface Color",0xe0e0e0},glow={L"Emission Color",0xffa040};
FILTER_ITEM_TRACK metal={L"Surface Metal",.1,0,1,.01},rough={L"Surface Roughness",.3,.045,1,.005};
FILTER_ITEM_TRACK coat={L"Surface Coat",0,0,1,.01},emission={L"Emission Power",0,0,64,.01};
FILTER_ITEM_TRACK transmission={L"Transmission",0,0,1,.01},ior={L"Glass IOR",1.5,1,2.5,.01};
constexpr auto images=L"Images (*.png;*.jpg;*.bmp;*.tif)\0*.png;*.jpg;*.jpeg;*.bmp;*.tif;*.tiff\0All Files\0*.*\0";
FILTER_ITEM_FILE color_map={L"Base Color Map",L"",images},normal_map={L"Normal Map",L"",images},orm={L"ORM Map",L"",images};
void* material_items[]={&layer_id,&part_id,&base,&metal,&rough,&coat,&glow,&emission,&transmission,&ior,
                        &color_map,&normal_map,&orm,nullptr};

bool control(FILTER_PROC_VIDEO* video, int mode) {
    S3D_FILTER_TRY
    if (mode==1 && video) {
        publish_light_gizmo(video, clamp_i(kind.value, 1, 4));
    }
    if (!video || !video->scene || !video->object || !video->get_framebuffer_texture2d ||
        !video->get_camera_control_object || !g_gpu_renderer) return false;
    aul2box_bus::RenderScope scope(video,g_host_version.load());
    auto* fb=video->get_framebuffer_texture2d();
    auto camera=reinterpret_cast<uintptr_t>(video->get_camera_control_object());
    if (!fb || !camera) return false;
    const int layer=video->object->layer;
    if (mode==0) {
        SceneOptions opt;
        opt.environment=float(environment.value);
        opt.shadows=shadows.value;
        opt.reflection=float(reflection.value);
        opt.bounce=float(gi.value);
        opt.distance=float(ray_dist.value/256);
        opt.samples=unsigned(quality.value);
        g_gpu_renderer->finish_scene(fb,camera,layer,opt);
        return false;
    }
    if (mode==2) {
        auto mat=std::make_shared<SceneMaterial>();
        mat->layer=int(layer_id.value);
        mat->part=int(part_id.value);
        mat->metal=float(metal.value);
        mat->rough=float(rough.value);
        mat->coat=float(coat.value);
        mat->transmission=float(transmission.value);
        mat->ior=float(ior.value);
        const auto color=[](float* out,const FILTER_ITEM_COLOR& field,float intensity) {
            XMFLOAT3 value;
            const auto c=field.value;
            XMStoreFloat3(&value,XMColorSRGBToRGB(XMVectorSet(c.r,c.g,c.b,255)/255)*intensity);
            out[0]=value.x; out[1]=value.y; out[2]=value.z;
        };
        color(mat->albedo,base,1);
        color(mat->emission,glow,float(emission.value));
        if (color_map.value) mat->paths[0]=color_map.value;
        if (normal_map.value) mat->paths[1]=normal_map.value;
        if (orm.value) mat->paths[2]=orm.value;
        g_gpu_renderer->add_material(fb,camera,layer,std::move(mat));
        return false;
    }
    const int type=clamp_i(kind.value,1,4);
    const auto pos=XMVectorSet(float(x.value),-float(y.value),-float(z.value),0)/256;
    const auto aim=XMVectorSet(float(tx.value),-float(ty.value),-float(tz.value),0)/256;
    const auto dir=XMVector3Equal(pos,aim) ? XMVectorSet(0,-1,0,0) : XMVector3Normalize(aim-pos);
    const auto up=std::abs(XMVectorGetY(dir))>.99f ? XMVectorSet(0,0,1,0) : XMVectorSet(0,1,0,0);
    const auto right=XMVector3Normalize(XMVector3Cross(dir,up));
    constexpr float half_node=1.f/(512.f*1.7320508075688772f);
    const auto u=right*(float(width.value)*half_node);
    const auto v=XMVector3Cross(right,dir)*(float(height.value)*half_node);
    const auto rgb=XMColorSRGBToRGB(XMVectorSet(tint.value.r,tint.value.g,tint.value.b,255)/255);
    SceneLight lights[4]{};
    const unsigned count=type==4 ? 4u : 1u;
    const auto store=[](float* a,FXMVECTOR vec,float w) {
        XMFLOAT3 t; XMStoreFloat3(&t,vec);
        a[0]=t.x; a[1]=t.y; a[2]=t.z; a[3]=w;
    };
    for (unsigned i=0;i<count;++i) {
        auto point=pos;
        if (type==4) point+=((i&1)?u:-u)+((i&2)?v:-v);
        store(lights[i].pos_or_dir_type,type==1 ? -dir : point,float(type));
        store(lights[i].color_range,rgb*float(power.value/count),float(reach.value/256));
        store(lights[i].spot_dir_inner,dir,cosf(XMConvertToRadians(float((std::max)(0.,cone.value-feather.value)))));
        lights[i].spot_outer_flags[0]=cosf(XMConvertToRadians(float(cone.value)));
        lights[i].spot_outer_flags[1]=occlude.value ? 1.f : 0.f;
    }
    GpuRenderer::PublishedSceneLight meta{};
    meta.layer   = layer;
    meta.kind    = type;
    meta.pos[0]  = float(x.value);  meta.pos[1]  = float(y.value);  meta.pos[2]  = float(z.value);
    meta.aim[0]  = float(tx.value); meta.aim[1]  = float(ty.value); meta.aim[2]  = float(tz.value);
    meta.rgb[0]  = float(tint.value.r) / 255.f;
    meta.rgb[1]  = float(tint.value.g) / 255.f;
    meta.rgb[2]  = float(tint.value.b) / 255.f;
    meta.power   = float(power.value);
    meta.reach   = float(reach.value);
    meta.outer   = float(cone.value);
    meta.feather = float(feather.value);
    meta.area    = (type == 4) ? float(width.value * height.value) : 0.f;
    g_gpu_renderer->add_lights(fb,camera,layer,lights,count,&meta);
    return false;
    S3D_FILTER_CATCH(false)
}
bool material_proc(FILTER_PROC_VIDEO* v) { return control(v,2); }
bool light_proc(FILTER_PROC_VIDEO* v) { return control(v,1); }
bool scene_proc(FILTER_PROC_VIDEO* v) { return control(v,0); }
constexpr int flags=FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_INPUT;
}
FILTER_PLUGIN_TABLE g_scene_material={flags,L"Mesh3D Scene Material",L"GfxCore",
    L"Override a model layer or material index before Mesh3D Scene.",material_items,&material_proc,nullptr,nullptr,nullptr};
FILTER_PLUGIN_TABLE g_scene_light={flags,L"Mesh3D Scene Light",L"GfxCore",
    L"Place after the models, before Mesh3D Scene. Positions use AviUtl2 pixels.",light_items,&light_proc,nullptr,nullptr,nullptr};
FILTER_PLUGIN_TABLE g_scene_output={flags,L"Mesh3D Scene",L"GfxCore",
    L"Resolve the preceding Mesh3D models and lights in one camera group.",scene_items,&scene_proc,nullptr,nullptr,nullptr};
} // namespace mesh3d
