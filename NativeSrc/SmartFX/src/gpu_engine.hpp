#pragma once

#include "common_smartfx.hpp"
#include "command_queue.hpp"
#include "dml_ort_engine.hpp"
#include "../../PublicSDK/aul2box_bus.hpp"
#include "../../PublicSDK/d3d11_state_guard.hpp"

namespace sai {

using aul2box_bus::D3D11StateGuard;

// - Unified PublicSDK D3D11StateGuard + PerfOpt v2 Cooperative VRAM Bus + Aul2GpuTimerRing
// - Zero-Copy D3D11<->D3D12 Shared NT-Handle DirectML Execution + GPU cs_pack_nchw/cs_unpack_nchw
// - SIMD AVX2/F16C-accelerated 3-slot Async Staging Ring Fallback (zero scalar FP32<->FP16 loops!)
// - 512px Overlap-Tiled 4K/8K Super-Resolution with Smooth Raised-Cosine Hanning Blending on GPU
// - Temporal EMA Percentile Range + Edge-Aware Bilateral Temporal Stabilization (cs_temporal_stab)
// - Multi-IO Video AI: RVM (recurrent r1..r4), RIFE (img0+img1+t), SAM2 (anchors), LaMa (image+mask)
// - Publishes cross-plugin zero-copy shared VRAM SRVs & Aul2AovMeta (Depth, Normal, Matte)!
class GpuEngine {
public:
    ID3D11ShaderResourceView* acquire_depth(ID3D11Device*, const Aul2RenderStamp*, Aul2DepthInfo*) const;

    static constexpr uint32_t kShaderCount      = 21;
    static constexpr uint32_t kDynamicCbBytes   = 4096;
    static constexpr uint32_t kStagingRingSlots = 3;

    GpuEngine() = default;
    ~GpuEngine() = default; // shutdown() MUST be called explicitly from UninitializePlugin()!

    GpuEngine(const GpuEngine&) = delete;
    GpuEngine& operator=(const GpuEngine&) = delete;

    bool execute_command(ID3D11Texture2D* obj_tex, int frame, const AiCommand& cmd, int64_t owner);

    // Cooperative VRAM eviction (PerfOpt v2 callback) & full host clear_cache purge
    uint64_t evict_vram(int pressure_level);
    void     clear_vram_cache();
    void     notify_settings_changed();
    void     shutdown();

    // Owning (AddRef'd under m_gpu_mtx) C-ABI Shared VRAM SRVs for cross-plugin zero-copy consumption.
    ID3D11ShaderResourceView* get_last_depth_srv() const;
    ID3D11ShaderResourceView* get_last_normal_srv() const;
    ID3D11ShaderResourceView* get_last_matte_srv() const;

    // Bus SDK v2 AOV Metadata query (channel_id: 0=Depth, 1=Normal, 2=Matte)
    bool get_aov_meta(uint32_t channel_id, Aul2AovMeta* out_meta) const;

    bool has_last_depth_srv() const;
    bool has_last_normal_srv() const;
    bool has_last_matte_srv() const;

    uint64_t        vram_used_bytes() const;
    double          last_gpu_time_ms() const;
    bool            last_ort_used_zerocopy() const noexcept { return m_ort.last_run_was_zerocopy(); }
    OrtCapabilities ort_capabilities();

    // Lightweight model inspection helper (no D3D11 work; safe from Lua script module)
    bool inspect_model_spec(const std::wstring& model_path, OrtModelSpec& out_spec);

private:
    Aul2RenderStamp m_depth_stamp{};
    struct PoolTexture {
        Microsoft::WRL::ComPtr<ID3D11Texture2D>           tex;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  srv;
        Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> uav;
        uint32_t    width     = 0;
        uint32_t    height    = 0;
        DXGI_FORMAT format    = DXGI_FORMAT_UNKNOWN;
        uint64_t    bytes     = 0;
        uint64_t    last_tick = 0;
        bool        in_use    = false;
    };

    struct SharedSurface {
        Microsoft::WRL::ComPtr<ID3D11Texture2D>           tex;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  srv;
        Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> uav;
        uint32_t    width    = 0;
        uint32_t    height   = 0;
        DXGI_FORMAT format   = DXGI_FORMAT_UNKNOWN;
        uint64_t    bytes    = 0;
        uint64_t    frame_id = 0;
        bool        valid    = false;
    };

    // 3-slot pinned async staging ring for fallback path when D3D12/DML zero-copy interop isn't available
    struct PackedStagingRing {
        Microsoft::WRL::ComPtr<ID3D11Texture2D>           gpu_tex;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  srv;
        Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> uav;
        Microsoft::WRL::ComPtr<ID3D11Texture2D>           staging[kStagingRingSlots];
        uint32_t tex_w       = 0;
        uint32_t tex_h       = 0;
        uint32_t cursor      = 0;
        bool     is_read     = true;
        uint64_t bytes       = 0;
    };

    struct TileRect {
        uint32_t x          = 0;
        uint32_t y          = 0;
        uint32_t w          = 0;
        uint32_t h          = 0;
        uint32_t edge_flags = 0; // Bit 0=left, 1=right, 2=top, 3=bottom
    };

    class ScopedTex {
    public:
        ScopedTex() = default;
        explicit ScopedTex(PoolTexture* p) noexcept : m_ptr(p) {}
        ~ScopedTex() noexcept { release(); }
        ScopedTex(ScopedTex&& o) noexcept : m_ptr(o.m_ptr) { o.m_ptr = nullptr; }
        ScopedTex& operator=(ScopedTex&& o) noexcept {
            if (this != &o) {
                release();
                m_ptr = o.m_ptr;
                o.m_ptr = nullptr;
            }
            return *this;
        }
        ScopedTex(const ScopedTex&) = delete;
        ScopedTex& operator=(const ScopedTex&) = delete;

        void release() noexcept {
            if (m_ptr) {
                m_ptr->in_use = false;
                m_ptr = nullptr;
            }
        }
        PoolTexture* get() const noexcept { return m_ptr; }
        PoolTexture* operator->() const noexcept { return m_ptr; }
        explicit operator bool() const noexcept { return m_ptr != nullptr; }

    private:
        PoolTexture* m_ptr = nullptr;
    };

    static std::vector<TileRect> build_tile_grid(
        uint32_t canvas_w, uint32_t canvas_h,
        uint32_t tile_w, uint32_t tile_h, uint32_t overlap);

    bool ensure_device_locked(ID3D11Device* dev);
    void release_device_resources_locked();
    void clear_transient_buffers_locked();
    void clear_vram_pool_locked();
    void evict_vram_to_budget_locked(uint64_t incoming_bytes);

    bool create_tex2d_srv_uav(
        ID3D11Device* dev, uint32_t w, uint32_t h, DXGI_FORMAT fmt,
        Microsoft::WRL::ComPtr<ID3D11Texture2D>& out_tex,
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>& out_srv,
        Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView>& out_uav);

    bool ensure_shared_surface_locked(SharedSurface& surf, uint32_t w, uint32_t h,
                                      DXGI_FORMAT fmt = DXGI_FORMAT_R16G16B16A16_FLOAT);
    void release_shared_surface_locked(SharedSurface& surf);
    bool ensure_staging_ring_locked(PackedStagingRing& ring, uint32_t elem_count, bool is_fp16, bool staging_read);
    void release_staging_ring_locked(PackedStagingRing& ring);

    ScopedTex acquire_tex_locked(uint32_t w, uint32_t h, DXGI_FORMAT fmt);
    bool upload_cb_locked(ID3D11DeviceContext* ctx, const void* data, size_t size_bytes);

    bool dispatch_cs_groups_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11ComputeShader* cs,
        const void* cb_data, size_t cb_size,
        ID3D11ShaderResourceView* const* srvs, UINT num_srvs,
        ID3D11UnorderedAccessView* const* uavs, UINT num_uavs,
        uint32_t gx, uint32_t gy, uint32_t gz,
        bool bind_sampler);

    bool dispatch_cs_2d_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11ComputeShader* cs,
        const void* cb_data, size_t cb_size,
        ID3D11ShaderResourceView* const* srvs, UINT num_srvs,
        ID3D11UnorderedAccessView* const* uavs, UINT num_uavs,
        uint32_t width, uint32_t height,
        bool bind_sampler);

    bool run_single_onnx_tile_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        const std::wstring& model_path,
        const OrtModelSpec& spec,
        ID3D11ShaderResourceView* src_srv,
        ID3D11ShaderResourceView* aux_srv,
        ID3D11UnorderedAccessView* dst_uav,
        uint32_t canvas_w, uint32_t canvas_h,
        const TileRect& tile, uint32_t overlap,
        uint32_t post_mode,
        bool imagenet_norm,
        uint32_t mask_mode,
        const float box_rect[4],
        const OrtRunExtras& extras);

    bool try_run_onnx_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        const std::wstring& model_path,
        ID3D11ShaderResourceView* src_srv,
        ID3D11ShaderResourceView* aux_srv,
        ID3D11UnorderedAccessView* dst_uav,
        uint32_t tex_w, uint32_t tex_h,
        uint32_t post_mode,
        bool imagenet_norm,
        bool allow_tiling,
        uint32_t tile_size,
        uint32_t tile_overlap,
        uint32_t mask_mode,
        const float box_rect[4],
        const OrtRunExtras& extras);

    bool run_anime4k_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
        uint32_t w, uint32_t h, int frame, const Anime4KParams& p);

    bool run_depth_relight_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
        uint32_t w, uint32_t h, int frame, const DepthRelightParams& p);

    bool run_matting_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
        uint32_t w, uint32_t h, int frame, const SmartMattingParams& p);

    bool run_denoise_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
        uint32_t w, uint32_t h, int frame, const JointDenoiseParams& p);

    bool run_frame_interp_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
        uint32_t w, uint32_t h, int frame, const FrameInterpParams& p);

    bool run_inpaint_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
        uint32_t w, uint32_t h, int frame, const InpaintParams& p);

    mutable std::mutex m_gpu_mtx;
    std::atomic<bool>  m_pending_flush{ false };

    Microsoft::WRL::ComPtr<ID3D11Device>       m_device;
    Microsoft::WRL::ComPtr<ID3D11Buffer>       m_cb_dynamic;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> m_samp_linear_clamp;

    // Multi-slot GPU-resident EMA percentile depth range buffer (8 slots * {curr, prev} + 1 matte slot = 17 float4)
    static constexpr uint32_t kDepthEmaSlots = 8u;
    Microsoft::WRL::ComPtr<ID3D11Buffer>              m_depth_ema_buf;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  m_depth_ema_srv;
    Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> m_depth_ema_uav;

    // 21 Precompiled DXBC cs_5_0 compute shaders
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_anime4k_feat;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_anime4k_recon;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_depth_cues;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_depth_blur_h;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_depth_blur_v;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_depth_refine;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_depth_relight;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_matte_border;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_matte_salience;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_guided_ab;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_guided_apply;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_denoise_guide;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_joint_nlm;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_pack_nchw;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_unpack_nchw;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_depth_ema_range;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_tile_clear;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_tile_finalize;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_temporal_stab;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_frame_interp_fb;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_inpaint_fb;

    // Shared cross-plugin AOV surfaces
    SharedSurface m_shared_depth;
    SharedSurface m_shared_normal;
    SharedSurface m_shared_matte;

    // Publish AOVs separately. Never advance history twice at the same time.
    struct HistoryOwner {
        int64_t effect = 0, object = 0;
        int32_t scene = 0;
        uint32_t reference = 0;
        bool operator==(const HistoryOwner&) const = default;
    };
    struct History {
        AiOp op = AiOp::None;
        HistoryOwner owner{};
        int frame = -1;
        uint64_t tick = 0;
        std::wstring model;
        DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
        SharedSurface prev, next, prev_guide, next_guide;
    };
    struct DepthEmaSlot {
        HistoryOwner owner{};
        int          last_frame = -1000000;
        uint32_t     width      = 0;
        uint32_t     height     = 0;
        std::wstring model;
        uint64_t     tick       = 0;
        bool         valid      = false;
    };
    History      m_history[8];
    DepthEmaSlot m_depth_ema_slots[kDepthEmaSlots];
    HistoryOwner m_owner{};
    DXGI_FORMAT  m_input_format = DXGI_FORMAT_UNKNOWN;
    uint32_t     find_depth_ema_slot_locked(const std::wstring& model, uint32_t w, uint32_t h, int frame, bool force_reset, uint32_t& out_reset_mode);
    void         drop_history_locked(History& h);
    History&     history_locked(AiOp op, int frame, uint32_t w, uint32_t h,
                                const std::wstring& model, bool reset);

    // Fallback 3-slot async staging rings (used only when D3D12/DML zero-copy interop isn't available)
    PackedStagingRing m_staging_in[2];
    PackedStagingRing m_staging_out;

    std::vector<std::unique_ptr<PoolTexture>> m_scratch_pool;
    uint64_t m_tick            = 0;
    uint64_t m_vram_used_bytes = 0;

    // Hardware GPU timestamp query ring (Bus SDK v2) & per-frame telemetry counters
    Aul2GpuTimerRing m_gpu_timer;
    int              m_frame_dispatches = 0;
    int              m_frame_readbacks  = 0;

    DmlOrtEngine m_ort;
};

extern CommandQueue* g_cmd_queue;
extern GpuEngine*    g_gpu_engine;

} // namespace sai
