#pragma once

#include "common_smartfx.hpp"
#include "command_queue.hpp"
#include "dml_ort_engine.hpp"

namespace sai {

class D3D11StateGuard;

// Central Direct3D 11 Zero-Copy GPU AI Visual Processing Engine
// - Exclusively executes D3D11 commands inside proc_video (RenderVideoWorker)
// - NEVER stores a persistent ID3D11DeviceContext* across calls
// - NEVER releases D3D11 COM objects inside static destructors or DllMain
// - Hosts 15 precompiled DXBC cs_5_0 compute shaders (Zero-Download Out-of-the-Box AI!)
// - Seamless DirectML + ONNX Runtime GPU acceleration when user supplies any .onnx model
// - Publishes cross-plugin zero-copy shared VRAM SRVs: Depth, Normal, Matte!
class GpuEngine {
public:
    static constexpr uint32_t kShaderCount    = 15;
    static constexpr uint32_t kDynamicCbBytes = 4096;

    GpuEngine() = default;
    ~GpuEngine() = default; // shutdown() MUST be called explicitly from UninitializePlugin()!

    GpuEngine(const GpuEngine&) = delete;
    GpuEngine& operator=(const GpuEngine&) = delete;

    bool execute_command(ID3D11Texture2D* obj_tex, int frame, const AiCommand& cmd);

    // Deterministic VRAM pool + shared surface + ORT session purge (arms ClearState()+Flush())
    void clear_vram_cache();

    void shutdown();

    // Owning (AddRef'd under m_gpu_mtx) C-ABI Shared VRAM SRVs for cross-plugin zero-copy consumption.
    // Caller MUST call Release() on any non-null pointer!
    ID3D11ShaderResourceView* get_last_depth_srv() const;
    ID3D11ShaderResourceView* get_last_normal_srv() const;
    ID3D11ShaderResourceView* get_last_matte_srv() const;

    bool has_last_depth_srv() const;
    bool has_last_normal_srv() const;
    bool has_last_matte_srv() const;

    uint64_t        vram_used_bytes() const;
    OrtCapabilities ort_capabilities();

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

    struct SharedSurface {
        Microsoft::WRL::ComPtr<ID3D11Texture2D>           tex;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  srv;
        Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> uav;
        uint32_t width  = 0;
        uint32_t height = 0;
        uint64_t bytes  = 0;
    };

    struct TensorGpuBuffer {
        Microsoft::WRL::ComPtr<ID3D11Buffer>              gpu_buf;
        Microsoft::WRL::ComPtr<ID3D11Buffer>              staging_buf;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  srv;
        Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> uav;
        uint32_t elem_count = 0;
        uint64_t bytes      = 0;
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
    void clear_vram_pool_locked();
    void evict_vram_to_budget_locked(uint64_t incoming_bytes);

    bool create_tex2d_srv_uav(
        ID3D11Device* dev, uint32_t w, uint32_t h, DXGI_FORMAT fmt,
        Microsoft::WRL::ComPtr<ID3D11Texture2D>& out_tex,
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>& out_srv,
        Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView>& out_uav);

    bool ensure_shared_surface_locked(SharedSurface& surf, uint32_t w, uint32_t h);
    void release_shared_surface_locked(SharedSurface& surf);
    bool ensure_tensor_buffer_locked(TensorGpuBuffer& tb, uint32_t elem_count, bool staging_read);
    void release_tensor_buffer_locked(TensorGpuBuffer& tb);

    ScopedTex acquire_tex_locked(uint32_t w, uint32_t h, DXGI_FORMAT fmt);
    bool upload_cb_locked(ID3D11DeviceContext* ctx, const void* data, size_t size_bytes);

    void dispatch_cs_groups_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11ComputeShader* cs,
        const void* cb_data, size_t cb_size,
        ID3D11ShaderResourceView* const* srvs, UINT num_srvs,
        ID3D11UnorderedAccessView* const* uavs, UINT num_uavs,
        uint32_t gx, uint32_t gy, uint32_t gz,
        bool bind_sampler);

    void dispatch_cs_2d_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11ComputeShader* cs,
        const void* cb_data, size_t cb_size,
        ID3D11ShaderResourceView* const* srvs, UINT num_srvs,
        ID3D11UnorderedAccessView* const* uavs, UINT num_uavs,
        uint32_t width, uint32_t height,
        bool bind_sampler);

    bool try_run_onnx_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        const std::wstring& model_path,
        ID3D11ShaderResourceView* src_srv,
        ID3D11UnorderedAccessView* dst_uav,
        uint32_t tex_w, uint32_t tex_h,
        uint32_t post_mode,
        bool imagenet_norm);

    bool run_anime4k_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
        uint32_t w, uint32_t h, const Anime4KParams& p);

    bool run_depth_relight_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
        uint32_t w, uint32_t h, int frame, const DepthRelightParams& p);

    bool run_matting_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
        uint32_t w, uint32_t h, const SmartMattingParams& p);

    bool run_denoise_locked(
        ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
        ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
        uint32_t w, uint32_t h, const JointDenoiseParams& p);

    mutable std::mutex m_gpu_mtx;
    std::atomic<bool>  m_pending_flush{ false };

    Microsoft::WRL::ComPtr<ID3D11Device>       m_device;
    Microsoft::WRL::ComPtr<ID3D11Buffer>       m_cb_dynamic;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> m_samp_linear_clamp;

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
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_tex_to_nchw;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_nchw_to_tex;

    SharedSurface m_shared_depth;
    SharedSurface m_shared_normal;
    SharedSurface m_shared_matte;

    TensorGpuBuffer m_ort_in_buf;
    TensorGpuBuffer m_ort_out_buf;

    std::vector<std::unique_ptr<PoolTexture>> m_scratch_pool;
    uint64_t m_tick            = 0;
    uint64_t m_vram_used_bytes = 0;

    DmlOrtEngine m_ort;
};

extern CommandQueue* g_cmd_queue;
extern GpuEngine*    g_gpu_engine;

}
