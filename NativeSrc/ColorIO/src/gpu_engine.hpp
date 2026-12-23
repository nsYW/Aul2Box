#pragma once

#include "common_colorio.hpp"
#include "command_queue.hpp"

namespace scio {

class D3D11StateGuard;

class ColorGpuEngine {
public:
    static constexpr uint32_t kShaderCount = 3u;

    ColorGpuEngine() = default;
    ~ColorGpuEngine() = default; // shutdown() MUST be called explicitly from UninitializePlugin!

    ColorGpuEngine(const ColorGpuEngine&) = delete;
    ColorGpuEngine& operator=(const ColorGpuEngine&) = delete;

    bool execute_command(ID3D11Texture2D* obj_tex, int frame, const ColorGpuCommand& cmd);

    ScopeSnapshot latest_scopes() const;

    uint64_t pool_used_bytes() const;
    uint64_t request_purge();
    uint64_t trim_cold_lru(uint64_t min_idle_ms = 10000ULL);

    void shutdown();

private:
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

    bool ensure_device_locked(ID3D11Device* dev);
    void release_device_resources_locked();
    uint64_t clear_pool_locked();
    ScopedTex acquire_tex_locked(ID3D11Device* dev, uint32_t w, uint32_t h, DXGI_FORMAT fmt);
    bool update_cb_locked(ID3D11DeviceContext* ctx, const void* data, size_t bytes);

    bool run_aces_grade_locked(
        ID3D11DeviceContext* ctx,
        D3D11StateGuard& guard,
        ID3D11ShaderResourceView* src_srv,
        ID3D11UnorderedAccessView* dst_uav,
        uint32_t w, uint32_t h,
        const AcesGradeParams& p);

    bool run_gpu_scopes_locked(
        ID3D11DeviceContext* ctx,
        D3D11StateGuard& guard,
        ID3D11ShaderResourceView* src_srv,
        uint32_t w, uint32_t h,
        const ScopesParams& p);

    mutable std::mutex m_gpu_mtx;
    mutable std::mutex m_scope_mtx;

    ID3D11Device* m_bound_device_raw = nullptr;
    bool          m_device_ready     = false;
    Microsoft::WRL::ComPtr<ID3D11Device>        m_device;
    Microsoft::WRL::ComPtr<ID3D11Buffer>        m_cb;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_aces_grade;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_scopes_clear;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> m_cs_gpu_scopes;

    Microsoft::WRL::ComPtr<ID3D11Buffer>              m_scopes_buf;
    Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> m_scopes_uav;
    Microsoft::WRL::ComPtr<ID3D11Buffer>              m_scopes_staging;

    std::vector<std::unique_ptr<PooledTex>> m_pool;
    uint64_t m_vram_used_bytes = 0;

    std::atomic<bool>     m_pending_flush{ false };
    std::atomic<uint64_t> m_scope_seq{ 0 };
    ScopeSnapshot         m_last_scopes{};
};

}
