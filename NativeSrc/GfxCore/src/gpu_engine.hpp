#pragma once
#include "../../PublicSDK/gfxcore_render_api.h"

#include "common_gfxcore.hpp"
#include <d3d11_1.h>
#include <DirectXMath.h>
#include "command_queue.hpp"
#include "../../PublicSDK/aul2box_bus.hpp"

namespace aul2box_bus {
class D3D11StateGuard;
}

#include "lens_textures.hpp"
#include "frame_pool.hpp"
namespace gfxcore {

using aul2box_bus::D3D11StateGuard;

void ensure_bus_registered() noexcept;

// - Exclusively executes D3D11 commands inside proc_video (RenderVideoWorker)
// - NEVER stores a persistent ID3D11DeviceContext* across calls
// - NEVER releases D3D11 COM objects inside static destructors or DllMain
// - Wired into PerfOpt v2 cooperative bus: Aul2GpuTimerRing, PerfOpt_ReportGpuMetrics, VRAM eviction
// - Triple-buffered non-blocking fluid staging ring (ZERO blocking Map(READ, 0) stalls!)
// - 2-pass separable LDS structure-tensor + compact 8-sector adaptive Kuwahara (<=49 reads/px)
// - Up to 8-cascade dynamic 2D Radiance Cascades GI with exterior-only ceil(log2) JFA
class GpuEngine {
public:
    static constexpr int      kMaxLutSlots       = 16;
    static constexpr size_t   kMaxFluidSims      = 16;
    static constexpr uint32_t kShaderCount       = 17;
    static constexpr uint32_t kDynamicCbBytes    = 4096;
    static constexpr GpuOp    kOpHistoryPush     = static_cast<GpuOp>(0x1001u);
    static constexpr GpuOp    kOpHistoryFetch    = static_cast<GpuOp>(0x1002u);
    static constexpr GpuOp    kOpParamCacheStore = static_cast<GpuOp>(0x1003u);
    static constexpr GpuOp    kOpParamCacheFetch = static_cast<GpuOp>(0x1004u);

    bool execute_script(FILTER_PROC_VIDEO* video, const ScriptShader& pass, const GfxCorePassV1* raw=nullptr);
    bool draw_sprites(FILTER_PROC_VIDEO* video, const GpuCommand& cmd, const OBJECT_IMAGE_PARAM* pose=nullptr,
                      const DirectX::XMFLOAT4X4* group=nullptr,unsigned output_blend=0);
    bool blur_image(FILTER_PROC_VIDEO* video, int rx, int ry, GpuOp op, const GpuCommand* glow=nullptr);
    inline bool resize_canvas(FILTER_PROC_VIDEO* video, const GpuCommand& cmd);
    GpuEngine() = default;
    ~GpuEngine() = default; // shutdown() MUST be called explicitly from UninitializePlugin()!

    GpuEngine(const GpuEngine&) = delete;
    GpuEngine& operator=(const GpuEngine&) = delete;

    bool set_lut3d_cpu(int slot, int size, std::vector<float>&& rgba_data);

    void     clear_vram_cache();
    uint64_t evict_vram(int pressure_level);
    uint64_t trim_to_budget();

    void shutdown();

    bool execute_command(ID3D11Texture2D* obj_tex, int frame, const GpuCommand& cmd);

    bool gpu_history_push(uint64_t key_u64, int64_t frame_idx, uint32_t max_frames, ID3D11Texture2D* src_tex);
    bool gpu_history_fetch(uint64_t key_u64, int64_t target_frame_idx, ID3D11Texture2D* dst_tex);
    bool gpu_history_has(uint64_t key_u64, int64_t target_frame_idx, uint32_t w = 0, uint32_t h = 0) const;

    bool            param_cache_store(uint64_t shader_hash, uint64_t input_hash,
                                      const void* cb_data, size_t cb_size, ID3D11Texture2D* src_tex);
    bool            param_cache_fetch(uint64_t shader_hash, uint64_t input_hash,
                                      const void* cb_data, size_t cb_size, ID3D11Texture2D* dst_tex);
    ParamCacheStats param_cache_stats() const noexcept;
    uint64_t        clear_param_cache(bool reset_stats = false);

    uint64_t vram_used_bytes() const;
    int      active_fluid_count() const;
    int      fluid_frame(int64_t id, uint32_t w, uint32_t h, bool paired, bool multigrid) const;
    int      loaded_lut_count() const;
    uint32_t last_rc_cascades() const noexcept;
    ID3D11ShaderResourceView* get_stbn_srv() const noexcept;
    bool     get_aov_meta(uint32_t channel_id, Aul2AovMeta* out_meta) const noexcept;

private:
    bool run_lens(ID3D11Device*,ID3D11DeviceContext*,ID3D11ShaderResourceView*,
                  ID3D11Texture2D*,const D3D11_TEXTURE2D_DESC&,int radius);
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

    class ScopedTex {
    public:
        ScopedTex() = default;
        ScopedTex(PoolTexture* p) noexcept : m_ptr(p) {}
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

    struct FluidCpuSnapshot {
        int      frame     = -1;
        uint64_t bytes     = 0;
        std::vector<uint8_t> vel_fp16;
        std::vector<uint8_t> dye_fp16;
        std::vector<uint8_t> press_fp16;
    };

    struct FluidStagingSlot {
        int  frame   = -1;
        bool pending = false;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> vel_stg;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> dye_stg;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> press_stg;
    };

    struct FluidSimState {
        static constexpr int      kSnapInterval      = 16;
        static constexpr size_t   kMaxSnapshots      = 16;
        static constexpr uint32_t kStagingRingSlots  = 3u;
        static constexpr uint64_t kMaxSnapBudgetB    = 64ULL * 1024ULL * 1024ULL;

        int64_t  sim_id     = 0;
        uint32_t width      = 0;
        uint32_t height     = 0;
        uint64_t bytes      = 0;
        uint64_t last_tick  = 0;
        int      last_frame = -1;
        bool     paired = false;
        bool     multigrid = false;
        bool     in_use     = false;

        Microsoft::WRL::ComPtr<ID3D11Texture2D>           vel_tex[2];
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  vel_srv[2];
        Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> vel_uav[2];

        Microsoft::WRL::ComPtr<ID3D11Texture2D>           dye_tex[2];
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  dye_srv[2];
        Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> dye_uav[2];

        Microsoft::WRL::ComPtr<ID3D11Texture2D>           press_tex[2];
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  press_srv[2];
        Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> press_uav[2];

        Microsoft::WRL::ComPtr<ID3D11Texture2D>           curl_tex;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  curl_srv;
        Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> curl_uav;

        Microsoft::WRL::ComPtr<ID3D11Texture2D>           div_tex;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  div_srv;
        Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> div_uav;

        // Triple-buffered non-blocking async staging ring (ZERO blocking Map(READ, 0) stalls!)
        std::array<FluidStagingSlot, kStagingRingSlots> staging_ring{};
        uint32_t staging_write_idx = 0;

        int vel_idx   = 0;
        int dye_idx   = 0;
        int press_idx = 0;

        std::vector<FluidCpuSnapshot> snapshots;
        uint64_t snap_bytes = 0;
    };

    struct LutCpuSlot {
        int                size       = 0;
        uint64_t           generation = 0;
        std::vector<float> rgba;
    };

    struct LutGpuSlot {
        int      size       = 0;
        uint64_t generation = 0;
        uint64_t bytes      = 0;
        Microsoft::WRL::ComPtr<ID3D11Texture3D>          tex;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
    };

    bool     ensure_device_locked(ID3D11Device* dev);
    void     release_device_resources_locked();
    uint64_t clear_vram_pool_locked();
    void     evict_vram_to_budget_locked(uint64_t incoming_bytes);

    ScopedTex acquire_tex_locked(uint32_t w, uint32_t h, DXGI_FORMAT fmt);
    bool create_tex2d_srv_uav(
        ID3D11Device* dev, uint32_t w, uint32_t h, DXGI_FORMAT fmt,
        Microsoft::WRL::ComPtr<ID3D11Texture2D>& out_tex,
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>& out_srv,
        Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView>& out_uav);

    bool upload_cb_locked(ID3D11DeviceContext* ctx, const void* data, size_t size_bytes);
    void dispatch_cs_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11ComputeShader* cs,
        const void* cb_data, size_t cb_size,
        ID3D11ShaderResourceView* const* srvs, UINT num_srvs,
        ID3D11UnorderedAccessView* const* uavs, UINT num_uavs,
        uint32_t width, uint32_t height,
        bool bind_sampler);

    FluidSimState* get_or_create_fluid_locked(ID3D11DeviceContext* ctx, int64_t sim_id, uint32_t w, uint32_t h, bool force_reset);
    void clear_fluid_gpu_locked(ID3D11DeviceContext* ctx, FluidSimState* st);
    bool ensure_fluid_staging_slot_locked(FluidSimState* st, FluidStagingSlot& slot);
    void harvest_fluid_snapshots_nonblocking_locked(ID3D11DeviceContext* ctx, FluidSimState* st);
    bool enqueue_fluid_snapshot_async_locked(ID3D11DeviceContext* ctx, FluidSimState* st, int frame);
    bool restore_fluid_snapshot_locked(ID3D11DeviceContext* ctx, FluidSimState* st, int target_frame);
    void ensure_lut3d_uploaded_locked(int slot, ID3D11ShaderResourceView** out_srv, uint32_t& out_size);

    bool run_jfa_sdf_internal(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11ShaderResourceView* src_srv,
        ID3D11UnorderedAccessView* out_color_uav,
        PoolTexture* sdf_out_tex,
        uint32_t w, uint32_t h,
        const JfaSdfParams& params,
        float luma_threshold,
        bool need_interior = true);

    bool run_radiance_cascades_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
        uint32_t w, uint32_t h, const RadianceCascadesParams& p);

    bool run_kawase_bloom_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
        uint32_t w, uint32_t h, const KawaseBloomParams& p,
        ScopedTex* out_hal_inner = nullptr,
        ScopedTex* out_hal_outer = nullptr);

    bool run_kuwahara_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
        uint32_t w, uint32_t h, const KuwaharaParams& p);

    bool run_fluid_step_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
        uint32_t w, uint32_t h, int frame, const FluidStepParams& p);

    bool run_agx_spectral_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
        uint32_t w, uint32_t h, int frame, const AgxSpectralParams& p,
        ID3D11ShaderResourceView* hal_inner_srv = nullptr,
        ID3D11ShaderResourceView* hal_outer_srv = nullptr);

    void ensure_script_scope_locked(ID3D11Device* dev);
    bool ensure_sampler_locked(ID3D11Device* dev,UINT index);
    bool ensure_sprite_buffers_locked(ID3D11Device* dev, bool colored, bool triangles, unsigned blend);

    struct ScriptState {
        // Keep the private binding state only. Never retain a host context
        // or any host texture between invocations. Reset on device change.
        bool tried_isolation=false;
        lens::TextureBank lensImages;
        Microsoft::WRL::ComPtr<ID3DDeviceContextState> isolated;
        Microsoft::WRL::ComPtr<ID3D11VertexShader> vertex;
        Microsoft::WRL::ComPtr<ID3D11VertexShader> sprite_vs;
        Microsoft::WRL::ComPtr<ID3D11PixelShader> sprite_ps[2];
        Microsoft::WRL::ComPtr<ID3D11InputLayout> sprite_layout[2];
        Microsoft::WRL::ComPtr<ID3D11BlendState> sprite_over[6];
        Microsoft::WRL::ComPtr<ID3D11Buffer> sprite_vb,sprite_ib;
        UINT sprite_vb_cursor=0;
        Microsoft::WRL::ComPtr<ID3D11ComputeShader> blur;
        Microsoft::WRL::ComPtr<ID3D11RasterizerState> raster,backface;
        Microsoft::WRL::ComPtr<ID3D11SamplerState> samplers[6];
        std::unordered_map<int,Microsoft::WRL::ComPtr<ID3D11PixelShader>> pixel;
        std::unordered_map<int,Microsoft::WRL::ComPtr<ID3D11ComputeShader>> compute;
    } scripts_;
    mutable std::mutex m_gpu_mtx;
    mutable std::mutex m_lut_cpu_mtx;

    Microsoft::WRL::ComPtr<ID3D11Device>        m_device;
    Microsoft::WRL::ComPtr<ID3D11Buffer>        m_cb_dynamic;
    Microsoft::WRL::ComPtr<ID3D11SamplerState>  m_samp_linear_clamp;

    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_jfa_seed;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_jfa_step;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_jfa_sdf;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_rc_cascade;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_rc_resolve;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_kawase_down;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_kawase_up;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_kuwahara_tensor_h;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_kuwahara_tensor_v;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_kuwahara;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_fluid_advect;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_fluid_proj;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_agx_spectral;

    Microsoft::WRL::ComPtr<ID3D11Texture3D>          m_dummy_lut3d_tex;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_dummy_lut3d_srv;
    Microsoft::WRL::ComPtr<ID3D11Texture2D>          m_dummy_black_2d_tex;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_dummy_black_2d_srv;
    Microsoft::WRL::ComPtr<ID3D11Texture3D>          m_stbn_tex;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_stbn_srv;

    aul2box_bus::Aul2GpuTimerRing                               m_gpu_timer;
    FrameHistoryRing                                            m_history_ring;
    ParamHashTextureCache                                       m_param_cache;
    std::vector<std::unique_ptr<PoolTexture>>                   m_scratch_pool;
    std::unordered_map<int64_t, std::unique_ptr<FluidSimState>> m_fluid_sims;
    std::array<LutCpuSlot, kMaxLutSlots>                        m_lut_cpu{};
    std::array<LutGpuSlot, kMaxLutSlots>                        m_lut_gpu{};

    uint64_t m_tick             = 0;
    uint64_t m_vram_used_bytes  = 0;
    uint64_t m_last_frame_id    = 0;
    double   m_last_gpu_ms      = 0.0;
    int      m_frame_dispatches = 0;
    uint32_t m_last_rc_cascades = 0;
    int      m_last_lut_slot    = -1;
    std::atomic<bool> m_pending_flush{ false };
};

extern CommandQueue* g_cmd_queue;
extern GpuEngine*    g_gpu_engine;

}
