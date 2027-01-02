#pragma once

#include "common_compkit.hpp"
#include "command_queue.hpp"
#include "one_euro_filter.hpp"
#include "motion_grid.hpp"
#include "../../PublicSDK/aul2box_bus.hpp"
#include "../../PublicSDK/d3d11_state_guard.hpp"

namespace scomp {

using aul2box_bus::D3D11StateGuard;

// Central Direct3D 11 Zero-Copy HDR Temporal Optical Flow & Pro Compositing Engine for CompKit.aux2
// - STRICT D3D11 Thread Safety: ALL ID3D11DeviceContext calls execute strictly inside execute_command (func_proc_video)!
// - 34 Precompiled DXBC cs_5_0 compute shaders (0 ms runtime HLSL compile hitch).
// - McGuire 2012 Multi-Scale TileMax + NeighborMax RSMB Motion Blur.
// - True Bidirectional Optical-Flow Frame Synthesis (occlusion-aware forward/backward Retime).
// - IBK Pro Keyer w/ Auto-Iterative Clean-Plate, Edge-Extend & True Separable Gaussian BG Light-Wrap.
// - Multi-Spline Keyframeable Bezier Roto (8 shapes, boolean ops, per-edge feather) + 4-Point Perspective Planar Tracker.
// - Multi-Layer Depth-Peel Z-Defocus Bokeh w/ 8x8 Tile CoC Dilation & Cat's-Eye Optical Vignetting.
// - Zero-Stall Async 6-DOF Stabilizer (triple-buffered D3D11_MAP_FLAG_DO_NOT_WAIT staging ring).
// - PerfOpt v2 cooperative VRAM eviction + Aul2GpuTimerRing telemetry + Aul2Box_GetAovMeta export.
class CompGpuEngine {
public:
    static constexpr uint32_t kDynamicCbBytes  = 4096;
    static constexpr uint32_t kReduceBufBytes  = 64;
    static constexpr uint32_t kReduceRingSlots = 3;
    static constexpr uint32_t kPlanarBufBytes  = 64u * 24u + 16u; // 64 samples x 6 floats + 2 mean luma floats = 1552 bytes
    static constexpr uint32_t kPyrLevels       = 4;
    static constexpr size_t   kMaxStabCacheEntries = 256;

    CompGpuEngine() = default;
    ~CompGpuEngine() = default; // shutdown() MUST be called explicitly from UninitializePlugin()!

    CompGpuEngine(const CompGpuEngine&) = delete;
    CompGpuEngine& operator=(const CompGpuEngine&) = delete;

    bool execute_command(ID3D11Texture2D* obj_tex, uint64_t instance_key, int frame, double fps, const CompGpuCommand& cmd);

    // Thread-safe instance cleanup called from func_destroy (never touches D3D11DeviceContext directly!)
    // Low 48 bits are the creation UID, above it the operation and reference flag.
    static constexpr uint64_t kUidMask = (1ULL << 48) - 1;
    static constexpr uint64_t kCreated = 1ULL << 63;
    static constexpr uint64_t kReference = 1ULL << 62;
    void release_instance(uint64_t uid);

    // Thread-safe full VRAM cache clear (arms flush_vram_reclaim on next RenderVideoWorker frame!)
    uint64_t request_purge();

    // PerfOpt v2 cooperative memory-pressure eviction callback
    uint64_t evict_for_pressure(int pressure_level);

    // Enforce live Control Center flow_cache_mb budget immediately
    void trim_to_budget();

    void shutdown();

    ID3D11ShaderResourceView* get_last_flow_srv() const noexcept;
    bool get_aov_meta(uint32_t channel_id, Aul2AovMeta* out_meta) const noexcept;
    bool get_last_planar_corners(float out_corners[4][2]) const noexcept;

    uint64_t vram_used_bytes() const;
    uint64_t vram_budget_bytes() const noexcept { return flow_cache_budget_bytes(); }
    double   last_flow_ms() const noexcept { return m_last_flow_gpu_ms.load(std::memory_order_relaxed); }
    double   last_gpu_ms() const noexcept { return m_last_gpu_ms.load(std::memory_order_relaxed); }
    int      last_frame_readbacks() const noexcept { return m_last_frame_readbacks.load(std::memory_order_relaxed); }

private:
    struct GpuTex {
        Microsoft::WRL::ComPtr<ID3D11Texture2D>           tex;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  srv;
        Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> uav;
        uint32_t    width  = 0;
        uint32_t    height = 0;
        DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
        uint64_t    bytes  = 0;

        void reset() noexcept {
            uav.Reset();
            srv.Reset();
            tex.Reset();
            width = height = 0;
            format = DXGI_FORMAT_UNKNOWN;
            bytes  = 0;
        }
        explicit operator bool() const noexcept { return tex && srv && uav; }
    };

    struct PoolTexture {
        GpuTex   gpu;
        uint64_t last_tick = 0;
        bool     in_use    = false;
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

    struct AsyncReduceSlot {
        Microsoft::WRL::ComPtr<ID3D11Buffer> staging;
        uint64_t owner_key = 0;
        int      frame     = (std::numeric_limits<int>::min)();
        uint32_t width     = 0;
        uint32_t height    = 0;
        uint32_t stride    = 2;
        float    rhs_scale = 16.0f;
        bool     pending   = false;
        void reset() noexcept {
            staging.Reset();
            owner_key = 0;
            frame     = (std::numeric_limits<int>::min)();
            width = height = 0;
            stride    = 2;
            rhs_scale = 16.0f;
            pending   = false;
        }
    };

    struct AsyncReduceResult {
        int      frame     = (std::numeric_limits<int>::min)();
        uint32_t width     = 0;
        uint32_t height    = 0;
        uint32_t stride    = 2;
        float    rhs_scale = 16.0f;
        int32_t  raw[14]{};
        uint64_t tick      = 0;
    };

    struct PlanarMatrixRecord {
        uint64_t owner_key = 0ULL;
        uint64_t source_id = 0ULL;
        int32_t  scene_id  = 0;
        int64_t  object_id = 0;
        uint32_t reference = 0u;
        int      frame     = (std::numeric_limits<int>::min)();
        uint32_t width     = 0u;
        uint32_t height    = 0u;
        uint64_t last_tick = 0ULL;
        double   H[9]      = { 1,0,0, 0,1,0, 0,0,1 };
        float    corners[4][2]{};
    };

    struct FrameSlot {
        GpuTex color;
        GpuTex pyr[kPyrLevels];
        int    frame = (std::numeric_limits<int>::min)();
        bool   valid = false;
        bool   has_pyramid = false;

        uint64_t total_bytes() const noexcept {
            uint64_t b = color.bytes;
            for (uint32_t i = 0; i < kPyrLevels; ++i) b += pyr[i].bytes;
            return b;
        }
        void reset() noexcept {
            color.reset();
            for (uint32_t i = 0; i < kPyrLevels; ++i) pyr[i].reset();
            frame = (std::numeric_limits<int>::min)();
            valid = false;
            has_pyramid = false;
        }
    };

    struct VectorHistory {
        Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> uav;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
        DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
        uint64_t bytes = 0;
        uint32_t width = 0, height = 0, capacity = 0, count = 0;
        int last_frame = -1;
    };

    struct TemporalInstance {
        uint64_t key       = 0;
        uint32_t width     = 0;
        uint32_t height    = 0;
        uint64_t last_tick = 0;
        int      curr_idx  = 0;

        FrameSlot slots[2];
        FrameSlot older; // Optional predecessor for one-frame reverse retiming.

        GpuTex mosh_accum, mosh_prior;
        VectorHistory mosh_vectors;
        int mosh_source = -1;
        int mosh_mode = -1;
        int mosh_frame = 0;
        bool mosh_prior_valid = false;
        bool   mosh_valid = false;

        GpuTex svgf_color[2];
        GpuTex svgf_moments[2];
        int    svgf_idx        = 0;
        int    svgf_frame      = (std::numeric_limits<int>::min)();
        bool   svgf_valid      = false;
        bool   svgf_prev_valid = false;
        double svgf_ema_luma   = -1.0;
        double svgf_last_ratio = 1.0;

        StabilizerTrajectory stab;
        MotionGrid motion_grid;

        struct StabCacheEntry {
            int                  frame = (std::numeric_limits<int>::min)();
            uint64_t             param_hash = 0ULL;
            uint32_t             width = 0u;
            uint32_t             height = 0u;
            uint64_t             last_used_tick = 0ULL;
            float                inv_H[9]{};
            float                cb_grid[64][2]{};
            uint32_t             border_mode = 0u;
            uint32_t             overlay_mode = 0u;
            StabilizerTrajectory stab_snapshot;
            MotionGrid           grid_snapshot;
        };
        std::vector<StabCacheEntry> stab_cache;

        GpuTex sv_ref_color;
        GpuTex sv_uv[2];
        GpuTex sv_conf[2];
        int    sv_idx        = 0;
        int    sv_frame      = (std::numeric_limits<int>::min)();
        bool   sv_valid      = false;
        bool   sv_prev_valid = false;

        GpuTex lap_plate_b;
        bool   lap_b_valid = false;

        GpuTex ibk_bg_plate;
        bool   ibk_bg_valid = false;

        // 4-Point Perspective Planar Tracker state (pixel-space corners + cumulative 3x3 homography ref -> curr)
        bool     planar_init            = false;
        bool     planar_has_input_quad  = false;
        int      planar_ref_frame       = (std::numeric_limits<int>::min)();
        uint64_t planar_last_quad_rev   = 0ULL;
        float    planar_last_input_corners[4][2]{};
        double   planar_H[9] = { 1,0,0, 0,1,0, 0,0,1 };
        double   planar_corners[4][2]{};

        uint64_t total_bytes() const noexcept {
            return older.total_bytes() + slots[0].total_bytes() + slots[1].total_bytes() +
                   mosh_accum.bytes + mosh_prior.bytes + mosh_vectors.bytes +
                   svgf_color[0].bytes + svgf_color[1].bytes +
                   svgf_moments[0].bytes + svgf_moments[1].bytes +
                   sv_ref_color.bytes + sv_uv[0].bytes + sv_uv[1].bytes +
                   sv_conf[0].bytes + sv_conf[1].bytes +
                   lap_plate_b.bytes + ibk_bg_plate.bytes;
        }

        void reset_all() noexcept {
            slots[0].reset();
            slots[1].reset();
            older.reset();
            mosh_accum.reset();
            mosh_prior.reset();
            mosh_vectors = {};
            mosh_source = -1;
            mosh_mode = -1;
            mosh_prior_valid = false;
            mosh_valid = false;
            svgf_color[0].reset();
            svgf_color[1].reset();
            svgf_moments[0].reset();
            svgf_moments[1].reset();
            svgf_idx        = 0;
            svgf_frame      = (std::numeric_limits<int>::min)();
            svgf_valid      = false;
            svgf_prev_valid = false;
            svgf_ema_luma   = -1.0;
            svgf_last_ratio = 1.0;
            sv_ref_color.reset();
            sv_uv[0].reset();
            sv_uv[1].reset();
            sv_conf[0].reset();
            sv_conf[1].reset();
            sv_idx        = 0;
            sv_frame      = (std::numeric_limits<int>::min)();
            sv_valid      = false;
            sv_prev_valid = false;
            lap_plate_b.reset();
            lap_b_valid = false;
            ibk_bg_plate.reset();
            ibk_bg_valid = false;
            planar_init           = false;
            planar_has_input_quad = false;
            planar_ref_frame      = (std::numeric_limits<int>::min)();
            planar_last_quad_rev  = 0ULL;
            mat3_identity(planar_H);
            stab.reset();
            motion_grid = {};
            stab_cache.clear();
            width = height = 0;
        }
    };

    uint64_t flow_cache_budget_bytes() const noexcept;
    DXGI_FORMAT flow_texture_format() const noexcept;

    bool ensure_device_locked(ID3D11Device* dev);
    void release_device_resources_locked();
    bool create_gpu_tex_locked(uint32_t w, uint32_t h, DXGI_FORMAT fmt, GpuTex& out);
    uint64_t evict_lru_to_budget_locked(uint64_t incoming_bytes, uint64_t protect_instance_key);
    ScopedTex acquire_tex_locked(uint32_t w, uint32_t h, DXGI_FORMAT fmt, uint64_t protect_instance_key);

    bool upload_cb_locked(ID3D11DeviceContext* ctx, const void* data, size_t size_bytes);
    bool dispatch_cs_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11ComputeShader* cs,
        const void* cb_data, size_t cb_size,
        ID3D11ShaderResourceView* const* srvs, UINT num_srvs,
        ID3D11UnorderedAccessView* const* uavs, UINT num_uavs,
        uint32_t dispatch_w, uint32_t dispatch_h,
        bool bind_sampler,
        uint32_t group_x = 16u, uint32_t group_y = 16u);

    TemporalInstance* prepare_temporal_frame_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11Texture2D* src_tex, ID3D11ShaderResourceView* src_srv,
        uint64_t instance_key, uint32_t w, uint32_t h, int frame,
        bool& out_has_prev, bool& out_same_frame, bool keep_older = false, int max_gap = 1, bool pyramid = true);

    bool compute_flow_pair_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        const FrameSlot& src_slot, const FrameSlot& dst_slot,
        ID3D11UnorderedAccessView* out_flow_uav,
        ID3D11UnorderedAccessView* out_conf_uav,
        uint64_t protect_key, uint32_t w, uint32_t h);

    bool compute_optical_flow_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        TemporalInstance& inst, bool has_prev, uint32_t w, uint32_t h, int frame);

    // Zero-stall triple-buffered async flow reduction (D3D11_MAP_FLAG_DO_NOT_WAIT)
    void drain_async_reduction_ring_locked(ID3D11DeviceContext* ctx);
    void clear_async_reduction_owner_locked(uint64_t owner_key) noexcept;

    bool poll_async_reduction_locked(
        ID3D11DeviceContext* ctx, uint64_t owner_key,
        uint32_t expected_w, uint32_t expected_h, int cur_frame,
        int32_t out_raw[14], uint32_t& out_w, uint32_t& out_h, uint32_t& out_stride, float& out_rhs_scale);

    void submit_async_reduction_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11ShaderResourceView* luma_srv,
        ID3D11ShaderResourceView* flow_srv,
        ID3D11ShaderResourceView* conf_srv,
        uint64_t owner_key, uint32_t w, uint32_t h, int frame,
        bool use_irls, const Affine6DofDelta& pred);

    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> probe_external_depth_srv_locked(
        ID3D11Device* dev, int requested_source, uint32_t& out_depth_mode) const noexcept;

    bool run_rsmb_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11Texture2D* src_tex, ID3D11ShaderResourceView* src_srv,
        ID3D11UnorderedAccessView* dst_uav,
        uint64_t inst_key, uint32_t w, uint32_t h, int frame, const RsmbParams& p);

    bool run_retime_mosh_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11Texture2D* src_tex, ID3D11ShaderResourceView* src_srv,
        ID3D11UnorderedAccessView* dst_uav,
        uint64_t inst_key, uint32_t w, uint32_t h, int frame, double fps, const RetimeMoshParams& p, bool& preserve_input);

    bool run_svgf_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11Texture2D* src_tex, ID3D11ShaderResourceView* src_srv,
        ID3D11UnorderedAccessView* dst_uav,
        uint64_t inst_key, uint32_t w, uint32_t h, int frame, const SvgfParams& p);

    bool run_planar_stabilizer_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11Texture2D* src_tex, ID3D11ShaderResourceView* src_srv,
        ID3D11UnorderedAccessView* dst_uav,
        uint64_t inst_key, uint32_t w, uint32_t h, int frame, double fps, const StabilizerParams& p);

    bool run_ibk_keyer_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11Texture2D* src_tex, ID3D11ShaderResourceView* src_srv,
        ID3D11UnorderedAccessView* dst_uav,
        uint64_t inst_key, uint32_t w, uint32_t h, const IbkKeyerParams& p);

    bool run_bezier_roto_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
        uint32_t w, uint32_t h, int frame, uint64_t link_source_id, const BezierRotoParams& p);

    bool run_planar_track_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11Texture2D* src_tex, ID3D11ShaderResourceView* src_srv,
        ID3D11UnorderedAccessView* dst_uav,
        uint64_t inst_key, uint64_t source_id, uint32_t w, uint32_t h, int frame, const PlanarTrackParams& p);

    bool run_optical_flares_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
        uint32_t w, uint32_t h, const OpticalFlaresParams& p);

    bool run_z_defocus_locked(
        ID3D11Device* dev, ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
        uint32_t w, uint32_t h, int frame, const ZDefocusParams& p);

    bool run_smartvector_uv_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11Texture2D* src_tex, ID3D11ShaderResourceView* src_srv,
        ID3D11UnorderedAccessView* dst_uav,
        uint64_t inst_key, uint32_t w, uint32_t h, int frame, const SmartVectorParams& p);

    bool run_laplacian_blend_locked(
        ID3D11Device* dev, ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11Texture2D* src_tex, ID3D11ShaderResourceView* src_srv,
        ID3D11UnorderedAccessView* dst_uav,
        uint64_t inst_key, uint32_t w, uint32_t h, const LaplacianBlendParams& p,
        bool& preserve_input);

    mutable std::mutex m_gpu_mtx;

    Microsoft::WRL::ComPtr<ID3D11Device>              m_device;
    Microsoft::WRL::ComPtr<ID3D11Buffer>              m_cb_dynamic;
    Microsoft::WRL::ComPtr<ID3D11SamplerState>        m_samp_linear_clamp;

    Microsoft::WRL::ComPtr<ID3D11Buffer>              m_reduce_buf;
    Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> m_reduce_uav;
    AsyncReduceSlot                                   m_reduce_ring[kReduceRingSlots]{};
    uint32_t                                          m_reduce_write_idx = 0;
    std::unordered_map<uint64_t, AsyncReduceResult>   m_reduce_mailbox;

    Microsoft::WRL::ComPtr<ID3D11Buffer>              m_planar_buf;
    Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> m_planar_uav;
    Microsoft::WRL::ComPtr<ID3D11Buffer>              m_planar_staging;

    Microsoft::WRL::ComPtr<ID3D11Texture2D>           m_dummy_rgba_tex;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  m_dummy_rgba_srv;
    Microsoft::WRL::ComPtr<ID3D11Texture3D>           m_dummy_stbn_tex;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  m_dummy_stbn_srv;

    // 34 Precompiled DXBC cs_5_0 compute shaders
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_luma_extract;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_pyramid_down;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_flow_lk_refine;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_flow_smooth;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_flow_reduce;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_planar_track_sample;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_rsmb_tile_max;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_rsmb_neighbor_max;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_rsmb_blur;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_flow_retime_mosh;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_planar_warp;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_svgf_temporal;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_svgf_atrous;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_ibk_cleanplate_init;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_ibk_cleanplate_stack;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_ibk_matte;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_ibk_edge_extend;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_ibk_gauss_h;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_ibk_gauss_v;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_ibk_refine_wrap;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_bezier_roto;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_optical_flares;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_zdefocus_coc;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_zdefocus_tile_coc;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_zdefocus_dilate_coc;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_zdefocus_bokeh;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_smartvector_init;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_smartvector_advect;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_smartvector_resolve;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_lap_prep_inputs;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_lap_reduce_h;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_lap_reduce_v;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_lap_blend_band;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_lap_reconstruct;

    GpuTex m_shared_flow;
    GpuTex m_shared_conf;
    Aul2AovMeta m_flow_meta{};
    bool        m_has_flow_meta = false;

    // Published 4-point planar homographies keyed by PlanarTrack instance owner_key
    // (filtered strictly by scene_id, object/source_id, reference flag, and dimensions)
    std::unordered_map<uint64_t, PlanarMatrixRecord> m_planar_records;

    Aul2GpuTimerRing    m_gpu_timer;
    std::atomic<double> m_last_gpu_ms{ 0.0 };
    std::atomic<double> m_last_flow_gpu_ms{ 0.0 };
    std::atomic<double> m_last_flow_cpu_ms{ 0.0 };
    std::atomic<int>    m_last_frame_readbacks{ 0 };
    int                 m_frame_draws     = 0;
    int                 m_frame_readbacks = 0;
    bool                m_flow_computed_this_frame = false;

    std::vector<std::unique_ptr<PoolTexture>>                       m_pool;
    std::unordered_map<uint64_t, std::unique_ptr<TemporalInstance>> m_instances;
    uint64_t          m_tick            = 0;
    uint64_t          m_vram_used_bytes = 0;
    std::atomic<bool> m_pending_flush{ false };
};

extern CompCommandQueue* g_cmd_queue;
extern CompGpuEngine*    g_gpu_engine;

} // namespace scomp
