#pragma once

#include "common_mesh3d.hpp"

namespace mesh3d {

struct Vertex3D {
    float    pos[3]         = { 0.0f, 0.0f, 0.0f };
    float    normal[3]      = { 0.0f, 1.0f, 0.0f };
    float    tangent[4]     = { 1.0f, 0.0f, 0.0f, 1.0f };
    float    uv[2]          = { 0.0f, 0.0f };
    uint32_t color_rgba8    = 0xFFFFFFFFu;
    uint16_t joints[4]      = { 0, 0, 0, 0 };    // 16-bit bone indices -> supports up to 65,535 bones (512 active)
    uint8_t  weights[4]     = { 255, 0, 0, 0 };
};
static_assert(sizeof(Vertex3D) == 64, "Vertex3D must be exactly 64 bytes");
static_assert(offsetof(Vertex3D, pos) == 0);
static_assert(offsetof(Vertex3D, normal) == 12);
static_assert(offsetof(Vertex3D, tangent) == 24);
static_assert(offsetof(Vertex3D, uv) == 40);
static_assert(offsetof(Vertex3D, color_rgba8) == 48);
static_assert(offsetof(Vertex3D, joints) == 52);
static_assert(offsetof(Vertex3D, weights) == 60);

enum class ProceduralMeshType : int {
    Sphere      = 0,
    RoundedCube = 1,
    Torus       = 2,
    Icosahedron = 3,
    BeveledGrid = 4,
    External    = 5,
    GroundPlane = 6,
};

enum class AlphaMode : uint8_t {
    Opaque = 0,
    Mask   = 1,
    Blend  = 2,
};

struct CpuTextureData {
    uint32_t             width  = 0;
    uint32_t             height = 0;
    std::vector<uint8_t> rgba8;
    bool                 srgb   = true;
};

struct CpuMaterialData {
    float     base_color[4]  = { 1.0f, 1.0f, 1.0f, 1.0f };
    float     metallic       = 0.0f;
    float     roughness      = 0.5f;
    float     emissive[3]    = { 0.0f, 0.0f, 0.0f };
    float     normal_scale   = 1.0f;
    float     alpha_cutoff   = 0.0f;
    AlphaMode alpha_mode     = AlphaMode::Opaque;
    bool      double_sided   = false;

    int       albedo_tex     = -1;
    int       normal_tex     = -1;
    int       mr_tex         = -1;
    int       emissive_tex   = -1;
    int       occlusion_tex  = -1;
};

struct CpuSubMesh {
    uint32_t index_offset   = 0;
    uint32_t index_count    = 0;
    int32_t  material_index = 0;
    int32_t  node_index     = -1;
};

struct SkeletonNode {
    int32_t      parent         = -1;
    std::wstring name_jp;
    std::string  name_utf8;
    float        translation[3] = { 0.0f, 0.0f, 0.0f };
    float        rotation[4]    = { 0.0f, 0.0f, 0.0f, 1.0f };
    float        scale[3]       = { 1.0f, 1.0f, 1.0f };
    bool         has_matrix     = false;
    float        local_matrix[16] = {
        1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1
    };
};

enum class AnimPath : uint8_t {
    Translation = 0,
    Rotation    = 1,
    Scale       = 2,
    Weights     = 3,
};

enum class AnimInterp : uint8_t {
    Linear      = 0,
    Step        = 1,
    CubicSpline = 2,
};

struct AnimChannel {
    int32_t            node_index   = -1;
    AnimPath           path         = AnimPath::Rotation;
    AnimInterp         interp       = AnimInterp::Linear;
    uint32_t           weight_count = 0;
    std::vector<float> times;
    std::vector<float> values;
};

struct AnimClip {
    std::string              name;
    float                    duration = 0.0f;
    std::vector<AnimChannel> channels;
};

struct SkeletonData {
    std::vector<SkeletonNode>          nodes;
    std::vector<int32_t>               joint_nodes;
    std::vector<DirectX::XMFLOAT4X4>   inv_bind_matrices;
    std::vector<AnimClip>              clips;
    bool                               has_skin = false;
};

struct BoneDualQuat {
    DirectX::XMFLOAT4 real_q = { 0.0f, 0.0f, 0.0f, 1.0f };
    DirectX::XMFLOAT4 dual_q = { 0.0f, 0.0f, 0.0f, 0.0f };
};
static_assert(sizeof(BoneDualQuat) == 32);

struct DualQuatPalette {
    std::array<BoneDualQuat, kMaxBones> bones{};
    uint32_t active_bones = 0;
};

struct MorphDelta {
    uint32_t vertex_index = 0;
    float    dpos[3]      = { 0.0f, 0.0f, 0.0f };
    float    dnrm[3]      = { 0.0f, 0.0f, 0.0f };
};

struct MorphTarget {
    std::wstring            name;
    float                   default_weight = 0.0f;
    std::vector<MorphDelta> deltas;
};

struct CpuModelData {
    std::vector<Vertex3D>        vertices;
    std::vector<uint32_t>        indices;
    std::vector<CpuSubMesh>      submeshes;
    std::vector<CpuMaterialData> materials;
    std::vector<CpuTextureData>  textures;
    SkeletonData                 skeleton;
    std::vector<MorphTarget>     morph_targets;

    float       bbox_min[3] = { -1.0f, -1.0f, -1.0f };
    float       bbox_max[3] = {  1.0f,  1.0f,  1.0f };
    float       center[3]   = {  0.0f,  0.0f,  0.0f };
    float       radius      = 1.0f;
    std::string format_name = "procedural";
    bool        valid       = false;
};

struct MeshInfoSummary {
    int vertices   = 0;
    int indices    = 0;
    int triangles  = 0;
    int submeshes  = 0;
    int materials  = 0;
    int textures   = 0;
    int bones      = 0;
    int animations = 0;
    int morphs     = 0;
    int valid      = 0;
};

struct EditorView {
    DirectX::XMFLOAT4X4 matrix{};
    DirectX::XMFLOAT3 eye{};
    float focal_px=0;
};

struct SceneMaterial;
// Borrowed from the issuing Script2 call only until render() returns.
struct ScriptBatch {
    const void* data;
    unsigned count, sampler;
    bool color, triangles, cull;
};

// A bounded number of UAV draws can serialize fragment allocation across
// individual primitives. Large streams retain their independent color key.
inline bool ordered_script_batch(const ScriptBatch& b) noexcept {
    return b.count<=(b.triangles ? 384u : 256u);
}

struct RenderRequest {
    std::vector<std::shared_ptr<SceneMaterial>> materials;
    EditorView editor{};
    int width  = 0;
    int height = 0;

    ProceduralMeshType model_type = ProceduralMeshType::Sphere;
    std::wstring       model_path;
    std::wstring       motion_path;            // Optional .vmd Vocaloid Motion Data file
    std::wstring       hdri_path;              // Optional .hdr / .exr equirectangular IBL map
    bool               auto_normalize = true;
    bool               sort_transparent = false;
    bool               weighted_oit = false;
    bool               exact_oit = false;
    bool               ground_plane   = true;
    bool               shadow_catcher = false; // Shadow Catcher ground plane for live video compositing
    float              shadow_catcher_opacity = 0.78f;
    float              ground_y       = -1.35f;
    int                shading_mode   = 0;

    float tx = 0.0f, ty = 0.0f, tz = 0.0f;
    float rx = 0.0f, ry = 0.0f, rz = 0.0f;
    float scale = 1.0f;

    float anim_time    = 0.0f;
    int   anim_clip    = 0;
    float dq_twist     = 0.0f;
    int   morph_index  = 0;
    float morph_weight = 0.0f;

    // A nonzero camera identifies an SDK scene framebuffer pass. The handle is
    // an identity only and is never dereferenced outside the callback.
    uintptr_t scene_camera = 0;
    int scene_layer = 0;
    bool media_plane = false; // Internal two-triangle gather only.
    bool media_group_parts = false; // Output pieces of one nested division or repeat.
    bool media_split = false; // Keep adjoining pieces clamped at their shared edge.
    unsigned media_blend = 0; // Script2 camera plane, precompose in the fragment list.
    unsigned media_billboard = 0; // 1 yaw, 2 yaw + pitch, 3 also cancels camera roll.
    bool media_script = false;
    bool media_group_projection = false; // Host group outputs carry independent projected cards.
    bool media_clip_pair = false; // Use raster depth for the two projected clipping images.
    DirectX::XMFLOAT4 media_support_plane{}; // Unit normal and signed world distance.
    int media_prior = -1;
    const ScriptBatch* script_batch = nullptr;
    UINT media_width=0,media_height=0;
    bool trace_scene=false;
    bool script_camera = false;
    bool camera_in_pixels = false;
    float camera_pixels[6]{};
    void set_host_view(float x,float y,float z,float tx_px,float ty_px,float tz_px) {
        camera_in_pixels=true;
        camera_pixels[0]=x; camera_pixels[1]=-y; camera_pixels[2]=-z;
        camera_pixels[3]=tx_px; camera_pixels[4]=-ty_px; camera_pixels[5]=-tz_px;
        for (int i=0; i<3; ++i) {
            cam_pos[i]=camera_pixels[i]/au2_cam_scale;
            cam_target[i]=camera_pixels[3+i]/au2_cam_scale;
        }
        use_explicit_cam=true;
    }
    float focal_px = 0;
    std::shared_ptr<CpuModelData> script_mesh;
    bool  host_mesh = false;
    bool  sync_au2_camera = false;
    float au2_cam_scale   = 256.0f;
    bool  use_explicit_cam = false;
    float cam_pos[3]      = { 0.0f, 1.2f, 4.2f };
    float cam_target[3]   = { 0.0f, 0.0f, 0.0f };
    float cam_roll_deg    = 0.0f;
    float editor_roll_deg = 0.0f;
    float cam_yaw_deg     = 25.0f;
    float cam_pitch_deg   = 18.0f;
    float cam_dist        = 4.2f;
    float cam_fov_deg     = 45.0f;

    bool                has_group_matrix = false;
    DirectX::XMFLOAT4X4 group_matrix     = {
        1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1
    };

    bool  override_material   = true;
    float albedo_rgb[3]       = { 0.85f, 0.88f, 0.94f };
    float opacity             = 1.0f;
    float metallic            = 0.85f;
    float roughness           = 0.22f;
    float anisotropy          = 0.25f;
    float clearcoat           = 0.30f;
    float clearcoat_roughness = 0.12f;
    float iridescence         = 0.45f;
    float film_thickness_nm   = 480.0f;
    float iridescence_ior     = 1.30f;
    float normal_strength     = 1.0f;
    float emissive_boost      = 1.0f;
    float wire_color_rgb[3]   = { 0.25f, 1.40f, 2.20f };

    float key_azim_deg   = 42.0f;
    float key_elev_deg   = 42.0f;
    float key_intensity  = 3.8f;
    float key_rgb[3]     = { 1.0f, 0.96f, 0.89f };

    float rim_intensity  = 1.6f;
    float rim_rgb[3]     = { 0.27f, 0.67f, 1.0f };

    bool  spot_enable    = false;
    float spot_pos[3]    = { -2.5f, 3.0f, 2.5f };
    float spot_rgb[3]    = { 1.0f, 0.75f, 0.45f };
    float spot_intensity = 4.0f;
    float spot_inner_deg = 18.0f;
    float spot_outer_deg = 32.0f;

    float ibl_intensity  = 0.85f;
    float ibl_rot_deg    = 0.0f;

    bool  cast_shadows    = true;
    float shadow_bias     = 0.0015f;
    float shadow_softness = 0.015f; // PCSS light radius in shadow UV space

    float ao_strength     = 0.65f;  // XeGTAO strength (0 = off)
    float ao_radius       = 0.45f;  // XeGTAO world-space radius

    int   tonemap_mode   = 2;    // 0=Linear HDR, 1=AgX Linear, 2=AgX Punchy Linear, 3=Khronos Neutral Linear, 4=ACES Linear
    float script_rotation[4]{0,0,0,1};
    float script_scale[3]{1,1,1};
    float sheen{}, bump{};
    float agx_punchy     = 0.0f;
    bool  opaque_background = false;
    float exposure_ev    = 0.0f;

    int   frame_index    = 0;
};

// Valid only during the synchronous SDK exec_effect callback. Each nested
// request restores its caller's slot, and never retains a Lua table.
inline thread_local RenderRequest* camera_query=nullptr;

class RenderCommandQueue {
public:
    static constexpr uint32_t kCapacityBits    = 8u;
    static constexpr uint32_t kCapacity        = 1u << kCapacityBits;
    static constexpr uint32_t kSlotMask        = kCapacity - 1u;
    static constexpr uint32_t kGenMask         = 0x7FFFFFu;
    static constexpr uint64_t kSlotTtlEnqueues = 128ULL;

    int32_t enqueue(RenderRequest&& req) {
        std::lock_guard<std::mutex> lk(m_mtx);
        ++m_seq;

        uint32_t chosen = m_cursor & kSlotMask;
        bool found = false;
        for (uint32_t p = 0; p < kCapacity; ++p) {
            uint32_t idx = (m_cursor + p) & kSlotMask;
            if (!m_slots[idx].active || (m_seq - m_slots[idx].seq) > kSlotTtlEnqueues) {
                chosen = idx;
                found = true;
                break;
            }
        }
        if (!found) {
            uint64_t oldest = (std::numeric_limits<uint64_t>::max)();
            for (uint32_t i = 0; i < kCapacity; ++i) {
                if (m_slots[i].seq < oldest) {
                    oldest = m_slots[i].seq;
                    chosen = i;
                }
            }
        }

        m_cursor = (chosen + 1u) & kSlotMask;
        Slot& s = m_slots[chosen];
        s.generation = (s.generation + 1u) & kGenMask;
        if (s.generation == 0u) s.generation = 1u;

        int32_t tok = static_cast<int32_t>((s.generation << kCapacityBits) | chosen);
        s.token  = tok;
        s.seq    = m_seq;
        s.active = true;
        s.req    = std::move(req);
        return tok;
    }

    bool consume(int32_t token, RenderRequest& out) {
        if (token <= 0) return false;
        std::lock_guard<std::mutex> lk(m_mtx);
        uint32_t idx = static_cast<uint32_t>(token) & kSlotMask;
        Slot& s = m_slots[idx];
        if (!s.active || s.token != token) return false;
        out = std::move(s.req);
        s.active = false;
        s.token  = 0;
        return true;
    }

    void clear() {
        std::lock_guard<std::mutex> lk(m_mtx);
        for (auto& s : m_slots) {
            s.active = false;
            s.token  = 0;
            s.req    = RenderRequest{};
        }
    }

    int pending_count() const {
        std::lock_guard<std::mutex> lk(m_mtx);
        int cnt = 0;
        for (const auto& s : m_slots) {
            if (s.active && (m_seq - s.seq) <= kSlotTtlEnqueues) ++cnt;
        }
        return cnt;
    }

private:
    struct Slot {
        uint32_t      generation = 0;
        int32_t       token      = 0;
        uint64_t      seq        = 0;
        bool          active     = false;
        RenderRequest req{};
    };

    mutable std::mutex          m_mtx;
    std::array<Slot, kCapacity> m_slots{};
    uint32_t                    m_cursor = 0;
    uint64_t                    m_seq    = 0;
};

} // namespace mesh3d
