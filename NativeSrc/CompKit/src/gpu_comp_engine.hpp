#pragma once

#include "common_compkit.hpp"
#include "command_queue.hpp"
#include "one_euro_filter.hpp"

namespace scomp {

class D3D11StateGuard;

// Central Direct3D 11 Zero-Copy HDR Temporal Optical Flow & Pro Compositing Engine for CompKit.aux2
// - STRICT D3D11 Thread Safety: ALL ID3D11DeviceContext calls execute strictly inside execute_command (func_proc_video)!
// - 16 Precompiled DXBC cs_5_0 compute shaders (0 ms runtime HLSL compile hitch).
// - Per-instance persistent FP16 VRAM Frame History Ring (2-slot prev/curr color + 4-level luma pyramid + SVGF/Datamosh state).
// - Strict 256 MB LRU VRAM cap covering BOTH transient scratch pool AND persistent temporal history rings.
// - ClearState() + Flush() executed safely inside D3D11StateGuard on pool clear / LRU trim.
// - Cross-plugin zero-copy VRAM interop:
//     * Dynamically resolves Mesh3D_GetLastDepthSRV / SmartFX_GetLastDepthSRV (GetModuleHandleW + GetProcAddress, ZERO hard link!)
//     * Exports CompKit_GetLastFlowSRV() (RG16_FLOAT motion vector SRV) for downstream plugins!
class CompGpuEngine {
public:
    static constexpr uint32_t kDynamicCbBytes = 4096;
    static constexpr uint32_t kReduceBufBytes = 64;
    static constexpr uint32_t kPyrLevels      = 4;

    CompGpuEngine() = default;
    ~CompGpuEngine() = default; // shutdown() MUST be called explicitly from UninitializePlugin()!

    CompGpuEngine(const CompGpuEngine&) = delete;
    CompGpuEngine& operator=(const CompGpuEngine&) = delete;

    bool execute_command(ID3D11Texture2D* obj_tex, uint64_t instance_key, int frame, double fps, const CompGpuCommand& cmd);

    // Thread-safe instance cleanup called from func_destroy (never touches D3D11DeviceContext directly!)
    void release_instance(uint64_t instance_key);

    // Thread-safe full VRAM cache clear (arms ClearState()+Flush() on next RenderVideoWorker frame!)
    uint64_t request_purge();

    void shutdown();

    ID3D11ShaderResourceView* get_last_flow_srv() const noexcept;

    uint64_t vram_used_bytes() const;
    double   last_flow_ms() const noexcept { return m_last_flow_ms.load(std::memory_order_relaxed); }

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

    // Per-instance persistent FP16 VRAM Frame History Ring (2-slot prev/curr + pyramids + SVGF/Datamosh/Stabilizer)
    struct FrameSlot {
        GpuTex color;
        GpuTex pyr[kPyrLevels];
        int    frame = (std::numeric_limits<int>::min)();
        bool   valid = false;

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
        }
    };

    struct TemporalInstance {
        uint64_t key       = 0;
        uint32_t width     = 0;
        uint32_t height    = 0;
        uint64_t last_tick = 0;
        int      curr_idx  = 0;

        FrameSlot slots[2];

        // Lazily allocated effect-specific persistent FP16 history buffers
        GpuTex mosh_accum;
        bool   mosh_valid = false;

        GpuTex svgf_color[2];
        GpuTex svgf_moments[2];
        int    svgf_idx   = 0;
        bool   svgf_valid = false;
        double svgf_ema_luma = -1.0;

        StabilizerTrajectory stab;

        GpuTex sv_ref_color;
        GpuTex sv_uv[2];
        GpuTex sv_conf[2];
        int    sv_idx   = 0;
        bool   sv_valid = false;

        GpuTex lap_plate_b;
        bool   lap_b_valid = false;

        uint64_t total_bytes() const noexcept {
            return slots[0].total_bytes() + slots[1].total_bytes() +
                   mosh_accum.bytes +
                   svgf_color[0].bytes + svgf_color[1].bytes +
                   svgf_moments[0].bytes + svgf_moments[1].bytes +
                   sv_ref_color.bytes + sv_uv[0].bytes + sv_uv[1].bytes +
                   sv_conf[0].bytes + sv_conf[1].bytes +
                   lap_plate_b.bytes;
        }

        void reset_all() noexcept {
            slots[0].reset();
            slots[1].reset();
            mosh_accum.reset();
            mosh_valid = false;
            svgf_color[0].reset();
            svgf_color[1].reset();
            svgf_moments[0].reset();
            svgf_moments[1].reset();
            svgf_idx = 0;
            svgf_valid = false;
            svgf_ema_luma = -1.0;
            sv_ref_color.reset();
            sv_uv[0].reset();
            sv_uv[1].reset();
            sv_conf[0].reset();
            sv_conf[1].reset();
            sv_idx = 0;
            sv_valid = false;
            lap_plate_b.reset();
            lap_b_valid = false;
            stab.reset();
            width = height = 0;
        }
    };

    bool ensure_device_locked(ID3D11Device* dev);
    void release_device_resources_locked();
    bool create_gpu_tex_locked(uint32_t w, uint32_t h, DXGI_FORMAT fmt, GpuTex& out);
    uint64_t evict_lru_to_budget_locked(uint64_t incoming_bytes, uint64_t protect_instance_key);
    ScopedTex acquire_tex_locked(uint32_t w, uint32_t h, DXGI_FORMAT fmt, uint64_t protect_instance_key);

    bool upload_cb_locked(ID3D11DeviceContext* ctx, const void* data, size_t size_bytes);
    void dispatch_cs_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11ComputeShader* cs,
        const void* cb_data, size_t cb_size,
        ID3D11ShaderResourceView* const* srvs, UINT num_srvs,
        ID3D11UnorderedAccessView* const* uavs, UINT num_uavs,
        uint32_t dispatch_w, uint32_t dispatch_h,
        bool bind_sampler);

    TemporalInstance* prepare_temporal_frame_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11Texture2D* src_tex, ID3D11ShaderResourceView* src_srv,
        uint64_t instance_key, uint32_t w, uint32_t h, int frame,
        bool& out_has_prev, bool& out_same_frame);

    bool compute_flow_pair_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        const FrameSlot& src_slot, const FrameSlot& dst_slot,
        ID3D11UnorderedAccessView* out_flow_uav,
        ID3D11UnorderedAccessView* out_conf_uav,
        uint64_t protect_key, uint32_t w, uint32_t h);

    bool compute_optical_flow_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        TemporalInstance& inst, bool has_prev, uint32_t w, uint32_t h);

    bool readback_flow_reduction_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11ShaderResourceView* luma_srv,
        ID3D11ShaderResourceView* flow_srv,
        ID3D11ShaderResourceView* conf_srv,
        uint32_t w, uint32_t h,
        bool use_irls, const SimilarityDelta& pred,
        int32_t out_raw[10]);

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
        uint64_t inst_key, uint32_t w, uint32_t h, int frame, const RetimeMoshParams& p);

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
        ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
        uint32_t w, uint32_t h, const IbkKeyerParams& p);

    bool run_bezier_roto_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
        uint32_t w, uint32_t h, const BezierRotoParams& p);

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
        uint64_t inst_key, uint32_t w, uint32_t h, const LaplacianBlendParams& p);

    mutable std::mutex m_gpu_mtx;

    Microsoft::WRL::ComPtr<ID3D11Device>              m_device;
    Microsoft::WRL::ComPtr<ID3D11Buffer>              m_cb_dynamic;
    Microsoft::WRL::ComPtr<ID3D11SamplerState>        m_samp_linear_clamp;

    Microsoft::WRL::ComPtr<ID3D11Buffer>              m_reduce_buf;
    Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> m_reduce_uav;
    Microsoft::WRL::ComPtr<ID3D11Buffer>              m_reduce_staging;

    Microsoft::WRL::ComPtr<ID3D11Texture2D>          m_dummy_rgba_tex;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_dummy_rgba_srv;
    Microsoft::WRL::ComPtr<ID3D11Texture3D>          m_dummy_stbn_tex;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_dummy_stbn_srv;

    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_luma_extract;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_pyramid_down;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_flow_lk_refine;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_flow_smooth;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_flow_reduce;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_rsmb_blur;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_flow_retime_mosh;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_planar_warp;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_svgf_temporal;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_svgf_atrous;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_ibk_matte;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_ibk_refine_wrap;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_bezier_roto;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_optical_flares;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_zdefocus_coc;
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

    std::vector<std::unique_ptr<PoolTexture>>                       m_pool;
    std::unordered_map<uint64_t, std::unique_ptr<TemporalInstance>> m_instances;
    uint64_t          m_tick            = 0;
    uint64_t          m_vram_used_bytes = 0;
    std::atomic<bool> m_pending_flush{ false };
    std::atomic<double> m_last_flow_ms{ 0.0 };
};

extern CompCommandQueue* g_cmd_queue;
extern CompGpuEngine*    g_gpu_engine;

}
