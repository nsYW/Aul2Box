#pragma once

#include "scene_types.hpp"

namespace mesh3d {

class GpuRenderer {
public:
    GpuRenderer() = default;
    ~GpuRenderer() = default; // shutdown() MUST be called explicitly in UninitializePlugin()!

    GpuRenderer(const GpuRenderer&) = delete;
    GpuRenderer& operator=(const GpuRenderer&) = delete;

    bool            preload_model_cpu(const std::wstring& path);
    MeshInfoSummary get_mesh_info_cpu(const std::wstring& path);

    bool render(ID3D11Texture2D* target_tex, const RenderRequest& req);

    void clear_cache();

    void shutdown();

    ID3D11ShaderResourceView* get_last_depth_srv() const noexcept;

    uint64_t vram_used_bytes() const noexcept;
    int      cached_model_count() const noexcept;
    int      msaa_sample_count() const noexcept;

private:
    struct FileStamp {
        uint64_t mtime = 0;
        uint64_t size  = 0;
        bool operator==(const FileStamp& o) const noexcept { return mtime == o.mtime && size == o.size; }
    };

    struct CpuCachedModel {
        FileStamp                     stamp{};
        uint64_t                      last_tick = 0;
        std::shared_ptr<CpuModelData> data;
    };

    struct GpuTexture {
        Microsoft::WRL::ComPtr<ID3D11Texture2D>          tex;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
        uint64_t                                         bytes = 0;
    };

    struct GpuModel {
        FileStamp                               stamp{};
        uint64_t                                last_tick = 0;
        uint64_t                                vram_bytes = 0;
        Microsoft::WRL::ComPtr<ID3D11Buffer>    vb;
        Microsoft::WRL::ComPtr<ID3D11Buffer>    ib;
        std::vector<GpuTexture>                 textures;
        std::vector<CpuMaterialData>            materials;
        std::vector<CpuSubMesh>                 submeshes;
        SkeletonData                            skeleton;
        float                                   center[3]   = { 0, 0, 0 };
        float                                   radius      = 1.0f;
        float                                   bbox_min[3] = { -1, -1, -1 };
        float                                   bbox_max[3] = {  1,  1,  1 };
    };

    static bool stat_file_w(const std::wstring& path, FileStamp& out) noexcept;
    static std::wstring canonical_key_w(const std::wstring& path);

    bool ensure_device_locked(ID3D11Device* dev);
    void release_device_resources_locked();
    void release_rt_resources_locked();
    bool ensure_render_targets_locked(uint32_t width, uint32_t height);
    bool create_default_textures_locked();
    bool create_shadow_map_locked();

    GpuModel* get_or_upload_procedural_locked(ID3D11DeviceContext* ctx, ProceduralMeshType type);
    GpuModel* get_or_upload_file_model_locked(ID3D11DeviceContext* ctx, const std::wstring& path);
    bool      upload_model_to_gpu_locked(ID3D11DeviceContext* ctx, const CpuModelData& cpu, const FileStamp& stamp, GpuModel& out);
    void      evict_gpu_models_to_budget_locked(uint64_t incoming_bytes);

    bool update_cb_locked(ID3D11DeviceContext* ctx, ID3D11Buffer* cb, const void* data, size_t bytes);
    void draw_model_shadow_locked(ID3D11DeviceContext* ctx, const GpuModel& model, const DirectX::XMMATRIX& world, bool use_skinning, uint32_t bone_count);
    void draw_model_main_locked(
        ID3D11DeviceContext* ctx,
        const GpuModel& model,
        const DirectX::XMMATRIX& world,
        const RenderRequest& req,
        bool is_ground,
        bool use_skinning,
        uint32_t bone_count,
        bool alpha_blend_pass);

    mutable std::mutex m_gpu_mtx;
    mutable std::mutex m_cpu_mtx;

    std::unordered_map<std::wstring, CpuCachedModel> m_cpu_cache;
    uint64_t m_cpu_tick = 0;

    Microsoft::WRL::ComPtr<ID3D11Device>              m_device;
    bool                                              m_device_ready = false;
    Microsoft::WRL::ComPtr<ID3D11InputLayout>         m_input_layout;
    Microsoft::WRL::ComPtr<ID3D11VertexShader>        m_vs_shadow;
    Microsoft::WRL::ComPtr<ID3D11VertexShader>        m_vs_main;
    Microsoft::WRL::ComPtr<ID3D11PixelShader>         m_ps_main;
    Microsoft::WRL::ComPtr<ID3D11PixelShader>         m_ps_wireframe;
    Microsoft::WRL::ComPtr<ID3D11VertexShader>        m_vs_fullscreen;
    Microsoft::WRL::ComPtr<ID3D11PixelShader>         m_ps_blit;

    Microsoft::WRL::ComPtr<ID3D11Buffer>              m_cb_frame;
    Microsoft::WRL::ComPtr<ID3D11Buffer>              m_cb_object;
    Microsoft::WRL::ComPtr<ID3D11Buffer>              m_cb_material;
    Microsoft::WRL::ComPtr<ID3D11Buffer>              m_cb_bones;

    Microsoft::WRL::ComPtr<ID3D11SamplerState>        m_samp_pbr;
    Microsoft::WRL::ComPtr<ID3D11SamplerState>        m_samp_shadow;
    Microsoft::WRL::ComPtr<ID3D11SamplerState>        m_samp_linear_clamp;

    Microsoft::WRL::ComPtr<ID3D11RasterizerState>     m_rs_cull_back;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState>     m_rs_cull_none;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState>     m_rs_wireframe;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState>     m_rs_shadow;

    Microsoft::WRL::ComPtr<ID3D11DepthStencilState>   m_ds_opaque;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState>   m_ds_blend;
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

    uint32_t m_rt_width     = 0;
    uint32_t m_rt_height    = 0;
    uint32_t m_msaa_samples = 4;
    uint64_t m_rt_bytes     = 0;

    Microsoft::WRL::ComPtr<ID3D11Texture2D>           m_msaa_color;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView>    m_msaa_color_rtv;
    Microsoft::WRL::ComPtr<ID3D11Texture2D>           m_msaa_depth_lin;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView>    m_msaa_depth_lin_rtv;
    Microsoft::WRL::ComPtr<ID3D11Texture2D>           m_msaa_ds;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilView>    m_msaa_dsv;

    Microsoft::WRL::ComPtr<ID3D11Texture2D>           m_resolved_color;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  m_resolved_color_srv;
    Microsoft::WRL::ComPtr<ID3D11Texture2D>           m_resolved_depth;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  m_resolved_depth_srv;

    std::unordered_map<int, std::unique_ptr<GpuModel>>          m_proc_models;
    std::unordered_map<std::wstring, std::unique_ptr<GpuModel>> m_file_models;
    uint64_t m_gpu_tick       = 0;
    uint64_t m_model_bytes    = 0;
};

extern RenderCommandQueue* g_cmd_queue;
extern GpuRenderer*        g_gpu_renderer;

}
