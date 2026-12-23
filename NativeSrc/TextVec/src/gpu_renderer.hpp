#pragma once

#include "vector_types.hpp"
#include "svg_engine.hpp"
#include "lottie_engine.hpp"
#include "typo_mtsdf.hpp"

namespace textvec {

class VectorGpuRenderer {
public:
    VectorGpuRenderer() = default;
    ~VectorGpuRenderer() { shutdown(); }

    VectorGpuRenderer(const VectorGpuRenderer&) = delete;
    VectorGpuRenderer& operator=(const VectorGpuRenderer&) = delete;

    FileInfoSummary get_file_info_cpu(const std::wstring& path);

    bool render(ID3D11Texture2D* target_tex, const VectorRequest& req);

    // Cache purge (sets pending ClearState()+Flush() + releases transient pools)
    void clear_cache();

    // Deterministic teardown (called in UninitializePlugin(), NEVER in DllMain!)
    void shutdown();

    uint64_t vram_used_bytes() const noexcept;
    int      msaa_sample_count() const noexcept;
    int      cached_glyph_count() const noexcept;
    int      cached_file_count() const noexcept;
    bool     dwrite_available() noexcept;
    bool     varfont_available() noexcept;
    bool     colr_available() noexcept;

private:
    struct CachedSvg {
        FileStamp   stamp{};
        uint64_t    tick = 0;
        VectorScene scene;
    };

    struct CachedLottie {
        FileStamp                       stamp{};
        uint64_t                        tick = 0;
        std::shared_ptr<LottieDocument> doc;
    };

    struct AtlasSlot {
        uint64_t key       = 0;
        uint32_t slot_idx  = 0;
        uint64_t last_tick = 0;
        float    u0 = 0.0f, v0 = 0.0f, u1 = 0.0f, v1 = 0.0f;
    };

    bool ensure_device_locked(ID3D11Device* dev);
    bool ensure_render_targets_locked(uint32_t width, uint32_t height);
    bool ensure_mtsdf_atlas_locked();
    bool ensure_dynamic_vb_ib_locked(size_t vb_bytes, size_t ib_bytes);
    bool ensure_glyph_vb_locked(size_t vb_bytes);
    bool ensure_seg_buf_locked(size_t seg_count);
    void release_rt_resources_locked();
    void release_device_resources_locked();

    static bool update_cb(ID3D11DeviceContext* ctx, ID3D11Buffer* cb, const void* data, size_t bytes);

    bool load_or_get_svg_cpu(const std::wstring& path, VectorScene& out_scene);
    std::shared_ptr<LottieDocument> load_or_get_lottie_cpu(const std::wstring& path);

    bool render_vector_mesh_locked(
        ID3D11DeviceContext* ctx,
        uint32_t             width,
        uint32_t             height,
        const TessellatedMesh2D& mesh);

    // GPU Analytical 4-Channel MTSDF Atlas (2048x2048 = 1024 slots of 64x64)
    static constexpr uint32_t kAtlasGrid  = kMtsdfAtlasSize / kMtsdfTileSize;
    static constexpr uint32_t kAtlasSlots = kAtlasGrid * kAtlasGrid;

    bool bake_mtsdf_glyph_locked(
        ID3D11DeviceContext*           ctx,
        class D3D11StateGuard&         guard,
        const MtsdfGlyphGeometry&      geom,
        std::array<bool, kAtlasSlots>& pinned,
        AtlasSlot&                     out_slot);

    bool render_mtsdf_text_locked(
        ID3D11DeviceContext*    ctx,
        class D3D11StateGuard&  guard,
        uint32_t                width,
        uint32_t                height,
        const MtsdfTextRequest& req);

    mutable std::mutex                             m_cpu_mtx;
    uint64_t                                       m_cpu_tick = 0;
    std::unordered_map<std::wstring, CachedSvg>    m_svg_cache;
    std::unordered_map<std::wstring, CachedLottie> m_lottie_cache;

    TypographyEngine m_typo;

    mutable std::mutex        m_gpu_mtx;
    std::atomic<bool>         m_pending_flush{ false };
    Microsoft::WRL::ComPtr<ID3D11Device> m_device;
    bool                      m_device_ready = false;

    Microsoft::WRL::ComPtr<ID3D11VertexShader>  m_vs_vec;
    Microsoft::WRL::ComPtr<ID3D11PixelShader>   m_ps_vec;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_mtsdf_gen;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_mtsdf_correct;
    Microsoft::WRL::ComPtr<ID3D11VertexShader>  m_vs_mtsdf_render;
    Microsoft::WRL::ComPtr<ID3D11PixelShader>   m_ps_mtsdf_render;
    Microsoft::WRL::ComPtr<ID3D11VertexShader>  m_vs_fullscreen;
    Microsoft::WRL::ComPtr<ID3D11PixelShader>   m_ps_blit;

    Microsoft::WRL::ComPtr<ID3D11InputLayout> m_il_vec;
    Microsoft::WRL::ComPtr<ID3D11InputLayout> m_il_glyph;

    Microsoft::WRL::ComPtr<ID3D11Buffer> m_cb_vec;
    Microsoft::WRL::ComPtr<ID3D11Buffer> m_cb_mtsdf_gen;
    Microsoft::WRL::ComPtr<ID3D11Buffer> m_cb_mtsdf_correct;
    Microsoft::WRL::ComPtr<ID3D11Buffer> m_cb_mtsdf_draw;

    Microsoft::WRL::ComPtr<ID3D11Buffer> m_vec_vb;
    Microsoft::WRL::ComPtr<ID3D11Buffer> m_vec_ib;
    size_t                               m_vec_vb_cap = 0;
    size_t                               m_vec_ib_cap = 0;

    Microsoft::WRL::ComPtr<ID3D11Buffer> m_glyph_vb;
    size_t                               m_glyph_vb_cap = 0;

    Microsoft::WRL::ComPtr<ID3D11RasterizerState>   m_rs_msaa;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> m_ds_none;
    Microsoft::WRL::ComPtr<ID3D11BlendState>        m_bs_premul;
    Microsoft::WRL::ComPtr<ID3D11BlendState>        m_bs_opaque;
    Microsoft::WRL::ComPtr<ID3D11SamplerState>      m_samp_linear_clamp;

    // 4xMSAA FP16 Render Target + Non-MSAA Fallback Blit Target
    UINT                                          m_msaa_samples = 4;
    uint32_t                                      m_rt_width     = 0;
    uint32_t                                      m_rt_height    = 0;
    uint64_t                                      m_rt_bytes     = 0;
    Microsoft::WRL::ComPtr<ID3D11Texture2D>        m_msaa_color;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> m_msaa_color_rtv;
    Microsoft::WRL::ComPtr<ID3D11Texture2D>        m_resolved_color;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_resolved_color_srv;

    Microsoft::WRL::ComPtr<ID3D11Texture2D>           m_mtsdf_raw_tile;
    Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> m_mtsdf_raw_uav;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  m_mtsdf_raw_srv;

    Microsoft::WRL::ComPtr<ID3D11Texture2D>           m_mtsdf_atlas;
    Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> m_mtsdf_atlas_uav;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  m_mtsdf_atlas_srv;

    Microsoft::WRL::ComPtr<ID3D11Buffer>              m_seg_buf;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  m_seg_srv;
    size_t                                            m_seg_cap = 0;

    uint64_t                                      m_atlas_tick = 0;
    uint64_t                                      m_atlas_bytes = 0;
    std::unordered_map<uint64_t, AtlasSlot>       m_atlas_map;
    std::array<uint64_t, kAtlasSlots>             m_slot_owner{};
};

extern RenderCommandQueue* g_cmd_queue;
extern VectorGpuRenderer*  g_gpu_renderer;

}
