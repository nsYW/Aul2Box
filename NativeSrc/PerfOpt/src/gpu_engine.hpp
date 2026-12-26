#pragma once

#include "common_opt.hpp"
#include "command_queue.hpp"
#include "../../PublicSDK/aul2box_bus.hpp"

namespace aul2box_bus {
class D3D11StateGuard;
}

namespace sopt {

using aul2box_bus::D3D11StateGuard;

// Central Direct3D 11 Zero-Copy HDR Performance Engine for PerfOpt.aux2
// - STRICT D3D11 Thread Safety: ALL ID3D11DeviceContext calls execute strictly inside execute_command (proc_video)!
// - ZERO per-call CreateBuffer / CreateUnorderedAccessView churn:
//     * One persistent 4 KB D3D11_USAGE_DYNAMIC CB
//     * Pooled size-keyed transient UAV/SRV texture cache ring (automatically evicted on clear_cache / VRAM pressure)
// - Real hardware GPU timing via triple-buffered non-blocking Aul2GpuTimerRing (D3D11_QUERY_TIMESTAMP_DISJOINT)
// - All 16 compute shaders precompiled offline via fxc (/WX /Ges /O3, cs_5_0).
class OptGpuEngine {
public:
    static constexpr uint32_t kShaderCount             = 16;
    static constexpr uint32_t kDynamicCbBytes          = 4096;
    static constexpr uint32_t kStatsBufBytes           = 1200;
    static constexpr uint32_t kMaxTransientSlotsPerKey = 4;

    OptGpuEngine() = default;
    ~OptGpuEngine() = default; // shutdown() MUST be called explicitly from UninitializePlugin()!

    OptGpuEngine(const OptGpuEngine&) = delete;
    OptGpuEngine& operator=(const OptGpuEngine&) = delete;

    bool execute_command(ID3D11Texture2D* obj_tex, int frame, const OptGpuCommand& cmd);

    // Thread-safe pool trimming (NEVER calls ID3D11DeviceContext off-thread; arms deferred flush!)
    uint64_t trim_cold_lru(uint64_t min_idle_ms = 10000ULL);
    uint64_t request_purge();

    void shutdown();

    uint64_t       pool_used_bytes() const;
    uint64_t       transient_ring_hits() const;
    uint64_t       transient_ring_creates() const;
    double         last_gpu_ms() const;
    GpuStatsResult last_stats() const;

private:
    struct PoolTexture {
        Microsoft::WRL::ComPtr<ID3D11Texture2D>           tex;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  srv;
        Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> uav;
        uint32_t    width      = 0;
        uint32_t    height     = 0;
        DXGI_FORMAT format     = DXGI_FORMAT_UNKNOWN;
        uint64_t    bytes      = 0;
        uint64_t    last_tick  = 0;
        uint64_t    last_ms    = 0;
        bool        in_use     = false;
    };

    struct TransientRingBucket {
        uint32_t    width  = 0;
        uint32_t    height = 0;
        DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
        size_t      cursor = 0;
        std::vector<std::unique_ptr<PoolTexture>> slots;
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

    bool ensure_device_locked(ID3D11Device* dev);
    void release_device_resources_locked();
    uint64_t clear_pool_locked();
    uint64_t evict_to_budget_locked(uint64_t incoming_bytes);

    ScopedTex acquire_tex_locked(uint32_t w, uint32_t h, DXGI_FORMAT fmt);
    ScopedTex acquire_transient_ring_tex_locked(uint32_t w, uint32_t h, DXGI_FORMAT fmt);
    bool create_tex2d_srv_uav(
        ID3D11Device* dev, uint32_t w, uint32_t h, DXGI_FORMAT fmt,
        Microsoft::WRL::ComPtr<ID3D11Texture2D>& out_tex,
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>& out_srv,
        Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView>& out_uav);

    bool upload_cb_locked(ID3D11DeviceContext* ctx, const void* data, size_t size_bytes);
    [[nodiscard]] bool dispatch_cs_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11ComputeShader* cs,
        const void* cb_data, size_t cb_size,
        ID3D11ShaderResourceView* const* srvs, UINT num_srvs,
        ID3D11UnorderedAccessView* const* uavs, UINT num_uavs,
        uint32_t width, uint32_t height,
        bool bind_sampler, uint32_t group_x = 16, uint32_t group_y = 16);

    bool run_fast_blur_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
        uint32_t w, uint32_t h, const FastBlurParams& p);

    bool run_fast_glow_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
        uint32_t w, uint32_t h, const FastGlowParams& p);

    bool run_fast_outline_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
        uint32_t w, uint32_t h, const FastOutlineParams& p);

    bool run_resize_anime4k_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
        uint32_t w, uint32_t h, const ResizeAnime4KParams& p);

    bool run_oklab_key_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
        uint32_t w, uint32_t h, const OklabKeyParams& p);

    bool run_noise_grain_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
        uint32_t w, uint32_t h, int frame, const NoiseGrainParams& p);

    bool run_reduce_stats_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11ShaderResourceView* src_srv,
        uint32_t w, uint32_t h, const ReduceStatsParams& p);

    mutable std::mutex m_gpu_mtx;
    mutable std::mutex m_stats_mtx;

    Microsoft::WRL::ComPtr<ID3D11Device>              m_device;
    Microsoft::WRL::ComPtr<ID3D11Buffer>              m_cb_dynamic;
    Microsoft::WRL::ComPtr<ID3D11SamplerState>        m_samp_linear_clamp;

    Microsoft::WRL::ComPtr<ID3D11Buffer>              m_stats_buf;
    Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> m_stats_uav;
    Microsoft::WRL::ComPtr<ID3D11Buffer>              m_stats_staging;

    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_blur_h;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_blur_v;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_kawase_down;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_kawase_up;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_glow_extract;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_glow_compose;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_jfa_seed;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_jfa_step;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_jfa_compose;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_resize;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_anime4k;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_cas;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_oklab_key;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_matte_refine;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_noise_grain;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_reduce_stats;

    aul2box_bus::Aul2GpuTimerRing             m_gpu_timer;
    std::vector<std::unique_ptr<PoolTexture>> m_pool;
    std::vector<TransientRingBucket>          m_transient_ring;

    uint64_t          m_tick               = 0;
    uint64_t          m_vram_used_bytes    = 0;
    uint64_t          m_transient_hits     = 0;
    uint64_t          m_transient_creates  = 0;
    int               m_frame_dispatches   = 0;
    double            m_last_gpu_ms        = 0.0;
    std::atomic<bool> m_pending_flush{ false };

    GpuStatsResult    m_last_stats{};
};

}
