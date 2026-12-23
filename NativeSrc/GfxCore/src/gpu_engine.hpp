#pragma once

#include "common_gfxcore.hpp"
#include "command_queue.hpp"

namespace gfxcore {

class D3D11StateGuard;

// Central Direct3D 11 Zero-Copy HDR GPU Engine
// - Exclusively executes D3D11 commands inside proc_video (RenderVideoWorker)
// - NEVER stores a persistent ID3D11DeviceContext* across calls
// - NEVER releases D3D11 COM objects inside static destructors or DllMain
// - Maintains LRU-bounded persistent FP16 VRAM pool (hard 256 MB cap),
//   persistent DYNAMIC CB, precompiled DXBC shaders, persistent Fluid sim states,
//   and thread-safe CPU->GPU 3D LUT staging slots!
class GpuEngine {
public:
    static constexpr int      kMaxLutSlots       = 16;
    static constexpr size_t   kMaxFluidSims      = 16;
    static constexpr uint32_t kShaderCount       = 11;
    static constexpr uint32_t kDynamicCbBytes    = 4096;

    GpuEngine() = default;
    ~GpuEngine() = default; // shutdown() MUST be called explicitly from UninitializePlugin()!

    GpuEngine(const GpuEngine&) = delete;
    GpuEngine& operator=(const GpuEngine&) = delete;

    bool set_lut3d_cpu(int slot, int size, std::vector<float>&& rgba_data);

    void clear_vram_cache();

    void shutdown();

    bool execute_command(ID3D11Texture2D* obj_tex, int frame, const GpuCommand& cmd);

    uint64_t vram_used_bytes() const;
    int      active_fluid_count() const;
    int      loaded_lut_count() const;
    ID3D11ShaderResourceView* get_stbn_srv() const noexcept;

private:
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

    struct FluidSimState {
        static constexpr int      kSnapInterval     = 16;
        static constexpr size_t   kMaxSnapshots     = 16;
        static constexpr uint64_t kMaxSnapBudgetB   = 64ULL * 1024ULL * 1024ULL;

        int64_t  sim_id    = 0;
        uint32_t width     = 0;
        uint32_t height    = 0;
        uint64_t bytes     = 0;
        uint64_t last_tick = 0;
        int      last_frame = -1;
        bool     in_use    = false;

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

        Microsoft::WRL::ComPtr<ID3D11Texture2D>           staging_read;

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

    bool ensure_device_locked(ID3D11Device* dev);
    void release_device_resources_locked();
    void clear_vram_pool_locked();
    void evict_vram_to_budget_locked(uint64_t incoming_bytes);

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
    bool save_fluid_snapshot_locked(ID3D11DeviceContext* ctx, FluidSimState* st, int frame);
    bool restore_fluid_snapshot_locked(ID3D11DeviceContext* ctx, FluidSimState* st, int target_frame);
    void ensure_lut3d_uploaded_locked(int slot, ID3D11ShaderResourceView** out_srv, uint32_t& out_size);

    bool run_jfa_sdf_internal(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11ShaderResourceView* src_srv,
        ID3D11UnorderedAccessView* out_color_uav, // optional (nullptr = SDF cache only)
        PoolTexture* sdf_out_tex,
        uint32_t w, uint32_t h,
        const JfaSdfParams& params,
        float luma_threshold);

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

    std::vector<std::unique_ptr<PoolTexture>>          m_scratch_pool;
    std::unordered_map<int64_t, std::unique_ptr<FluidSimState>> m_fluid_sims;
    std::array<LutCpuSlot, kMaxLutSlots> m_lut_cpu{};
    std::array<LutGpuSlot, kMaxLutSlots> m_lut_gpu{};

    uint64_t m_tick            = 0;
    uint64_t m_vram_used_bytes = 0;
};

extern CommandQueue* g_cmd_queue;
extern GpuEngine*    g_gpu_engine;

}
