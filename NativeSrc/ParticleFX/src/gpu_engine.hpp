#pragma once

#include "common_volfx.hpp"
#include "command_queue.hpp"
#include "../../PublicSDK/frame_graph.hpp"
#include "../../PublicSDK/aul2box_bus.hpp"

namespace aul2box_bus {
class D3D11StateGuard;
}

namespace volfx {

using aul2box_bus::D3D11StateGuard;

// Central Direct3D 11 Zero-Copy HDR GPU Volumetric & 1M-Particle Engine
// - Exclusively executes D3D11 commands inside proc_video (RenderVideoWorker)
// - NEVER stores a persistent ID3D11DeviceContext* across calls
// - NEVER releases D3D11 COM objects in DllMain or static destructors
// - Deterministic timeline scrubbing up to 1M particles via zero-stall GPU compressed FP16 snapshot ring
// - 4-bit stable radix passes over 16-, 24- and 32-bit GPU keys
// - Live input-layer RGB+Alpha GPU active-pixel emission & 3D Depth-Buffer Collision
// - Dynamic 128^2..256^2 GPU 2D MLS-MPM with live RGB pixel-melting
// - Half-resolution depth/opacity-aware bilateral-upsampled volumetric clouds
class VolGpuEngine {
public:
    static constexpr uint32_t kShaderCount         = 38u; // Includes five lazily created draw shaders.
    static constexpr uint32_t kDynamicCbBytes      = 4096u;
    static constexpr size_t   kMaxParticleSims     = 8u;
    static constexpr uint32_t kGpuParticleBytes    = 64u;
    static constexpr uint32_t kPackedSnapBytes     = 48u;
    static constexpr uint32_t kSortEntryBytes      = 8u;
    static constexpr uint32_t kEmitSampleBytes     = 16u;
    static constexpr uint32_t kMaxEmitSamples      = 262144u;
    static constexpr uint32_t kMpmParticleBytes    = 80u;
    static constexpr uint32_t kMpmDefaultGridRes   = 256u;
    static constexpr uint32_t kMinMpmParticles     = 512u;
    static constexpr uint32_t kMaxMpmParticles     = 131072u;

    VolGpuEngine() = default;
    ~VolGpuEngine() = default; // shutdown() MUST be called explicitly from UninitializePlugin()!

    VolGpuEngine(const VolGpuEngine&) = delete;
    VolGpuEngine& operator=(const VolGpuEngine&) = delete;

    enum class SimKind : uint8_t {
        None = 0,
        Particles,
        Mpm2D,
        Both,
    };

    bool execute_command(ID3D11Texture2D* obj_tex, int frame, double obj_time, const VolCommand& cmd,
                         FILTER_PROC_VIDEO* video = nullptr, const Aul2ParticleStage* stage = nullptr,
                         bool* drawn = nullptr);

    void release_sim(int64_t sim_id, SimKind kind = SimKind::Both);

    // Deterministic VRAM pool & particle state clear (arms unbind+Flush on next frame)
    void clear_cache();

    // Cooperative PerfOpt v2 memory pressure eviction callback (returns bytes freed)
    uint64_t evict_for_pressure(int pressure_level);

    // Bus SDK v2 AOV metadata query
    bool get_aov_meta(uint32_t channel_id, Aul2AovMeta* out_meta) const noexcept;
    bool acquire_foreground(ID3D11Device*, const Aul2RenderStamp*, int32_t, Aul2ParticleForeground*) const;

    void shutdown();

    uint64_t vram_used_bytes() const;
    int      active_particle_sims() const;
    bool     has_external_depth_provider() const noexcept;
    double   last_gpu_ms() const noexcept { return m_last_gpu_ms.load(std::memory_order_relaxed); }

private:
    struct PoolTexture {
        Microsoft::WRL::ComPtr<ID3D11Texture2D>           tex;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  srv;
        Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> uav;
        Microsoft::WRL::ComPtr<ID3D11RenderTargetView>    rtv;
        uint32_t    width     = 0;
        uint32_t    height    = 0;
        uint32_t    mip_levels = 1;
        DXGI_FORMAT format    = DXGI_FORMAT_UNKNOWN;
        uint64_t    bytes     = 0;
        uint64_t    last_tick = 0;
        bool        in_use    = false;
    };

    class ScopedTex {
    public:
        ScopedTex() = default;
        explicit ScopedTex(PoolTexture* p) noexcept : m_ptr(p) {}
        ~ScopedTex() noexcept { release(); }
        ScopedTex(ScopedTex&& o) noexcept { *this = std::move(o); }
        explicit ScopedTex(aul2box::SurfaceLease&& slot) noexcept : m_lease(std::move(slot)) {
            m_borrowed.tex=m_lease->texture;
            m_borrowed.srv=m_lease->srv;
            m_borrowed.uav=m_lease->uav;
            m_borrowed.rtv=m_lease.rtv();
            m_ptr=&m_borrowed;
        }
        ScopedTex& operator=(ScopedTex&& o) noexcept {
            if (this != &o) {
                release();
                m_lease=std::move(o.m_lease);
                m_borrowed=std::move(o.m_borrowed);
                m_ptr=o.m_ptr==&o.m_borrowed ? &m_borrowed : o.m_ptr;
                o.m_ptr = nullptr;
            }
            return *this;
        }
        ScopedTex(const ScopedTex&) = delete;
        ScopedTex& operator=(const ScopedTex&) = delete;

        void release() noexcept {
            if (m_ptr) {
                if (m_ptr==&m_borrowed) {
                    m_borrowed={};
                    m_lease.reset();
                } else m_ptr->in_use = false;
                m_ptr = nullptr;
            }
        }
        PoolTexture* get() const noexcept { return m_ptr; }
        PoolTexture* operator->() const noexcept { return m_ptr; }
        explicit operator bool() const noexcept { return m_ptr != nullptr; }

    private:
        aul2box::SurfaceLease m_lease;
        PoolTexture m_borrowed;
        PoolTexture* m_ptr = nullptr;
    };

    struct GpuSnapshotSlot {
        int      frame = -1;
        bool     contact_volume = false;
        uint64_t contact_prefix = 0;
        int64_t  contact_anchor = -1; // Negative for legacy particle / MPM snapshots.
        uint64_t bytes = 0;
        Microsoft::WRL::ComPtr<ID3D11Buffer>              buf;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  srv;
        Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> uav;
    };

    struct ParticleSimState {
        static constexpr int      kSnapInterval    = 16;
        static constexpr size_t   kMaxSnapshots    = 4;
        static constexpr uint32_t kMaxSnapCount    = kMaxParticles;
        static constexpr uint64_t kMaxSnapBudgetB  = 144ULL * 1024ULL * 1024ULL;

        int64_t  sim_id         = 0;
        uint32_t particle_count = 0;
        uint64_t config_hash    = 0;
        uint64_t vram_bytes     = 0;
        uint64_t last_tick      = 0;
        int      last_frame     = -1;
        bool     in_use         = false;

        Microsoft::WRL::ComPtr<ID3D11Buffer>              pt_buf;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  pt_srv;
        Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> pt_uav;

        bool contact_slots_pinned = false;

        // Ping-pong sort buffers + radix sort histogram/spine buffers
        Microsoft::WRL::ComPtr<ID3D11Buffer>              sort_buf[2];
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  sort_srv[2];
        Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> sort_uav[2];

        Microsoft::WRL::ComPtr<ID3D11Buffer>              radix_hist_buf;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  radix_hist_srv;
        Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> radix_hist_uav;

        Microsoft::WRL::ComPtr<ID3D11Buffer>              radix_blk_buf;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  radix_blk_srv;
        Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> radix_blk_uav;
        Microsoft::WRL::ComPtr<ID3D11Buffer>              radix_cb[8];
        bool                                              radix_ready = false;

        std::vector<GpuSnapshotSlot> snapshots;
        uint64_t snap_bytes = 0;
    };

    struct MpmSimState {
        static constexpr int      kSnapInterval   = 16;
        static constexpr size_t   kMaxSnapshots   = 4;
        static constexpr uint32_t kMaxSnapCount   = kMaxMpmParticles;
        static constexpr uint64_t kMaxSnapBudgetB = 48ULL * 1024ULL * 1024ULL;

        int64_t  sim_id         = 0;
        uint32_t particle_count = 0;
        uint32_t grid_res       = kMpmDefaultGridRes;
        uint32_t splat_res      = kMpmDefaultGridRes * 2u;
        uint64_t config_hash    = 0;
        uint64_t vram_bytes     = 0;
        uint64_t last_tick      = 0;
        int      last_frame     = -1;
        bool     in_use         = false;

        Microsoft::WRL::ComPtr<ID3D11Buffer>              pt_buf;
        Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> pt_uav;

        Microsoft::WRL::ComPtr<ID3D11Buffer>              grid_buf;
        Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> grid_uav;

        Microsoft::WRL::ComPtr<ID3D11Buffer>              gvel_buf;
        Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> gvel_uav;

        Microsoft::WRL::ComPtr<ID3D11Buffer>              splat_buf;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  splat_srv;
        Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> splat_uav;

        std::vector<GpuSnapshotSlot> snapshots;
        uint64_t snap_bytes = 0;
    };

    bool ensure_device_locked(ID3D11Device* dev);
    void release_device_resources_locked();
    void clear_vram_pool_locked();
    void evict_vram_to_budget_locked(uint64_t incoming_bytes);
    bool ensure_emit_collector_locked();

    ScopedTex acquire_tex_locked(uint32_t w, uint32_t h, DXGI_FORMAT fmt, bool panorama = false, bool render = false);
    bool update_cb_locked(ID3D11DeviceContext* ctx, const void* data, size_t bytes);

    ParticleSimState* get_or_create_sim_locked(int64_t sim_id, uint32_t count);
    bool ensure_radix_buffers_locked(ParticleSimState& sim);
    void save_sim_snapshot_locked(ID3D11DeviceContext* ctx, D3D11StateGuard& guard, ParticleSimState& sim, int frame, const void* step_cb, size_t step_cb_bytes);
    bool restore_nearest_snapshot_locked(ID3D11DeviceContext* ctx, D3D11StateGuard& guard, ParticleSimState& sim, int target_frame, const void* step_cb, size_t step_cb_bytes);

    MpmSimState* get_or_create_mpm_sim_locked(int64_t sim_id, uint32_t count, uint32_t grid_res);
    void save_mpm_snapshot_locked(ID3D11DeviceContext* ctx, MpmSimState& sim, int frame);
    bool restore_nearest_mpm_snapshot_locked(ID3D11DeviceContext* ctx, MpmSimState& sim, int target_frame);

    bool collect_layer_pixels_locked(
        ID3D11DeviceContext* ctx,
        D3D11StateGuard& guard,
        ID3D11ShaderResourceView* src_srv,
        uint32_t src_w, uint32_t src_h,
        uint32_t& out_gw, uint32_t& out_gh);

    struct ExternalDepthRef {
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
        uint32_t source_type = 0u; // 0 = none, 1 = Mesh3D linear meters, 2 = SmartFX normalized (near=1..far=0)
        float    near_z      = 0.5f;
        float    far_z       = 16.0f;
    };

    ExternalDepthRef discover_external_depth_srv_locked(ID3D11Device* dev) const noexcept;

    bool run_grid_locked(ID3D11DeviceContext*, D3D11StateGuard&, FILTER_PROC_VIDEO*,
                         ID3D11Texture2D*, D3D11_TEXTURE2D_DESC&, ParticleField, int&);
    bool run_particles_locked(
        ID3D11Device* dev,
        ID3D11DeviceContext* ctx,
        D3D11StateGuard& guard,
        FILTER_PROC_VIDEO* video,
        ID3D11Texture2D* obj_tex,
        D3D11_TEXTURE2D_DESC& obj_desc,
        int frame,
        double obj_time,
        const ParticleParams& p,
        int& out_draws, const Aul2ParticleStage* stage, bool* drawn);

    bool run_radix_sort_locked(
        ID3D11DeviceContext* ctx,
        D3D11StateGuard& guard,
        ParticleSimState& sim,
        int& out_draws,
        uint32_t passes = 4u,
        ID3D11Buffer* indirect = nullptr,
        uint32_t offset = 0u);

    bool run_vol_clouds_locked(
        ID3D11Device* dev,
        ID3D11DeviceContext* ctx,
        D3D11StateGuard& guard,
        ID3D11ShaderResourceView* src_srv,
        ID3D11UnorderedAccessView* dst_uav,
        uint32_t w,
        uint32_t h,
        int frame,
        double obj_time,
        const VolCloudsParams& p,
        int& out_draws);

    bool run_vol_fire_smoke_locked(
        ID3D11Device* dev,
        ID3D11DeviceContext* ctx,
        D3D11StateGuard& guard,
        ID3D11ShaderResourceView* src_srv,
        ID3D11UnorderedAccessView* dst_uav,
        uint32_t w,
        uint32_t h,
        int frame,
        double obj_time,
        const VolFireSmokeParams& p,
        int& out_draws);

    bool run_vol_fog_rays_locked(
        ID3D11Device* dev,
        ID3D11DeviceContext* ctx,
        D3D11StateGuard& guard,
        ID3D11ShaderResourceView* src_srv,
        ID3D11UnorderedAccessView* dst_uav,
        uint32_t w,
        uint32_t h,
        int frame,
        double obj_time,
        const VolFogRaysParams& p,
        int& out_draws);

    bool run_mpm_2d_locked(
        ID3D11Device* dev,
        ID3D11DeviceContext* ctx,
        D3D11StateGuard& guard,
        ID3D11ShaderResourceView* src_srv,
        ID3D11UnorderedAccessView* dst_uav,
        uint32_t w,
        uint32_t h,
        int frame,
        double obj_time,
        const Mpm2DParams& p,
        int& out_draws);

    mutable std::mutex m_gpu_mtx;
    std::atomic<bool>  m_pending_flush{ false };
    std::atomic<double> m_last_gpu_ms{ 0.0 };
    uint64_t           m_vram_used_bytes = 0;
    uint64_t           m_tick            = 0;
    Aul2AovMeta        m_last_meta{};
    bool               m_has_meta        = false;
    uint64_t           m_device_gen      = 0;
    uint64_t           m_meta_device_gen = 0;

    aul2box_bus::Aul2GpuTimerRing m_gpu_timer;

    Microsoft::WRL::ComPtr<ID3D11Device>              m_device;
    bool                                              m_device_ready = false;
    Microsoft::WRL::ComPtr<ID3D11Buffer>              m_cb_dynamic;
    Microsoft::WRL::ComPtr<ID3D11Buffer>              m_cb_life_lut;
    Microsoft::WRL::ComPtr<ID3D11SamplerState>        m_samp_linear_clamp;
    Microsoft::WRL::ComPtr<ID3D11SamplerState>        m_samp_panorama;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState>     m_rs_cull_none;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState>   m_ds_disabled;
    Microsoft::WRL::ComPtr<ID3D11BlendState>          m_bs_additive_hdr;
    Microsoft::WRL::ComPtr<ID3D11BlendState>          m_bs_premul_alpha;

    Microsoft::WRL::ComPtr<ID3D11Texture2D>           m_dummy_rgba_tex;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  m_dummy_rgba_srv;
    Microsoft::WRL::ComPtr<ID3D11Texture2D>           m_dummy_depth_tex;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  m_dummy_depth_srv;
    Microsoft::WRL::ComPtr<ID3D11Texture3D>           m_dummy_stbn_tex;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  m_dummy_stbn_srv;

    Microsoft::WRL::ComPtr<ID3D11Buffer>              m_emit_samples_buf;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  m_emit_samples_srv;
    Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> m_emit_samples_uav;
    Microsoft::WRL::ComPtr<ID3D11Buffer>              m_emit_counter_buf;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  m_emit_counter_srv;
    Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> m_emit_counter_uav;
    uint64_t                                          m_emit_collector_bytes = 0;

    Microsoft::WRL::ComPtr<ID3D11ComputeShader>       m_cs_pt_init;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader>       m_cs_field;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader>       m_cs_hash, m_cs_contact, m_cs_advance;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader>       m_cs_ranges, m_cs_spread, m_cs_continue;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader>       m_cs_schedule, m_cs_tail;
    Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> m_buckets, m_impulses;
    Microsoft::WRL::ComPtr<ID3D11Buffer>              m_contact_args;
    Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> m_contact_args_uav;
    uint32_t m_collision_capacity{};
    uint64_t release_contact_scratch_locked();
    bool run_contact_step_locked(ID3D11DeviceContext*, D3D11StateGuard&, ParticleSimState&, const ParticleField&,
                                 ID3D11ShaderResourceView*, ID3D11UnorderedAccessView* const*, int&);
    bool run_field_locked(ID3D11DeviceContext*, D3D11StateGuard&, ParticleSimState&, const ParticleField&,
                          ID3D11ShaderResourceView*, const FieldHistory*, const FieldLifeLut*, bool, int&);
    Microsoft::WRL::ComPtr<ID3D11DepthStencilView>    m_layer_depth;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState>   m_layer_test;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  m_layer_depth_srv, m_layer_color_srv;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView>    m_layer_color;
    Aul2ParticleForeground m_foreground{};
    Aul2RenderStamp m_layer_stamp{};
    int32_t m_layer_index = -1;
    bool m_layer_shared = false;
    uint64_t release_layer_targets_locked() noexcept;
    uint32_t m_layer_width{}, m_layer_height{};
    bool prepare_field_buffers(ID3D11Device*, ParticleField&);
    bool prepare_field_depth(ID3D11Device*, ID3D11DeviceContext*, const ParticleField&);
    Microsoft::WRL::ComPtr<ID3D11VertexShader>        m_vs_field;
    Microsoft::WRL::ComPtr<ID3D11PixelShader>         m_ps_field;
    Microsoft::WRL::ComPtr<ID3D11VertexShader>        m_vs_grid;
    Microsoft::WRL::ComPtr<ID3D11PixelShader>         m_ps_grid;
    Microsoft::WRL::ComPtr<ID3D11PixelShader>         m_ps_field_overlay;
    Microsoft::WRL::ComPtr<ID3D11VertexShader>        m_vs_field_scene;
    Microsoft::WRL::ComPtr<ID3D11PixelShader>         m_ps_field_scene;
    Microsoft::WRL::ComPtr<ID3D11Buffer>              m_field_view;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  m_cells_srv;
    Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> m_cells_uav;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader>       m_cs_pt_layer_collect;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader>       m_cs_pt_emit_layer_rgb;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader>       m_cs_pt_step;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader>       m_cs_pt_snap_pack;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader>       m_cs_pt_snap_unpack;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader>       m_cs_radix_hist;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader>       m_cs_radix_scan_blk;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader>       m_cs_radix_scan_spn;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader>       m_cs_radix_scatter;
    Microsoft::WRL::ComPtr<ID3D11VertexShader>        m_vs_pt_draw;
    Microsoft::WRL::ComPtr<ID3D11PixelShader>         m_ps_pt_draw;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader>       m_cs_vol_clouds_half;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader>       m_cs_vol_clouds_up;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader>       m_cs_vol_fire_smoke;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader>       m_cs_vol_fog_rays;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader>       m_cs_mpm_init;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader>       m_cs_mpm_p2g;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader>       m_cs_mpm_grid;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader>       m_cs_mpm_g2p;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader>       m_cs_mpm_splat;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader>       m_cs_mpm_resolve;

    std::vector<std::unique_ptr<PoolTexture>>                       m_scratch_pool;
    std::unordered_map<int64_t, std::unique_ptr<ParticleSimState>>  m_particle_sims;
    std::unordered_map<int64_t, std::unique_ptr<MpmSimState>>       m_mpm_sims;
};

}
