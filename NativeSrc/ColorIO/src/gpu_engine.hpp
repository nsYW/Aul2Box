#pragma once

#include "common_colorio.hpp"
#include "command_queue.hpp"
#include "cube_lut.hpp"
#include "grade_state.hpp"
#include "../../PublicSDK/aul2box_bus.hpp"
#include "../../PublicSDK/d3d11_state_guard.hpp"

namespace scio {

class ColorGpuEngine {
public:
    static constexpr uint32_t kShaderCount    = 4u;
    static constexpr uint32_t kScopeRingSlots = 3u;

    ColorGpuEngine() = default;
    ~ColorGpuEngine() = default; // shutdown() MUST be called explicitly from UninitializePlugin!

    ColorGpuEngine(const ColorGpuEngine&) = delete;
    ColorGpuEngine& operator=(const ColorGpuEngine&) = delete;

    bool execute_command(ID3D11Texture2D* obj_tex, int frame, const ColorGpuCommand& cmd);
    bool execute_curves_wheels(ID3D11Texture2D* obj_tex, int frame, const BakedGradeSlot& baked, float mix);

    ScopeSnapshot latest_scopes() const;

    ID3D11ShaderResourceView* get_last_lut_srv() const noexcept;
    bool get_aov_meta(uint32_t channel_id, Aul2AovMeta* out_meta) const noexcept;

    uint64_t pool_used_bytes() const;
    uint64_t request_purge();
    uint64_t trim_cold_lru(uint64_t min_idle_ms = 10000ULL);
    void     invalidate_lut_cache() noexcept;
    double   last_gpu_ms() const noexcept;

    void shutdown();

private:
    struct FileStamp {
        uint64_t mtime = 0;
        uint64_t size  = 0;
        bool operator==(const FileStamp& o) const noexcept { return mtime == o.mtime && size == o.size; }
    };

    struct PooledTex {
        uint32_t    width   = 0;
        uint32_t    height  = 0;
        DXGI_FORMAT format  = DXGI_FORMAT_UNKNOWN;
        uint64_t    bytes   = 0;
        uint64_t    last_ms = 0;
        bool        in_use  = false;
        Microsoft::WRL::ComPtr<ID3D11Texture2D>           tex;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>  srv;
        Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> uav;
    };

    struct ScopedTex {
        PooledTex* ptr = nullptr;
        ScopedTex() = default;
        explicit ScopedTex(PooledTex* p) : ptr(p) {}
        ~ScopedTex() { if (ptr) ptr->in_use = false; }
        ScopedTex(const ScopedTex&) = delete;
        ScopedTex& operator=(const ScopedTex&) = delete;
        ScopedTex(ScopedTex&& o) noexcept : ptr(o.ptr) { o.ptr = nullptr; }
        ScopedTex& operator=(ScopedTex&& o) noexcept {
            if (this != &o) {
                if (ptr) ptr->in_use = false;
                ptr = o.ptr;
                o.ptr = nullptr;
            }
            return *this;
        }
        PooledTex* operator->() const { return ptr; }
        explicit operator bool() const { return ptr != nullptr; }
    };

    struct ScopeRingSlot {
        Microsoft::WRL::ComPtr<ID3D11Buffer> staging;
        bool     pending          = false;
        bool     use_oklab_vector = false;
        float    hdr_ceiling      = 1.25f;
        uint32_t src_width        = 0;
        uint32_t src_height       = 0;
    };

    struct CachedLut3D {
        std::wstring path;
        FileStamp    stamp{};
        uint32_t     requested_grid_size = 0;
        uint32_t     size_3d             = 0;
        float        domain_min[3] = { 0.0f, 0.0f, 0.0f };
        float        domain_max[3] = { 1.0f, 1.0f, 1.0f };
        uint64_t     bytes         = 0;
        Microsoft::WRL::ComPtr<ID3D11Texture3D>          tex;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
    };

    static bool stat_file_w(LPCWSTR path, FileStamp& out) noexcept;

    bool ensure_device_locked(ID3D11Device* dev);
    void release_device_resources_locked();
    uint64_t clear_pool_locked();
    ScopedTex acquire_tex_locked(ID3D11Device* dev, uint32_t w, uint32_t h, DXGI_FORMAT fmt);
    bool update_cb_locked(ID3D11DeviceContext* ctx, const void* data, size_t bytes);
    bool ensure_lut3d_locked(ID3D11Device* dev, const std::wstring& path);
    void reap_scope_ring_locked(ID3D11DeviceContext* ctx);

    bool run_aces_grade_locked(
        ID3D11Device* dev,
        ID3D11DeviceContext* ctx,
        aul2box_bus::D3D11StateGuard& guard,
        ID3D11ShaderResourceView* src_srv,
        ID3D11UnorderedAccessView* dst_uav,
        uint32_t w, uint32_t h,
        const AcesGradeParams& p);

    bool run_gpu_scopes_locked(
        ID3D11DeviceContext* ctx,
        aul2box_bus::D3D11StateGuard& guard,
        ID3D11ShaderResourceView* src_srv,
        uint32_t w, uint32_t h,
        const ScopesParams& p);

    bool run_curves_wheels_locked(
        ID3D11DeviceContext* ctx,
        aul2box_bus::D3D11StateGuard& guard,
        ID3D11ShaderResourceView* src_srv,
        ID3D11UnorderedAccessView* dst_uav,
        uint32_t w, uint32_t h,
        const BakedGradeSlot& baked,
        float mix);

    mutable std::mutex m_gpu_mtx;
    mutable std::mutex m_scope_mtx;

    ID3D11Device* m_bound_device_raw = nullptr;
    bool          m_device_ready     = false;
    Microsoft::WRL::ComPtr<ID3D11Device>        m_device;
    Microsoft::WRL::ComPtr<ID3D11Buffer>        m_cb;
    Microsoft::WRL::ComPtr<ID3D11Buffer>        m_cb_curves;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_aces_grade;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_scopes_clear;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_gpu_scopes;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_curves_wheels;

    Microsoft::WRL::ComPtr<ID3D11Buffer>              m_scopes_buf;
    Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> m_scopes_uav;
    ScopeRingSlot m_scope_ring[kScopeRingSlots]{};
    uint32_t      m_scope_write_idx = 0;
    uint32_t      m_scope_read_idx  = 0;

    Microsoft::WRL::ComPtr<ID3D11Texture3D>          m_fallback_lut_tex;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_fallback_lut_srv;
    CachedLut3D                                      m_lut3d;

    aul2box_bus::Aul2GpuTimerRing m_gpu_timer;
    uint64_t                      m_last_frame_id = 0;
    double                        m_last_gpu_ms   = 0.0;

    std::vector<std::unique_ptr<PooledTex>> m_pool;
    uint64_t m_vram_used_bytes = 0;

    std::atomic<bool>     m_pending_flush{ false };
    std::atomic<uint64_t> m_scope_seq{ 0 };
    ScopeSnapshot         m_last_scopes{};
};

} // namespace scio
