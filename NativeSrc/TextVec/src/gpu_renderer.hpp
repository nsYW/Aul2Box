#pragma once

#include "vector_types.hpp"
#include "svg_engine.hpp"
#include "lottie_engine.hpp"
#include "typo_mtsdf.hpp"
#include "stroke_split.hpp"
#include "../../PublicSDK/aul2box_bus.hpp"
#include "../../PublicSDK/d3d11_state_guard.hpp"

namespace textvec {

using aul2box_bus::D3D11StateGuard;

class VectorGpuRenderer {
public:
    VectorGpuRenderer() = default;
    ~VectorGpuRenderer() { shutdown(); }

    VectorGpuRenderer(const VectorGpuRenderer&) = delete;
    VectorGpuRenderer& operator=(const VectorGpuRenderer&) = delete;

    FileInfoSummary get_file_info_cpu(const std::wstring& path);

    std::shared_ptr<const StrokeSplitData> split_text_strokes_cpu(
        const std::wstring& text,
        const std::wstring& font_name,
        float               font_size,
        float               weight,
        bool                italic,
        int                 split_mode);

    bool render_stroke_units_cpu(
        uint8_t*                   dst_rgba,
        int                        w,
        int                        h,
        const std::wstring&        text,
        const std::wstring&        font_name,
        float                      font_size,
        float                      weight,
        bool                       italic,
        int                        split_mode,
        uint8_t                    base_r,
        uint8_t                    base_g,
        uint8_t                    base_b,
        const StrokeUnitTransform* xforms,
        size_t                     xform_count,
        float                      origin_x = 0.0f,
        float                      origin_y = 0.0f);

    int cached_stroke_split_count() const noexcept;

    bool render(ID3D11Texture2D* target_tex, const VectorRequest& req);

    // Cache purge (sets pending hazard-unbind + Flush() and releases transient pools)
    void clear_cache();

    // Hot-apply Control Center settings (atlas tile size flush & glyph cache LRU trim)
    void apply_settings();

    // Cooperative memory eviction for PerfOpt v2 Bus (returns estimated freed bytes)
    uint64_t evict_memory(bool hard);

    // Deterministic teardown (called in UninitializePlugin(), NEVER in DllMain!)
    void shutdown();

    uint64_t vram_used_bytes() const noexcept;
    int      msaa_sample_count() const noexcept;
    int      cached_glyph_count() const noexcept;
    int      cached_file_count() const noexcept;
    int      atlas_bake_count() const noexcept;
    int      atlas_evict_count() const noexcept;
    int      svg_tess_count() const noexcept;
    int      svg_cache_hits() const noexcept;
    double   last_gpu_ms() const noexcept;
    bool     dwrite_available() noexcept;
    bool     varfont_available() noexcept;
    bool     colr_available() noexcept;
    bool     colrv1_available() noexcept;

private:
    static constexpr uint32_t kMaxAtlasSlots   = kMtsdfMaxAtlasSlots; // up to 4096 slots on 2048x2048 @ 32px
    static constexpr size_t   kMaxMaskDepth    = 4;
    static constexpr size_t   kMaxStaticMeshes = 16;

    struct CachedSvg {
        FileStamp   stamp{};
        uint64_t    tick = 0;
        VectorScene scene;
    };

    struct CachedInlineSvg {
        uint64_t    hash = 0;
        uint64_t    tick = 0;
        std::string source;
        VectorScene scene;
    };

    struct CachedLottie {
        FileStamp                       stamp{};
        uint64_t                        tick = 0;
        std::shared_ptr<LottieDocument> doc;
    };

    struct StaticMeshKey {
        uint64_t src_hash   = 0;
        uint64_t stamp_hi   = 0;
        uint64_t stamp_lo   = 0;
        uint32_t width      = 0;
        uint32_t height     = 0;
        uint32_t precision  = 1;
        uint32_t fbits[14]  = {};

        bool operator==(const StaticMeshKey& o) const noexcept {
            return src_hash == o.src_hash && stamp_hi == o.stamp_hi && stamp_lo == o.stamp_lo &&
                   width == o.width && height == o.height && precision == o.precision &&
                   std::memcmp(fbits, o.fbits, sizeof(fbits)) == 0;
        }
    };

    struct StaticMeshKeyHash {
        size_t operator()(const StaticMeshKey& k) const noexcept {
            uint64_t h = 14695981039346656037ULL;
            auto mix = [&](uint64_t v) { h ^= v; h *= 1099511628211ULL; };
            mix(k.src_hash);
            mix(k.stamp_hi);
            mix(k.stamp_lo);
            mix((static_cast<uint64_t>(k.width) << 32u) | k.height);
            mix(k.precision);
            for (uint32_t b : k.fbits) mix(b);
            return static_cast<size_t>(h);
        }
    };

    struct CachedStaticMesh {
        uint64_t                           tick      = 0;
        uint64_t                           gpu_bytes = 0;
        std::vector<DrawBatchGPU>          batches;
        Microsoft::WRL::ComPtr<ID3D11Buffer> vb;
        Microsoft::WRL::ComPtr<ID3D11Buffer> ib;
    };

    struct AtlasSlot {
        uint64_t key      = 0;
        uint32_t slot_idx = 0;
        float    u0 = 0.0f, v0 = 0.0f, u1 = 0.0f, v1 = 0.0f;
    };

    struct MaskLayerPair {
        Microsoft::WRL::ComPtr<ID3D11Texture2D>          msaa_content;
        Microsoft::WRL::ComPtr<ID3D11RenderTargetView>   rtv_content;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv_content;

        Microsoft::WRL::ComPtr<ID3D11Texture2D>          msaa_matte;
        Microsoft::WRL::ComPtr<ID3D11RenderTargetView>   rtv_matte;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv_matte;

        uint64_t bytes = 0;

        void reset() noexcept {
            msaa_content.Reset(); rtv_content.Reset(); srv_content.Reset();
            msaa_matte.Reset();   rtv_matte.Reset();   srv_matte.Reset();
            bytes = 0;
        }
    };

    struct ResolveScratch;
    struct ResolveFallback {
        Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
    };

    bool ensure_device_locked(ID3D11Device* dev);
    bool ensure_render_targets_locked(uint32_t width, uint32_t height);
    bool ensure_mask_layer_locked(size_t depth);
    bool ensure_mtsdf_atlas_locked();
    bool ensure_dynamic_vb_ib_locked(size_t vb_bytes, size_t ib_bytes);
    bool ensure_glyph_vb_locked(size_t vb_bytes);
    bool ensure_seg_buf_locked(size_t seg_count);
    void release_rt_resources_locked();
    void release_static_mesh_cache_locked();
    void release_device_resources_locked();

    void atlas_reset_lru_locked();
    void atlas_trim_to_cap_locked(uint32_t max_entries);
    void lru_detach_locked(uint32_t slot_idx) noexcept;
    void lru_push_front_locked(uint32_t slot_idx) noexcept;
    void lru_touch_locked(uint32_t slot_idx) noexcept;

    static bool update_cb(ID3D11DeviceContext* ctx, ID3D11Buffer* cb, const void* data, size_t bytes);
    static StaticMeshKey build_static_mesh_key(
        uint64_t src_hash, const FileStamp& stamp, uint32_t width, uint32_t height,
        const PathModifierParams& mods, float pos_x, float pos_y, float scale,
        float rotate_deg, float hdr_boost, float opacity) noexcept;

    bool load_or_get_svg_cpu(const std::wstring& path, VectorScene& out_scene, FileStamp* out_stamp = nullptr, uint64_t* out_key_hash = nullptr);
    bool parse_or_get_svg_text_cpu(const std::string& svg_text, VectorScene& out_scene, uint64_t* out_key_hash = nullptr);
    std::shared_ptr<LottieDocument> load_or_get_lottie_cpu(const std::wstring& path);

    bool render_vector_mesh_buffers_locked(
        ID3D11DeviceContext*             ctx,
        D3D11StateGuard&                 guard,
        uint32_t                         width,
        uint32_t                         height,
        const std::vector<DrawBatchGPU>& batches,
        ID3D11Buffer*                    vb,
        ID3D11Buffer*                    ib,
        int&                             out_draws);

    bool render_vector_mesh_locked(
        ID3D11DeviceContext*     ctx,
        D3D11StateGuard&         guard,
        uint32_t                 width,
        uint32_t                 height,
        const TessellatedMesh2D& mesh,
        int&                     out_draws);

    bool bake_mtsdf_glyph_locked(
        ID3D11DeviceContext*              ctx,
        D3D11StateGuard&                  guard,
        const MtsdfGlyphGeometry&         geom,
        std::array<bool, kMaxAtlasSlots>& pinned,
        uint32_t                          effective_cap,
        AtlasSlot&                        out_slot);

    bool render_mtsdf_text_locked(
        ID3D11DeviceContext*    ctx,
        D3D11StateGuard&        guard,
        uint32_t                width,
        uint32_t                height,
        const MtsdfTextRequest& req,
        int&                    out_draws);

    mutable std::mutex                                m_cpu_mtx;
    uint64_t                                          m_cpu_tick = 0;
    std::unordered_map<std::wstring, CachedSvg>       m_svg_cache;
    std::unordered_map<uint64_t, CachedInlineSvg>     m_svg_text_cache;
    std::unordered_map<std::wstring, CachedLottie>    m_lottie_cache;

    TypographyEngine  m_typo;
    StrokeSplitEngine m_stroke_split;

    mutable std::mutex        m_gpu_mtx;
    std::atomic<bool>         m_pending_flush{ false };
    Microsoft::WRL::ComPtr<ID3D11Device> m_device;
    bool                      m_device_ready = false;

    aul2box_bus::Aul2GpuTimerRing m_gpu_timer;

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
    Microsoft::WRL::ComPtr<ID3D11Buffer> m_cb_blit_mask;

    Microsoft::WRL::ComPtr<ID3D11Buffer> m_vec_vb;
    Microsoft::WRL::ComPtr<ID3D11Buffer> m_vec_ib;
    size_t                               m_vec_vb_cap = 0;
    size_t                               m_vec_ib_cap = 0;

    Microsoft::WRL::ComPtr<ID3D11Buffer> m_glyph_vb;
    size_t                               m_glyph_vb_cap = 0;

    Microsoft::WRL::ComPtr<ID3D11RasterizerState>   m_rs_msaa;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> m_ds_none;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> m_ds_clip_write;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> m_ds_clip_intersect;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> m_ds_clip_test;
    Microsoft::WRL::ComPtr<ID3D11BlendState>        m_bs_premul;
    Microsoft::WRL::ComPtr<ID3D11BlendState>        m_bs_opaque;
    Microsoft::WRL::ComPtr<ID3D11BlendState>        m_bs_no_color;
    Microsoft::WRL::ComPtr<ID3D11SamplerState>      m_samp_linear_clamp;

    // 4xMSAA FP16 Render Target + 4xMSAA D24S8 Stencil + Lazy Mask Stack + Fallback Resolve
    UINT                                             m_msaa_samples = 4;
    uint32_t                                         m_rt_width     = 0;
    uint32_t                                         m_rt_height    = 0;
    uint64_t                                         m_rt_bytes     = 0;
    Microsoft::WRL::ComPtr<ID3D11Texture2D>          m_msaa_color;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView>   m_msaa_color_rtv;
    Microsoft::WRL::ComPtr<ID3D11Texture2D>          m_msaa_ds;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilView>   m_msaa_dsv;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_single_color_srv;
    std::array<ResolveFallback, 2>                   m_resolve_fallback{};
    std::array<MaskLayerPair, kMaxMaskDepth>         m_mask_layers{};

    // Hash-Keyed Static SVG Geometry + Immutable GPU VB/IB Cache
    uint64_t                                                                    m_static_mesh_tick  = 0;
    uint64_t                                                                    m_static_mesh_bytes = 0;
    std::unordered_map<StaticMeshKey, CachedStaticMesh, StaticMeshKeyHash>      m_static_mesh_cache;
    std::atomic<int>                                                            m_svg_tess_count{ 0 };
    std::atomic<int>                                                            m_svg_cache_hits{ 0 };

    // 2048x2048 Analytical 4-Channel MTSDF Atlas with O(1) Doubly-Linked LRU
    Microsoft::WRL::ComPtr<ID3D11Texture2D>           m_mtsdf_raw_tile;
    Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> m_mtsdf_raw_uav;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  m_mtsdf_raw_srv;

    Microsoft::WRL::ComPtr<ID3D11Texture2D>           m_mtsdf_atlas;
    Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> m_mtsdf_atlas_uav;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  m_mtsdf_atlas_srv;

    Microsoft::WRL::ComPtr<ID3D11Buffer>              m_seg_buf;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  m_seg_srv;
    size_t                                            m_seg_cap = 0;

    uint32_t                                      m_atlas_tile_size = 48;
    uint32_t                                      m_atlas_grid      = kMtsdfAtlasSize / 48;
    uint32_t                                      m_atlas_slots     = (kMtsdfAtlasSize / 48) * (kMtsdfAtlasSize / 48);
    uint64_t                                      m_atlas_bytes = 0;
    std::unordered_map<uint64_t, AtlasSlot>       m_atlas_map;
    std::array<uint64_t, kMaxAtlasSlots>          m_slot_owner{};
    std::array<int32_t, kMaxAtlasSlots>           m_lru_prev{};
    std::array<int32_t, kMaxAtlasSlots>           m_lru_next{};
    int32_t                                       m_lru_head = -1;
    int32_t                                       m_lru_tail = -1;
    std::vector<uint32_t>                         m_free_slots;
    std::atomic<int>                              m_atlas_bake_count{ 0 };
    std::atomic<int>                              m_atlas_evict_count{ 0 };
};

extern RenderCommandQueue* g_cmd_queue;
extern VectorGpuRenderer*  g_gpu_renderer;

}
