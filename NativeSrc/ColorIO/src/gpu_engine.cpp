#include "gpu_engine.hpp"
#include "../../PublicSDK/frame_graph.hpp"
#include "scope_window.hpp"

#include "aces_log_grade_dxbc.hpp"
#include "scopes_clear_dxbc.hpp"
#include "gpu_scopes_dxbc.hpp"
#include "curves_wheels_grade_dxbc.hpp"

namespace scio {

using Microsoft::WRL::ComPtr;
using aul2box_bus::D3D11StateGuard;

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
    float    offset[4];

    float    hvh0[4];
    float    hvh1[4];
    float    hvs0[4];
    float    hvs1[4];       // [2]=mix, [3]=peak_nits

    float    lut_dmin[4];   // [0..2]=domain_min, [3]=lut_strength
    float    lut_dmax[4];   // [0..2]=domain_max, [3]=(float)lut_size
    uint32_t lut_flags[4];  // [0]=lut_enabled, [1]=lut_space
};
static_assert(sizeof(CBAcesLogGrade) == 224 && sizeof(CBAcesLogGrade) % 16 == 0);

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

struct alignas(16) CBCurvesWheelsGrade {
    uint32_t width;
    uint32_t height;
    float    mix;
    float    pad0;

    float    lift[4];
    float    gamma[4];
    float    gain[4];
    float    tone[4];

    float    lut[256][4];
};
static_assert(sizeof(CBCurvesWheelsGrade) == 4176 && sizeof(CBCurvesWheelsGrade) % 16 == 0);

constexpr uint32_t kSharedCbBytes = 256u;

float bits_to_finite_float(uint32_t bits) noexcept {
    float f = 0.0f;
    std::memcpy(&f, &bits, sizeof(f));
    return std::isfinite(f) ? f : 0.0f;
}

double qpc_now_us() noexcept {
    static LARGE_INTEGER freq = []() {
        LARGE_INTEGER f{};
        QueryPerformanceFrequency(&f);
        return f;
    }();
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    return (freq.QuadPart > 0) ? (static_cast<double>(now.QuadPart) * 1.0e6 / static_cast<double>(freq.QuadPart)) : 0.0;
}

} // namespace

bool ColorGpuEngine::stat_file_w(LPCWSTR path, FileStamp& out) noexcept {
    out = FileStamp{};
    if (!path || path[0] == L'\0') return false;
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!GetFileAttributesExW(path, GetFileExInfoStandard, &fad)) return false;
    out.mtime = (static_cast<uint64_t>(fad.ftLastWriteTime.dwHighDateTime) << 32u) |
                 static_cast<uint64_t>(fad.ftLastWriteTime.dwLowDateTime);
    out.size  = (static_cast<uint64_t>(fad.nFileSizeHigh) << 32u) |
                 static_cast<uint64_t>(fad.nFileSizeLow);
    return true;
}

ScopeSnapshot ColorGpuEngine::latest_scopes() const {
    std::lock_guard<std::mutex> lk(m_scope_mtx);
    return m_last_scopes;
}

ID3D11ShaderResourceView* ColorGpuEngine::get_last_lut_srv() const noexcept {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    if (ID3D11ShaderResourceView* p = m_lut3d.srv.Get()) {
        p->AddRef();
        return p;
    }
    return nullptr;
}

bool ColorGpuEngine::get_aov_meta(uint32_t channel_id, Aul2AovMeta* out_meta) const noexcept {
    if (!out_meta || out_meta->struct_size < sizeof(Aul2AovMeta)) return false;
    if (channel_id != aul2box_bus::kAovChannelLut3D) return false;
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    if (!m_lut3d.srv || m_lut3d.size_3d < 2u) return false;
    out_meta->frame_id    = m_last_frame_id;
    out_meta->width       = m_lut3d.size_3d;
    out_meta->height      = m_lut3d.size_3d;
    out_meta->flags       = aul2box_bus::kAovFlagValid | aul2box_bus::kAovFlagHasLut3D;
    out_meta->depth_near  = 0.0f;
    out_meta->depth_far   = static_cast<float>(m_lut3d.size_3d);
    out_meta->gpu_time_ms = m_last_gpu_ms;
    return true;
}

uint64_t ColorGpuEngine::pool_used_bytes() const {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    return m_vram_used_bytes + m_lut3d.bytes;
}

double ColorGpuEngine::last_gpu_ms() const noexcept {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    return m_last_gpu_ms;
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
    if (m_lut3d.bytes > 0) {
        freed += m_lut3d.bytes;
        m_lut3d = CachedLut3D{};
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

void ColorGpuEngine::invalidate_lut_cache() noexcept {
    try {
        std::lock_guard<std::mutex> lk(m_gpu_mtx);
        if (m_lut3d.srv || m_lut3d.bytes > 0) {
            m_lut3d = CachedLut3D{};
            m_pending_flush.store(true, std::memory_order_release);
        }
    } catch (...) {
    }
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
    m_gpu_timer.reset();
    m_pool.clear();
    m_vram_used_bytes = 0;

    m_lut3d = CachedLut3D{};
    m_fallback_lut_srv.Reset();
    m_fallback_lut_tex.Reset();

    for (uint32_t i = 0; i < kScopeRingSlots; ++i) {
        m_scope_ring[i].staging.Reset();
        m_scope_ring[i].pending = false;
    }
    m_scope_write_idx = 0;
    m_scope_read_idx  = 0;

    m_scopes_uav.Reset();
    m_scopes_buf.Reset();

    m_cs_aces_grade.Reset();
    m_cs_scopes_clear.Reset();
    m_cs_gpu_scopes.Reset();
    m_cs_curves_wheels.Reset();
    m_cb_curves.Reset();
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

    if (FAILED(dev->CreateComputeShader(g_aces_log_grade_dxbc,      sizeof(g_aces_log_grade_dxbc),      nullptr, m_cs_aces_grade.GetAddressOf())) ||
        FAILED(dev->CreateComputeShader(g_scopes_clear_dxbc,        sizeof(g_scopes_clear_dxbc),        nullptr, m_cs_scopes_clear.GetAddressOf())) ||
        FAILED(dev->CreateComputeShader(g_gpu_scopes_dxbc,          sizeof(g_gpu_scopes_dxbc),          nullptr, m_cs_gpu_scopes.GetAddressOf())) ||
        FAILED(dev->CreateComputeShader(g_curves_wheels_grade_dxbc, sizeof(g_curves_wheels_grade_dxbc), nullptr, m_cs_curves_wheels.GetAddressOf()))) {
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

    cbd.ByteWidth = static_cast<UINT>(sizeof(CBCurvesWheelsGrade));
    if (FAILED(dev->CreateBuffer(&cbd, nullptr, m_cb_curves.GetAddressOf()))) {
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

    // Triple-buffered non-blocking async staging ring for GPU Scopes (0 pipeline stalls)
    D3D11_BUFFER_DESC stg{};
    stg.ByteWidth      = kScopeBufBytes;
    stg.Usage          = D3D11_USAGE_STAGING;
    stg.BindFlags      = 0u;
    stg.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    for (uint32_t i = 0; i < kScopeRingSlots; ++i) {
        if (FAILED(dev->CreateBuffer(&stg, nullptr, m_scope_ring[i].staging.GetAddressOf()))) {
            release_device_resources_locked();
            return false;
        }
        m_scope_ring[i].pending = false;
    }

    // 2x2x2 identity fallback Texture3D so t1 is always validly bound
    {
        uint16_t id_lut[2 * 2 * 2 * 4]{};
        const uint16_t h0 = float_to_half_safe(0.0f);
        const uint16_t h1 = float_to_half_safe(1.0f);
        for (int b = 0; b < 2; ++b) {
            for (int g = 0; g < 2; ++g) {
                for (int r = 0; r < 2; ++r) {
                    const int idx = (b * 4 + g * 2 + r) * 4;
                    id_lut[idx + 0] = r ? h1 : h0;
                    id_lut[idx + 1] = g ? h1 : h0;
                    id_lut[idx + 2] = b ? h1 : h0;
                    id_lut[idx + 3] = h1;
                }
            }
        }
        D3D11_TEXTURE3D_DESC td3{};
        td3.Width     = 2u;
        td3.Height    = 2u;
        td3.Depth     = 2u;
        td3.MipLevels = 1u;
        td3.Format    = DXGI_FORMAT_R16G16B16A16_FLOAT;
        td3.Usage     = D3D11_USAGE_IMMUTABLE;
        td3.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA init{};
        init.pSysMem          = id_lut;
        init.SysMemPitch      = 2u * 8u;
        init.SysMemSlicePitch = 2u * 2u * 8u;
        if (FAILED(dev->CreateTexture3D(&td3, &init, m_fallback_lut_tex.GetAddressOf())) ||
            FAILED(dev->CreateShaderResourceView(m_fallback_lut_tex.Get(), nullptr, m_fallback_lut_srv.GetAddressOf()))) {
            release_device_resources_locked();
            return false;
        }
    }

    m_gpu_timer.init(dev);
    m_device_ready = true;
    return true;
}

bool ColorGpuEngine::ensure_lut3d_locked(ID3D11Device* dev, const std::wstring& path) {
    if (!dev || path.empty()) return false;
    FileStamp st{};
    if (!stat_file_w(path.c_str(), st)) return false;
    const uint32_t target_grid = static_cast<uint32_t>(get_lut_grid_size());

    if (m_lut3d.srv && m_lut3d.path == path && m_lut3d.stamp == st && m_lut3d.requested_grid_size == target_grid) {
        return true;
    }

    CubeLutData parsed;
    if (!load_cube_lut_file(path.c_str(), parsed, target_grid) || !parsed.valid || parsed.size_3d < 2u) {
        return false;
    }

    const uint32_t n = parsed.size_3d;
    D3D11_TEXTURE3D_DESC td3{};
    td3.Width     = n;
    td3.Height    = n;
    td3.Depth     = n;
    td3.MipLevels = 1u;
    td3.Format    = DXGI_FORMAT_R16G16B16A16_FLOAT;
    td3.Usage     = D3D11_USAGE_IMMUTABLE;
    td3.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA init{};
    init.pSysMem          = parsed.rgba16f.data();
    init.SysMemPitch      = n * 8u;
    init.SysMemSlicePitch = n * n * 8u;

    ComPtr<ID3D11Texture3D> tex3d;
    ComPtr<ID3D11ShaderResourceView> srv3d;
    if (FAILED(dev->CreateTexture3D(&td3, &init, tex3d.GetAddressOf())) ||
        FAILED(dev->CreateShaderResourceView(tex3d.Get(), nullptr, srv3d.GetAddressOf()))) {
        return false;
    }

    m_lut3d.path                = path;
    m_lut3d.stamp               = st;
    m_lut3d.requested_grid_size = target_grid;
    m_lut3d.size_3d             = n;
    m_lut3d.domain_min[0] = parsed.domain_min[0];
    m_lut3d.domain_min[1] = parsed.domain_min[1];
    m_lut3d.domain_min[2] = parsed.domain_min[2];
    m_lut3d.domain_max[0] = parsed.domain_max[0];
    m_lut3d.domain_max[1] = parsed.domain_max[1];
    m_lut3d.domain_max[2] = parsed.domain_max[2];
    m_lut3d.bytes         = static_cast<uint64_t>(n) * n * n * 8ULL;
    m_lut3d.tex           = std::move(tex3d);
    m_lut3d.srv           = std::move(srv3d);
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

    PooledTex* raw = entry.get();
    m_pool.push_back(std::move(entry));
    m_vram_used_bytes += bytes;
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
    ID3D11Device* dev,
    ID3D11DeviceContext* ctx,
    D3D11StateGuard& guard,
    ID3D11ShaderResourceView* src_srv,
    ID3D11UnorderedAccessView* dst_uav,
    uint32_t w, uint32_t h,
    const AcesGradeParams& p) {

    const bool want_lut = (!p.lut_path.empty() && p.lut_strength > 1e-4f);
    bool lut_ready = false;
    if (want_lut) {
        lut_ready = ensure_lut3d_locked(dev, p.lut_path);
    }

    CBAcesLogGrade cb{};
    cb.width         = w;
    cb.height        = h;
    cb.idt_mode      = static_cast<uint32_t>(clamp_i(p.idt_mode, 0, 9));
    cb.odt_mode      = static_cast<uint32_t>(clamp_i(p.odt_mode, 0, static_cast<int>(kMaxOdtMode)));

    cb.exposure_ev   = clamp_f(p.exposure_ev,   -12.0f, 12.0f);
    cb.temperature   = clamp_f(p.temperature,    -1.0f,  1.0f);
    cb.tint          = clamp_f(p.tint,           -1.0f,  1.0f);
    cb.contrast      = clamp_f(p.contrast,       0.05f,  4.0f);

    cb.shadow_bal    = clamp_f(p.shadow_bal,     -4.0f,  4.0f);
    cb.midtone_bal   = clamp_f(p.midtone_bal,    -4.0f,  4.0f);
    cb.highlight_bal = clamp_f(p.highlight_bal,  -4.0f,  4.0f);
    cb.saturation    = clamp_f(p.saturation,      0.0f,  4.0f);

    cb.lift[0]    = clamp_f(p.lift_r,        -1.0f, 1.0f);
    cb.lift[1]    = clamp_f(p.lift_g,        -1.0f, 1.0f);
    cb.lift[2]    = clamp_f(p.lift_b,        -1.0f, 1.0f);
    cb.lift[3]    = clamp_f(p.lift_master,   -1.0f, 1.0f);

    cb.gamma[0]   = clamp_f(p.gamma_r,        0.1f, 5.0f);
    cb.gamma[1]   = clamp_f(p.gamma_g,        0.1f, 5.0f);
    cb.gamma[2]   = clamp_f(p.gamma_b,        0.1f, 5.0f);
    cb.gamma[3]   = clamp_f(p.gamma_master,   0.1f, 5.0f);

    cb.gain[0]    = clamp_f(p.gain_r,         0.0f, 8.0f);
    cb.gain[1]    = clamp_f(p.gain_g,         0.0f, 8.0f);
    cb.gain[2]    = clamp_f(p.gain_b,         0.0f, 8.0f);
    cb.gain[3]    = clamp_f(p.gain_master,    0.0f, 8.0f);

    cb.offset[0]  = clamp_f(p.offset_r,      -1.0f, 1.0f);
    cb.offset[1]  = clamp_f(p.offset_g,      -1.0f, 1.0f);
    cb.offset[2]  = clamp_f(p.offset_b,      -1.0f, 1.0f);
    cb.offset[3]  = clamp_f(p.offset_master, -1.0f, 1.0f);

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
    const uint32_t ws = static_cast<uint32_t>(clamp_i((p.working_space >= 0) ? p.working_space : get_default_working_space(), 0, 2));
    const uint32_t hdr_rolloff_bit = is_auto_hdr_tonemap_enabled() ? 8u : 0u;
    cb.lut_flags[2] = (p.legacy_peak ? 1u : 0u) | ((ws & 3u) << 1u) | hdr_rolloff_bit;
    cb.hvs1[3]  = clamp_f(p.peak_nits, 100.0f, 10000.0f);
    if (p.legacy_peak && cb.hvs1[3] <= 105.0f &&
        (p.odt_mode == 5 || p.odt_mode == 7 || p.odt_mode == 9)) cb.hvs1[3] = 1000.0f;

    if (lut_ready && m_lut3d.srv) {
        cb.lut_dmin[0]  = m_lut3d.domain_min[0];
        cb.lut_dmin[1]  = m_lut3d.domain_min[1];
        cb.lut_dmin[2]  = m_lut3d.domain_min[2];
        cb.lut_dmin[3]  = clamp_f(p.lut_strength, 0.0f, 1.0f);
        cb.lut_dmax[0]  = m_lut3d.domain_max[0];
        cb.lut_dmax[1]  = m_lut3d.domain_max[1];
        cb.lut_dmax[2]  = m_lut3d.domain_max[2];
        cb.lut_dmax[3]  = static_cast<float>(m_lut3d.size_3d);
        cb.lut_flags[0] = 1u;
        cb.lut_flags[1] = (p.lut_space != 0) ? 1u : 0u;
    } else {
        cb.lut_dmin[0] = cb.lut_dmin[1] = cb.lut_dmin[2] = 0.0f;
        cb.lut_dmin[3] = 0.0f;
        cb.lut_dmax[0] = cb.lut_dmax[1] = cb.lut_dmax[2] = 1.0f;
        cb.lut_dmax[3] = 2.0f;
        cb.lut_flags[0] = 0u;
        cb.lut_flags[1] = 0u;
    }
    cb.lut_flags[3] = p.look_only;
    if (p.look_only > 1u) cb.lut_dmin[3] = clamp_f(p.lut_strength, 0.0f, 1.0f);

    if (!update_cb_locked(ctx, &cb, sizeof(cb))) return false;

    ID3D11Buffer* cbs[1] = { m_cb.Get() };
    ID3D11ShaderResourceView* srvs[2] = {
        src_srv,
        (lut_ready && m_lut3d.srv) ? m_lut3d.srv.Get() : m_fallback_lut_srv.Get()
    };
    ID3D11UnorderedAccessView* uavs[1] = { dst_uav };

    ctx->CSSetShader(m_cs_aces_grade.Get(), nullptr, 0);
    ctx->CSSetConstantBuffers(0, 1, cbs);
    ctx->CSSetShaderResources(0, 2, srvs);
    ctx->CSSetUnorderedAccessViews(0, 1, uavs, nullptr);

    ctx->Dispatch(div_ceil_u32(w, 8u), div_ceil_u32(h, 8u), 1u);
    guard.unbind_compute_io();
    return true;
}

void ColorGpuEngine::reap_scope_ring_locked(ID3D11DeviceContext* ctx) {
    if (!ctx) return;
    bool updated = false;
    for (uint32_t step = 0; step < kScopeRingSlots; ++step) {
        ScopeRingSlot& slot = m_scope_ring[m_scope_read_idx];
        if (!slot.pending || !slot.staging) break;

        D3D11_MAPPED_SUBRESOURCE mapped{};
        const HRESULT hr = ctx->Map(slot.staging.Get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mapped);
        if (hr == DXGI_ERROR_WAS_STILL_DRAWING) {
            break; // Oldest slot still running on GPU — zero stall!
        }
        if (FAILED(hr)) {
            slot.pending = false;
            m_scope_read_idx = (m_scope_read_idx + 1u) % kScopeRingSlots;
            continue;
        }

        const auto* raw = static_cast<const uint32_t*>(mapped.pData);
        ScopeSnapshot snap{};
        snap.valid            = true;
        snap.use_oklab_vector = slot.use_oklab_vector;
        snap.hdr_ceiling      = slot.hdr_ceiling;
        snap.src_width        = slot.src_width;
        snap.src_height       = slot.src_height;
        snap.frame_seq        = m_scope_seq.fetch_add(1u, std::memory_order_relaxed) + 1u;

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

        ctx->Unmap(slot.staging.Get(), 0);

        {
            std::lock_guard<std::mutex> slk(m_scope_mtx);
            m_last_scopes = snap;
        }
        updated = true;

        slot.pending = false;
        m_scope_read_idx = (m_scope_read_idx + 1u) % kScopeRingSlots;
    }

    if (updated && g_scope_window) {
        g_scope_window->request_repaint();
    }
}

bool ColorGpuEngine::run_gpu_scopes_locked(
    ID3D11DeviceContext* ctx,
    D3D11StateGuard& guard,
    ID3D11ShaderResourceView* src_srv,
    uint32_t w, uint32_t h,
    const ScopesParams& p) {

    // 1. Non-blocking reap of any completed staging ring slots from previous frames
    reap_scope_ring_locked(ctx);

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

    // 2. Enqueue async GPU -> staging copy into next free ring slot (never blocks!)
    ScopeRingSlot& wslot = m_scope_ring[m_scope_write_idx];
    if (!wslot.pending && wslot.staging) {
        ctx->CopyResource(wslot.staging.Get(), m_scopes_buf.Get());
        wslot.use_oklab_vector = p.use_oklab_vector;
        wslot.hdr_ceiling      = hdr_ceil;
        wslot.src_width        = w;
        wslot.src_height       = h;
        wslot.pending          = true;
        m_scope_write_idx      = (m_scope_write_idx + 1u) % kScopeRingSlots;
    }

    if (g_scope_window && p.display_mode >= 0 && p.display_mode <= 4) {
        g_scope_window->set_mode(p.display_mode);
    }

    // 3. Opportunistic non-blocking reap (D3D11_MAP_FLAG_DO_NOT_WAIT -> zero pipeline stall!)
    reap_scope_ring_locked(ctx);
    return true;
}

bool ColorGpuEngine::execute_command(ID3D11Texture2D* obj_tex, int frame, const ColorGpuCommand& cmd) {
    if (!obj_tex || cmd.op == ColorOp::None) return false;

    const double cpu_t0 = qpc_now_us();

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

    bool ok = false;
    int draws = 0;
    double gpu_ms = 0.0;
    double vram_kb = 0.0;

    {
        std::lock_guard<std::mutex> lk(m_gpu_mtx);
        if (!ensure_device_locked(dev.Get())) {
            return false;
        }

        D3D11StateGuard state_guard(ctx.Get());

        if (m_pending_flush.exchange(false, std::memory_order_acq_rel)) {
            state_guard.flush_vram_reclaim();
        }

        m_last_frame_id = static_cast<uint64_t>((frame >= 0) ? frame : 0);

        {
            aul2box_bus::ScopedGpuTimer gpu_zone(m_gpu_timer, dev.Get(), ctx.Get());

            if (cmd.op == ColorOp::GpuScopes) {
                const aul2box::HostTextureViews io(dev.Get(), obj_tex, desc, desc.Format, aul2box::TexturePass::ReadOnly);
                ScopedTex src_copy;
                auto* srv = io.input.Get();
                if (!srv) {
                    src_copy = acquire_tex_locked(dev.Get(), desc.Width, desc.Height, desc.Format);
                    if (!src_copy) return false;
                    ctx->CopySubresourceRegion(src_copy->tex.Get(), 0, 0, 0, 0, obj_tex, 0, nullptr);
                    srv = src_copy->srv.Get();
                }
                ok = run_gpu_scopes_locked(ctx.Get(), state_guard, srv, desc.Width, desc.Height, cmd.scopes);
                draws = 2;
            } else if (cmd.op == ColorOp::AcesLogGrade) {
                aul2box::FrameGraph io(dev.Get(), ctx.Get(), obj_tex, desc, desc.Format,
                                        aul2box::TexturePass::Filter, cmd.measure_graded);
                ScopedTex src_copy, fallback_dst;
                if (!io.input) src_copy = acquire_tex_locked(dev.Get(), desc.Width, desc.Height, desc.Format);
                if (!io.output) fallback_dst = acquire_tex_locked(dev.Get(), desc.Width, desc.Height, desc.Format);
                if ((!io.input && !src_copy) || (!io.output && !fallback_dst)) {
                    return false;
                }
                if (src_copy)
                    ctx->CopySubresourceRegion(src_copy->tex.Get(), 0, 0, 0, 0, obj_tex, 0, nullptr);
                auto* src_srv = io.input ? io.input : src_copy->srv.Get();
                auto* dst_uav = io.output ? io.output : fallback_dst->uav.Get();

                ok = run_aces_grade_locked(
                    dev.Get(), ctx.Get(), state_guard, src_srv, dst_uav,
                    desc.Width, desc.Height, cmd.aces);
                draws = 1;

                if (ok && cmd.measure_graded) {
                    state_guard.unbind_compute_io();
                    auto* graded = fallback_dst ? fallback_dst->srv.Get() : io.result_srv();
                    // A scopes failure must never cause a second grade on fallback.
                    if (graded && run_gpu_scopes_locked(ctx.Get(),state_guard,graded,desc.Width,desc.Height,cmd.scopes))
                        draws += 2;
                }
                if (ok) io.commit(state_guard, fallback_dst ? fallback_dst->tex.Get() : nullptr);
            }
        }

        gpu_ms = m_gpu_timer.last_ms();
        m_last_gpu_ms = gpu_ms;
        vram_kb = static_cast<double>(m_vram_used_bytes + m_lut3d.bytes) / 1024.0;
    }

    const double cpu_us = (std::max)(0.0, qpc_now_us() - cpu_t0);
    aul2box_bus::report_gpu_metrics("ColorIO", cpu_us, gpu_ms, vram_kb, draws, 0);
    return ok;
}

bool ColorGpuEngine::run_curves_wheels_locked(
    ID3D11DeviceContext* ctx,
    D3D11StateGuard& guard,
    ID3D11ShaderResourceView* src_srv,
    ID3D11UnorderedAccessView* dst_uav,
    uint32_t w, uint32_t h,
    const BakedGradeSlot& baked,
    float mix) {
    if (!ctx || !m_cb_curves || !m_cs_curves_wheels || !src_srv || !dst_uav) return false;

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(ctx->Map(m_cb_curves.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
        return false;
    }
    auto* cb = static_cast<CBCurvesWheelsGrade*>(mapped.pData);
    cb->width  = w;
    cb->height = h;
    cb->mix    = clamp_f(mix, 0.0f, 1.0f);
    cb->pad0   = 0.0f;

    cb->lift[0]  = baked.lift_rgb[0];
    cb->lift[1]  = baked.lift_rgb[1];
    cb->lift[2]  = baked.lift_rgb[2];
    cb->lift[3]  = baked.lift_y;

    cb->gamma[0] = baked.gamma_rgb[0];
    cb->gamma[1] = baked.gamma_rgb[1];
    cb->gamma[2] = baked.gamma_rgb[2];
    cb->gamma[3] = baked.gamma_y;

    cb->gain[0]  = baked.gain_rgb[0];
    cb->gain[1]  = baked.gain_rgb[1];
    cb->gain[2]  = baked.gain_rgb[2];
    cb->gain[3]  = baked.gain_y;

    cb->tone[0]  = baked.contrast;
    cb->tone[1]  = baked.saturation;
    cb->tone[2]  = baked.temp;
    cb->tone[3]  = baked.tint;

    for (size_t i = 0; i < 256; ++i) {
        cb->lut[i][0] = baked.lut_r[i];
        cb->lut[i][1] = baked.lut_g[i];
        cb->lut[i][2] = baked.lut_b[i];
        cb->lut[i][3] = 0.0f;
    }
    ctx->Unmap(m_cb_curves.Get(), 0);

    ID3D11Buffer* cbs[1]             = { m_cb_curves.Get() };
    ID3D11ShaderResourceView* srvs[1]= { src_srv };
    ID3D11UnorderedAccessView* uavs[1]= { dst_uav };

    ctx->CSSetShader(m_cs_curves_wheels.Get(), nullptr, 0);
    ctx->CSSetConstantBuffers(0, 1, cbs);
    ctx->CSSetShaderResources(0, 1, srvs);
    ctx->CSSetUnorderedAccessViews(0, 1, uavs, nullptr);

    ctx->Dispatch(div_ceil_u32(w, 8u), div_ceil_u32(h, 8u), 1u);
    guard.unbind_compute_io();
    return true;
}

bool ColorGpuEngine::execute_curves_wheels(ID3D11Texture2D* obj_tex, int frame, const BakedGradeSlot& baked, float mix) {
    if (!obj_tex) return false;
    if (!baked.active || mix <= 1e-4f) return true;

    const double cpu_t0 = qpc_now_us();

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

    bool ok = false;
    double gpu_ms = 0.0;
    double vram_kb = 0.0;

    {
        std::lock_guard<std::mutex> lk(m_gpu_mtx);
        if (!ensure_device_locked(dev.Get())) {
            return false;
        }

        D3D11StateGuard state_guard(ctx.Get());

        if (m_pending_flush.exchange(false, std::memory_order_acq_rel)) {
            state_guard.flush_vram_reclaim();
        }

        m_last_frame_id = static_cast<uint64_t>((frame >= 0) ? frame : 0);

        {
            aul2box_bus::ScopedGpuTimer gpu_zone(m_gpu_timer, dev.Get(), ctx.Get());

            aul2box::FrameGraph io(dev.Get(), ctx.Get(), obj_tex, desc, desc.Format,
                                   aul2box::TexturePass::Filter, false);
            ScopedTex src_copy, fallback_dst;
            if (!io.input)  src_copy     = acquire_tex_locked(dev.Get(), desc.Width, desc.Height, desc.Format);
            if (!io.output) fallback_dst = acquire_tex_locked(dev.Get(), desc.Width, desc.Height, desc.Format);
            if ((!io.input && !src_copy) || (!io.output && !fallback_dst)) {
                return false;
            }
            if (src_copy) {
                ctx->CopySubresourceRegion(src_copy->tex.Get(), 0, 0, 0, 0, obj_tex, 0, nullptr);
            }
            auto* src_srv = io.input  ? io.input  : src_copy->srv.Get();
            auto* dst_uav = io.output ? io.output : fallback_dst->uav.Get();

            ok = run_curves_wheels_locked(ctx.Get(), state_guard, src_srv, dst_uav,
                                          desc.Width, desc.Height, baked, mix);
            if (ok) {
                io.commit(state_guard, fallback_dst ? fallback_dst->tex.Get() : nullptr);
            }
        }

        gpu_ms = m_gpu_timer.last_ms();
        m_last_gpu_ms = gpu_ms;
        vram_kb = static_cast<double>(m_vram_used_bytes + m_lut3d.bytes) / 1024.0;
    }

    const double cpu_us = (std::max)(0.0, qpc_now_us() - cpu_t0);
    aul2box_bus::report_gpu_metrics("ColorIO", cpu_us, gpu_ms, vram_kb, 1, 0);
    return ok;
}

} // namespace scio
