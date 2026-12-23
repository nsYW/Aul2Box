#pragma once

#include "common_volfx.hpp"
#include "command_queue.hpp"

namespace volfx {

class D3D11StateGuard;

// Central Direct3D 11 Zero-Copy HDR GPU Volumetric & 1M-Particle Engine
// - Exclusively executes D3D11 commands inside proc_video (RenderVideoWorker)
// - NEVER stores a persistent ID3D11DeviceContext* across calls
// - NEVER releases D3D11 COM objects in DllMain or static destructors
// - Deterministic timeline scrubbing via bounded CPU-staged snapshot ring + fixed-dt Philox4x32 stepping
class VolGpuEngine {
public:
    static constexpr uint32_t kShaderCount         = 14u;
    static constexpr uint32_t kDynamicCbBytes      = 4096u;
    static constexpr size_t   kMaxParticleSims     = 8u;
    static constexpr uint32_t kGpuParticleBytes    = 48u;
    static constexpr uint32_t kSortEntryBytes      = 8u;
    static constexpr uint32_t kMpmParticleBytes    = 64u;
    static constexpr uint32_t kMpmGridRes          = 128u;
    static constexpr uint32_t kMpmSplatRes         = 256u;
    static constexpr uint32_t kMinMpmParticles     = 512u;
    static constexpr uint32_t kMaxMpmParticles     = 131072u;

    VolGpuEngine() = default;
    ~VolGpuEngine() = default; // shutdown() MUST be called explicitly from UninitializePlugin()!

    VolGpuEngine(const VolGpuEngine&) = delete;
    VolGpuEngine& operator=(const VolGpuEngine&) = delete;

    bool execute_command(ID3D11Texture2D* obj_tex, int frame, double obj_time, const VolCommand& cmd);

    void release_sim(int64_t sim_id);

    // Deterministic VRAM pool & particle state clear (arms ClearState()+Flush() on next frame)
    void clear_cache();

    void shutdown();

    uint64_t vram_used_bytes() const;
    int      active_particle_sims() const;
    bool     has_external_depth_provider() const noexcept;

private:
    struct PoolTexture {
        Microsoft::WRL::ComPtr<ID3D11Texture2D>           tex;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  srv;
        Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> uav;
        Microsoft::WRL::ComPtr<ID3D11RenderTargetView>    rtv;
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

    struct ParticleCpuSnapshot {
        int                  frame = -1;
        uint64_t             bytes = 0;
        std::vector<uint8_t> pt_blob;
    };

    struct ParticleSimState {
        static constexpr int      kSnapInterval    = 16;
        static constexpr size_t   kMaxSnapshots    = 4;
        static constexpr uint32_t kMaxSnapCount    = 262144u;
        static constexpr uint64_t kMaxSnapBudgetB  = 64ULL * 1024ULL * 1024ULL;

        int64_t  sim_id         = 0;
        uint32_t particle_count = 0;
        uint32_t pow2_count     = 0;
        uint64_t config_hash    = 0;
        uint64_t vram_bytes     = 0;
        uint64_t last_tick      = 0;
        int      last_frame     = -1;
        bool     in_use         = false;

        Microsoft::WRL::ComPtr<ID3D11Buffer>              pt_buf;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  pt_srv;
        Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> pt_uav;

        Microsoft::WRL::ComPtr<ID3D11Buffer>              sort_buf;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  sort_srv;
        Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> sort_uav;

        Microsoft::WRL::ComPtr<ID3D11Buffer>              staging_read;

        std::vector<ParticleCpuSnapshot> snapshots;
        uint64_t snap_bytes = 0;
    };

    struct MpmSimState {
        static constexpr int      kSnapInterval   = 16;
        static constexpr size_t   kMaxSnapshots   = 4;
        static constexpr uint32_t kMaxSnapCount   = 65536u;
        static constexpr uint64_t kMaxSnapBudgetB = 32ULL * 1024ULL * 1024ULL;

        int64_t  sim_id         = 0;
        uint32_t particle_count = 0;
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

        Microsoft::WRL::ComPtr<ID3D11Buffer>              staging_read;

        std::vector<ParticleCpuSnapshot> snapshots;
        uint64_t snap_bytes = 0;
    };

    bool ensure_device_locked(ID3D11Device* dev);
    void release_device_resources_locked();
    void clear_vram_pool_locked();
    void evict_vram_to_budget_locked(uint64_t incoming_bytes);

    ScopedTex acquire_tex_locked(uint32_t w, uint32_t h, DXGI_FORMAT fmt);
    bool update_cb_locked(ID3D11DeviceContext* ctx, const void* data, size_t bytes);

    ParticleSimState* get_or_create_sim_locked(int64_t sim_id, uint32_t count, uint32_t pow2_count);
    void save_sim_snapshot_locked(ID3D11DeviceContext* ctx, ParticleSimState& sim, int frame);
    bool restore_nearest_snapshot_locked(ID3D11DeviceContext* ctx, ParticleSimState& sim, int target_frame);

    MpmSimState* get_or_create_mpm_sim_locked(int64_t sim_id, uint32_t count);
    void save_mpm_snapshot_locked(ID3D11DeviceContext* ctx, MpmSimState& sim, int frame);
    bool restore_nearest_mpm_snapshot_locked(ID3D11DeviceContext* ctx, MpmSimState& sim, int target_frame);

    struct ExternalDepthRef {
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
        uint32_t source_type = 0u; // 0 = none, 1 = Mesh3D linear meters, 2 = SmartFX normalized (near=1..far=0)
    };

    ExternalDepthRef discover_external_depth_srv_locked(ID3D11Device* dev) const noexcept;

    bool run_particles_locked(
        ID3D11Device* dev,
        ID3D11DeviceContext* ctx,
        D3D11StateGuard& guard,
        ID3D11Texture2D* obj_tex,
        const D3D11_TEXTURE2D_DESC& obj_desc,
        int frame,
        double obj_time,
        const ParticleParams& p);

    bool run_bitonic_sort_locked(
        ID3D11DeviceContext* ctx,
        D3D11StateGuard& guard,
        ID3D11UnorderedAccessView* sort_uav,
        uint32_t pow2_count);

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
        const VolCloudsParams& p);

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
        const VolFireSmokeParams& p);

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
        const VolFogRaysParams& p);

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
        const Mpm2DParams& p);

    mutable std::mutex m_gpu_mtx;
    std::atomic<bool>  m_pending_flush{ false };
    uint64_t           m_vram_used_bytes = 0;
    uint64_t           m_tick            = 0;

    Microsoft::WRL::ComPtr<ID3D11Device>              m_device;
    bool                                              m_device_ready = false;
    Microsoft::WRL::ComPtr<ID3D11Buffer>              m_cb_dynamic;
    Microsoft::WRL::ComPtr<ID3D11SamplerState>        m_samp_linear_clamp;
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

    Microsoft::WRL::ComPtr<ID3D11ComputeShader>       m_cs_pt_init;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader>       m_cs_pt_step;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader>       m_cs_pt_sort;
    Microsoft::WRL::ComPtr<ID3D11VertexShader>        m_vs_pt_draw;
    Microsoft::WRL::ComPtr<ID3D11PixelShader>         m_ps_pt_draw;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader>       m_cs_vol_clouds;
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
