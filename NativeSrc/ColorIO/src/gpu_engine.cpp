#include "gpu_engine.hpp"
#include "d3d11_state_guard.hpp"
#include "scope_window.hpp"

#include "../shaders/generated/aces_log_grade_dxbc.hpp"
#include "../shaders/generated/scopes_clear_dxbc.hpp"
#include "../shaders/generated/gpu_scopes_dxbc.hpp"

namespace scio {

using Microsoft::WRL::ComPtr;

namespace {

struct alignas(16) CBAcesLogGrade {
    uint32_t width;
    uint32_t height;
    uint32_t idt_mode;
    uint32_t odt_mode;

    float    exposure_ev;
    float    temperature;
    float    tint;
    float    contrast;

    float    shadow_bal;
    float    midtone_bal;
    float    highlight_bal;
    float    saturation;

    float    lift[4];
    float    gamma[4];
    float    gain[4];

    float    hvh0[4];
    float    hvh1[4];
    float    hvs0[4];
    float    hvs1[4];
};
static_assert(sizeof(CBAcesLogGrade) == 160 && sizeof(CBAcesLogGrade) % 16 == 0);

struct alignas(16) CBScopes {
    uint32_t width;
    uint32_t height;
    uint32_t use_oklab_vec;
    uint32_t is_linear_in;

    float    hdr_ceiling;
    uint32_t stride;
    float    pad0;
    float    pad1;
};
static_assert(sizeof(CBScopes) == 32 && sizeof(CBScopes) % 16 == 0);

constexpr uint32_t kSharedCbBytes = 256u;

float bits_to_finite_float(uint32_t bits) noexcept {
    float f = 0.0f;
    std::memcpy(&f, &bits, sizeof(f));
    return std::isfinite(f) ? f : 0.0f;
}

}

ScopeSnapshot ColorGpuEngine::latest_scopes() const {
    std::lock_guard<std::mutex> lk(m_scope_mtx);
    return m_last_scopes;
}

uint64_t ColorGpuEngine::pool_used_bytes() const {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    return m_vram_used_bytes;
}

uint64_t ColorGpuEngine::clear_pool_locked() {
    uint64_t freed = 0;
    auto it = m_pool.begin();
    while (it != m_pool.end()) {
        if (!(*it)->in_use) {
            freed += (*it)->bytes;
            m_vram_used_bytes = (m_vram_used_bytes >= (*it)->bytes) ? (m_vram_used_bytes - (*it)->bytes) : 0;
            it = m_pool.erase(it);
        } else {
            ++it;
        }
    }
    if (freed > 0) {
        m_pending_flush.store(true, std::memory_order_release);
    }
    return freed;
}

uint64_t ColorGpuEngine::request_purge() {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    uint64_t freed = clear_pool_locked();
    m_pending_flush.store(true, std::memory_order_release);
    return freed;
}

uint64_t ColorGpuEngine::trim_cold_lru(uint64_t min_idle_ms) {
    const uint64_t now_ms = GetTickCount64();
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    uint64_t freed = 0;
    auto it = m_pool.begin();
    while (it != m_pool.end()) {
        if (!(*it)->in_use && now_ms >= (*it)->last_ms && (now_ms - (*it)->last_ms) >= min_idle_ms) {
            freed += (*it)->bytes;
            m_vram_used_bytes = (m_vram_used_bytes >= (*it)->bytes) ? (m_vram_used_bytes - (*it)->bytes) : 0;
            it = m_pool.erase(it);
        } else {
            ++it;
        }
    }
    if (freed > 0) {
        m_pending_flush.store(true, std::memory_order_release);
    }
    return freed;
}

void ColorGpuEngine::release_device_resources_locked() {
    m_pool.clear();
    m_vram_used_bytes = 0;

    m_scopes_uav.Reset();
    m_scopes_buf.Reset();
    m_scopes_staging.Reset();

    m_cs_aces_grade.Reset();
    m_cs_scopes_clear.Reset();
    m_cs_gpu_scopes.Reset();
    m_cb.Reset();
    m_device.Reset();
    m_bound_device_raw = nullptr;
    m_device_ready     = false;
}

void ColorGpuEngine::shutdown() {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    release_device_resources_locked();
}

bool ColorGpuEngine::ensure_device_locked(ID3D11Device* dev) {
    if (!dev) return false;
    if (FAILED(dev->GetDeviceRemovedReason())) {
        release_device_resources_locked();
        return false;
    }
    if (m_device_ready && m_bound_device_raw == dev) {
        return true;
    }

    release_device_resources_locked();
    m_device           = dev;
    m_bound_device_raw = dev;

    if (FAILED(dev->CreateComputeShader(g_aces_log_grade_dxbc, sizeof(g_aces_log_grade_dxbc), nullptr, m_cs_aces_grade.GetAddressOf())) ||
        FAILED(dev->CreateComputeShader(g_scopes_clear_dxbc,   sizeof(g_scopes_clear_dxbc),   nullptr, m_cs_scopes_clear.GetAddressOf())) ||
        FAILED(dev->CreateComputeShader(g_gpu_scopes_dxbc,     sizeof(g_gpu_scopes_dxbc),     nullptr, m_cs_gpu_scopes.GetAddressOf()))) {
        log_error(L"ColorIO: failed to create precompiled DXBC compute shaders");
        release_device_resources_locked();
        return false;
    }

    D3D11_BUFFER_DESC cbd{};
    cbd.ByteWidth      = kSharedCbBytes;
    cbd.Usage          = D3D11_USAGE_DYNAMIC;
    cbd.BindFlags      = D3D11_BIND_CONSTANT_BUFFER;
    cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(dev->CreateBuffer(&cbd, nullptr, m_cb.GetAddressOf()))) {
        release_device_resources_locked();
        return false;
    }

    D3D11_BUFFER_DESC sbd{};
    sbd.ByteWidth = kScopeBufBytes;
    sbd.Usage     = D3D11_USAGE_DEFAULT;
    sbd.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
    sbd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;
    if (FAILED(dev->CreateBuffer(&sbd, nullptr, m_scopes_buf.GetAddressOf()))) {
        release_device_resources_locked();
        return false;
    }

    D3D11_UNORDERED_ACCESS_VIEW_DESC uavd{};
    uavd.Format              = DXGI_FORMAT_R32_TYPELESS;
    uavd.ViewDimension       = D3D11_UAV_DIMENSION_BUFFER;
    uavd.Buffer.FirstElement = 0u;
    uavd.Buffer.NumElements  = kScopeBufDwords;
    uavd.Buffer.Flags        = D3D11_BUFFER_UAV_FLAG_RAW;
    if (FAILED(dev->CreateUnorderedAccessView(m_scopes_buf.Get(), &uavd, m_scopes_uav.GetAddressOf()))) {
        release_device_resources_locked();
        return false;
    }

    D3D11_BUFFER_DESC stg{};
    stg.ByteWidth      = kScopeBufBytes;
    stg.Usage          = D3D11_USAGE_STAGING;
    stg.BindFlags      = 0u;
    stg.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    if (FAILED(dev->CreateBuffer(&stg, nullptr, m_scopes_staging.GetAddressOf()))) {
        release_device_resources_locked();
        return false;
    }

    m_device_ready = true;
    return true;
}

ColorGpuEngine::ScopedTex ColorGpuEngine::acquire_tex_locked(
    ID3D11Device* dev, uint32_t w, uint32_t h, DXGI_FORMAT fmt) {
    const uint64_t now_ms = GetTickCount64();

    for (auto& entry : m_pool) {
        if (!entry->in_use && entry->width == w && entry->height == h && entry->format == fmt) {
            entry->in_use  = true;
            entry->last_ms = now_ms;
            return ScopedTex(entry.get());
        }
    }

    uint64_t px = 0;
    uint64_t bytes = 0;
    if (!checked_mul_u64(w, h, px) || !checked_mul_u64(px, bytes_per_pixel(fmt), bytes)) {
        return ScopedTex();
    }

    while (m_vram_used_bytes + bytes > kDefaultVramCap) {
        auto victim = m_pool.end();
        uint64_t oldest = (std::numeric_limits<uint64_t>::max)();
        for (auto it = m_pool.begin(); it != m_pool.end(); ++it) {
            if (!(*it)->in_use && (*it)->last_ms < oldest) {
                oldest = (*it)->last_ms;
                victim = it;
            }
        }
        if (victim == m_pool.end()) break;
        m_vram_used_bytes = (m_vram_used_bytes >= (*victim)->bytes) ? (m_vram_used_bytes - (*victim)->bytes) : 0;
        m_pool.erase(victim);
        m_pending_flush.store(true, std::memory_order_release);
    }

    DXGI_FORMAT create_fmt = (fmt == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB) ? DXGI_FORMAT_R8G8B8A8_UNORM : fmt;

    D3D11_TEXTURE2D_DESC td{};
    td.Width            = w;
    td.Height           = h;
    td.MipLevels        = 1u;
    td.ArraySize        = 1u;
    td.Format           = create_fmt;
    td.SampleDesc.Count = 1u;
    td.Usage            = D3D11_USAGE_DEFAULT;
    td.BindFlags        = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;

    auto entry = std::make_unique<PooledTex>();
    entry->width   = w;
    entry->height  = h;
    entry->format  = fmt;
    entry->bytes   = bytes;
    entry->last_ms = now_ms;
    entry->in_use  = true;

    if (FAILED(dev->CreateTexture2D(&td, nullptr, entry->tex.GetAddressOf())) ||
        FAILED(dev->CreateShaderResourceView(entry->tex.Get(), nullptr, entry->srv.GetAddressOf())) ||
        FAILED(dev->CreateUnorderedAccessView(entry->tex.Get(), nullptr, entry->uav.GetAddressOf()))) {
        return ScopedTex();
    }

    m_vram_used_bytes += bytes;
    PooledTex* raw = entry.get();
    m_pool.push_back(std::move(entry));
    return ScopedTex(raw);
}

bool ColorGpuEngine::update_cb_locked(ID3D11DeviceContext* ctx, const void* data, size_t bytes) {
    if (!ctx || !m_cb || !data || bytes > kSharedCbBytes) return false;
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(ctx->Map(m_cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
        return false;
    }
    std::memcpy(mapped.pData, data, bytes);
    ctx->Unmap(m_cb.Get(), 0);
    return true;
}

bool ColorGpuEngine::run_aces_grade_locked(
    ID3D11DeviceContext* ctx,
    D3D11StateGuard& guard,
    ID3D11ShaderResourceView* src_srv,
    ID3D11UnorderedAccessView* dst_uav,
    uint32_t w, uint32_t h,
    const AcesGradeParams& p) {

    CBAcesLogGrade cb{};
    cb.width         = w;
    cb.height        = h;
    cb.idt_mode      = static_cast<uint32_t>(clamp_i(p.idt_mode, 0, 9));
    cb.odt_mode      = static_cast<uint32_t>(clamp_i(p.odt_mode, 0, 6));

    cb.exposure_ev   = clamp_f(p.exposure_ev,   -12.0f, 12.0f);
    cb.temperature   = clamp_f(p.temperature,    -1.0f,  1.0f);
    cb.tint          = clamp_f(p.tint,           -1.0f,  1.0f);
    cb.contrast      = clamp_f(p.contrast,       0.05f,  4.0f);

    cb.shadow_bal    = clamp_f(p.shadow_bal,     -4.0f,  4.0f);
    cb.midtone_bal   = clamp_f(p.midtone_bal,    -4.0f,  4.0f);
    cb.highlight_bal = clamp_f(p.highlight_bal,  -4.0f,  4.0f);
    cb.saturation    = clamp_f(p.saturation,      0.0f,  4.0f);

    cb.lift[0]  = clamp_f(p.lift_r,      -1.0f, 1.0f);
    cb.lift[1]  = clamp_f(p.lift_g,      -1.0f, 1.0f);
    cb.lift[2]  = clamp_f(p.lift_b,      -1.0f, 1.0f);
    cb.lift[3]  = clamp_f(p.lift_master, -1.0f, 1.0f);

    cb.gamma[0] = clamp_f(p.gamma_r,      0.1f, 5.0f);
    cb.gamma[1] = clamp_f(p.gamma_g,      0.1f, 5.0f);
    cb.gamma[2] = clamp_f(p.gamma_b,      0.1f, 5.0f);
    cb.gamma[3] = clamp_f(p.gamma_master, 0.1f, 5.0f);

    cb.gain[0]  = clamp_f(p.gain_r,       0.0f, 8.0f);
    cb.gain[1]  = clamp_f(p.gain_g,       0.0f, 8.0f);
    cb.gain[2]  = clamp_f(p.gain_b,       0.0f, 8.0f);
    cb.gain[3]  = clamp_f(p.gain_master,  0.0f, 8.0f);

    cb.hvh0[0]  = clamp_f(p.hvh[0], -180.0f, 180.0f);
    cb.hvh0[1]  = clamp_f(p.hvh[1], -180.0f, 180.0f);
    cb.hvh0[2]  = clamp_f(p.hvh[2], -180.0f, 180.0f);
    cb.hvh0[3]  = clamp_f(p.hvh[3], -180.0f, 180.0f);
    cb.hvh1[0]  = clamp_f(p.hvh[4], -180.0f, 180.0f);
    cb.hvh1[1]  = clamp_f(p.hvh[5], -180.0f, 180.0f);
    cb.hvh1[2]  = clamp_f(p.sat_shadow,    -1.0f, 2.0f);
    cb.hvh1[3]  = clamp_f(p.sat_highlight, -1.0f, 2.0f);

    cb.hvs0[0]  = clamp_f(p.hvs[0], -1.0f, 2.0f);
    cb.hvs0[1]  = clamp_f(p.hvs[1], -1.0f, 2.0f);
    cb.hvs0[2]  = clamp_f(p.hvs[2], -1.0f, 2.0f);
    cb.hvs0[3]  = clamp_f(p.hvs[3], -1.0f, 2.0f);
    cb.hvs1[0]  = clamp_f(p.hvs[4], -1.0f, 2.0f);
    cb.hvs1[1]  = clamp_f(p.hvs[5], -1.0f, 2.0f);
    cb.hvs1[2]  = clamp_f(p.mix,     0.0f, 1.0f);
    cb.hvs1[3]  = 0.0f;

    if (!update_cb_locked(ctx, &cb, sizeof(cb))) return false;

    ID3D11Buffer* cbs[1] = { m_cb.Get() };
    ID3D11ShaderResourceView*  srvs[1] = { src_srv };
    ID3D11UnorderedAccessView* uavs[1] = { dst_uav };

    ctx->CSSetShader(m_cs_aces_grade.Get(), nullptr, 0);
    ctx->CSSetConstantBuffers(0, 1, cbs);
    ctx->CSSetShaderResources(0, 1, srvs);
    ctx->CSSetUnorderedAccessViews(0, 1, uavs, nullptr);

    ctx->Dispatch(div_ceil_u32(w, 8u), div_ceil_u32(h, 8u), 1u);
    guard.unbind_compute_io();
    return true;
}

bool ColorGpuEngine::run_gpu_scopes_locked(
    ID3D11DeviceContext* ctx,
    D3D11StateGuard& guard,
    ID3D11ShaderResourceView* src_srv,
    uint32_t w, uint32_t h,
    const ScopesParams& p) {

    const uint32_t stride = static_cast<uint32_t>(clamp_i(p.stride, 1, 8));
    const float hdr_ceil  = clamp_f(p.hdr_ceiling, 1.0f, 16.0f);

    CBScopes cb{};
    cb.width         = w;
    cb.height        = h;
    cb.use_oklab_vec = p.use_oklab_vector ? 1u : 0u;
    cb.is_linear_in  = p.is_linear_in     ? 1u : 0u;
    cb.hdr_ceiling   = hdr_ceil;
    cb.stride        = stride;
    cb.pad0          = 0.0f;
    cb.pad1          = 0.0f;

    if (!update_cb_locked(ctx, &cb, sizeof(cb))) return false;

    ID3D11Buffer*              cbs[1]  = { m_cb.Get() };
    ID3D11UnorderedAccessView* uavs[1] = { m_scopes_uav.Get() };
    ID3D11ShaderResourceView*  srvs[1] = { src_srv };

    ctx->CSSetShader(m_cs_scopes_clear.Get(), nullptr, 0);
    ctx->CSSetUnorderedAccessViews(0, 1, uavs, nullptr);
    ctx->Dispatch(div_ceil_u32(kScopeBufDwords, 256u), 1u, 1u);

    ctx->CSSetShader(m_cs_gpu_scopes.Get(), nullptr, 0);
    ctx->CSSetConstantBuffers(0, 1, cbs);
    ctx->CSSetShaderResources(0, 1, srvs);
    ctx->CSSetUnorderedAccessViews(0, 1, uavs, nullptr);

    const uint32_t eff_w = div_ceil_u32(w, stride);
    const uint32_t eff_h = div_ceil_u32(h, stride);
    ctx->Dispatch(div_ceil_u32(eff_w, 16u), div_ceil_u32(eff_h, 16u), 1u);

    guard.unbind_compute_io();

    // Compact 116 KB GPU -> CPU readback (~280x smaller than 4K FP16 RGBA!)
    ctx->CopyResource(m_scopes_staging.Get(), m_scopes_buf.Get());

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(ctx->Map(m_scopes_staging.Get(), 0, D3D11_MAP_READ, 0, &mapped))) {
        return false;
    }

    const auto* raw = static_cast<const uint32_t*>(mapped.pData);
    ScopeSnapshot snap{};
    snap.valid              = true;
    snap.use_oklab_vector   = p.use_oklab_vector;
    snap.hdr_ceiling        = hdr_ceil;
    snap.src_width          = w;
    snap.src_height         = h;
    snap.frame_seq          = m_scope_seq.fetch_add(1u, std::memory_order_relaxed) + 1u;

    std::memcpy(snap.waveform.data(),    raw + kScopeOffWaveform, snap.waveform.size()    * sizeof(uint32_t));
    std::memcpy(snap.parade_r.data(),    raw + kScopeOffParadeR,  snap.parade_r.size()    * sizeof(uint32_t));
    std::memcpy(snap.parade_g.data(),    raw + kScopeOffParadeG,  snap.parade_g.size()    * sizeof(uint32_t));
    std::memcpy(snap.parade_b.data(),    raw + kScopeOffParadeB,  snap.parade_b.size()    * sizeof(uint32_t));
    std::memcpy(snap.vectorscope.data(), raw + kScopeOffVector,   snap.vectorscope.size() * sizeof(uint32_t));
    std::memcpy(snap.cie1931.data(),     raw + kScopeOffCie1931,  snap.cie1931.size()     * sizeof(uint32_t));
    std::memcpy(snap.hist_r.data(),      raw + kScopeOffHistR,    snap.hist_r.size()      * sizeof(uint32_t));
    std::memcpy(snap.hist_g.data(),      raw + kScopeOffHistG,    snap.hist_g.size()      * sizeof(uint32_t));
    std::memcpy(snap.hist_b.data(),      raw + kScopeOffHistB,    snap.hist_b.size()      * sizeof(uint32_t));
    std::memcpy(snap.hist_y.data(),      raw + kScopeOffHistY,    snap.hist_y.size()      * sizeof(uint32_t));

    const uint32_t* meta    = raw + kScopeOffMeta;
    snap.total_pixels       = meta[0];
    snap.hdr_over100_pixels = meta[1];
    snap.clip_zero_pixels   = meta[2];
    snap.non_finite_pixels  = meta[3];
    snap.max_luma           = bits_to_finite_float(meta[4]);
    snap.max_r              = bits_to_finite_float(meta[5]);
    snap.max_g              = bits_to_finite_float(meta[6]);
    snap.max_b              = bits_to_finite_float(meta[7]);

    const uint64_t luma_fp64 = (static_cast<uint64_t>(meta[9]) << 32) | static_cast<uint64_t>(meta[8]);
    snap.mean_luma = (snap.total_pixels > 0u)
        ? (static_cast<double>(luma_fp64) / (256.0 * static_cast<double>(snap.total_pixels)))
        : 0.0;

    ctx->Unmap(m_scopes_staging.Get(), 0);

    {
        std::lock_guard<std::mutex> slk(m_scope_mtx);
        m_last_scopes = snap;
    }

    if (g_scope_window) {
        if (p.display_mode >= 0 && p.display_mode <= 4) {
            g_scope_window->set_mode(p.display_mode);
        }
        g_scope_window->request_repaint();
    }
    return true;
}

bool ColorGpuEngine::execute_command(ID3D11Texture2D* obj_tex, int , const ColorGpuCommand& cmd) {
    if (!obj_tex || cmd.op == ColorOp::None) return false;

    D3D11_TEXTURE2D_DESC desc{};
    obj_tex->GetDesc(&desc);
    if (desc.Width == 0 || desc.Height == 0 || desc.Width > kMaxTextureDim || desc.Height > kMaxTextureDim) {
        return false;
    }
    if (desc.SampleDesc.Count != 1 || desc.ArraySize != 1) {
        log_warn(L"ColorIO: unsupported MSAA or Texture2DArray host texture skipped safely");
        return false;
    }
    if (!is_supported_color_format(desc.Format)) {
        log_warn(L"ColorIO: unsupported texture DXGI_FORMAT skipped safely");
        return false;
    }
    uint64_t pixels = 0;
    if (!checked_mul_u64(desc.Width, desc.Height, pixels) || pixels > kMaxTexturePixels) {
        return false;
    }

    ComPtr<ID3D11Device> dev;
    obj_tex->GetDevice(dev.GetAddressOf());
    if (!dev) return false;

    ComPtr<ID3D11DeviceContext> ctx;
    dev->GetImmediateContext(ctx.GetAddressOf());
    if (!ctx) return false;

    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    if (!ensure_device_locked(dev.Get())) {
        return false;
    }

    D3D11StateGuard state_guard(ctx.Get());

    if (m_pending_flush.exchange(false, std::memory_order_acq_rel)) {
        state_guard.flush_vram_reclaim();
    }

    if (cmd.op == ColorOp::GpuScopes) {
        ComPtr<ID3D11ShaderResourceView> direct_srv;
        ScopedTex src_copy;
        ID3D11ShaderResourceView* srv = nullptr;
        if ((desc.BindFlags & D3D11_BIND_SHADER_RESOURCE) != 0 && desc.SampleDesc.Count == 1) {
            if (SUCCEEDED(dev->CreateShaderResourceView(obj_tex, nullptr, direct_srv.GetAddressOf()))) {
                srv = direct_srv.Get();
            }
        }
        if (!srv) {
            src_copy = acquire_tex_locked(dev.Get(), desc.Width, desc.Height, desc.Format);
            if (!src_copy) return false;
            ctx->CopySubresourceRegion(src_copy->tex.Get(), 0, 0, 0, 0, obj_tex, 0, nullptr);
            srv = src_copy->srv.Get();
        }
        return run_gpu_scopes_locked(ctx.Get(), state_guard, srv, desc.Width, desc.Height, cmd.scopes);
    }

    if (cmd.op == ColorOp::AcesLogGrade) {
        // Snapshot input texture so SRV never aliases UAV
        ScopedTex src_copy = acquire_tex_locked(dev.Get(), desc.Width, desc.Height, desc.Format);
        if (!src_copy) return false;
        ctx->CopySubresourceRegion(src_copy->tex.Get(), 0, 0, 0, 0, obj_tex, 0, nullptr);

        ComPtr<ID3D11UnorderedAccessView> direct_uav;
        ScopedTex fallback_dst;
        ID3D11UnorderedAccessView* dst_uav = nullptr;

        if ((desc.BindFlags & D3D11_BIND_UNORDERED_ACCESS) != 0 &&
            desc.SampleDesc.Count == 1) {
            if (SUCCEEDED(dev->CreateUnorderedAccessView(obj_tex, nullptr, direct_uav.GetAddressOf()))) {
                dst_uav = direct_uav.Get();
            }
        }
        if (!dst_uav) {
            fallback_dst = acquire_tex_locked(dev.Get(), desc.Width, desc.Height, desc.Format);
            if (!fallback_dst) return false;
            dst_uav = fallback_dst->uav.Get();
        }

        const bool ok = run_aces_grade_locked(
            ctx.Get(), state_guard, src_copy->srv.Get(), dst_uav,
            desc.Width, desc.Height, cmd.aces);

        if (ok && fallback_dst) {
            state_guard.unbind_compute_io();
            ctx->CopySubresourceRegion(obj_tex, 0, 0, 0, 0, fallback_dst->tex.Get(), 0, nullptr);
        }
        return ok;
    }

    return false;
}

}
