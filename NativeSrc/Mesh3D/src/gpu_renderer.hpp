#pragma once

#include "scene_types.hpp"
#include "media_depth.hpp"
#include "volumetric_light.hpp"
#include <d3d11_1.h>
#include <memory>
#include "editor_orbit.hpp"
#include "scene_trace.hpp"
#include "vmd_loader.hpp"
#include "hdri_loader.hpp"
#include "../../PublicSDK/aul2box_bus.hpp"
#include "../../PublicSDK/frame_graph.hpp"

namespace mesh3d {

class GpuRenderer {
public:
    ID3D11ShaderResourceView* acquire_depth(ID3D11Device*, const Aul2RenderStamp*, Aul2DepthInfo*, uintptr_t camera=0) const;
    struct DepthCameraView {
        float eye[3]{};
        float forward[3]{};
        float up[3]{};
        float focal_px = 0.f;
        bool  editing  = false;
    };
    bool query_depth_camera(const Aul2RenderStamp& wanted, DepthCameraView& out) const noexcept;

    GpuRenderer() = default;
    ~GpuRenderer() = default; // shutdown() MUST be called explicitly in UninitializePlugin()!

    GpuRenderer(const GpuRenderer&) = delete;
    GpuRenderer& operator=(const GpuRenderer&) = delete;

    bool            preload_model_cpu(const std::wstring& path);
    MeshInfoSummary get_mesh_info_cpu(const std::wstring& path);

    struct HostMesh {
        std::vector<VERTEX_COLOR_NORM> vertices;
        void sort_faces(const RenderRequest&);
        void append(const CpuModelData&, const std::vector<Vertex3D>&, const DualQuatPalette&,
                    const RenderRequest&, const DirectX::XMMATRIX&, bool ground);
    };
    bool render(ID3D11Texture2D* target_tex, const RenderRequest& req, HostMesh* host = nullptr,
                const Aul2ParticleScene* particles = nullptr);
    bool render_light_3d(PIXEL_RGBA* dst, int w, int h, const Light3DParams& params);

    // Private media-plane callback payload, valid only for the duration
    // of its synchronous render() call. Never applied to external particles.
    struct PlaneInput {
        ID3D11Texture2D* image;
        const OBJECT_IMAGE_PARAM* transform;
        const RenderRequest* camera_request=nullptr; // borrowed for synchronous gather only
    };
    struct LayerMask {
        ID3D11Texture2D* texture{};
        OBJECT_IMAGE_PARAM pose{};
    };
    // A non-null scene view is supplied synchronously by the locked OIT pass.
    bool draw_layer(ID3D11Texture2D* source, ID3D11Texture2D* target,
                    const OBJECT_IMAGE_PARAM& image, const DirectX::XMMATRIX& group,
                    const Aul2ParticleView* view, unsigned blend=0, const LayerMask* mask=nullptr,
                    bool host_output=false, bool supplies_clip=false,
                    const RenderRequest* projection=nullptr);
    struct PublishedSceneLight {
        int   layer   = -1; // 0-based host layer index
        int   kind    = 1;  // 1=Directional, 2=Point, 3=Spot, 4=Rectangle
        float pos[3]{};     // AviUtl2 pixels
        float aim[3]{};     // AviUtl2 pixels
        float rgb[3]{};     // sRGB 0..1
        float power   = 5.f;
        float reach   = 3072.f;
        float outer   = 35.f;
        float feather = 10.f;
        float area    = 0.f;
    };
    void add_material(ID3D11Texture2D*,uintptr_t,int,std::shared_ptr<SceneMaterial>);
    void add_lights(ID3D11Texture2D*,uintptr_t,int,const SceneLight*,unsigned,const PublishedSceneLight* meta=nullptr);
    void publish_external_light(int slot_1based, int32_t scene_id, int32_t timeline_frame,
                                int32_t layer, const SceneLight& light, const PublishedSceneLight& meta,
                                uint32_t reference = 0u) noexcept;
    void clear_external_light(int slot_1based) noexcept;
    void clear_all_external_lights() noexcept;
    bool apply_scene_node(ID3D11Texture2D*,uintptr_t,int,const SceneLight*,unsigned,const PublishedSceneLight*,
                          std::shared_ptr<SceneMaterial>,const SceneOptions*);
    bool query_scene_light(const Aul2RenderStamp& wanted, int layer_1based, PublishedSceneLight& out) const noexcept;
    bool finish_scene(ID3D11Texture2D*,uintptr_t,int,SceneOptions);
    void load_editor_views(const wchar_t* path);
    bool editor_view(FILTER_PROC_VIDEO*,ID3D11Texture2D*,RenderRequest&);
    struct EditorSnapshots {
        aul2box::SurfaceLease images[2];
        bool pooled=false;
    };
    uint64_t begin_editor_edges(ID3D11Texture2D* target, EditorSnapshots& snapshots);
    void resolve_editor_edges(ID3D11Texture2D* target, uint64_t serial, float opacity, const EditorSnapshots& snapshots);
    void     clear_cache();
    void     enforce_vram_budget();
    uint64_t evict_memory(int pressure_level);
    void     shutdown();

    ID3D11ShaderResourceView* acquire_ibl(ID3D11Device*, const Aul2RenderStamp*, Aul2SceneLighting*) const;
    ID3D11ShaderResourceView* get_last_depth_srv() const noexcept;
    ID3D11ShaderResourceView* get_last_normal_srv() const noexcept;
    bool                      get_aov_meta(uint32_t channel_id, Aul2AovMeta* out_meta) const noexcept;

    uint64_t vram_used_bytes() const noexcept;
    int      cached_model_count() const noexcept;
    int      msaa_sample_count() const noexcept;
    uint32_t shadow_map_size() const noexcept;

private:
    Aul2RenderStamp m_depth_stamp{};
    uintptr_t m_depth_camera=0;
    DepthCameraView m_depth_view{};
    Aul2SceneLighting m_scene_light{};
    struct ScenePass {
        Aul2RenderStamp stamp{};
        uintptr_t camera=0;
        uintptr_t target=0;
        int layer=0;
        bool transparent=false;
        float ao=0, radius=0;
        EditorView editor{};
        std::pair<ProceduralMeshType,int64_t> priority{};
        bool particles=false;
        uint32_t mesh_cutoff=0;
        // The host can sort camera targets in either direction. A repeated
        // layer inside this range starts a new pass, even at the same stamp.
        int low=0,high=0;
        bool plane=false;
        bool media_only=false;
        bool ordered_media=false;
        bool standalone_media=false;
        bool direct_planes=false;
        bool standalone_batch=false;
        bool signed_media=false;
        bool lit=false; // This camera pass owns or inherits a valid environment.
        uint64_t plane_limit=0;
        D3D11_RECT saved_region{};
        bool follows_plane(const RenderRequest& req) const {
            return plane && (req.media_plane || req.script_batch) && req.media_prior>=0 && req.media_prior==layer;
        }
        bool continues(const RenderRequest& req,ID3D11Texture2D* destination,bool editing) const {
            const auto& now=aul2box_bus::current_render;
            return stamp.valid && now.valid && camera==req.scene_camera && target==reinterpret_cast<uintptr_t>(destination)
                && (req.scene_layer<low || req.scene_layer>high || follows_plane(req)) && (editor.focal_px>0)==editing &&
                aul2box_bus::same_render(now,&stamp);
        }
    } m_scene_pass;
    std::unordered_map<int,EditorOrbit> m_orbits;
    uint64_t m_project=0;
    struct CameraLightBank {
        Aul2RenderStamp stamp{};
        uintptr_t camera = 0;
        uintptr_t target = 0;
        std::vector<SceneLight> lights;
        std::vector<PublishedSceneLight> meta;
        std::vector<std::shared_ptr<SceneMaterial>> materials;
        bool matches(const Aul2RenderStamp& now, ID3D11Texture2D* fb, uintptr_t cam) const noexcept {
            return stamp.valid && now.valid && camera == cam &&
                   target == reinterpret_cast<uintptr_t>(fb) &&
                   aul2box_bus::same_render(now, &stamp);
        }
    } m_camera_lights;
    static constexpr uint32_t kMaxScriptLightSlots = 8u;
    struct ScriptLightSlot {
        bool                valid          = false;
        int32_t             scene_id       = 0;
        int32_t             timeline_frame = 0;
        int32_t             layer          = -1;
        uint32_t            reference      = 0u;
        SceneLight          light{};
        PublishedSceneLight meta{};
    };
    mutable std::mutex m_script_lights_mtx;
    std::array<ScriptLightSlot, kMaxScriptLightSlots> m_script_lights{};
    void collect_active_script_lights_locked(int32_t scene_id, int32_t timeline_frame, uint32_t reference,
                                             std::vector<SceneLight>& out_lights,
                                             std::vector<PublishedSceneLight>* out_meta) const;
    SceneBatch m_pending;
    SceneTrace m_trace;
    bool accepts_control(ID3D11Texture2D*,uintptr_t,int) const;
    bool finish_scene_locked(ID3D11Texture2D*,uintptr_t,int,SceneOptions);
    bool render_locked(ID3D11Texture2D*,const RenderRequest&,HostMesh*,const SceneBatch*,bool,
                       const Aul2ParticleScene* particles=nullptr);
    struct ProjectionProbe;
    std::shared_ptr<ProjectionProbe> m_probe;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_backdrop;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_backdrop_srv;
    struct EditorEdges {
        Microsoft::WRL::ComPtr<ID3D11Texture2D> image[2];
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view[2];
        uint64_t bytes=0;
    } m_edges;
    Microsoft::WRL::ComPtr<ID3D11PixelShader>         m_ps_edges;
    Microsoft::WRL::ComPtr<ID3D11Buffer>              m_cb_edges;
    uint64_t m_edge_serial=0;
    Microsoft::WRL::ComPtr<ID3D11PixelShader>         m_ps_volumetric_light;
    Microsoft::WRL::ComPtr<ID3D11Buffer>              m_cb_volumetric_light;
    Microsoft::WRL::ComPtr<ID3D11Texture2D>           m_light_rt;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView>    m_light_rtv;
    Microsoft::WRL::ComPtr<ID3D11Texture2D>           m_light_staging;
    uint32_t                                          m_light_rt_w = 0;
    uint32_t                                          m_light_rt_h = 0;
    uint64_t                                          m_light_rt_bytes = 0;
    static constexpr uint32_t kIblEnvSize    = 256u;
    static constexpr uint32_t kIblIrradSize  = 32u;
    static constexpr uint32_t kIblSpecSize   = 128u;
    static constexpr uint32_t kIblSpecMips   = 5u;
    static constexpr uint32_t kBrdfLutSize   = 128u;

    struct FileStamp {
        uint64_t mtime = 0;
        uint64_t size  = 0;
        bool operator==(const FileStamp& o) const noexcept { return mtime == o.mtime && size == o.size; }
        bool operator!=(const FileStamp& o) const noexcept { return !(*this == o); }
    };

    struct MapEntry {
        FileStamp stamp{};
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
        uint64_t bytes=0,used=0;
    };
    std::unordered_map<std::wstring,MapEntry> m_maps;
    uint64_t m_map_bytes=0;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> material_map_locked(const std::wstring& path);
    struct CpuCachedModel {
        FileStamp                     stamp{};
        uint64_t                      last_tick = 0;
        std::shared_ptr<CpuModelData> data;
    };

    struct CachedVmd {
        FileStamp                      stamp{};
        uint64_t                       last_tick = 0;
        std::shared_ptr<VmdMotionData> data;
    };

    struct GpuTexture {
        Microsoft::WRL::ComPtr<ID3D11Texture2D>          tex;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
        uint64_t                                         bytes = 0;
    };

    struct GpuModel {
        std::shared_ptr<const CpuModelData> geometry;
        std::vector<DirectX::XMFLOAT3> submesh_centers;
        FileStamp                               stamp{};
        uint64_t                                last_tick = 0;
        uint64_t                                vram_bytes = 0;
        Microsoft::WRL::ComPtr<ID3D11Buffer>    vb;
        Microsoft::WRL::ComPtr<ID3D11Buffer>    ib;
        bool                                    vb_dynamic = false;
        std::vector<GpuTexture>                 textures;
        std::vector<CpuMaterialData>            materials;
        std::vector<CpuSubMesh>                 submeshes;
        SkeletonData                            skeleton;
        std::vector<MorphTarget>                morph_targets;
        std::vector<Vertex3D>                   base_vertices;
        std::vector<Vertex3D>                   morphed_scratch;
        std::vector<float>                      last_morph_weights;
        float                                   center[3]   = { 0, 0, 0 };
        float                                   radius      = 1.0f;
        float                                   bbox_min[3] = { -1, -1, -1 };
        float                                   bbox_max[3] = {  1,  1,  1 };
    };

    static bool stat_file_w(const std::wstring& path, FileStamp& out) noexcept;
    static std::wstring canonical_key_w(const std::wstring& path);

    bool ensure_device_locked(ID3D11Device* dev);
    uint32_t resolve_supported_msaa_locked(ID3D11Device* dev, uint32_t wanted) const noexcept;
    bool ensure_model_pipeline_locked();
    void release_device_resources_locked();
    void release_rt_resources_locked();
    void release_ibl_resources_locked();
    void release_shadow_map_locked() noexcept;
    bool ensure_oit_locked(bool pooled);
    bool ensure_lists_locked(bool scene=false);
    bool draw_sorted_locked(ID3D11DeviceContext* ctx, const GpuModel& model,
        const DirectX::XMMATRIX& world, const RenderRequest& req, bool skin,
        uint32_t bones, int& draws, bool append, const ScenePass& pass,
        const Aul2ParticleScene* particles, const Aul2ParticleView& camera,
        ID3D11RenderTargetView* destination=nullptr, bool isolated=false);
    bool ensure_render_targets_locked(uint32_t width, uint32_t height);
    bool ensure_model_targets_locked(bool snapshot);
    bool create_default_textures_locked();
    bool ensure_shadow_map_locked();
    bool ensure_ibl_locked(ID3D11DeviceContext* ctx, const RenderRequest& req, const DirectX::XMFLOAT3& sun_dir);

    GpuModel*                     get_or_upload_procedural_locked(ID3D11DeviceContext* ctx, ProceduralMeshType type);
    GpuModel*                     get_or_upload_file_model_locked(ID3D11DeviceContext* ctx, const std::wstring& path);
    std::shared_ptr<VmdMotionData> get_or_load_vmd_locked(const std::wstring& path);
    bool                          upload_model_to_gpu_locked(ID3D11DeviceContext* ctx, const CpuModelData& cpu, const FileStamp& stamp, GpuModel& out);
    void                          apply_morph_targets_locked(ID3D11DeviceContext* ctx, GpuModel& model, const std::vector<float>& weights);
    void                          evict_gpu_models_to_budget_locked(uint64_t incoming_bytes);

    bool update_cb_locked(ID3D11DeviceContext* ctx, ID3D11Buffer* cb, const void* data, size_t bytes);
    int  draw_model_shadow_locked(ID3D11DeviceContext* ctx, const GpuModel& model, const DirectX::XMMATRIX& world, bool use_skinning, uint32_t bone_count);
    int  draw_model_main_locked(
        ID3D11DeviceContext* ctx,
        const GpuModel& model,
        const DirectX::XMMATRIX& world,
        const RenderRequest& req,
        bool is_ground,
        bool is_shadow_catcher,
        bool use_skinning,
        uint32_t bone_count,
        bool alpha_blend_pass, const DirectX::XMMATRIX* view = nullptr);

    static D3D11_RECT projected_bounds(float width,float height,
        const DirectX::XMFLOAT4X4& view,const DirectX::XMFLOAT4X4& projection,
        UINT viewport_width,UINT viewport_height);
    struct LayerPipeline;
    std::shared_ptr<LayerPipeline> m_layer;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext1> m_plane_context;
    Microsoft::WRL::ComPtr<ID3DDeviceContextState> m_plane_state;
    D3D11_RECT m_plane_clip{}; // Only used inside the locked media gather.
    mutable std::mutex m_gpu_mtx;
    mutable std::mutex m_cpu_mtx;

    std::unordered_map<std::wstring, CpuCachedModel> m_cpu_cache;
    uint64_t m_cpu_tick = 0;

    std::unordered_map<std::wstring, CachedVmd> m_vmd_cache;
    uint64_t m_vmd_tick = 0;

    Microsoft::WRL::ComPtr<ID3D11Device>              m_device;
    bool                                              m_device_ready = false;
    Microsoft::WRL::ComPtr<ID3D11InputLayout>         m_input_layout;
    Microsoft::WRL::ComPtr<ID3D11VertexShader>        m_vs_shadow;
    Microsoft::WRL::ComPtr<ID3D11PixelShader>         m_ps_shadow_alpha;
    Microsoft::WRL::ComPtr<ID3D11VertexShader>        m_vs_main;
    Microsoft::WRL::ComPtr<ID3D11PixelShader>         m_ps_main;
    Microsoft::WRL::ComPtr<ID3D11PixelShader>         m_ps_wireframe;
    Microsoft::WRL::ComPtr<ID3D11VertexShader>        m_vs_fullscreen;
    Microsoft::WRL::ComPtr<ID3D11PixelShader>         m_ps_blit;
    Microsoft::WRL::ComPtr<ID3D11PixelShader>         m_ps_scene_blit;
    Microsoft::WRL::ComPtr<ID3D11PixelShader>         m_ps_scene_resolve;
    Microsoft::WRL::ComPtr<ID3D11PixelShader>         m_ps_particle_overlay;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader>       m_cs_ibl_equirect;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader>       m_cs_ibl_irrad;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader>       m_cs_ibl_prefilter;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader>       m_cs_ibl_brdf_lut;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader>       m_cs_msaa_resolve;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader>       m_cs_xegtao_main;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader>       m_cs_xegtao_apply;

    Microsoft::WRL::ComPtr<ID3D11Buffer>              m_cb_frame;
    Microsoft::WRL::ComPtr<ID3D11Buffer>              m_cb_object;
    Microsoft::WRL::ComPtr<ID3D11Buffer>              m_cb_material;
    Microsoft::WRL::ComPtr<ID3D11Buffer>              m_cb_ibl_gen;
    Microsoft::WRL::ComPtr<ID3D11Buffer>              m_cb_resolve;
    Microsoft::WRL::ComPtr<ID3D11Buffer>              m_cb_xegtao;

    Microsoft::WRL::ComPtr<ID3D11Buffer>              m_bones_buf;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  m_bones_srv;

    Microsoft::WRL::ComPtr<ID3D11SamplerState>        m_samp_pbr;
    Microsoft::WRL::ComPtr<ID3D11SamplerState>        m_samp_shadow;
    Microsoft::WRL::ComPtr<ID3D11SamplerState>        m_samp_linear_clamp;
    Microsoft::WRL::ComPtr<ID3D11SamplerState>        m_samp_media_border;
    Microsoft::WRL::ComPtr<ID3D11SamplerState>        m_samp_equirect;

    Microsoft::WRL::ComPtr<ID3D11RasterizerState>     m_rs_cull_back;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState>     m_rs_cull_none;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState>     m_rs_wireframe;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState>     m_rs_shadow;

    Microsoft::WRL::ComPtr<ID3D11DepthStencilState>   m_ds_opaque;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState>   m_ds_blend;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState>   m_scene_write, m_scene_strict, m_scene_read;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState>   m_ds_none;

    Microsoft::WRL::ComPtr<ID3D11BlendState>          m_bs_opaque;
    Microsoft::WRL::ComPtr<ID3D11BlendState>          m_bs_premul_alpha;

    Microsoft::WRL::ComPtr<ID3D11Texture2D>           m_def_white_tex;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  m_def_white_srv;
    Microsoft::WRL::ComPtr<ID3D11Texture2D>           m_def_normal_tex;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  m_def_normal_srv;

    Microsoft::WRL::ComPtr<ID3D11Texture2D>           m_shadow_tex;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilView>    m_shadow_dsv;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  m_shadow_srv;
    uint32_t                                          m_shadow_size  = 0;
    uint64_t                                          m_shadow_bytes = 0;

    // GPU HDRI / Nishita Sky Cubemap IBL Cache
    Microsoft::WRL::ComPtr<ID3D11Texture2D>           m_ibl_env_tex;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  m_ibl_env_srv;
    Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> m_ibl_env_uav;
    Microsoft::WRL::ComPtr<ID3D11Texture2D>           m_ibl_irrad_tex;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  m_ibl_irrad_srv;
    Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> m_ibl_irrad_uav;
    Microsoft::WRL::ComPtr<ID3D11Texture2D>           m_ibl_spec_tex;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  m_ibl_spec_srv;
    Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> m_ibl_spec_uav[kIblSpecMips];
    Microsoft::WRL::ComPtr<ID3D11Texture2D>           m_brdf_lut_tex;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  m_brdf_lut_srv;
    Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> m_brdf_lut_uav;
    bool                                              m_brdf_lut_ready = false;
    bool                                              m_ibl_valid      = false;
    bool                                              m_ibl_from_hdri  = false;
    std::wstring                                      m_ibl_hdri_key;
    FileStamp                                         m_ibl_hdri_stamp{};
    int                                               m_ibl_sun_q[2]   = { -9999, -9999 };
    uint64_t                                          m_ibl_bytes      = 0;

    bool m_empty_plane_aovs=false;
    bool m_plane_primed=false, m_pair_primed=false;
    // Render targets & resolved AOV / XeGTAO buffers
    uint32_t m_rt_width     = 0;
    uint32_t m_rt_height    = 0;
    struct FragmentLists {
        // When nonzero, plane_samples bounds the number of fragments per
        // sample. Direct planes reserve a known address range. Only a
        // generic gather requires reading the true counter from heads[0].
        bool reserved_planes=false;
        bool only_fused=false;
        uint32_t used=0, plane_samples=0;
        uint32_t pending_clip_blend=0;
        int pending_clip_layer=-1;
        uint64_t plane_max_nodes=0;
        MediaOrder order;
        float plane_nearest=0;
        D3D11_RECT plane_union{};
        Microsoft::WRL::ComPtr<ID3D11PixelShader> gather, composite, planes, plane_pair, script_resolve;
        Microsoft::WRL::ComPtr<ID3D11ComputeShader> rewind;
        Microsoft::WRL::ComPtr<ID3D11Buffer> heads, nodes, constants, count, rectangle, layer_ranges;
        struct PlaneSlot {
            unsigned char params[272]{};
            Microsoft::WRL::ComPtr<ID3D11Buffer> buffer;
            bool ready=false;
        };
        static constexpr UINT slot_count=64;
        std::unique_ptr<PlaneSlot[]> slots;
        Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> uav[2];
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv[2];
        uint32_t capacity=0, pixels=0;
        uint64_t bytes=0;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> opaque;
    } m_lists;
    bool sync_plane_count_locked(ID3D11DeviceContext* ctx);
    struct DeepResolve {
        struct Buffer {
            Microsoft::WRL::ComPtr<ID3D11Buffer> resource;
            Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
            Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> uav;
            UINT count=0;
        } lists, jobs, order;
        Microsoft::WRL::ComPtr<ID3D11Buffer> constants;
        Microsoft::WRL::ComPtr<ID3D11ComputeShader> measure, flatten, seed, merge, compose, restore;
        bool prepare(ID3D11Device* dev, UINT capacity, uint64_t& bytes);
        static bool allocate(ID3D11Device* dev, Buffer& buffer, UINT n, UINT stride, uint64_t& bytes);
    } m_deep;
    struct Transparency {
        Microsoft::WRL::ComPtr<ID3D11PixelShader> accumulate, resolve;
        Microsoft::WRL::ComPtr<ID3D11BlendState> blend;
        Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rtv[2];
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv[2];
    } m_oit;
    uint32_t m_msaa_samples = 4;
    uint64_t m_rt_bytes     = 0;

    Microsoft::WRL::ComPtr<ID3D11Texture2D>           m_msaa_color;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView>    m_msaa_color_rtv;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  m_scene_color_srv;
    Microsoft::WRL::ComPtr<ID3D11Texture2D>           m_msaa_depth_lin;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView>    m_msaa_depth_lin_rtv;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  m_msaa_depth_lin_srv;
    Microsoft::WRL::ComPtr<ID3D11Texture2D>           m_msaa_normal;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView>    m_msaa_normal_rtv;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  m_msaa_normal_srv;
    Microsoft::WRL::ComPtr<ID3D11Texture2D>           m_msaa_ds;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilView>    m_msaa_dsv;

    struct LocalScratch {
        Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
        Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> uav;
    } m_color_fallback, m_ao_fallback;
    bool scratch_locked(aul2box::SurfaceLease&, LocalScratch&, DXGI_FORMAT, aul2box::ScratchSurface&);
    Microsoft::WRL::ComPtr<ID3D11Texture2D>           m_resolved_depth;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  m_resolved_depth_srv;
    Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> m_resolved_depth_uav;
    Microsoft::WRL::ComPtr<ID3D11Texture2D>           m_resolved_normal;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  m_resolved_normal_srv;
    Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> m_resolved_normal_uav;

    std::unordered_map<int, std::unique_ptr<GpuModel>>          m_proc_models;
    std::unordered_map<std::wstring, std::unique_ptr<GpuModel>> m_file_models;
    uint64_t m_gpu_tick    = 0;
    uint64_t m_model_bytes = 0;

    Aul2GpuTimerRing m_gpu_timer;
    Aul2AovMeta      m_last_aov_meta{};
    uint64_t         m_frame_counter = 0;
    DualQuatPalette  m_dq_scratch{};
};

extern RenderCommandQueue* g_cmd_queue;
extern GpuRenderer*        g_gpu_renderer;

} // namespace mesh3d
