#include "common_mesh3d.hpp"
#include "../../PublicSDK/rgb_item.hpp"
#include "../../PublicSDK/aul2box_bus.hpp"
#include "../../PublicSDK/automatic_output.hpp"
#include "../../PublicSDK/host_camera.hpp"
#include "scene_types.hpp"
#include "media_depth.hpp"
#include "gpu_renderer.hpp"
#include "camera_view.hpp"

// Native AviUtl2 .auf2 Filters hosted inside Mesh3D.aux2:
//  1. "Mesh3D PBR Model" (User-facing Media Object: FLAG_VIDEO | FLAG_INPUT | FLAG_USERDATA)
//     - Hardware D3D11 4xMSAA Linear FP16 PBR + GPU HDRI/Nishita IBL + PCSS + Shadow Catcher + XeGTAO
//     - 512-Bone DQ Skinning + .vmd Motion + glTF/PMX Morph Targets + Live AviUtl2 Camera Sync + 3D Gizmos
//  2. "Mesh3D::Dispatch" (Hidden Zero-Copy Script Bridge: FLAG_VIDEO | FILTER | HIDEMENU gated >= 2011000)

namespace mesh3d {
bool can_submit_geometry(FILTER_PROC_VIDEO*, int64_t script_owner = 0);

using namespace DirectX;

namespace {

constexpr DWORD kVerGroupMatrix = 2011000;
constexpr float kDegToRad       = 3.14159265358979323846f / 180.0f;
constexpr float kRadToDeg       = 180.0f / 3.14159265358979323846f;

struct Mesh3DInstanceData {
    int64_t effect_id    = 0;
    int     frames_drawn = 0;
};

struct GizmoAnchorData {
    float model_px[3] = { 0.0f, 0.0f, 0.0f };
    float light_px[3] = { 120.0f, -145.0f, -110.0f };
    int   version     = 2;
};

bool has_active_camera_effect(FILTER_PROC_VIDEO* video) noexcept;

bool read_host_camera(FILTER_PROC_VIDEO* video, DWORD ver, RenderRequest& req) noexcept {
    CAMERA_PARAM p{};
    if (!aul2box::host_camera::read(video,ver,p)) return false;
    req.set_host_view(p.pos.x,p.pos.y,p.pos.z,p.target.x,p.target.y,p.target.z);
    req.cam_roll_deg=camera::host_roll(req.camera_pixels,p.angle,p.up.x,p.up.y,p.up.z);
    req.focal_px=p.distance;
    if (video->scene && video->scene->height>0)
        req.cam_fov_deg=2.f*std::atan(.5f*video->scene->height/p.distance)*kRadToDeg;
    return true;
}

void apply_aviutl2_camera_and_group_sync(FILTER_PROC_VIDEO* video, RenderRequest& req,
        OBJECT_HANDLE control=nullptr,CAMERA_MODE verified_mode=CAMERA_MODE::OFF,
        bool allow_script_fallback=false) noexcept {
    if (!video) return;
    const DWORD ver = g_host_version.load(std::memory_order_relaxed);
    const float inv_scale = 1.0f / clamp_f(req.au2_cam_scale, 16.0f, 4096.0f);

    if (ver >= kVerGroupMatrix && video->get_group_matrix) {
        XMMATRIX au2_grp = XMMatrixIdentity();
        if (video->get_group_matrix(&au2_grp)) {
            XMMATRIX S = XMMatrixScaling(1.0f, -1.0f, -1.0f);
            XMMATRIX converted = S * au2_grp * S;
            XMFLOAT4X4 m{};
            XMStoreFloat4x4(&m, converted);
            m._41 *= inv_scale;
            m._42 *= inv_scale;
            m._43 *= inv_scale;
            req.group_matrix     = m;
            req.has_group_matrix = true;
        }
    }

    if (!req.sync_au2_camera || req.script_camera) return;
    if (ver < kVerCameraSync || !video->get_camera_mode) return;

    CAMERA_MODE cm = control ? verified_mode : video->get_camera_mode();
    if (cm == CAMERA_MODE::OFF) return;
    // The free editor viewport has a separate projection and picking path.
    if (cm == CAMERA_MODE::ON && read_host_camera(video,ver,req)) return;
    if (cm == CAMERA_MODE::ON && allow_script_fallback && video->exec_effect &&
        has_active_camera_effect(video)) {
        struct ViewScope {
            RenderRequest* saved=camera_query;
            ~ViewScope() { camera_query=saved; }
        } scope;
        camera_query=&req;
        video->exec_effect(L"Mesh3DView@Aul2Box_Shader",nullptr,0,nullptr);
        if (req.script_camera) return;
    }
    if (!video->get_camera_control_object || !video->edit) return;

    OBJECT_HANDLE cam_obj = control ? control : video->get_camera_control_object();
    if (!cam_obj || !video->edit->get_object_track_value) return;

    double scene_frame = 0.0;
    if (video->object) {
        scene_frame = static_cast<double>(video->object->frame_s + video->object->frame);
    }

    // A group can submit dozens of different images through the same
    // camera, with identical scene time. Reuse only its numeric tracks
    // within the host-validated run. Always recompute each group matrix.
    struct CameraTracks {
        Aul2RenderStamp stamp{};
        uintptr_t identity=0;
        double frame=0;
        CAMERA_MODE mode{};
        int layer=-1;
        float pixels[6]{};
        float roll=0, fov=0, focal=0;
        int height=0;
    };
    static thread_local CameraTracks memo;
    const auto& stamp=aul2box_bus::current_render;
    const auto camera_id=reinterpret_cast<uintptr_t>(cam_obj);
    const bool media=req.media_plane && stamp.valid && video->object && video->scene;
    if (media && req.media_prior>=0 && memo.layer==req.media_prior && memo.stamp.valid &&
        memo.identity==camera_id && memo.frame==scene_frame && memo.mode==cm &&
        memo.height==video->scene->height && aul2box_bus::same_render(stamp,&memo.stamp)) {
        const auto* a=memo.pixels;
        req.set_host_view(a[0],-a[1],-a[2],a[3],-a[4],-a[5]);
        req.cam_roll_deg=memo.roll;
        req.cam_fov_deg=memo.fov;
        req.focal_px=memo.focal;
        memo.layer=video->object->layer;
        return;
    }
    memo.layer=-1;
    auto read_cam_track = [&](LPCWSTR item, double fallback) -> double {
        double v = fallback;
        if (video->edit->get_object_track_value(cam_obj, L"カメラ制御", item, scene_frame, &v) && std::isfinite(v)) {
            return v;
        }
        return fallback;
    };

    double cx   = read_cam_track(L"X",     0.0);
    double cy   = read_cam_track(L"Y",     0.0);
    double cz   = read_cam_track(L"Z",    -1024.0);
    double tx   = read_cam_track(L"目標X", 0.0);
    double ty   = read_cam_track(L"目標Y", 0.0);
    double tz   = read_cam_track(L"目標Z", 0.0);
    double roll = read_cam_track(L"傾き",  0.0);
    double fov  = read_cam_track(L"視野角", static_cast<double>(req.cam_fov_deg));

    req.set_host_view(float(cx),float(cy),float(cz),float(tx),float(ty),float(tz));
    req.cam_roll_deg  = static_cast<float>(roll);
    if (fov >= 10.0 && fov <= 130.0) {
        req.cam_fov_deg = static_cast<float>(fov);
    }
    if (video->scene && video->scene->height>0) {
        req.focal_px = (fov>=1.0 && fov<179.0)
            ? float(0.5*video->scene->height / std::tan(fov*0.008726646259971648)) : 1024.f;
    }
    req.use_explicit_cam = true;
    if (media) {
        memo.stamp=stamp;
        memo.stamp.effect_id=memo.stamp.object_id=0;
        memo.identity=camera_id;
        memo.frame=scene_frame;
        memo.mode=cm;
        memo.height=video->scene->height;
        memo.layer=video->object->layer;
        std::memcpy(memo.pixels,req.camera_pixels,sizeof(memo.pixels));
        memo.roll=req.cam_roll_deg;
        memo.fov=req.cam_fov_deg;
        memo.focal=req.focal_px;
    }
}

FILTER_ITEM_SELECT::ITEM g_model_src_opts[] = {
    { L"PBR Sphere",                          0 },
    { L"Rounded Cube",                        1 },
    { L"PBR Torus (DQ Skinned)",              2 },
    { L"Platonic Icosahedron",                3 },
    { L"3D Beveled Grid",                     4 },
    { L"External File (.glb/.gltf/.obj/.pmx)",5 },
    { nullptr,                                0 }
};

FILTER_ITEM_SELECT::ITEM g_ground_opts[] = {
    { L"Off",                     0 },
    { L"Solid PBR Floor",         1 },
    { L"Shadow Catcher (Alpha)",  2 },
    { nullptr,                    0 }
};

FILTER_ITEM_SELECT::ITEM g_shading_opts[] = {
    { L"Hardware 4xMSAA PBR",  0 },
    { L"HDR Wireframe",        1 },
    { L"World Normals Debug",  2 },
    { L"Linear Depth Debug",   3 },
    { L"UV Checker Debug",     4 },
    { L"Shadow Map Mask",      5 },
    { L"Iridescent Studio",    6 },
    { nullptr,                 0 }
};

FILTER_ITEM_SELECT::ITEM g_tonemap_opts[] = {
    { L"Linear HDR (Off)",    0 },
    { L"Troy Sobotka AgX",    1 },
    { L"AgX Punchy",          2 },
    { L"Khronos PBR Neutral", 3 },
    { L"ACES Filmic",         4 },
    { nullptr,                0 }
};

FILTER_ITEM_GROUP  g_grp_model    = { L"Model & Canvas", true };
FILTER_ITEM_TRACK  g_m3d_w        = { L"Width",           1280.0, 64.0,  4096.0, 1.0 };
FILTER_ITEM_TRACK  g_m3d_h        = { L"Height",          720.0,  64.0,  4096.0, 1.0 };
FILTER_ITEM_SELECT g_m3d_src      = { L"Model Source",    0,      g_model_src_opts };
FILTER_ITEM_FILE   g_m3d_file     = { L"Model File",      L"",    L"3D Models (*.glb;*.gltf;*.obj;*.pmd;*.pmx)\0*.glb;*.gltf;*.obj;*.pmd;*.pmx\0All Files (*.*)\0*.*\0" };
FILTER_ITEM_FILE   g_m3d_vmd      = { L"Motion File (.vmd)", L"", L"MMD Motion (*.vmd)\0*.vmd\0All Files (*.*)\0*.*\0" };
FILTER_ITEM_FILE   g_m3d_hdri     = { L"HDRI Map (.hdr/.exr)", L"", L"HDRI Environment (*.hdr;*.exr;*.pic)\0*.hdr;*.exr;*.pic\0All Files (*.*)\0*.*\0" };
FILTER_ITEM_CHECK  g_m3d_norm     = { L"Auto Normalize",  true };
FILTER_ITEM_SELECT g_m3d_ground   = { L"Ground Mode",     1,      g_ground_opts };
FILTER_ITEM_SELECT g_m3d_shading  = { L"Shading Mode",    0,      g_shading_opts };

FILTER_ITEM_GROUP  g_grp_xform    = { L"Transform & Animation", true };
FILTER_ITEM_TRACK  g_m3d_tx       = { L"Model X",         0.0,   -20.0,  20.0,   0.01 };
FILTER_ITEM_TRACK  g_m3d_ty       = { L"Model Y",         0.0,   -20.0,  20.0,   0.01 };
FILTER_ITEM_TRACK  g_m3d_tz       = { L"Model Z",         0.0,   -20.0,  20.0,   0.01 };
FILTER_ITEM_TRACK  g_m3d_rx       = { L"Rot X",           0.0,   -360.0, 360.0,  0.5  };
FILTER_ITEM_TRACK  g_m3d_ry       = { L"Rot Y",           0.0,   -360.0, 360.0,  0.5  };
FILTER_ITEM_TRACK  g_m3d_rz       = { L"Rot Z",           0.0,   -360.0, 360.0,  0.5  };
FILTER_ITEM_TRACK  g_m3d_scale    = { L"Scale",           1.0,    0.05,  20.0,   0.01 };
FILTER_ITEM_TRACK  g_m3d_anim_t   = { L"Anim Time (s)",   0.0,    0.0,   3600.0, 0.01 };
FILTER_ITEM_CHECK  g_m3d_sync_t   = { L"Sync Object Time",true };
FILTER_ITEM_TRACK  g_m3d_dq_twist = { L"DQ Skin Twist",   0.0,   -180.0, 180.0,  1.0  };
FILTER_ITEM_TRACK  g_m3d_morph_w  = { L"Morph Weight",    0.0,    0.0,   1.0,    0.01 };

FILTER_ITEM_GROUP  g_grp_cam      = { L"Camera & AviUtl2 Sync", true };
FILTER_ITEM_CHECK  g_m3d_mesh = { L"Draw Mesh in AviUtl2", true };
FILTER_ITEM_CHECK  g_m3d_sync_cam = { L"Sync AviUtl2 Camera", true };
FILTER_ITEM_TRACK  g_m3d_edit_roll = { L"Free View Roll (deg)", 0.0, -3600.0, 3600.0, 0.01 };
FILTER_ITEM_TRACK  g_m3d_cam_sc   = { L"Camera Scale (px/u)", 256.0, 16.0, 2048.0, 1.0 };
FILTER_ITEM_TRACK  g_m3d_yaw      = { L"Orbit Yaw",       25.0,  -360.0, 360.0,  0.5  };
FILTER_ITEM_TRACK  g_m3d_pitch    = { L"Orbit Pitch",     18.0,  -85.0,  85.0,   0.5  };
FILTER_ITEM_TRACK  g_m3d_dist     = { L"Camera Dist",     4.2,    0.5,   50.0,   0.05 };
FILTER_ITEM_TRACK  g_m3d_fov      = { L"FOV (deg)",       45.0,   10.0,  120.0,  0.5  };

FILTER_ITEM_GROUP  g_grp_mat      = { L"PBR Material", true };
aul2box::RgbItem  g_m3d_albedo   = { L"Base Albedo",     0xD8E0F0 };
FILTER_ITEM_CHECK  g_m3d_ovr_mat  = { L"Override Material", false };
FILTER_ITEM_TRACK  g_m3d_metal    = { L"Metallic",        0.85,   0.0,   1.0,    0.01 };
FILTER_ITEM_TRACK  g_m3d_rough    = { L"Roughness",       0.22,   0.045, 1.0,    0.005 };
FILTER_ITEM_TRACK  g_m3d_aniso    = { L"Anisotropy",      0.25,  -0.95,  0.95,   0.01 };
FILTER_ITEM_TRACK  g_m3d_coat     = { L"Clearcoat",       0.30,   0.0,   1.0,    0.01 };
FILTER_ITEM_TRACK  g_m3d_coat_r   = { L"Clearcoat Rough", 0.12,   0.045, 1.0,    0.01 };
FILTER_ITEM_TRACK  g_m3d_irid     = { L"Iridescence",     0.45,   0.0,   1.0,    0.01 };
FILTER_ITEM_TRACK  g_m3d_film_nm  = { L"Film Thickness",  480.0,  100.0, 1200.0, 1.0  };
FILTER_ITEM_TRACK  g_m3d_nrm_str  = { L"Normal Strength", 1.0,    0.0,   3.0,    0.02 };
FILTER_ITEM_TRACK  g_m3d_emiss    = { L"Emissive Boost",  1.0,    0.0,   16.0,   0.05 };

FILTER_ITEM_GROUP  g_grp_light    = { L"Lighting, IBL, PCSS & XeGTAO", true };
FILTER_ITEM_TRACK  g_m3d_k_azim   = { L"Key Azimuth",     42.0,  -180.0, 180.0,  0.5  };
FILTER_ITEM_TRACK  g_m3d_k_elev   = { L"Key Elevation",   42.0,  -45.0,  89.0,   0.5  };
FILTER_ITEM_TRACK  g_m3d_k_int    = { L"Key Intensity",   3.8,    0.0,   20.0,   0.05 };
aul2box::RgbItem  g_m3d_k_col    = { L"Key Color",       0xFFF4E4 };
FILTER_ITEM_TRACK  g_m3d_r_int    = { L"Rim Intensity",   1.6,    0.0,   20.0,   0.05 };
aul2box::RgbItem  g_m3d_r_col    = { L"Rim Color",       0x44AAFF };
FILTER_ITEM_TRACK  g_m3d_ibl_int  = { L"IBL Intensity",   0.85,   0.0,   8.0,    0.02 };
FILTER_ITEM_TRACK  g_m3d_ibl_rot  = { L"IBL Rotation",    0.0,   -180.0, 180.0,  1.0  };
FILTER_ITEM_CHECK  g_m3d_shadow   = { L"PCSS Soft Shadows",true };
FILTER_ITEM_TRACK  g_m3d_sh_soft  = { L"Shadow Softness", 0.015,  0.002, 0.06,   0.001 };
FILTER_ITEM_TRACK  g_m3d_sh_bias  = { L"Shadow Bias",     0.0015, 0.0001,0.02,   0.0001 };
FILTER_ITEM_TRACK  g_m3d_ao_str   = { L"XeGTAO Strength", 0.65,   0.0,   2.0,    0.02 };
FILTER_ITEM_SELECT g_m3d_tonemap  = { L"Tonemap",         2,      g_tonemap_opts };
FILTER_ITEM_TRACK  g_m3d_ev       = { L"Exposure (EV)",   0.0,   -6.0,   6.0,    0.05 };
FILTER_ITEM_GROUP  g_grp_end      = { L"",                true };

FILTER_ITEM_DATA<GizmoAnchorData> g_m3d_gizmo_data = { L"Mesh3DGizmo" };

void* g_pbr_model_items[] = {
    &g_grp_model,
    &g_m3d_w, &g_m3d_h, &g_m3d_src, &g_m3d_file, &g_m3d_vmd, &g_m3d_hdri, &g_m3d_norm, &g_m3d_ground, &g_m3d_shading,
    &g_grp_xform,
    &g_m3d_tx, &g_m3d_ty, &g_m3d_tz, &g_m3d_rx, &g_m3d_ry, &g_m3d_rz, &g_m3d_scale,
    &g_m3d_anim_t, &g_m3d_sync_t, &g_m3d_dq_twist, &g_m3d_morph_w,
    &g_grp_cam,
    &g_m3d_sync_cam, &g_m3d_cam_sc, &g_m3d_yaw, &g_m3d_pitch, &g_m3d_dist, &g_m3d_fov,
    &g_grp_mat,
    &g_m3d_albedo, &g_m3d_ovr_mat, &g_m3d_metal, &g_m3d_rough, &g_m3d_aniso,
    &g_m3d_coat, &g_m3d_coat_r, &g_m3d_irid, &g_m3d_film_nm, &g_m3d_nrm_str, &g_m3d_emiss,
    &g_grp_light,
    &g_m3d_k_azim, &g_m3d_k_elev, &g_m3d_k_int, &g_m3d_k_col, &g_m3d_r_int, &g_m3d_r_col,
    &g_m3d_ibl_int, &g_m3d_ibl_rot, &g_m3d_shadow, &g_m3d_sh_soft, &g_m3d_sh_bias, &g_m3d_ao_str,
    &g_m3d_tonemap, &g_m3d_ev,
    &g_grp_end,
    &g_m3d_gizmo_data, &g_m3d_mesh, &g_m3d_edit_roll,
    nullptr
};

void* proc_create_pbr_model(int64_t effect_id) {
    try {
        auto* inst = new Mesh3DInstanceData();
        inst->effect_id = effect_id;
        return inst;
    } catch (...) {
        return nullptr;
    }
}

void proc_destroy_pbr_model(int64_t, void* userdata) {
    delete static_cast<Mesh3DInstanceData*>(userdata);
}

void on_pbr_gizmo_drag(ANCHOR_SECTION* anchor) {
    if (!anchor) return;
    const float cam_sc = clamp_f(safe_finite_f(g_m3d_cam_sc.value, 256.0f), 16.0f, 2048.0f);

    if (anchor->index == 0) {
        float nx = clamp_f( anchor->x / cam_sc, -20.0f, 20.0f);
        float ny = clamp_f(-anchor->y / cam_sc, -20.0f, 20.0f);
        float nz = clamp_f(-anchor->z / cam_sc, -20.0f, 20.0f);
        if (g_m3d_gizmo_data.value) {
            g_m3d_gizmo_data.value->model_px[0] = anchor->x;
            g_m3d_gizmo_data.value->model_px[1] = anchor->y;
            g_m3d_gizmo_data.value->model_px[2] = anchor->z;
        }
        if (anchor->set_filter_item_track_value) {
            anchor->set_filter_item_track_value(&g_m3d_tx, 0, nx);
            anchor->set_filter_item_track_value(&g_m3d_ty, 0, ny);
            anchor->set_filter_item_track_value(&g_m3d_tz, 0, nz);
        }
    } else if (anchor->index == 1) {
        float ox =  safe_finite_f(g_m3d_tx.value, 0.0f) * cam_sc;
        float oy = -safe_finite_f(g_m3d_ty.value, 0.0f) * cam_sc;
        float oz = -safe_finite_f(g_m3d_tz.value, 0.0f) * cam_sc;

        float dx =  (anchor->x - ox);
        float dy = -(anchor->y - oy);
        float dz = -(anchor->z - oz);
        float len = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (len > 1e-3f) {
            dx /= len; dy /= len; dz /= len;
            float elev = clamp_f(std::asin(clamp_f(dy, -1.0f, 1.0f)) * kRadToDeg, -45.0f, 89.0f);
            float azim = std::atan2(dz, dx) * kRadToDeg;
            if (g_m3d_gizmo_data.value) {
                g_m3d_gizmo_data.value->light_px[0] = anchor->x;
                g_m3d_gizmo_data.value->light_px[1] = anchor->y;
                g_m3d_gizmo_data.value->light_px[2] = anchor->z;
            }
            if (anchor->set_filter_item_track_value) {
                anchor->set_filter_item_track_value(&g_m3d_k_azim, 0, azim);
                anchor->set_filter_item_track_value(&g_m3d_k_elev, 0, elev);
            }
        }
    }
}

void publish_pbr_3d_gizmos(FILTER_PROC_VIDEO* video, const RenderRequest& req) noexcept {
    const DWORD ver = g_host_version.load(std::memory_order_relaxed);
    if (ver < kVerAnchorHandle || !video || !video->anchor || !video->anchor->set_anchor_move_point) {
        return;
    }

    const float cam_sc = clamp_f(req.au2_cam_scale, 16.0f, 2048.0f);
    const float ox =  req.tx * cam_sc;
    const float oy = -req.ty * cam_sc;
    const float oz = -req.tz * cam_sc;

    const float ka = req.key_azim_deg * kDegToRad;
    const float ke = req.key_elev_deg * kDegToRad;
    const float arm = 220.0f;
    const float lx = ox + std::cos(ke) * std::cos(ka) * arm;
    const float ly = oy - std::sin(ke) * arm;
    const float lz = oz - std::cos(ke) * std::sin(ka) * arm;

    if (g_m3d_gizmo_data.value) {
        g_m3d_gizmo_data.value->model_px[0] = ox;
        g_m3d_gizmo_data.value->model_px[1] = oy;
        g_m3d_gizmo_data.value->model_px[2] = oz;
        g_m3d_gizmo_data.value->light_px[0] = lx;
        g_m3d_gizmo_data.value->light_px[1] = ly;
        g_m3d_gizmo_data.value->light_px[2] = lz;
    }

    video->anchor->set_anchor_move_point(0, ox, oy, oz, 0, &on_pbr_gizmo_drag);
    video->anchor->set_anchor_move_point(1, lx, ly, lz, ANCHOR_HANDLE::FLAG_SMALL_POINT, &on_pbr_gizmo_drag);
    if (video->anchor->set_anchor_line_color) {
        video->anchor->set_anchor_line_color(ox, oy, oz, lx, ly, lz, 0, PIXEL_RGBA::FROM_CODE(0xFFD866));
    }
}

// All models in a scene use 256 host pixels per GPU world unit. In particular
// the projection's depth must not depend on an individual model's camera scale.
bool render_scene(FILTER_PROC_VIDEO* video, ID3D11Texture2D* object, RenderRequest req,
                  const Aul2ParticlePrepare* particles=nullptr, const OBJECT_IMAGE_PARAM* media=nullptr,
                  CAMERA_MODE mode=CAMERA_MODE::OFF, ID3D11Texture2D* target=nullptr, unsigned blend=0) {
    const bool edit=(media ? mode : video->get_camera_mode())==CAMERA_MODE::EDIT_VIEW;
    if (!video->get_framebuffer_texture2d || !video->scene || !video->object ||
        (!edit && !req.use_explicit_cam) || !video->get_camera_control_object) return false;
    auto* fb=media ? target : video->get_framebuffer_texture2d();
    if (!fb || fb==object) return false;
    if (particles || (media && !blend)) {
        Microsoft::WRL::ComPtr<ID3D11Device> a,b;
        fb->GetDevice(&a);
        object->GetDevice(&b);
        if (!a || a.Get()!=b.Get()) return false;
    }
    const auto camera=media ? reinterpret_cast<OBJECT_HANDLE>(req.scene_camera) : video->get_camera_control_object();
    if (!camera) return false;
    req.scene_camera=reinterpret_cast<uintptr_t>(camera);
    req.scene_layer=video->object->layer;
    const float unit=req.au2_cam_scale;
    const float scale=unit/256.f;
    auto world=XMMatrixIdentity();
    OBJECT_IMAGE_PARAM out{};
    if (media) { out=*media; req.media_plane=!req.script_batch; }
    if (media || (video->get_output_image_param &&
        video->get_output_image_param(nullptr,0,&out,sizeof(out)))) {
        constexpr float rad=0.01745329252f;
        world=XMMatrixScaling(out.sx,out.sy,out.sz);
        if (out.cx || out.cy || out.cz)
            world=XMMatrixTranslation(-out.cx/unit,out.cy/unit,out.cz/unit)*world;
        if (out.rz) world*=XMMatrixRotationZ(-out.rz*rad);
        if (out.ry) world*=XMMatrixRotationY(-out.ry*rad);
        if (out.rx) world*=XMMatrixRotationX(out.rx*rad);
        if (out.x || out.y || out.z)
            world*=XMMatrixTranslation(out.x/unit,-out.y/unit,-out.z/unit);
        req.opacity *= clamp_f(out.alpha,0,1);
    }
    const auto group=req.has_group_matrix ? XMLoadFloat4x4(&req.group_matrix) : XMMatrixIdentity();
    if (media && !req.media_billboard && !req.media_clip_pair)
        req.media_support_plane=media_support(out,req.script_batch,group,unit);
    if (req.has_group_matrix) world *= group;
    if (scale!=1.f) world*=XMMatrixScaling(scale,scale,scale);
    XMStoreFloat4x4(&req.group_matrix,world);
    req.has_group_matrix=true;
    for (int i=0; i<3; ++i) {
        // Never round-trip camera coordinates through the per-model scale.
        req.cam_pos[i]=req.camera_in_pixels ? req.camera_pixels[i]/256.f : req.cam_pos[i]*scale;
        req.cam_target[i]=req.camera_in_pixels ? req.camera_pixels[3+i]/256.f : req.cam_target[i]*scale;
    }
    if (edit && (!video->draw_poly || !g_gpu_renderer->editor_view(video,fb,req))) return false;
    if (media && req.media_billboard) {
        // Script2 aligns the source axes *before* applying the local pivot
        // and angles. Keep the position, including group translation.
        const auto eye=XMVectorSet(req.cam_pos[0],req.cam_pos[1],req.cam_pos[2],1);
        const auto aim=XMVectorSet(req.cam_target[0],req.cam_target[1],req.cam_target[2],1);
        const auto view=edit ? XMLoadFloat4x4(&req.editor.matrix) :
            camera::roll(camera::look_at(eye,aim),req.cam_roll_deg);
        if (!camera::billboard(world,view,group,req.media_billboard)) return false;
        XMStoreFloat4x4(&req.group_matrix,world);
    }
    // Point sampling needs the gather shader's viewport-based UV correction.
    if (media && blend && (!req.media_blend || (req.script_batch &&
        (req.script_batch->color || req.script_batch->sampler!=5)))) {
        // A disjoint projection only needs a single draw, even with
        // different Z values. No pixels are committed on rejection.
        const bool drawn=g_gpu_renderer->draw_layer(object,fb,*media,XMMatrixIdentity(),nullptr,blend,nullptr,true,false,&req);
        if (drawn || !req.media_blend) return drawn;
    }
    if (media) {
        // These inputs are already prepared. Submit directly, while still
        // sharing the exact scene and depth lists with meshes and particles.
        using State=GpuRenderer::PlaneInput;
        State state{object,media};
        state.camera_request=&req;
        const Aul2ParticleScene scene{sizeof(scene),&state,[](void* ptr,const Aul2ParticleView* view) {
            auto& s=*static_cast<State*>(ptr);
            return view && g_gpu_renderer->draw_layer(s.image,nullptr,*s.transform,XMMatrixIdentity(),view,
                         0,nullptr,false,false,s.camera_request);
        }};
        if (g_gpu_renderer->render(fb,req,nullptr,&scene)) return true;
        // Never replay a rejected sorted batch as unsorted source-over.
        return req.media_blend && !req.script_batch && g_gpu_renderer->draw_layer(
            object,fb,*media,XMMatrixIdentity(),nullptr,blend,nullptr,true,false,&req);
    }
    if (!particles) return g_gpu_renderer->render(fb,req);
    // Camera probing and host callbacks are done before either engine is
    // locked. From here on the lock order is always ParticleFX -> Mesh3D.
    auto submit=[&](const Aul2ParticleScene* stream) {
        return stream && stream->struct_size==sizeof(*stream) && stream->gather &&
               g_gpu_renderer->render(fb,req,nullptr,stream);
    };
    const Aul2ParticleStage stage{&submit,[](void* state,const Aul2ParticleScene* stream) {
        return (*static_cast<decltype(submit)*>(state))(stream);
    }};
    particles->execute(particles->state,&stage);
    return true;
}

bool has_active_camera_effect(FILTER_PROC_VIDEO* video) noexcept {
    if (!video || !video->get_camera_control_object) return false;
    OBJECT_HANDLE cam = video->get_camera_control_object();
    if (!cam) return false;
    if (!video->edit || !video->edit->get_effect_list) return true;
    EFFECT_HANDLE items[32]{};
    const int n = video->edit->get_effect_list(cam, items, 32);
    if (n <= 1) return false;
    const int lim = (n < 32) ? n : 32;
    for (int i = 1; i < lim; ++i) {
        if (!items[i]) continue;
        if (!video->edit->get_effect_enable || video->edit->get_effect_enable(items[i])) return true;
    }
    return false;
}

bool render_to_host(FILTER_PROC_VIDEO* video, ID3D11Texture2D* tex, const RenderRequest& req, bool& drawn,
                    int64_t script_owner = 0, const bool* prechecked_geometry = nullptr) {
    const bool direct = req.host_mesh && req.sync_au2_camera && req.shading_mode == 0 &&
        g_host_version.load(std::memory_order_relaxed) >= kVerCameraSync && video->draw_poly &&
        video->get_camera_mode && video->get_camera_mode() != CAMERA_MODE::OFF &&
        !(video->object && video->object->is_filter_object()) &&
        (prechecked_geometry ? *prechecked_geometry : can_submit_geometry(video, script_owner));
    if (direct && render_scene(video,tex,req)) {
        drawn=true;
        if (video->set_default_anchor) video->set_default_anchor(0,0);
        return true;
    }
    GpuRenderer::HostMesh mesh;
    if (!g_gpu_renderer->render(tex, req, direct ? &mesh : nullptr)) return false;
    // The renderer has restored D3D state and released its lock before host callbacks.
    if (!mesh.vertices.empty()) {
        mesh.sort_faces(req);
        auto* fb = video->get_camera_mode()==CAMERA_MODE::EDIT_VIEW && video->get_framebuffer_texture2d
            ? video->get_framebuffer_texture2d() : nullptr;
        float opacity=req.opacity;
        OBJECT_IMAGE_PARAM out{};
        if (fb && video->get_output_image_param &&
            video->get_output_image_param(nullptr,0,&out,sizeof(out))) opacity*=out.alpha;
        GpuRenderer::EditorSnapshots snapshots;
        const auto serial = fb && fb!=tex ? g_gpu_renderer->begin_editor_edges(fb,snapshots) : 0;
        drawn = video->draw_poly(VERTEX_TYPE::TRIANGLE_COLOR_NORM, mesh.vertices.data(),
                                 static_cast<int>(mesh.vertices.size()), nullptr);
        if (drawn && serial && video->get_framebuffer_texture2d()==fb)
            g_gpu_renderer->resolve_editor_edges(fb,serial,opacity,snapshots);
        if (drawn && video->set_default_anchor) video->set_default_anchor(0, 0);
    }
    return true;
}

bool proc_video_pbr_model(FILTER_PROC_VIDEO* video) {
    S3D_FILTER_TRY
    if (!g_cfg_enabled.load(std::memory_order_relaxed)) return false;
    if (!video || !video->get_image_texture2d || !g_gpu_renderer) return false;

    int w = clamp_i(static_cast<int>(std::llround(safe_finite(g_m3d_w.value, 1280.0))), 64, static_cast<int>(kMaxCanvasDim));
    int h = clamp_i(static_cast<int>(std::llround(safe_finite(g_m3d_h.value, 720.0))),  64, static_cast<int>(kMaxCanvasDim));

    if (video->set_image_data) {
        video->set_image_data(nullptr, w, h);
    }

    ID3D11Texture2D* tex = video->get_image_texture2d();
    if (!tex) return false;

    RenderRequest req{};
    req.width  = w;
    req.height = h;

    int src_idx = clamp_i(g_m3d_src.value, 0, 5);
    req.model_type = static_cast<ProceduralMeshType>(src_idx);
    if (g_m3d_file.value && g_m3d_file.value[0] != L'\0') {
        req.model_path = g_m3d_file.value;
    }
    if (g_m3d_vmd.value && g_m3d_vmd.value[0] != L'\0') {
        req.motion_path = g_m3d_vmd.value;
    }
    if (g_m3d_hdri.value && g_m3d_hdri.value[0] != L'\0') {
        req.hdri_path = g_m3d_hdri.value;
    }
    req.auto_normalize = g_m3d_norm.value;
    const int gmode    = clamp_i(g_m3d_ground.value, 0, 2);
    req.ground_plane   = (gmode == 1);
    req.shadow_catcher = (gmode == 2);
    req.shading_mode   = clamp_i(g_m3d_shading.value, 0, 6);

    req.tx    = safe_finite_f(g_m3d_tx.value, 0.0f);
    req.ty    = safe_finite_f(g_m3d_ty.value, 0.0f);
    req.tz    = safe_finite_f(g_m3d_tz.value, 0.0f);
    req.rx    = safe_finite_f(g_m3d_rx.value, 0.0f);
    req.ry    = safe_finite_f(g_m3d_ry.value, 0.0f);
    req.rz    = safe_finite_f(g_m3d_rz.value, 0.0f);
    req.scale = safe_finite_f(g_m3d_scale.value, 1.0f);

    double base_t = safe_finite(g_m3d_anim_t.value, 0.0);
    if (g_m3d_sync_t.value && video->object) {
        base_t += safe_finite(video->object->time, 0.0);
    }
    req.anim_time    = static_cast<float>(base_t);
    req.dq_twist     = safe_finite_f(g_m3d_dq_twist.value, 0.0f);
    req.morph_weight = clamp_f(safe_finite_f(g_m3d_morph_w.value, 0.0f), 0.0f, 1.0f);

    req.host_mesh = g_m3d_mesh.value;
    req.editor_roll_deg = safe_finite_f(g_m3d_edit_roll.value, 0.0f);
    req.sync_au2_camera = g_m3d_sync_cam.value;
    req.au2_cam_scale   = safe_finite_f(g_m3d_cam_sc.value, 256.0f);
    req.cam_yaw_deg     = safe_finite_f(g_m3d_yaw.value, 25.0f);
    req.cam_pitch_deg   = safe_finite_f(g_m3d_pitch.value, 18.0f);
    req.cam_dist        = safe_finite_f(g_m3d_dist.value, 4.2f);
    req.cam_fov_deg     = safe_finite_f(g_m3d_fov.value, 45.0f);

    req.override_material   = (req.model_type != ProceduralMeshType::External) || g_m3d_ovr_mat.value;
    req.albedo_rgb[0]       = static_cast<float>(g_m3d_albedo.value.r) / 255.0f;
    req.albedo_rgb[1]       = static_cast<float>(g_m3d_albedo.value.g) / 255.0f;
    req.albedo_rgb[2]       = static_cast<float>(g_m3d_albedo.value.b) / 255.0f;
    req.metallic            = safe_finite_f(g_m3d_metal.value, 0.85f);
    req.roughness           = safe_finite_f(g_m3d_rough.value, 0.22f);
    req.anisotropy          = safe_finite_f(g_m3d_aniso.value, 0.25f);
    req.clearcoat           = safe_finite_f(g_m3d_coat.value, 0.30f);
    req.clearcoat_roughness = safe_finite_f(g_m3d_coat_r.value, 0.12f);
    req.iridescence         = safe_finite_f(g_m3d_irid.value, 0.45f);
    req.film_thickness_nm   = safe_finite_f(g_m3d_film_nm.value, 480.0f);
    req.normal_strength     = safe_finite_f(g_m3d_nrm_str.value, 1.0f);
    req.emissive_boost      = safe_finite_f(g_m3d_emiss.value, 1.0f);

    req.key_azim_deg    = safe_finite_f(g_m3d_k_azim.value, 42.0f);
    req.key_elev_deg    = safe_finite_f(g_m3d_k_elev.value, 42.0f);
    req.key_intensity   = safe_finite_f(g_m3d_k_int.value, 3.8f);
    req.key_rgb[0]      = static_cast<float>(g_m3d_k_col.value.r) / 255.0f;
    req.key_rgb[1]      = static_cast<float>(g_m3d_k_col.value.g) / 255.0f;
    req.key_rgb[2]      = static_cast<float>(g_m3d_k_col.value.b) / 255.0f;
    req.rim_intensity   = safe_finite_f(g_m3d_r_int.value, 1.6f);
    req.rim_rgb[0]      = static_cast<float>(g_m3d_r_col.value.r) / 255.0f;
    req.rim_rgb[1]      = static_cast<float>(g_m3d_r_col.value.g) / 255.0f;
    req.rim_rgb[2]      = static_cast<float>(g_m3d_r_col.value.b) / 255.0f;
    req.ibl_intensity   = safe_finite_f(g_m3d_ibl_int.value, 0.85f);
    req.ibl_rot_deg     = safe_finite_f(g_m3d_ibl_rot.value, 0.0f);
    req.cast_shadows    = g_m3d_shadow.value;
    req.shadow_softness = safe_finite_f(g_m3d_sh_soft.value, 0.015f);
    req.shadow_bias     = safe_finite_f(g_m3d_sh_bias.value, 0.0015f);
    req.ao_strength     = safe_finite_f(g_m3d_ao_str.value, 0.65f);
    req.tonemap_mode    = clamp_i(g_m3d_tonemap.value, 0, 4);
    req.exposure_ev     = safe_finite_f(g_m3d_ev.value, 0.0f);
    req.frame_index     = (video->object) ? video->object->frame : 0;

    // Pre-check geometry submission BEFORE any video->exec_effect call: in AviUtl2 v2.1.24,
    // exec_effect can overwrite the thread-local EDIT_SECTION string buffer with a stack
    // address that becomes invalid on return, so calling edit->get_effect_item_value after
    // exec_effect would crash the host with 0xC0000409 (FAST_FAIL_INVALID_ARG).
    // Also skip exec_effect completely when the Camera Control has no extra camera effects.
    const bool can_direct = can_submit_geometry(video, 0);
    apply_aviutl2_camera_and_group_sync(video, req, nullptr, CAMERA_MODE::OFF, can_direct && req.host_mesh);

    aul2box_bus::RenderScope render_scope(video, g_host_version.load(std::memory_order_relaxed));
    bool drawn = false;
    bool ok = render_to_host(video, tex, req, drawn, 0, &can_direct);

    if (g_host_version.load(std::memory_order_relaxed) >= kVerUserDataSafe && video->userdata) {
        static_cast<Mesh3DInstanceData*>(video->userdata)->frames_drawn++;
    }
    publish_pbr_3d_gizmos(video, req);

    return ok && !drawn;
    S3D_FILTER_CATCH(false)
}

FILTER_ITEM_TRACK  g_disp_token     = { L"token",     0.0, 0.0, 2147483647.0, 1.0 };
FILTER_ITEM_STRING g_disp_token_str = { L"token_str", L"" };
void* g_disp_items[] = { &g_disp_token, &g_disp_token_str, nullptr };

int32_t parse_dispatch_token(int64_t& owner) noexcept {
    if (g_disp_token_str.value && g_disp_token_str.value[0] != L'\0') {
        // obj.effect runs a temporary dispatcher. Pass the persistent script ID
        // through to the same terminal-effect check used for layer output.
        uint32_t token = 0;
        if (aul2box::read_final_owner(g_disp_token_str.value, token, owner))
            return static_cast<int32_t>(token);
        wchar_t* endp = nullptr;
        long long parsed = std::wcstoll(g_disp_token_str.value, &endp, 0);
        if (endp != g_disp_token_str.value && !*endp && parsed > 0 && parsed <= 0x7FFFFFFFLL) {
            return static_cast<int32_t>(parsed);
        }
        return 0;
    }
    double v = safe_finite(g_disp_token.value, 0.0);
    if (v >= 1.0 && v <= 2147483647.0) {
        return static_cast<int32_t>(std::llround(v));
    }
    return 0;
}

bool proc_video_dispatch(FILTER_PROC_VIDEO* video) {
    S3D_FILTER_TRY
    int64_t owner = 0;
    int32_t tok = parse_dispatch_token(owner);
    if (tok <= 0) return true;
    aul2_dispatch::Receipt receipt(tok);

    if (!video || !video->get_image_texture2d || !g_cmd_queue || !g_gpu_renderer) {
        receipt.status = aul2_dispatch::unavailable;
        return true;
    }

    RenderRequest req{};
    if (!g_cmd_queue->consume(tok, req)) {
        receipt.status = aul2_dispatch::unavailable;
        return true;
    }

    if (!g_cfg_enabled.load(std::memory_order_relaxed)) {
        receipt.status = aul2_dispatch::unavailable;
        return true;
    }

    if (req.width > 0 && req.height > 0 && video->set_image_data &&
        (!video->object || !video->object->is_filter_object())) {
        int cur_w = video->object ? video->object->width  : 0;
        int cur_h = video->object ? video->object->height : 0;
        if (cur_w != req.width || cur_h != req.height) {
            video->set_image_data(nullptr, req.width, req.height);
        }
    }

    ID3D11Texture2D* tex = video->get_image_texture2d();
    if (!tex) return true;

    if (video->object) {
        req.frame_index = video->object->frame;
    }
    apply_aviutl2_camera_and_group_sync(video, req);

    receipt.status = aul2_dispatch::failed;
    aul2box_bus::RenderScope render_scope(video, g_host_version.load(std::memory_order_relaxed));
    bool drawn = false;
    receipt.complete(render_to_host(video, tex, req, drawn, owner));
    // obj.effect() may return control to Lua, which would otherwise draw the image again.
    if (drawn && video->set_image_data) {
        const PIXEL_RGBA clear{};
        video->set_image_data(&clear, 1, 1);
    }
    return !drawn;
    S3D_FILTER_CATCH(true)
}

} // namespace

bool collect_layer(FILTER_PROC_VIDEO* video, ID3D11Texture2D* image, const OBJECT_IMAGE_PARAM& transform,int prior,
                   CAMERA_MODE mode,ID3D11Texture2D* target,unsigned blend,OBJECT_HANDLE camera,bool split,
                   bool group_projection,const ScriptBatch* batch,unsigned billboard,bool script,bool tilted_pair) {
    if (!g_cfg_enabled.load(std::memory_order_relaxed)) return false;
    if (!camera || !image) return false;
    aul2box_bus::RenderScope scope(video,g_host_version.load(std::memory_order_relaxed));
    if (!aul2box_bus::current_render.valid) return false;
    RenderRequest req{};
    req.sync_au2_camera=true;
    req.ground_plane=req.cast_shadows=false;
    req.ao_strength=req.ao_radius=0;
    req.frame_index=video->object->frame;
    req.media_prior=prior;
    req.media_clip_pair=tilted_pair;
    req.media_billboard=billboard;
    req.media_script=script && !batch && !blend;
    req.script_batch=batch;
    req.media_plane=true;
    // Each camera output callback receives one independent media image.
    // Even an adjoining tile has its own border and projected corners.
    req.media_group_parts=split && group_projection;
    req.media_split=split && !group_projection && mode==CAMERA_MODE::EDIT_VIEW;
    // Rotated cards use the same snapped, perspective-interpolated
    // triangles as independently projected parts. Mixing analytic plane
    // Z and snapped Z flips cutout order at coplanar borders.
    req.media_group_projection=group_projection || script || split || transform.rz!=0;
    req.scene_camera=reinterpret_cast<uintptr_t>(camera);
    apply_aviutl2_camera_and_group_sync(video,req,camera,mode);
    // A later special blend can still sort before the first explicit
    // draw. Keep its depth and original backdrop even on the first call.
    if ((script || tilted_pair) && !batch) req.media_blend=blend;
    if (script && blend && batch && batch->count>(batch->triangles ? 3u : 4u)) {
        // Atomic allocation order within one draw cannot break coplanar
        // ties. Keep flat batches on the ordered raster path.
        const auto z=[&](unsigned i) {
            return batch->color ? static_cast<const VERTEX_COLOR*>(batch->data)[i].z :
                                  static_cast<const VERTEX_TEXTURE*>(batch->data)[i].z;
        };
        for (unsigned i=1; i<batch->count; ++i) {
            if (z(i)==z(0)) continue;
            // The collector streams ordered runs into a single list. Do not
            // resolve at a run boundary: later faces may cross the first.
            req.media_blend=blend;
            break;
        }
    }
    if (!blend || req.media_blend) {
        D3D11_TEXTURE2D_DESC size{};
        image->GetDesc(&size);
        if (size.SampleDesc.Count!=1 || size.ArraySize!=1 || size.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT ||
            !(size.BindFlags&D3D11_BIND_SHADER_RESOURCE)) return false;
        req.media_width=size.Width;
        req.media_height=size.Height;
    }
    return render_scene(video,image,std::move(req),nullptr,&transform,mode,target,blend);
}

extern "C" bool Mesh3D_DrawParticleScene(void* host, ID3D11Texture2D* object, const Aul2ParticlePrepare* particles) {
    S3D_FILTER_TRY
    if (!g_cfg_enabled.load(std::memory_order_relaxed)) return false;
    auto* video=static_cast<FILTER_PROC_VIDEO*>(host);
    const auto ver=g_host_version.load(std::memory_order_relaxed);
    if (!g_gpu_renderer || !object || !particles || particles->struct_size!=sizeof(*particles) ||
        !particles->execute || !video || !video->object || video->object->is_filter_object() ||
        ver<kVerCameraSync || !video->get_camera_mode || video->get_camera_mode()==CAMERA_MODE::OFF ||
        !can_submit_geometry(video)) return false;
    aul2box_bus::RenderScope scope(video,ver);
    if (!aul2box_bus::current_render.valid) return false;
    RenderRequest req{};
    req.sync_au2_camera=true;
    req.ground_plane=req.cast_shadows=false;
    req.ao_strength=req.ao_radius=0;
    req.frame_index=video->object->frame;
    apply_aviutl2_camera_and_group_sync(video,req);
    return render_scene(video,object,req,particles);
    S3D_FILTER_CATCH(false)
}

FILTER_PLUGIN_TABLE g_filter_pbr_model = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_INPUT,
    L"Mesh3D PBR Model",
    L"GfxCore",
    L"Mesh3D Hardware D3D11 4xMSAA PBR + HDRI IBL + PCSS + XeGTAO + 512-Bone/VMD Renderer v1.0.0",
    g_pbr_model_items,
    &proc_video_pbr_model,
    nullptr,
    &proc_create_pbr_model,
    &proc_destroy_pbr_model
};

FILTER_PLUGIN_TABLE g_filter_dispatch = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER,
    L"Mesh3D::Dispatch",
    L"GfxCore",
    L"Mesh3D Zero-Copy Hardware PBR Script Bridge v1.0.0",
    g_disp_items,
    &proc_video_dispatch,
    nullptr,
    nullptr,
    nullptr
};

} // namespace mesh3d
