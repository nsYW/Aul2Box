#include "frame_pool.hpp"
#include "gpu_engine.hpp"
#include "../../PublicSDK/frame_graph.hpp"
#include "../../PublicSDK/d3d11_state_guard.hpp"

#include "jfa_seed_dxbc.hpp"
#include "jfa_step_dxbc.hpp"
#include "jfa_sdf_dxbc.hpp"
#include "rc_2d_cascade_dxbc.hpp"
#include "rc_2d_resolve_dxbc.hpp"
#include "kawase_down_dxbc.hpp"
#include "kawase_up_dxbc.hpp"
#include "kuwahara_tensor_h_dxbc.hpp"
#include "kuwahara_tensor_v_dxbc.hpp"
#include "kuwahara_aniso_dxbc.hpp"
#include "fluid_maccormack_dxbc.hpp"
#include "fluid_vorticity_proj_dxbc.hpp"
#include "agx_lut3d_spectral_dxbc.hpp"

namespace gfxcore {

using Microsoft::WRL::ComPtr;

namespace {

struct alignas(16) CBJfaSeed {
    uint32_t width;
    uint32_t height;
    float    alpha_threshold;
    float    luma_threshold;
};
static_assert(sizeof(CBJfaSeed) == 16 && sizeof(CBJfaSeed) % 16 == 0);

struct alignas(16) CBJfaStep {
    uint32_t width;
    uint32_t height;
    uint32_t step;
    uint32_t pad0;
};
static_assert(sizeof(CBJfaStep) == 16 && sizeof(CBJfaStep) % 16 == 0);

struct alignas(16) CBJfaSdf {
    uint32_t width;
    uint32_t height;
    uint32_t output_mode;
    uint32_t write_color;
    float    max_dist;
    float    glow_strength;
    float    outline_width;
    uint32_t has_interior;
    float    glow_color[4];
};
static_assert(sizeof(CBJfaSdf) == 48 && sizeof(CBJfaSdf) % 16 == 0);

struct alignas(16) CBRcCascade {
    uint32_t atlas_w;
    uint32_t atlas_h;
    uint32_t img_w;
    uint32_t img_h;
    uint32_t cascade_idx;
    uint32_t num_cascades;
    uint32_t base_spacing;
    uint32_t max_steps;
    float    interval_base;
    float    emission_boost;
    float    absorption;
    float    luma_threshold;
    float    ambient_sky[4];
};
static_assert(sizeof(CBRcCascade) == 64 && sizeof(CBRcCascade) % 16 == 0);

struct alignas(16) CBRcResolve {
    uint32_t img_w;
    uint32_t img_h;
    uint32_t atlas_w;
    uint32_t atlas_h;
    uint32_t base_spacing;
    float    gi_intensity;
    float    direct_mix;
    float    alpha_glow;
};
static_assert(sizeof(CBRcResolve) == 32 && sizeof(CBRcResolve) % 16 == 0);

struct alignas(16) CBKawaseDown {
    uint32_t dst_w;
    uint32_t dst_h;
    uint32_t src_w;
    uint32_t src_h;
    uint32_t pass_index;
    float    threshold;
    float    soft_knee;
    float    radius;
};
static_assert(sizeof(CBKawaseDown) == 32 && sizeof(CBKawaseDown) % 16 == 0);

struct alignas(16) CBKawaseUp {
    uint32_t dst_w;
    uint32_t dst_h;
    uint32_t src_w;
    uint32_t src_h;
    uint32_t is_final;
    float    radius;
    float    scatter;
    float    alpha_boost;
    float    tint[4];
};
static_assert(sizeof(CBKawaseUp) == 48 && sizeof(CBKawaseUp) % 16 == 0);

struct alignas(16) CBKuwahara {
    uint32_t width;
    uint32_t height;
    int32_t  radius;
    float    sharpness;
    float    eccentricity;
    float    alpha_aniso;
    float    pad0;
    float    pad1;
};
static_assert(sizeof(CBKuwahara) == 32 && sizeof(CBKuwahara) % 16 == 0);

struct alignas(16) CBFluidAdvect {
    uint32_t width;
    uint32_t height;
    uint32_t pass_mode;
    uint32_t use_obstacle;
    float    dt;
    float    dissipation;
    float    splat_x;
    float    splat_y;
    float    splat_fx;
    float    splat_fy;
    float    splat_radius;
    float    blend;
    float    splat_dye[4];
};
static_assert(sizeof(CBFluidAdvect) == 64 && sizeof(CBFluidAdvect) % 16 == 0);

struct alignas(16) CBFluidProj {
    uint32_t width;
    uint32_t height;
    uint32_t pass_mode;
    uint32_t use_obstacle;
    float    dt;
    float    vorticity;
    float    viscosity;
    uint32_t paired;
};
static_assert(sizeof(CBFluidProj) == 32 && sizeof(CBFluidProj) % 16 == 0);

struct alignas(16) CBAgxSpectral {
    uint32_t width;
    uint32_t height;
    uint32_t enable_agx;
    uint32_t lut_size;
    float    exposure_ev;
    float    dispersion;
    float    contrast;
    float    saturation;
    float    vignette;
    float    grain;
    float    lut_strength;
    float    frame_seed;
    float    halation;
    float    halation_tail;
    uint32_t frame_idx;
    uint32_t has_stbn;
    float    halation_tint[4];
    uint32_t film_stock;
    float    gate_weave;
    float    halation_thresh;
    float    pad0;
};
static_assert(sizeof(CBAgxSpectral) == 96 && sizeof(CBAgxSpectral) % 16 == 0);

constexpr uint32_t kStbnDim    = 64u;
constexpr uint32_t kStbnSlices = 16u;

const char* op_metric_name(GpuOp op) noexcept {
    switch (op) {
        case GpuOp::JfaSdf:           return "GfxCore::JfaSdf";
        case GpuOp::RadianceCascades: return "GfxCore::RadianceGI";
        case GpuOp::KawaseBloom:      return "GfxCore::KawaseBloom";
        case GpuOp::Kuwahara:         return "GfxCore::Kuwahara";
        case GpuOp::FluidStep:        return "GfxCore::Fluid";
        case GpuOp::AgxLut3dSpectral: return "GfxCore::AgxSpectral";
        case GpuOp::CinematicPost:    return "GfxCore::CinematicPost";
        case GpuOp::Spectrum:         return "AudioKit::Spectrum";
        default:                      return "GfxCore::Dispatch";
    }
}

bool spectrum_pass(ID3D11Device* dev, ID3D11DeviceContext* ctx, ID3D11Texture2D* image,
                   ID3D11ShaderResourceView* source, ID3D11UnorderedAccessView* dest,
                   UINT w, UINT h, const GpuCommand& cmd) noexcept {
    using Image = bool (*)(ID3D11Device*,ID3D11DeviceContext*,ID3D11Texture2D*,float,float,UINT) noexcept;
    using Pass = bool (*)(ID3D11Device*,ID3D11DeviceContext*,ID3D11ShaderResourceView*,
                          ID3D11UnorderedAccessView*,UINT,UINT,float,float,UINT) noexcept;
    HMODULE audio=nullptr;
    if (!GetModuleHandleExW(0,L"AudioKit.aux2",&audio)) return false;
    bool ok=false;
    if (image) {
        auto fn=reinterpret_cast<Image>(GetProcAddress(audio,"AudioKit_SpectrumV1"));
        ok=fn && fn(dev,ctx,image,1.05f,cmd.spectrum_pulse,cmd.spectrum_mode);
    } else {
        auto fn=reinterpret_cast<Pass>(GetProcAddress(audio,"AudioKit_SpectrumPassV1"));
        ok=fn && fn(dev,ctx,source,dest,w,h,1.05f,cmd.spectrum_pulse,cmd.spectrum_mode);
    }
    FreeLibrary(audio);
    return ok;
}

uint32_t ceil_log2_u32(uint32_t v) noexcept {
    if (v <= 1u) return 1u;
    uint32_t bits = 0u;
    uint32_t x    = v - 1u;
    while (x > 0u) {
        x >>= 1u;
        ++bits;
    }
    return bits;
}

std::vector<uint8_t> generate_stbn_64x64x16() {
    constexpr uint32_t kN2 = kStbnDim * kStbnDim;
    constexpr uint32_t kTotal = kN2 * kStbnSlices;
    std::vector<float> vol(kTotal, 0.0f);

    uint64_t rng = 0x9E3779B97F4A7C15ULL;
    auto next_u32 = [&]() noexcept -> uint32_t {
        rng ^= rng >> 12;
        rng ^= rng << 25;
        rng ^= rng >> 27;
        return static_cast<uint32_t>((rng * 0x2545F4914F6CDD1DULL) >> 32);
    };

    // Exact stratified uniform quantile initialization per temporal slice
    std::vector<uint32_t> perm(kN2);
    for (uint32_t i = 0; i < kN2; ++i) perm[i] = i;
    for (uint32_t t = 0; t < kStbnSlices; ++t) {
        for (uint32_t i = kN2 - 1u; i > 0u; --i) {
            uint32_t j = next_u32() % (i + 1u);
            std::swap(perm[i], perm[j]);
        }
        float* slice = vol.data() + static_cast<size_t>(t) * kN2;
        for (uint32_t i = 0; i < kN2; ++i) {
            slice[i] = (static_cast<float>(perm[i]) + 0.5f) / static_cast<float>(kN2);
        }
    }

    // Spatiotemporal Gaussian kernel weights (sigma_s = 1.9, sigma_t = 1.0)
    struct OffsetW { int dx; int dy; int dt; float w; };
    std::vector<OffsetW> kernel;
    kernel.reserve(48);
    constexpr float kInv2SigS2 = 1.0f / (2.0f * 1.9f * 1.9f);
    constexpr float kInv2SigT2 = 1.0f / (2.0f * 1.0f * 1.0f);
    for (int dt = -1; dt <= 1; ++dt) {
        int rad = (dt == 0) ? 2 : 1;
        for (int dy = -rad; dy <= rad; ++dy) {
            for (int dx = -rad; dx <= rad; ++dx) {
                if (dx == 0 && dy == 0 && dt == 0) continue;
                float r2 = static_cast<float>(dx * dx + dy * dy);
                float t2 = static_cast<float>(dt * dt);
                float w  = std::exp(-r2 * kInv2SigS2 - t2 * kInv2SigT2);
                kernel.push_back({ dx, dy, dt, w });
            }
        }
    }

    auto eval_energy = [&](uint32_t x, uint32_t y, uint32_t t, float val) noexcept -> float {
        float acc = 0.0f;
        for (const auto& k : kernel) {
            uint32_t nx = (x + static_cast<uint32_t>(k.dx + static_cast<int>(kStbnDim))) & (kStbnDim - 1u);
            uint32_t ny = (y + static_cast<uint32_t>(k.dy + static_cast<int>(kStbnDim))) & (kStbnDim - 1u);
            uint32_t nt = (t + static_cast<uint32_t>(k.dt + static_cast<int>(kStbnSlices))) & (kStbnSlices - 1u);
            float nb = vol[static_cast<size_t>(nt) * kN2 + ny * kStbnDim + nx];
            float d  = val - nb;
            acc += k.w / (d * d + 0.04f);
        }
        return acc;
    };

    // 2 passes of intra-slice energy-minimizing swaps (preserves exact uniform histogram per slice)
    for (int pass = 0; pass < 2; ++pass) {
        for (uint32_t t = 0; t < kStbnSlices; ++t) {
            float* slice = vol.data() + static_cast<size_t>(t) * kN2;
            for (uint32_t idxA = 0; idxA < kN2; ++idxA) {
                uint32_t idxB = next_u32() & (kN2 - 1u);
                if (idxA == idxB) continue;
                uint32_t xA = idxA & (kStbnDim - 1u), yA = idxA >> 6u;
                uint32_t xB = idxB & (kStbnDim - 1u), yB = idxB >> 6u;
                float vA = slice[idxA];
                float vB = slice[idxB];
                float e_cur  = eval_energy(xA, yA, t, vA) + eval_energy(xB, yB, t, vB);
                float e_swap = eval_energy(xA, yA, t, vB) + eval_energy(xB, yB, t, vA);
                if (e_swap < e_cur) {
                    slice[idxA] = vB;
                    slice[idxB] = vA;
                }
            }
        }
    }

    std::vector<uint8_t> out(kTotal);
    for (uint32_t i = 0; i < kTotal; ++i) {
        int q = static_cast<int>(vol[i] * 256.0f);
        out[i] = static_cast<uint8_t>(clamp_i(q, 0, 255));
    }
    return out;
}

}

bool GpuEngine::set_lut3d_cpu(int slot, int size, std::vector<float>&& rgba_data) {
    if (slot < 0 || slot >= kMaxLutSlots) return false;
    if (size < 2 || size > 65) return false;
    size_t expected = static_cast<size_t>(size) * static_cast<size_t>(size) * static_cast<size_t>(size) * 4u;
    if (rgba_data.size() != expected) return false;

    std::lock_guard<std::mutex> lk(m_lut_cpu_mtx);
    LutCpuSlot& dst = m_lut_cpu[static_cast<size_t>(slot)];
    dst.size = size;
    dst.rgba = std::move(rgba_data);
    ++dst.generation;
    return true;
}

void GpuEngine::clear_vram_cache() {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    clear_vram_pool_locked();
    m_pending_flush.store(true, std::memory_order_release);
}

uint64_t GpuEngine::evict_vram(int pressure_level) {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    if (pressure_level >= aul2box_bus::kPressureCrit) {
        uint64_t freed = clear_vram_pool_locked();
        m_pending_flush.store(true, std::memory_order_release);
        return freed;
    }

    // Soft eviction (WARN): release unused scratch textures + history ring + param cache + fluid CPU snapshots
    uint64_t freed = m_history_ring.purge() + m_param_cache.purge(false);
    auto it = m_scratch_pool.begin();
    while (it != m_scratch_pool.end()) {
        if (!(*it)->in_use) {
            freed += (*it)->bytes;
            m_vram_used_bytes = (m_vram_used_bytes >= (*it)->bytes) ? (m_vram_used_bytes - (*it)->bytes) : 0;
            it = m_scratch_pool.erase(it);
        } else {
            ++it;
        }
    }
    for (auto& kv : m_fluid_sims) {
        if (!kv.second->in_use && !kv.second->snapshots.empty()) {
            freed += kv.second->snap_bytes;
            kv.second->snapshots.clear();
            kv.second->snapshots.shrink_to_fit();
            kv.second->snap_bytes = 0;
        }
    }
    if (freed > 0) {
        m_pending_flush.store(true, std::memory_order_release);
    }
    return freed;
}

uint64_t GpuEngine::trim_to_budget() {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    const uint64_t before = m_vram_used_bytes;
    evict_vram_to_budget_locked(0ULL);
    const uint64_t freed_pool = (before >= m_vram_used_bytes) ? (before - m_vram_used_bytes) : 0ULL;
    const uint64_t freed_hist = m_history_ring.trim_to_budget();
    const uint64_t freed_pc   = m_param_cache.trim_to_budget();
    const uint64_t freed      = freed_pool + freed_hist + freed_pc;
    if (freed > 0ULL) {
        m_pending_flush.store(true, std::memory_order_release);
    }
    return freed;
}

void GpuEngine::shutdown() {
    {
        std::lock_guard<std::mutex> lk(m_gpu_mtx);
        release_device_resources_locked();
    }
    {
        std::lock_guard<std::mutex> lk(m_lut_cpu_mtx);
        for (auto& slot : m_lut_cpu) {
            slot.size = 0;
            slot.generation = 0;
            slot.rgba.clear();
            slot.rgba.shrink_to_fit();
        }
    }
}

uint64_t GpuEngine::vram_used_bytes() const {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    return m_vram_used_bytes + m_history_ring.resident_bytes() + m_param_cache.resident_bytes();
}

static void fluid_dimensions(uint32_t& sw, uint32_t& sh) {
    while (sw > 1024u || sh > 1024u) {
        sw = (std::max)(16u, sw >> 1u);
        sh = (std::max)(16u, sh >> 1u);
    }
}

int GpuEngine::fluid_frame(int64_t id, uint32_t w, uint32_t h, bool paired, bool multigrid) const {
    fluid_dimensions(w, h);
    std::lock_guard<std::mutex> lock(m_gpu_mtx);
    const auto it = m_fluid_sims.find(id);
    if (it == m_fluid_sims.end()) return -1;
    const auto& state = *it->second;
    return state.width == w && state.height == h && state.paired == paired && state.multigrid == multigrid ? state.last_frame : -1;
}

int GpuEngine::active_fluid_count() const {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    return static_cast<int>(m_fluid_sims.size());
}

int GpuEngine::loaded_lut_count() const {
    std::lock_guard<std::mutex> lk(m_lut_cpu_mtx);
    int n = 0;
    for (const auto& s : m_lut_cpu) {
        if (s.size >= 2 && !s.rgba.empty()) ++n;
    }
    return n;
}

uint32_t GpuEngine::last_rc_cascades() const noexcept {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    return m_last_rc_cascades;
}

ID3D11ShaderResourceView* GpuEngine::get_stbn_srv() const noexcept {
    if (!g_gfxcore_stbn_dither.load(std::memory_order_relaxed)) {
        return nullptr;
    }
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    if (ID3D11ShaderResourceView* p = m_stbn_srv.Get()) {
        p->AddRef();
        return p;
    }
    return nullptr;
}

bool GpuEngine::get_aov_meta(uint32_t channel_id, Aul2AovMeta* out_meta) const noexcept {
    if (!out_meta) return false;
    if (out_meta->struct_size != 0u && out_meta->struct_size < sizeof(Aul2AovMeta)) {
        return false;
    }

    std::lock_guard<std::mutex> lk(m_gpu_mtx);

    // Channel 0 (default) or 6: GfxCore_GetStbnSRV (64x64x16 R8_UNORM STBN Texture3D)
    if (channel_id == 0u || channel_id == 6u) {
        if (!m_stbn_srv || !g_gfxcore_stbn_dither.load(std::memory_order_relaxed)) return false;
        std::memset(out_meta, 0, sizeof(Aul2AovMeta));
        out_meta->struct_size = static_cast<uint32_t>(sizeof(Aul2AovMeta));
        out_meta->frame_id    = m_last_frame_id;
        out_meta->width       = kStbnDim;
        out_meta->height      = kStbnDim;
        out_meta->flags       = aul2box_bus::kAovFlagValid;
        out_meta->depth_near  = 0.0f;
        out_meta->depth_far   = static_cast<float>(kStbnSlices);
        out_meta->gpu_time_ms = m_last_gpu_ms;
        return true;
    }

    if (channel_id == aul2box_bus::kAovChannelLut3D) {
        if (m_last_lut_slot >= 0 && m_last_lut_slot < kMaxLutSlots) {
            const LutGpuSlot& gs = m_lut_gpu[static_cast<size_t>(m_last_lut_slot)];
            if (gs.srv && gs.size >= 2) {
                std::memset(out_meta, 0, sizeof(Aul2AovMeta));
                out_meta->struct_size = static_cast<uint32_t>(sizeof(Aul2AovMeta));
                out_meta->frame_id    = m_last_frame_id;
                out_meta->width       = static_cast<uint32_t>(gs.size);
                out_meta->height      = static_cast<uint32_t>(gs.size);
                out_meta->flags       = aul2box_bus::kAovFlagValid | aul2box_bus::kAovFlagHasLut3D;
                out_meta->depth_near  = 0.0f;
                out_meta->depth_far   = static_cast<float>(gs.size);
                out_meta->gpu_time_ms = m_last_gpu_ms;
                return true;
            }
        }
    }

    return false;
}

uint64_t GpuEngine::clear_vram_pool_locked() {
    uint64_t freed = m_vram_used_bytes + m_history_ring.purge() + m_param_cache.purge(false);
    for (auto& kv : m_fluid_sims) {
        freed += kv.second->snap_bytes;
    }
    m_scratch_pool.clear();
    m_fluid_sims.clear();
    for (auto& g : m_lut_gpu) {
        g.srv.Reset();
        g.tex.Reset();
        g.size       = 0;
        g.generation = 0;
        g.bytes      = 0;
    }
    m_vram_used_bytes = 0;
    m_last_lut_slot   = -1;
    return freed;
}

void GpuEngine::release_device_resources_locked() {
    scripts_ = {};
    m_gpu_timer.reset();
    clear_vram_pool_locked();

    m_stbn_srv.Reset();
    m_stbn_tex.Reset();
    m_dummy_black_2d_srv.Reset();
    m_dummy_black_2d_tex.Reset();
    m_dummy_lut3d_srv.Reset();
    m_dummy_lut3d_tex.Reset();

    m_cs_jfa_seed.Reset();
    m_cs_jfa_step.Reset();
    m_cs_jfa_sdf.Reset();
    m_cs_rc_cascade.Reset();
    m_cs_rc_resolve.Reset();
    m_cs_kawase_down.Reset();
    m_cs_kawase_up.Reset();
    m_cs_kuwahara_tensor_h.Reset();
    m_cs_kuwahara_tensor_v.Reset();
    m_cs_kuwahara.Reset();
    m_cs_fluid_advect.Reset();
    m_cs_fluid_proj.Reset();
    m_cs_agx_spectral.Reset();

    m_samp_linear_clamp.Reset();
    m_cb_dynamic.Reset();
    m_device.Reset();
}

bool GpuEngine::ensure_device_locked(ID3D11Device* dev) {
    if (!dev) return false;

    if (m_device.Get() == dev && m_cb_dynamic && m_cs_agx_spectral && m_cs_kuwahara_tensor_v) {
        if (FAILED(dev->GetDeviceRemovedReason())) {
            log_warn(L"GfxCore detected D3D11 device removal; clearing GPU pool");
            release_device_resources_locked();
            return false;
        }
        return true;
    }

    if (m_device != nullptr) {
        release_device_resources_locked();
    }
    if (FAILED(dev->GetDeviceRemovedReason())) {
        release_device_resources_locked();
        return false;
    }

    m_device = dev;

    D3D11_BUFFER_DESC cbd{};
    cbd.ByteWidth      = kDynamicCbBytes;
    cbd.Usage          = D3D11_USAGE_DYNAMIC;
    cbd.BindFlags      = D3D11_BIND_CONSTANT_BUFFER;
    cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(dev->CreateBuffer(&cbd, nullptr, m_cb_dynamic.GetAddressOf()))) {
        release_device_resources_locked();
        return false;
    }

    D3D11_SAMPLER_DESC sd{};
    sd.Filter         = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU       = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.AddressV       = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.AddressW       = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sd.MinLOD         = 0.0f;
    sd.MaxLOD         = D3D11_FLOAT32_MAX;
    if (FAILED(dev->CreateSamplerState(&sd, m_samp_linear_clamp.GetAddressOf()))) {
        release_device_resources_locked();
        return false;
    }

    auto make_cs = [&](const unsigned char* bc, size_t sz, ComPtr<ID3D11ComputeShader>& out) -> bool {
        return SUCCEEDED(dev->CreateComputeShader(bc, sz, nullptr, out.GetAddressOf()));
    };

    bool ok =
        make_cs(g_jfa_seed_cs_dxbc,             sizeof(g_jfa_seed_cs_dxbc),             m_cs_jfa_seed) &&
        make_cs(g_jfa_step_cs_dxbc,             sizeof(g_jfa_step_cs_dxbc),             m_cs_jfa_step) &&
        make_cs(g_jfa_sdf_cs_dxbc,              sizeof(g_jfa_sdf_cs_dxbc),              m_cs_jfa_sdf) &&
        make_cs(g_rc_2d_cascade_cs_dxbc,        sizeof(g_rc_2d_cascade_cs_dxbc),        m_cs_rc_cascade) &&
        make_cs(g_rc_2d_resolve_cs_dxbc,        sizeof(g_rc_2d_resolve_cs_dxbc),        m_cs_rc_resolve) &&
        make_cs(g_kawase_down_cs_dxbc,          sizeof(g_kawase_down_cs_dxbc),          m_cs_kawase_down) &&
        make_cs(g_kawase_up_cs_dxbc,            sizeof(g_kawase_up_cs_dxbc),            m_cs_kawase_up) &&
        make_cs(g_kuwahara_tensor_h_cs_dxbc,    sizeof(g_kuwahara_tensor_h_cs_dxbc),    m_cs_kuwahara_tensor_h) &&
        make_cs(g_kuwahara_tensor_v_cs_dxbc,    sizeof(g_kuwahara_tensor_v_cs_dxbc),    m_cs_kuwahara_tensor_v) &&
        make_cs(g_kuwahara_aniso_cs_dxbc,       sizeof(g_kuwahara_aniso_cs_dxbc),       m_cs_kuwahara) &&
        make_cs(g_fluid_maccormack_cs_dxbc,     sizeof(g_fluid_maccormack_cs_dxbc),     m_cs_fluid_advect) &&
        make_cs(g_fluid_vorticity_proj_cs_dxbc, sizeof(g_fluid_vorticity_proj_cs_dxbc), m_cs_fluid_proj) &&
        make_cs(g_agx_lut3d_spectral_cs_dxbc,   sizeof(g_agx_lut3d_spectral_cs_dxbc),   m_cs_agx_spectral);

    if (!ok) {
        log_error(L"GfxCore failed to create one or more precompiled DXBC compute shaders");
        release_device_resources_locked();
        return false;
    }

    D3D11_TEXTURE3D_DESC td3{};
    td3.Width     = 1;
    td3.Height    = 1;
    td3.Depth     = 1;
    td3.MipLevels = 1;
    td3.Format    = DXGI_FORMAT_R32G32B32A32_FLOAT;
    td3.Usage     = D3D11_USAGE_IMMUTABLE;
    td3.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    const float init_px[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    D3D11_SUBRESOURCE_DATA init_data{};
    init_data.pSysMem          = init_px;
    init_data.SysMemPitch      = sizeof(init_px);
    init_data.SysMemSlicePitch = sizeof(init_px);
    if (FAILED(dev->CreateTexture3D(&td3, &init_data, m_dummy_lut3d_tex.GetAddressOf())) ||
        FAILED(dev->CreateShaderResourceView(m_dummy_lut3d_tex.Get(), nullptr, m_dummy_lut3d_srv.GetAddressOf()))) {
        release_device_resources_locked();
        return false;
    }

    {
        D3D11_TEXTURE2D_DESC td2{};
        td2.Width            = 1;
        td2.Height           = 1;
        td2.MipLevels        = 1;
        td2.ArraySize        = 1;
        td2.Format           = DXGI_FORMAT_R32G32B32A32_FLOAT;
        td2.SampleDesc.Count = 1;
        td2.Usage            = D3D11_USAGE_IMMUTABLE;
        td2.BindFlags        = D3D11_BIND_SHADER_RESOURCE;
        const float black_px[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        D3D11_SUBRESOURCE_DATA init2{};
        init2.pSysMem     = black_px;
        init2.SysMemPitch = sizeof(black_px);
        if (FAILED(dev->CreateTexture2D(&td2, &init2, m_dummy_black_2d_tex.GetAddressOf())) ||
            FAILED(dev->CreateShaderResourceView(m_dummy_black_2d_tex.Get(), nullptr, m_dummy_black_2d_srv.GetAddressOf()))) {
            release_device_resources_locked();
            return false;
        }
    }

    {
        std::vector<uint8_t> stbn_data = generate_stbn_64x64x16();
        D3D11_TEXTURE3D_DESC sd3{};
        sd3.Width     = kStbnDim;
        sd3.Height    = kStbnDim;
        sd3.Depth     = kStbnSlices;
        sd3.MipLevels = 1;
        sd3.Format    = DXGI_FORMAT_R8_UNORM;
        sd3.Usage     = D3D11_USAGE_IMMUTABLE;
        sd3.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA sinit{};
        sinit.pSysMem          = stbn_data.data();
        sinit.SysMemPitch      = kStbnDim;
        sinit.SysMemSlicePitch = kStbnDim * kStbnDim;
        if (FAILED(dev->CreateTexture3D(&sd3, &sinit, m_stbn_tex.GetAddressOf())) ||
            FAILED(dev->CreateShaderResourceView(m_stbn_tex.Get(), nullptr, m_stbn_srv.GetAddressOf()))) {
            release_device_resources_locked();
            return false;
        }
    }

    m_gpu_timer.init(dev);
    return true;
}

bool GpuEngine::create_tex2d_srv_uav(
    ID3D11Device* dev, uint32_t w, uint32_t h, DXGI_FORMAT fmt,
    ComPtr<ID3D11Texture2D>& out_tex,
    ComPtr<ID3D11ShaderResourceView>& out_srv,
    ComPtr<ID3D11UnorderedAccessView>& out_uav) {
    if (!dev || w == 0 || h == 0 || w > kMaxTextureDim || h > kMaxTextureDim) return false;
    uint64_t pixels = 0;
    if (!checked_mul_u64(w, h, pixels) || pixels > kMaxTexturePixels) return false;

    D3D11_TEXTURE2D_DESC td{};
    td.Width              = w;
    td.Height             = h;
    td.MipLevels          = 1;
    td.ArraySize          = 1;
    td.Format             = fmt;
    td.SampleDesc.Count   = 1;
    td.SampleDesc.Quality = 0;
    td.Usage              = D3D11_USAGE_DEFAULT;
    td.BindFlags          = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;

    if (FAILED(dev->CreateTexture2D(&td, nullptr, out_tex.GetAddressOf()))) return false;
    if (FAILED(dev->CreateShaderResourceView(out_tex.Get(), nullptr, out_srv.GetAddressOf()))) return false;
    if (FAILED(dev->CreateUnorderedAccessView(out_tex.Get(), nullptr, out_uav.GetAddressOf()))) return false;
    return true;
}

void GpuEngine::evict_vram_to_budget_locked(uint64_t incoming_bytes) {
    const uint64_t budget = gfxcore_vram_pool_bytes();
    while (m_vram_used_bytes + incoming_bytes > budget) {
        size_t victim_idx = static_cast<size_t>(-1);
        uint64_t oldest_tick = (std::numeric_limits<uint64_t>::max)();
        for (size_t i = 0; i < m_scratch_pool.size(); ++i) {
            if (!m_scratch_pool[i]->in_use && m_scratch_pool[i]->last_tick < oldest_tick) {
                oldest_tick = m_scratch_pool[i]->last_tick;
                victim_idx = i;
            }
        }
        if (victim_idx != static_cast<size_t>(-1)) {
            uint64_t b = m_scratch_pool[victim_idx]->bytes;
            m_vram_used_bytes = (m_vram_used_bytes >= b) ? (m_vram_used_bytes - b) : 0;
            m_scratch_pool.erase(m_scratch_pool.begin() + static_cast<ptrdiff_t>(victim_idx));
            continue;
        }

        if (!m_fluid_sims.empty()) {
            auto victim_it = m_fluid_sims.end();
            uint64_t oldest_f = (std::numeric_limits<uint64_t>::max)();
            for (auto it = m_fluid_sims.begin(); it != m_fluid_sims.end(); ++it) {
                if (!it->second->in_use && it->second->last_tick < oldest_f) {
                    oldest_f = it->second->last_tick;
                    victim_it = it;
                }
            }
            if (victim_it != m_fluid_sims.end()) {
                uint64_t b = victim_it->second->bytes;
                m_vram_used_bytes = (m_vram_used_bytes >= b) ? (m_vram_used_bytes - b) : 0;
                m_fluid_sims.erase(victim_it);
                continue;
            }
        }

        break;
    }
}

GpuEngine::ScopedTex GpuEngine::acquire_tex_locked(uint32_t w, uint32_t h, DXGI_FORMAT fmt) {
    ++m_tick;
    for (auto& pt : m_scratch_pool) {
        if (!pt->in_use && pt->width == w && pt->height == h && pt->format == fmt) {
            pt->in_use    = true;
            pt->last_tick = m_tick;
            return ScopedTex(pt.get());
        }
    }

    uint64_t pixels = 0;
    uint64_t bytes  = 0;
    if (!checked_mul_u64(w, h, pixels) || pixels > kMaxTexturePixels ||
        !checked_mul_u64(pixels, bytes_per_pixel(fmt), bytes)) {
        return ScopedTex();
    }

    evict_vram_to_budget_locked(bytes);

    auto entry = std::make_unique<PoolTexture>();
    if (!create_tex2d_srv_uav(m_device.Get(), w, h, fmt, entry->tex, entry->srv, entry->uav)) {
        return ScopedTex();
    }
    entry->width     = w;
    entry->height    = h;
    entry->format    = fmt;
    entry->bytes     = bytes;
    entry->last_tick = m_tick;
    entry->in_use    = true;

    m_vram_used_bytes += bytes;
    PoolTexture* raw = entry.get();
    m_scratch_pool.push_back(std::move(entry));
    return ScopedTex(raw);
}

bool GpuEngine::upload_cb_locked(ID3D11DeviceContext* ctx, const void* data, size_t size_bytes) {
    if (!ctx || !m_cb_dynamic || !data || size_bytes == 0 || size_bytes > kDynamicCbBytes) return false;
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(ctx->Map(m_cb_dynamic.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
        return false;
    }
    std::memcpy(mapped.pData, data, size_bytes);
    ctx->Unmap(m_cb_dynamic.Get(), 0);
    return true;
}

bool GpuEngine::dispatch_cs_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11ComputeShader* cs,
    const void* cb_data, size_t cb_size,
    ID3D11ShaderResourceView* const* srvs, UINT num_srvs,
    ID3D11UnorderedAccessView* const* uavs, UINT num_uavs,
    uint32_t width, uint32_t height,
    bool bind_sampler) {
    if (!ctx || !cs || width == 0 || height == 0) return false;

    guard.unbind_compute_io();

    if (cb_data && cb_size > 0) {
        if (!upload_cb_locked(ctx, cb_data, cb_size)) return false;
        ID3D11Buffer* cbs[1] = { m_cb_dynamic.Get() };
        ctx->CSSetConstantBuffers(0, 1, cbs);
    }

    if (bind_sampler && m_samp_linear_clamp) {
        ID3D11SamplerState* samps[1] = { m_samp_linear_clamp.Get() };
        ctx->CSSetSamplers(0, 1, samps);
    }

    if (srvs && num_srvs > 0) {
        ctx->CSSetShaderResources(0, num_srvs, srvs);
    }
    if (uavs && num_uavs > 0) {
        ctx->CSSetUnorderedAccessViews(0, num_uavs, uavs, nullptr);
    }

    ctx->CSSetShader(cs, nullptr, 0);
    ctx->Dispatch(div_ceil_u32(width, 8u), div_ceil_u32(height, 8u), 1u);
    ++m_frame_dispatches;

    guard.unbind_compute_io();
    return true;
}

bool GpuEngine::run_jfa_sdf_internal(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11ShaderResourceView* src_srv,
    ID3D11UnorderedAccessView* out_color_uav,
    PoolTexture* sdf_out_tex,
    uint32_t w, uint32_t h,
    const JfaSdfParams& params,
    float luma_threshold,
    bool need_interior) {
    if (!src_srv || !sdf_out_tex) return false;

    ScopedTex ext_a = acquire_tex_locked(w, h, DXGI_FORMAT_R32_UINT);
    ScopedTex ext_b = acquire_tex_locked(w, h, DXGI_FORMAT_R32_UINT);
    if (!ext_a || !ext_b) return false;

    ScopedTex int_a;
    ScopedTex int_b;
    if (need_interior) {
        int_a = acquire_tex_locked(w, h, DXGI_FORMAT_R32_UINT);
        int_b = acquire_tex_locked(w, h, DXGI_FORMAT_R32_UINT);
        if (!int_a || !int_b) return false;
    }

    CBJfaSeed cb_seed{};
    cb_seed.width           = w;
    cb_seed.height          = h;
    cb_seed.alpha_threshold = clamp_f(params.alpha_threshold, 0.001f, 0.999f);
    cb_seed.luma_threshold  = clamp_f(luma_threshold, 0.0f, 65000.0f);

    // When need_interior==false, ext_b safely absorbs u1 during seed and is immediately overwritten by step 0
    ID3D11ShaderResourceView*  seed_srvs[1] = { src_srv };
    ID3D11UnorderedAccessView* seed_uavs[2] = { ext_a->uav.Get(), need_interior ? int_a->uav.Get() : ext_b->uav.Get() };
    if (!dispatch_cs_locked(ctx, guard, m_cs_jfa_seed.Get(), &cb_seed, sizeof(cb_seed), seed_srvs, 1, seed_uavs, 2, w, h, false)) {
        return false;
    }

    // Exact ceil(log2(reach)) JFA schedule (eliminates redundant step >= max_dim passes!)
    const uint32_t max_dim = (std::max)(w, h);
    uint32_t reach = max_dim;
    if (need_interior && params.max_dist > 0.0f) {
        const uint32_t dist_reach = static_cast<uint32_t>(std::ceil(clamp_f(params.max_dist, 2.0f, 16384.0f)));
        reach = (std::min)(max_dim, (std::max)(2u, dist_reach));
    }
    const uint32_t num_steps = ceil_log2_u32(reach);
    uint32_t start_step = (num_steps > 0u) ? (1u << (num_steps - 1u)) : 1u;
    start_step = (std::min)(start_step, 4096u);

    auto run_jfa_chain = [&](PoolTexture* a, PoolTexture* b, bool add_refinement_pass) -> PoolTexture* {
        PoolTexture* cur_in  = a;
        PoolTexture* cur_out = b;
        for (uint32_t step = start_step; step >= 1u; step >>= 1u) {
            CBJfaStep cb{ w, h, step, 0u };
            ID3D11ShaderResourceView*  srvs[1] = { cur_in->srv.Get() };
            ID3D11UnorderedAccessView* uavs[1] = { cur_out->uav.Get() };
            if (!dispatch_cs_locked(ctx, guard, m_cs_jfa_step.Get(), &cb, sizeof(cb), srvs, 1, uavs, 1, w, h, false)) {
                return nullptr;
            }
            std::swap(cur_in, cur_out);
            if (step == 1u) break;
        }
        if (add_refinement_pass) {
            CBJfaStep cb{ w, h, 1u, 0u };
            ID3D11ShaderResourceView*  srvs[1] = { cur_in->srv.Get() };
            ID3D11UnorderedAccessView* uavs[1] = { cur_out->uav.Get() };
            if (!dispatch_cs_locked(ctx, guard, m_cs_jfa_step.Get(), &cb, sizeof(cb), srvs, 1, uavs, 1, w, h, false)) {
                return nullptr;
            }
            std::swap(cur_in, cur_out);
        }
        return cur_in;
    };

    PoolTexture* final_ext = run_jfa_chain(ext_a.get(), ext_b.get(), need_interior);
    if (!final_ext) return false;
    PoolTexture* final_int = need_interior ? run_jfa_chain(int_a.get(), int_b.get(), true) : final_ext;
    if (!final_int) return false;

    CBJfaSdf cb_sdf{};
    cb_sdf.width         = w;
    cb_sdf.height        = h;
    cb_sdf.output_mode   = static_cast<uint32_t>(clamp_i(params.output_mode, 0, 2));
    cb_sdf.write_color   = (out_color_uav != nullptr) ? 1u : 0u;
    cb_sdf.max_dist      = clamp_f(params.max_dist, 1.0f, 16384.0f);
    cb_sdf.glow_strength = clamp_f(params.glow_strength, 0.0f, 32.0f);
    cb_sdf.outline_width = clamp_f(params.outline_width, 0.0f, 128.0f);
    cb_sdf.has_interior  = need_interior ? 1u : 0u;
    cb_sdf.glow_color[0] = clamp_f(params.glow_r, 0.0f, 100.0f);
    cb_sdf.glow_color[1] = clamp_f(params.glow_g, 0.0f, 100.0f);
    cb_sdf.glow_color[2] = clamp_f(params.glow_b, 0.0f, 100.0f);
    cb_sdf.glow_color[3] = 1.0f;

    ID3D11ShaderResourceView*  sdf_srvs[3] = { src_srv, final_ext->srv.Get(), final_int->srv.Get() };
    ID3D11UnorderedAccessView* sdf_uavs[2] = { sdf_out_tex->uav.Get(), out_color_uav };
    return dispatch_cs_locked(ctx, guard, m_cs_jfa_sdf.Get(), &cb_sdf, sizeof(cb_sdf),
                              sdf_srvs, 3, sdf_uavs, (out_color_uav != nullptr) ? 2u : 1u, w, h, false);
}

bool GpuEngine::run_radiance_cascades_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
    uint32_t w, uint32_t h, const RadianceCascadesParams& p) {
    if (!src_srv || !dst_uav) return false;

    // 1. Exterior-only exact ceil(log2(max_dim)) JFA SDF for O(log R) sphere tracing (skips interior JFA!)
    ScopedTex sdf_tex = acquire_tex_locked(w, h, DXGI_FORMAT_R16_FLOAT);
    if (!sdf_tex) return false;

    JfaSdfParams jfa_p{};
    jfa_p.alpha_threshold = 0.10f;
    jfa_p.max_dist        = static_cast<float>((std::max)(w, h));
    if (!run_jfa_sdf_internal(ctx, guard, src_srv, nullptr, sdf_tex.get(), w, h, jfa_p, 0.0f, /*need_interior=*/false)) {
        return false;
    }

    // 2. Dynamic resolution-adaptive cascade hierarchy up to 8 cascades (NO silent 5-cascade clamp!)
    const uint32_t max_dim      = (std::max)(w, h);
    const uint32_t base_spacing = (max_dim <= 128u) ? 1u : ((max_dim <= 4096u) ? 2u : 4u);
    uint32_t       num_cascades = static_cast<uint32_t>(clamp_i(p.num_cascades, 2, 8));

    auto compute_atlas = [&](uint32_t nc, uint32_t& out_aw, uint32_t& out_ah) noexcept {
        const uint32_t top_spacing  = base_spacing << (nc - 1u);
        const uint32_t top_ang_side = 2u << (nc - 1u);
        const uint32_t probes_x_top = (std::max)(1u, div_ceil_u32(w, top_spacing));
        const uint32_t probes_y_top = (std::max)(1u, div_ceil_u32(h, top_spacing));
        out_aw = probes_x_top * top_ang_side;
        out_ah = probes_y_top * top_ang_side;
    };

    uint32_t atlas_w = 0u;
    uint32_t atlas_h = 0u;
    compute_atlas(num_cascades, atlas_w, atlas_h);

    // 24M-pixel atlas ceiling accommodates full 8 cascades through 4K (3840x2304 = 8.85M px)
    while ((atlas_w > kMaxTextureDim || atlas_h > kMaxTextureDim ||
            static_cast<uint64_t>(atlas_w) * atlas_h > 25165824ULL) && num_cascades > 2u) {
        --num_cascades;
        compute_atlas(num_cascades, atlas_w, atlas_h);
    }

    m_last_rc_cascades = num_cascades;

    const DXGI_FORMAT color_fmt = gfxcore_hdr_color_format();
    ScopedTex rc_a = acquire_tex_locked(atlas_w, atlas_h, color_fmt);
    ScopedTex rc_b = acquire_tex_locked(atlas_w, atlas_h, color_fmt);
    if (!rc_a || !rc_b) return false;

    PoolTexture* upper_tex = rc_b.get();
    PoolTexture* out_tex   = rc_a.get();

    for (int c = static_cast<int>(num_cascades) - 1; c >= 0; --c) {
        CBRcCascade cb{};
        cb.atlas_w        = atlas_w;
        cb.atlas_h        = atlas_h;
        cb.img_w          = w;
        cb.img_h          = h;
        cb.cascade_idx    = static_cast<uint32_t>(c);
        cb.num_cascades   = num_cascades;
        cb.base_spacing   = base_spacing;
        cb.max_steps      = 40u;
        cb.interval_base  = clamp_f(p.interval_base, 0.5f, 32.0f);
        cb.emission_boost = clamp_f(p.emission_boost, 0.0f, 32.0f);
        cb.absorption     = clamp_f(p.absorption, 0.0f, 8.0f);
        cb.luma_threshold = clamp_f(p.luma_threshold, 0.0f, 16.0f);
        cb.ambient_sky[0] = clamp_f(p.ambient_r, 0.0f, 16.0f);
        cb.ambient_sky[1] = clamp_f(p.ambient_g, 0.0f, 16.0f);
        cb.ambient_sky[2] = clamp_f(p.ambient_b, 0.0f, 16.0f);
        cb.ambient_sky[3] = clamp_f(p.sky_strength, 0.0f, 8.0f);

        ID3D11ShaderResourceView*  srvs[3] = { src_srv, sdf_tex->srv.Get(), upper_tex->srv.Get() };
        ID3D11UnorderedAccessView* uavs[1] = { out_tex->uav.Get() };
        if (!dispatch_cs_locked(ctx, guard, m_cs_rc_cascade.Get(), &cb, sizeof(cb), srvs, 3, uavs, 1, atlas_w, atlas_h, true)) {
            return false;
        }

        std::swap(upper_tex, out_tex);
    }

    CBRcResolve cb_res{};
    cb_res.img_w        = w;
    cb_res.img_h        = h;
    cb_res.atlas_w      = atlas_w;
    cb_res.atlas_h      = atlas_h;
    cb_res.base_spacing = base_spacing;
    cb_res.gi_intensity = clamp_f(p.gi_intensity, 0.0f, 16.0f);
    cb_res.direct_mix   = clamp_f(p.direct_mix, 0.0f, 4.0f);
    cb_res.alpha_glow   = clamp_f(p.alpha_glow, 0.0f, 4.0f);

    ID3D11ShaderResourceView*  res_srvs[2] = { src_srv, upper_tex->srv.Get() };
    ID3D11UnorderedAccessView* res_uavs[1] = { dst_uav };
    return dispatch_cs_locked(ctx, guard, m_cs_rc_resolve.Get(), &cb_res, sizeof(cb_res), res_srvs, 2, res_uavs, 1, w, h, false);
}

static int halation_mip_count_for_quality(int qual) noexcept {
    return (qual == 0) ? 2 : ((qual == 2) ? 5 : 4);
}

static void select_halation_mip_indices(int qual, size_t mip_count,
                                        size_t& out_in, size_t& out_out) noexcept {
    if (mip_count == 0u) {
        out_in  = 0u;
        out_out = 0u;
        return;
    }
    const size_t desired_in  = (qual == 0) ? 0u : 1u;
    const size_t desired_out = (qual == 0) ? 1u : ((qual == 2) ? 4u : 3u);
    out_in  = (std::min)(desired_in, mip_count - 1u);
    out_out = (std::min)(desired_out, mip_count - 1u);
}

bool GpuEngine::run_kawase_bloom_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
    uint32_t w, uint32_t h, const KawaseBloomParams& p,
    ScopedTex* out_hal_inner,
    ScopedTex* out_hal_outer) {
    if (!src_srv || !dst_uav) return false;

    const int qual = clamp_i(g_gfxcore_bloom_quality.load(std::memory_order_relaxed), 0, 2);
    const int base_levels = clamp_i(p.mip_levels, 2, 7);
    const int levels = (qual == 0) ? clamp_i(base_levels - 2, 2, 4)
                     : (qual == 2) ? clamp_i(base_levels + 2, 5, 7)
                                   : base_levels;
    const DXGI_FORMAT color_fmt = gfxcore_hdr_color_format();
    std::vector<ScopedTex> down_mips;
    down_mips.reserve(static_cast<size_t>(levels));

    uint32_t mw = w;
    uint32_t mh = h;
    for (int i = 0; i < levels; ++i) {
        mw = (std::max)(1u, mw >> 1u);
        mh = (std::max)(1u, mh >> 1u);
        ScopedTex t = acquire_tex_locked(mw, mh, color_fmt);
        if (!t) break;
        down_mips.push_back(std::move(t));
        if (mw <= 2u && mh <= 2u) break;
    }
    if (down_mips.empty()) return false;

    // Downsample chain (Pass 0 applies Karis anti-firefly bright prefilter)
    for (size_t i = 0; i < down_mips.size(); ++i) {
        uint32_t sw = (i == 0) ? w : down_mips[i - 1]->width;
        uint32_t sh = (i == 0) ? h : down_mips[i - 1]->height;
        ID3D11ShaderResourceView* in_srv = (i == 0) ? src_srv : down_mips[i - 1]->srv.Get();

        CBKawaseDown cb{};
        cb.dst_w      = down_mips[i]->width;
        cb.dst_h      = down_mips[i]->height;
        cb.src_w      = sw;
        cb.src_h      = sh;
        cb.pass_index = static_cast<uint32_t>(i);
        cb.threshold  = clamp_f(p.threshold, 0.0f, 65000.0f);
        cb.soft_knee  = clamp_f(p.soft_knee, 0.01f, 2.0f);
        cb.radius     = clamp_f(p.radius, 0.25f, 4.0f);

        ID3D11ShaderResourceView*  srvs[1] = { in_srv };
        ID3D11UnorderedAccessView* uavs[1] = { down_mips[i]->uav.Get() };
        if (!dispatch_cs_locked(ctx, guard, m_cs_kawase_down.Get(), &cb, sizeof(cb), srvs, 1, uavs, 1, cb.dst_w, cb.dst_h, true)) {
            return false;
        }
    }

    ScopedTex up_prev;
    PoolTexture* cur_low = down_mips.back().get();

    for (int i = static_cast<int>(down_mips.size()) - 2; i >= 0; --i) {
        PoolTexture* hi = down_mips[static_cast<size_t>(i)].get();
        ScopedTex up_dst = acquire_tex_locked(hi->width, hi->height, color_fmt);
        if (!up_dst) return false;

        CBKawaseUp cb{};
        cb.dst_w       = hi->width;
        cb.dst_h       = hi->height;
        cb.src_w       = cur_low->width;
        cb.src_h       = cur_low->height;
        cb.is_final    = 0u;
        cb.radius      = clamp_f(p.radius, 0.25f, 4.0f);
        cb.scatter     = clamp_f(p.scatter, 0.05f, 0.98f);
        cb.alpha_boost = 0.0f;
        cb.tint[0] = cb.tint[1] = cb.tint[2] = cb.tint[3] = 1.0f;

        ID3D11ShaderResourceView*  srvs[2] = { cur_low->srv.Get(), hi->srv.Get() };
        ID3D11UnorderedAccessView* uavs[1] = { up_dst->uav.Get() };
        if (!dispatch_cs_locked(ctx, guard, m_cs_kawase_up.Get(), &cb, sizeof(cb), srvs, 2, uavs, 1, cb.dst_w, cb.dst_h, true)) {
            return false;
        }

        up_prev = std::move(up_dst);
        cur_low = up_prev.get();
    }

    CBKawaseUp cb_fin{};
    cb_fin.dst_w       = w;
    cb_fin.dst_h       = h;
    cb_fin.src_w       = cur_low->width;
    cb_fin.src_h       = cur_low->height;
    cb_fin.is_final    = 1u;
    cb_fin.radius      = clamp_f(p.radius, 0.25f, 4.0f);
    cb_fin.scatter     = clamp_f(p.intensity, 0.0f, 16.0f);
    cb_fin.alpha_boost = clamp_f(p.alpha_boost, 0.0f, 4.0f);
    cb_fin.tint[0]     = clamp_f(p.tint_r, 0.0f, 16.0f);
    cb_fin.tint[1]     = clamp_f(p.tint_g, 0.0f, 16.0f);
    cb_fin.tint[2]     = clamp_f(p.tint_b, 0.0f, 16.0f);
    cb_fin.tint[3]     = 1.0f;

    ID3D11ShaderResourceView*  fin_srvs[2] = { cur_low->srv.Get(), src_srv };
    ID3D11UnorderedAccessView* fin_uavs[1] = { dst_uav };
    if (!dispatch_cs_locked(ctx, guard, m_cs_kawase_up.Get(), &cb_fin, sizeof(cb_fin), fin_srvs, 2, fin_uavs, 1, w, h, true)) {
        return false;
    }

    if ((out_hal_inner || out_hal_outer) && !down_mips.empty()) {
        size_t idx_in = 0u, idx_out = 0u;
        select_halation_mip_indices(qual, down_mips.size(), idx_in, idx_out);
        if (out_hal_inner) {
            *out_hal_inner = std::move(down_mips[idx_in]);
        }
        if (out_hal_outer && idx_out != idx_in && down_mips[idx_out]) {
            *out_hal_outer = std::move(down_mips[idx_out]);
        }
    }
    return true;
}

bool GpuEngine::run_kuwahara_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
    uint32_t w, uint32_t h, const KuwaharaParams& p) {
    if (!src_srv || !dst_uav) return false;

    // 2-Pass Separable LDS Structure Tensor + Compact 8-Sector Adaptive Anisotropic Kernel (<=49 reads/px total!)
    ScopedTex tensor_h = acquire_tex_locked(w, h, DXGI_FORMAT_R16G16B16A16_FLOAT);
    ScopedTex tensor_v = acquire_tex_locked(w, h, DXGI_FORMAT_R16G16B16A16_FLOAT);
    if (!tensor_h || !tensor_v) return false;

    CBKuwahara cb{};
    cb.width        = w;
    cb.height       = h;
    cb.radius       = clamp_i(p.radius, 1, 10);
    cb.sharpness    = clamp_f(p.sharpness, 1.0f, 20.0f);
    cb.eccentricity = clamp_f(p.eccentricity, 0.0f, 1.0f);
    cb.alpha_aniso  = clamp_f(p.alpha_aniso, 0.2f, 4.0f);
    cb.pad0         = 0.0f;
    cb.pad1         = 0.0f;

    // Pass 1: Scharr + Horizontal 5-tap Gaussian structure tensor (LDS, ~2.2 reads/px)
    {
        ID3D11ShaderResourceView*  srvs[1] = { src_srv };
        ID3D11UnorderedAccessView* uavs[1] = { tensor_h->uav.Get() };
        if (!dispatch_cs_locked(ctx, guard, m_cs_kuwahara_tensor_h.Get(), &cb, sizeof(cb), srvs, 1, uavs, 1, w, h, false)) {
            return false;
        }
    }

    // Pass 2: Vertical 5-tap Gaussian + eigendecomposition -> (cos_t, sin_t, aniso, 1) (LDS, ~1.5 reads/px)
    {
        ID3D11ShaderResourceView*  srvs[1] = { tensor_h->srv.Get() };
        ID3D11UnorderedAccessView* uavs[1] = { tensor_v->uav.Get() };
        if (!dispatch_cs_locked(ctx, guard, m_cs_kuwahara_tensor_v.Get(), &cb, sizeof(cb), srvs, 1, uavs, 1, w, h, false)) {
            return false;
        }
    }

    // Pass 3: Compact 8-sector adaptive unit-disk kernel with hardware bilinear sampling (<=42 reads/px)
    {
        ID3D11ShaderResourceView*  srvs[2] = { src_srv, tensor_v->srv.Get() };
        ID3D11UnorderedAccessView* uavs[1] = { dst_uav };
        return dispatch_cs_locked(ctx, guard, m_cs_kuwahara.Get(), &cb, sizeof(cb), srvs, 2, uavs, 1, w, h, true);
    }
}

void GpuEngine::clear_fluid_gpu_locked(ID3D11DeviceContext* ctx, FluidSimState* st) {
    if (!ctx || !st) return;
    const float zeros[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    for (int i = 0; i < 2; ++i) {
        if (st->vel_uav[i])   ctx->ClearUnorderedAccessViewFloat(st->vel_uav[i].Get(), zeros);
        if (st->dye_uav[i])   ctx->ClearUnorderedAccessViewFloat(st->dye_uav[i].Get(), zeros);
        if (st->press_uav[i]) ctx->ClearUnorderedAccessViewFloat(st->press_uav[i].Get(), zeros);
    }
    if (st->curl_uav) ctx->ClearUnorderedAccessViewFloat(st->curl_uav.Get(), zeros);
    if (st->div_uav)  ctx->ClearUnorderedAccessViewFloat(st->div_uav.Get(), zeros);
    for (auto& slot : st->staging_ring) {
        slot.pending = false;
        slot.frame   = -1;
    }
    st->vel_idx = st->dye_idx = st->press_idx = 0;
}

bool GpuEngine::ensure_fluid_staging_slot_locked(FluidSimState* st, FluidStagingSlot& slot) {
    if (!st || !m_device) return false;
    if (slot.vel_stg && slot.dye_stg && slot.press_stg) return true;

    D3D11_TEXTURE2D_DESC sd{};
    sd.Width            = st->width;
    sd.Height           = st->height;
    sd.MipLevels        = 1;
    sd.ArraySize        = 1;
    sd.Format           = DXGI_FORMAT_R16G16B16A16_FLOAT;
    sd.SampleDesc.Count = 1;
    sd.Usage            = D3D11_USAGE_STAGING;
    sd.CPUAccessFlags   = D3D11_CPU_ACCESS_READ;

    if (!slot.vel_stg && FAILED(m_device->CreateTexture2D(&sd, nullptr, slot.vel_stg.GetAddressOf()))) return false;
    if (!slot.dye_stg && FAILED(m_device->CreateTexture2D(&sd, nullptr, slot.dye_stg.GetAddressOf()))) return false;
    if (!slot.press_stg && FAILED(m_device->CreateTexture2D(&sd, nullptr, slot.press_stg.GetAddressOf()))) return false;
    return true;
}

void GpuEngine::harvest_fluid_snapshots_nonblocking_locked(ID3D11DeviceContext* ctx, FluidSimState* st) {
    if (!ctx || !st) return;
    const uint32_t sw          = st->width;
    const uint32_t sh          = st->height;
    const size_t   row_bytes   = static_cast<size_t>(sw) * 8u;
    const uint64_t plane_bytes = static_cast<uint64_t>(sw) * static_cast<uint64_t>(sh) * 8ULL;
    const uint64_t snap_total  = plane_bytes * 3ULL;

    for (auto& slot : st->staging_ring) {
        if (!slot.pending || slot.frame < 0 || !slot.vel_stg || !slot.dye_stg || !slot.press_stg) {
            continue;
        }

        // Strict NON-BLOCKING map check on press_stg (last CopyResource issued in GPU queue)
        D3D11_MAPPED_SUBRESOURCE map_p{};
        HRESULT hr_p = ctx->Map(slot.press_stg.Get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &map_p);
        if (hr_p == DXGI_ERROR_WAS_STILL_DRAWING) {
            continue; // Still in-flight on GPU; ZERO stall!
        }
        if (FAILED(hr_p)) {
            slot.pending = false;
            slot.frame   = -1;
            continue;
        }

        D3D11_MAPPED_SUBRESOURCE map_v{};
        HRESULT hr_v = ctx->Map(slot.vel_stg.Get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &map_v);
        if (FAILED(hr_v)) {
            ctx->Unmap(slot.press_stg.Get(), 0);
            if (hr_v != DXGI_ERROR_WAS_STILL_DRAWING) {
                slot.pending = false;
                slot.frame   = -1;
            }
            continue;
        }

        D3D11_MAPPED_SUBRESOURCE map_d{};
        HRESULT hr_d = ctx->Map(slot.dye_stg.Get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &map_d);
        if (FAILED(hr_d)) {
            ctx->Unmap(slot.vel_stg.Get(), 0);
            ctx->Unmap(slot.press_stg.Get(), 0);
            if (hr_d != DXGI_ERROR_WAS_STILL_DRAWING) {
                slot.pending = false;
                slot.frame   = -1;
            }
            continue;
        }

        FluidCpuSnapshot snap{};
        snap.frame = slot.frame;
        snap.bytes = snap_total;
        snap.vel_fp16.resize(static_cast<size_t>(plane_bytes));
        snap.dye_fp16.resize(static_cast<size_t>(plane_bytes));
        snap.press_fp16.resize(static_cast<size_t>(plane_bytes));

        const auto* vp = static_cast<const uint8_t*>(map_v.pData);
        const auto* dp = static_cast<const uint8_t*>(map_d.pData);
        const auto* pp = static_cast<const uint8_t*>(map_p.pData);
        for (uint32_t y = 0; y < sh; ++y) {
            const size_t dst_off = static_cast<size_t>(y) * row_bytes;
            std::memcpy(snap.vel_fp16.data()   + dst_off, vp + static_cast<size_t>(y) * map_v.RowPitch, row_bytes);
            std::memcpy(snap.dye_fp16.data()   + dst_off, dp + static_cast<size_t>(y) * map_d.RowPitch, row_bytes);
            std::memcpy(snap.press_fp16.data() + dst_off, pp + static_cast<size_t>(y) * map_p.RowPitch, row_bytes);
        }

        ctx->Unmap(slot.dye_stg.Get(), 0);
        ctx->Unmap(slot.vel_stg.Get(), 0);
        ctx->Unmap(slot.press_stg.Get(), 0);

        slot.pending = false;
        slot.frame   = -1;

        // Upsert chronologically without exceeding snapshot budget
        for (auto it = st->snapshots.begin(); it != st->snapshots.end();) {
            if (it->frame == snap.frame) {
                st->snap_bytes = (st->snap_bytes >= it->bytes) ? (st->snap_bytes - it->bytes) : 0;
                it = st->snapshots.erase(it);
            } else {
                ++it;
            }
        }
        while (!st->snapshots.empty() &&
               (st->snapshots.size() >= FluidSimState::kMaxSnapshots ||
                st->snap_bytes + snap_total > FluidSimState::kMaxSnapBudgetB)) {
            size_t evict_idx = (st->snapshots.size() > 1 && st->snapshots[0].frame == 0) ? 1u : 0u;
            uint64_t b = st->snapshots[evict_idx].bytes;
            st->snap_bytes = (st->snap_bytes >= b) ? (st->snap_bytes - b) : 0;
            st->snapshots.erase(st->snapshots.begin() + static_cast<ptrdiff_t>(evict_idx));
        }

        st->snap_bytes += snap_total;
        auto pos = std::lower_bound(st->snapshots.begin(), st->snapshots.end(), snap.frame,
                                    [](const FluidCpuSnapshot& s, int f) { return s.frame < f; });
        st->snapshots.insert(pos, std::move(snap));
    }
}

bool GpuEngine::enqueue_fluid_snapshot_async_locked(ID3D11DeviceContext* ctx, FluidSimState* st, int frame) {
    if (!ctx || !st || !m_device || frame < 0) return false;
    const uint64_t plane_bytes = static_cast<uint64_t>(st->width) * static_cast<uint64_t>(st->height) * 8ULL;
    const uint64_t snap_total  = plane_bytes * 3ULL;
    if (snap_total > FluidSimState::kMaxSnapBudgetB) return false;

    // First harvest any completed older staging slots non-blockingly
    harvest_fluid_snapshots_nonblocking_locked(ctx, st);

    // Select a free slot in the 3-slot staging ring (never stalls if all 3 are in-flight!)
    FluidStagingSlot* chosen = nullptr;
    for (uint32_t probe = 0; probe < FluidSimState::kStagingRingSlots; ++probe) {
        const uint32_t idx = (st->staging_write_idx + probe) % FluidSimState::kStagingRingSlots;
        if (!st->staging_ring[idx].pending) {
            chosen = &st->staging_ring[idx];
            st->staging_write_idx = (idx + 1u) % FluidSimState::kStagingRingSlots;
            break;
        }
    }
    if (!chosen) return false;
    if (!ensure_fluid_staging_slot_locked(st, *chosen)) return false;

    // Pure GPU-side async DMA enqueue (ZERO CPU Map() on this frame -> ZERO pipeline stall!)
    ctx->CopyResource(chosen->vel_stg.Get(),   st->vel_tex[st->vel_idx].Get());
    ctx->CopyResource(chosen->dye_stg.Get(),   st->dye_tex[st->dye_idx].Get());
    ctx->CopyResource(chosen->press_stg.Get(), st->press_tex[st->press_idx].Get());
    chosen->frame   = frame;
    chosen->pending = true;
    return true;
}

bool GpuEngine::restore_fluid_snapshot_locked(ID3D11DeviceContext* ctx, FluidSimState* st, int target_frame) {
    if (!ctx || !st) return false;

    // Harvest any finished async staging slots non-blockingly first
    harvest_fluid_snapshots_nonblocking_locked(ctx, st);

    const FluidCpuSnapshot* best_cpu = nullptr;
    for (const auto& s : st->snapshots) {
        if (s.frame <= target_frame && (!best_cpu || s.frame > best_cpu->frame)) {
            best_cpu = &s;
        }
    }

    // Check if an in-flight GPU staging slot holds a fresher snapshot <= target_frame!
    // If so, restore purely on the GPU timeline via CopyResource(DEFAULT, STAGING) with ZERO CPU stall!
    const FluidStagingSlot* best_gpu = nullptr;
    for (const auto& slot : st->staging_ring) {
        if (slot.pending && slot.frame >= 0 && slot.frame <= target_frame &&
            slot.vel_stg && slot.dye_stg && slot.press_stg) {
            if (!best_gpu || slot.frame > best_gpu->frame) {
                best_gpu = &slot;
            }
        }
    }

    if (best_gpu && (!best_cpu || best_gpu->frame >= best_cpu->frame)) {
        ctx->CopyResource(st->vel_tex[0].Get(),   best_gpu->vel_stg.Get());
        ctx->CopyResource(st->dye_tex[0].Get(),   best_gpu->dye_stg.Get());
        ctx->CopyResource(st->press_tex[0].Get(), best_gpu->press_stg.Get());
        st->vel_idx    = 0;
        st->dye_idx    = 0;
        st->press_idx  = 0;
        st->last_frame = best_gpu->frame;
        return true;
    }

    if (!best_cpu) return false;

    const UINT row_pitch = st->width * 8u;
    ctx->UpdateSubresource(st->vel_tex[0].Get(),   0, nullptr, best_cpu->vel_fp16.data(),   row_pitch, 0);
    ctx->UpdateSubresource(st->dye_tex[0].Get(),   0, nullptr, best_cpu->dye_fp16.data(),   row_pitch, 0);
    ctx->UpdateSubresource(st->press_tex[0].Get(), 0, nullptr, best_cpu->press_fp16.data(), row_pitch, 0);
    st->vel_idx    = 0;
    st->dye_idx    = 0;
    st->press_idx  = 0;
    st->last_frame = best_cpu->frame;
    return true;
}

GpuEngine::FluidSimState* GpuEngine::get_or_create_fluid_locked(
    ID3D11DeviceContext* ctx, int64_t sim_id, uint32_t w, uint32_t h, bool force_reset) {
    uint32_t sw = w;
    uint32_t sh = h;
    fluid_dimensions(sw, sh);

    ++m_tick;
    auto it = m_fluid_sims.find(sim_id);
    bool need_alloc = (it == m_fluid_sims.end() || it->second->width != sw || it->second->height != sh);
    if (!need_alloc) {
        FluidSimState* st = it->second.get();
        st->last_tick = m_tick;
        if (force_reset && ctx) {
            clear_fluid_gpu_locked(ctx, st);
            st->snapshots.clear();
            st->snap_bytes = 0;
            st->last_frame = -1;
        }
        return st;
    }

    if (it != m_fluid_sims.end()) {
        uint64_t old_b = it->second->bytes;
        m_vram_used_bytes = (m_vram_used_bytes >= old_b) ? (m_vram_used_bytes - old_b) : 0;
        m_fluid_sims.erase(it);
    }

    while (m_fluid_sims.size() >= kMaxFluidSims) {
        auto victim = m_fluid_sims.end();
        uint64_t oldest_f = (std::numeric_limits<uint64_t>::max)();
        for (auto jt = m_fluid_sims.begin(); jt != m_fluid_sims.end(); ++jt) {
            if (!jt->second->in_use && jt->second->last_tick < oldest_f) {
                oldest_f = jt->second->last_tick;
                victim = jt;
            }
        }
        if (victim == m_fluid_sims.end()) break;
        uint64_t b = victim->second->bytes;
        m_vram_used_bytes = (m_vram_used_bytes >= b) ? (m_vram_used_bytes - b) : 0;
        m_fluid_sims.erase(victim);
    }

    uint64_t tex_bytes = static_cast<uint64_t>(sw) * static_cast<uint64_t>(sh) * 8ULL;
    uint64_t total_bytes = tex_bytes * 8ULL;
    evict_vram_to_budget_locked(total_bytes);

    auto st = std::make_unique<FluidSimState>();
    st->sim_id    = sim_id;
    st->width     = sw;
    st->height    = sh;
    st->bytes     = total_bytes;
    st->last_tick = m_tick;

    bool ok = true;
    for (int i = 0; i < 2; ++i) {
        ok = ok && create_tex2d_srv_uav(m_device.Get(), sw, sh, DXGI_FORMAT_R16G16B16A16_FLOAT,
                                        st->vel_tex[i], st->vel_srv[i], st->vel_uav[i]);
        ok = ok && create_tex2d_srv_uav(m_device.Get(), sw, sh, DXGI_FORMAT_R16G16B16A16_FLOAT,
                                        st->dye_tex[i], st->dye_srv[i], st->dye_uav[i]);
        ok = ok && create_tex2d_srv_uav(m_device.Get(), sw, sh, DXGI_FORMAT_R16G16B16A16_FLOAT,
                                        st->press_tex[i], st->press_srv[i], st->press_uav[i]);
    }
    ok = ok && create_tex2d_srv_uav(m_device.Get(), sw, sh, DXGI_FORMAT_R16G16B16A16_FLOAT,
                                    st->curl_tex, st->curl_srv, st->curl_uav);
    ok = ok && create_tex2d_srv_uav(m_device.Get(), sw, sh, DXGI_FORMAT_R16G16B16A16_FLOAT,
                                    st->div_tex, st->div_srv, st->div_uav);
    if (!ok) return nullptr;

    if (ctx) {
        clear_fluid_gpu_locked(ctx, st.get());
    }

    m_vram_used_bytes += total_bytes;
    FluidSimState* raw = st.get();
    m_fluid_sims[sim_id] = std::move(st);
    return raw;
}

bool GpuEngine::run_fluid_step_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
    uint32_t w, uint32_t h, int frame, const FluidStepParams& p) {
    if (!src_srv || !dst_uav) return false;

    const int safe_frame = (frame < 0) ? 0 : frame;
    const bool explicit_reset = p.reset;
    FluidSimState* st = get_or_create_fluid_locked(ctx, p.sim_id, w, h, explicit_reset);
    if (!st) return false;
    struct ScopedFluidUse {
        FluidSimState* s;
        explicit ScopedFluidUse(FluidSimState* ptr) noexcept : s(ptr) { if (s) s->in_use = true; }
        ~ScopedFluidUse() noexcept { if (s) s->in_use = false; }
    } fluid_pin(st);

    if (st->paired != p.paired || st->multigrid != p.multigrid) {
        clear_fluid_gpu_locked(ctx, st);
        st->snapshots.clear();
        st->snap_bytes = 0;
        st->last_frame = -1;
        st->paired = p.paired;
        st->multigrid = p.multigrid;
    }
    // Opportunistically harvest any completed async staging ring slots (ZERO stall!)
    harvest_fluid_snapshots_nonblocking_locked(ctx, st);

    const uint32_t sw = st->width;
    const uint32_t sh = st->height;
    const float dt = clamp_f(p.dt, 0.0005f, 0.1f);

    if (safe_frame < st->last_frame && !restore_fluid_snapshot_locked(ctx, st, safe_frame)) {
        clear_fluid_gpu_locked(ctx, st);
        st->last_frame = -1;
    }
    // A cold seek must include the initial splat (frame zero).
    if (st->last_frame < safe_frame) {
        ScopedTex sdf_obs;
        ID3D11ShaderResourceView* obs_srv = nullptr;
        uint32_t use_obs = 0u;
        if (p.use_src_obstacle) {
            sdf_obs = acquire_tex_locked(w, h, DXGI_FORMAT_R16_FLOAT);
            if (sdf_obs) {
                JfaSdfParams jp{};
                jp.alpha_threshold = 0.5f;
                jp.max_dist = 64.0f;
                if (run_jfa_sdf_internal(ctx, guard, src_srv, nullptr, sdf_obs.get(), w, h, jp, 0.0f, /*need_interior=*/true)) {
                    obs_srv = sdf_obs->srv.Get();
                    use_obs = 1u;
                }
            }
        }

        ScopedTex tmp0 = acquire_tex_locked(sw, sh, DXGI_FORMAT_R16G16B16A16_FLOAT);
        ScopedTex tmp1 = acquire_tex_locked(sw, sh, DXGI_FORMAT_R16G16B16A16_FLOAT);
        if (!tmp0 || !tmp1) return false;

        // Coarse correction is only valid on an unmasked, even rectangular grid.
        // Reserve the three pooled textures once for the entire replay.
        ScopedTex residual, correction[2];
        if (p.multigrid && !use_obs && !(sw%2) && !(sh%2) && sw>=16 && sh>=16 && p.pressure_iters>=12) {
            residual = acquire_tex_locked(sw/2, sh/2, DXGI_FORMAT_R16G16B16A16_FLOAT);
            for (auto& t : correction) t = acquire_tex_locked(sw/2, sh/2, DXGI_FORMAT_R16G16B16A16_FLOAT);
            if (!residual || !correction[0] || !correction[1]) return false;
        }

        auto advect_maccormack = [&](ID3D11ShaderResourceView* vel_srv,
                                     ID3D11ShaderResourceView* field_in_srv,
                                     ID3D11UnorderedAccessView* field_out_uav,
                                     float dissipation) -> bool {
            CBFluidAdvect cb{};
            cb.width        = sw;
            cb.height       = sh;
            cb.use_obstacle = use_obs;
            cb.dissipation  = 1.0f;

            cb.pass_mode = 0u;
            cb.dt        = dt;
            {
                ID3D11ShaderResourceView*  srvs[4] = { vel_srv, field_in_srv, nullptr, obs_srv };
                ID3D11UnorderedAccessView* uavs[1] = { tmp0->uav.Get() };
                if (!dispatch_cs_locked(ctx, guard, m_cs_fluid_advect.Get(), &cb, sizeof(cb), srvs, 4, uavs, 1, sw, sh, true)) return false;
            }
            cb.pass_mode = 0u;
            cb.dt        = -dt;
            {
                ID3D11ShaderResourceView*  srvs[4] = { vel_srv, tmp0->srv.Get(), nullptr, obs_srv };
                ID3D11UnorderedAccessView* uavs[1] = { tmp1->uav.Get() };
                if (!dispatch_cs_locked(ctx, guard, m_cs_fluid_advect.Get(), &cb, sizeof(cb), srvs, 4, uavs, 1, sw, sh, true)) return false;
            }
            cb.pass_mode   = 1u;
            cb.dt          = dt;
            cb.dissipation = clamp_f(dissipation, 0.5f, 1.0f);
            {
                ID3D11ShaderResourceView*  srvs[4] = { vel_srv, field_in_srv, tmp1->srv.Get(), obs_srv };
                ID3D11UnorderedAccessView* uavs[1] = { field_out_uav };
                if (!dispatch_cs_locked(ctx, guard, m_cs_fluid_advect.Get(), &cb, sizeof(cb), srvs, 4, uavs, 1, sw, sh, true)) return false;
            }
            return true;
        };

        while (st->last_frame < safe_frame) {
            const int cur_f = st->last_frame + 1;

            {
                int vi = st->vel_idx;
                int vn = 1 - vi;
                CBFluidAdvect cb{};
                cb.width        = sw;
                cb.height       = sh;
                cb.pass_mode    = 2u;
                cb.use_obstacle = use_obs;
                cb.dt           = dt;
                cb.dissipation  = 1.0f;
                cb.splat_x      = clamp_f(p.splat_x, 0.0f, 1.0f);
                cb.splat_y      = clamp_f(p.splat_y, 0.0f, 1.0f);
                cb.splat_fx     = clamp_f(p.splat_fx, -4000.0f, 4000.0f);
                cb.splat_fy     = clamp_f(p.splat_fy, -4000.0f, 4000.0f);
                cb.splat_radius = clamp_f(p.splat_radius, 0.005f, 0.5f);
                cb.blend        = 1.0f;
                cb.splat_dye[0] = clamp_f(p.dye_r, 0.0f, 100.0f);
                cb.splat_dye[1] = clamp_f(p.dye_g, 0.0f, 100.0f);
                cb.splat_dye[2] = clamp_f(p.dye_b, 0.0f, 100.0f);
                cb.splat_dye[3] = 1.0f;
                if (p.replay && cur_f < safe_frame && size_t(cur_f) < p.replay->size()) {
                    const auto& f = (*p.replay)[cur_f];
                    cb.splat_x = clamp_f(f.u, 0, 1); cb.splat_y = clamp_f(f.v, 0, 1);
                    cb.splat_fx = clamp_f(f.fx, -4000, 4000); cb.splat_fy = clamp_f(f.fy, -4000, 4000);
                    cb.splat_dye[0] = clamp_f(f.r, 0, 100);
                    cb.splat_dye[1] = clamp_f(f.g, 0, 100);
                    cb.splat_dye[2] = clamp_f(f.b, 0, 100);
                }

                ID3D11ShaderResourceView*  srvs[1] = { st->vel_srv[vi].Get() };
                ID3D11UnorderedAccessView* uavs[1] = { st->vel_uav[vn].Get() };
                if (!dispatch_cs_locked(ctx, guard, m_cs_fluid_advect.Get(), &cb, sizeof(cb), srvs, 1, uavs, 1, sw, sh, true)) return false;
                st->vel_idx = vn;

                int di = st->dye_idx;
                int dn = 1 - di;
                cb.splat_dye[3] = 0.0f;
                ID3D11ShaderResourceView*  dsrvs[1] = { st->dye_srv[di].Get() };
                ID3D11UnorderedAccessView* duavs[1] = { st->dye_uav[dn].Get() };
                if (!dispatch_cs_locked(ctx, guard, m_cs_fluid_advect.Get(), &cb, sizeof(cb), dsrvs, 1, duavs, 1, sw, sh, true)) return false;
                st->dye_idx = dn;
            }

            {
                int vi = st->vel_idx;
                int vn = 1 - vi;
                CBFluidProj cb{};
                cb.width        = sw;
                cb.height       = sh;
                cb.pass_mode    = 0u;
                cb.use_obstacle = use_obs;
                cb.dt           = dt;
                cb.vorticity    = clamp_f(p.vorticity, 0.0f, 100.0f);
                cb.viscosity    = clamp_f(p.viscosity, 0.0f, 1.0f);

                ID3D11ShaderResourceView*  srvs0[3] = { st->vel_srv[vi].Get(), nullptr, obs_srv };
                ID3D11UnorderedAccessView* uavs0[1] = { st->curl_uav.Get() };
                if (!dispatch_cs_locked(ctx, guard, m_cs_fluid_proj.Get(), &cb, sizeof(cb), srvs0, 3, uavs0, 1, sw, sh, true)) return false;

                cb.pass_mode = 1u;
                ID3D11ShaderResourceView*  srvs1[3] = { st->vel_srv[vi].Get(), st->curl_srv.Get(), obs_srv };
                ID3D11UnorderedAccessView* uavs1[1] = { st->vel_uav[vn].Get() };
                if (!dispatch_cs_locked(ctx, guard, m_cs_fluid_proj.Get(), &cb, sizeof(cb), srvs1, 3, uavs1, 1, sw, sh, true)) return false;
                st->vel_idx = vn;
            }

            auto advect_velocity = [&]() -> bool {
                int vi = st->vel_idx;
                int vn = 1 - vi;
                if (!advect_maccormack(st->vel_srv[vi].Get(), st->vel_srv[vi].Get(), st->vel_uav[vn].Get(), 0.995f)) return false;
                st->vel_idx = vn;
                return true;
            };
            if (p.paired && !advect_velocity()) return false;
            {
                int vi = st->vel_idx;
                CBFluidProj cb{};
                cb.width        = sw;
                cb.height       = sh;
                cb.paired       = p.paired ? 1u : 0u;
                cb.pass_mode    = 2u;
                cb.use_obstacle = use_obs;
                cb.dt           = dt;

                ID3D11ShaderResourceView*  srvs_d[3] = { st->vel_srv[vi].Get(), nullptr, obs_srv };
                ID3D11UnorderedAccessView* uavs_d[1] = { st->div_uav.Get() };
                if (!dispatch_cs_locked(ctx, guard, m_cs_fluid_proj.Get(), &cb, sizeof(cb), srvs_d, 3, uavs_d, 1, sw, sh, true)) return false;

                const int iters = clamp_i(p.pressure_iters, 4, 48);
                auto pressure_pass = [&](unsigned mode, bool coarse, ID3D11ShaderResourceView* a,
                                         ID3D11ShaderResourceView* b, ID3D11UnorderedAccessView* dest) -> bool {
                    cb.pass_mode = mode;
                    cb.width = coarse ? sw/2 : sw;
                    cb.height = coarse ? sh/2 : sh;
                    ID3D11ShaderResourceView* views[] = {a,b,obs_srv};
                    return dispatch_cs_locked(ctx,guard,m_cs_fluid_proj.Get(),&cb,sizeof(cb),views,3,&dest,1,cb.width,cb.height,true);
                };
                auto fine = [&](int steps) -> bool {
                    for (int k=0; k<steps; ++k) {
                        int pi = st->press_idx;
                        if (!pressure_pass(3,false,st->press_srv[pi].Get(),st->div_srv.Get(),st->press_uav[1-pi].Get())) return false;
                        st->press_idx = 1-pi;
                    }
                    return true;
                };
                if (residual) {
                    // Keep the dispatch count fixed. Smooth both sides of the correction.
                    if (!fine(3)) return false;
                    int pi = st->press_idx;
                    if (!pressure_pass(5,true,st->press_srv[pi].Get(),st->div_srv.Get(),residual->uav.Get())) return false;
                    const float zero[4]={};
                    ctx->ClearUnorderedAccessViewFloat(correction[0]->uav.Get(),zero);
                    int cur=0;
                    for (int k=0; k<iters-8; ++k) {
                        if (!pressure_pass(3,true,correction[cur]->srv.Get(),residual->srv.Get(),correction[1-cur]->uav.Get())) return false;
                        cur=1-cur;
                    }
                    if (!pressure_pass(6,false,st->press_srv[pi].Get(),correction[cur]->srv.Get(),st->press_uav[1-pi].Get())) return false;
                    st->press_idx = 1-pi;
                    if (!fine(3)) return false;
                } else {
                    if (!fine(iters)) return false;
                }

                int vn = 1 - vi;
                cb.pass_mode = 4u;
                ID3D11ShaderResourceView*  srvs_g[3] = { st->vel_srv[vi].Get(), st->press_srv[st->press_idx].Get(), obs_srv };
                ID3D11UnorderedAccessView* uavs_g[1] = { st->vel_uav[vn].Get() };
                if (!dispatch_cs_locked(ctx, guard, m_cs_fluid_proj.Get(), &cb, sizeof(cb), srvs_g, 3, uavs_g, 1, sw, sh, true)) return false;
                st->vel_idx = vn;
            }

            if (!p.paired && !advect_velocity()) return false;
            {
                int di = st->dye_idx;
                int dn = 1 - di;
                if (!advect_maccormack(st->vel_srv[st->vel_idx].Get(), st->dye_srv[di].Get(), st->dye_uav[dn].Get(), p.dissipation)) return false;
                st->dye_idx = dn;
            }

            st->last_frame = cur_f;

            // Triple-buffered NON-BLOCKING async staging enqueue (ZERO Map(READ, 0) GPU stall!)
            if (cur_f == 0 || (cur_f % FluidSimState::kSnapInterval) == 0) {
                guard.unbind_compute_io();
                enqueue_fluid_snapshot_async_locked(ctx, st, cur_f);
            }
        }
    }

    {
        CBFluidAdvect cb{};
        cb.width     = w;
        cb.height    = h;
        cb.pass_mode = 3u;
        cb.blend     = clamp_f(p.blend, 0.0f, 8.0f);

        ID3D11ShaderResourceView*  srvs[2] = { src_srv, st->dye_srv[st->dye_idx].Get() };
        ID3D11UnorderedAccessView* uavs[1] = { dst_uav };
        return dispatch_cs_locked(ctx, guard, m_cs_fluid_advect.Get(), &cb, sizeof(cb), srvs, 2, uavs, 1, w, h, true);
    }
}

void GpuEngine::ensure_lut3d_uploaded_locked(int slot, ID3D11ShaderResourceView** out_srv, uint32_t& out_size) {
    *out_srv = m_dummy_lut3d_srv.Get();
    out_size = 0u;
    if (slot < 0 || slot >= kMaxLutSlots || !m_device) return;

    int      cpu_size = 0;
    uint64_t cpu_gen  = 0;
    std::vector<float> cpu_copy;

    {
        std::lock_guard<std::mutex> lk(m_lut_cpu_mtx);
        const LutCpuSlot& cs = m_lut_cpu[static_cast<size_t>(slot)];
        cpu_size = cs.size;
        cpu_gen  = cs.generation;
        if (cpu_size < 2 || cs.rgba.empty()) {
            return;
        }
        LutGpuSlot& gs = m_lut_gpu[static_cast<size_t>(slot)];
        if (gs.srv && gs.generation == cpu_gen && gs.size == cpu_size) {
            *out_srv = gs.srv.Get();
            out_size = static_cast<uint32_t>(gs.size);
            m_last_lut_slot = slot;
            return;
        }
        cpu_copy = cs.rgba;
    }

    LutGpuSlot& gs = m_lut_gpu[static_cast<size_t>(slot)];
    if (gs.bytes > 0) {
        m_vram_used_bytes = (m_vram_used_bytes >= gs.bytes) ? (m_vram_used_bytes - gs.bytes) : 0;
    }
    gs.srv.Reset();
    gs.tex.Reset();
    gs.bytes = 0;

    uint64_t bytes = static_cast<uint64_t>(cpu_copy.size()) * sizeof(float);
    evict_vram_to_budget_locked(bytes);

    D3D11_TEXTURE3D_DESC td3{};
    td3.Width     = static_cast<UINT>(cpu_size);
    td3.Height    = static_cast<UINT>(cpu_size);
    td3.Depth     = static_cast<UINT>(cpu_size);
    td3.MipLevels = 1;
    td3.Format    = DXGI_FORMAT_R32G32B32A32_FLOAT;
    td3.Usage     = D3D11_USAGE_IMMUTABLE;
    td3.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA init{};
    init.pSysMem          = cpu_copy.data();
    init.SysMemPitch      = static_cast<UINT>(cpu_size * 4 * sizeof(float));
    init.SysMemSlicePitch = static_cast<UINT>(cpu_size * cpu_size * 4 * sizeof(float));

    if (SUCCEEDED(m_device->CreateTexture3D(&td3, &init, gs.tex.GetAddressOf())) &&
        SUCCEEDED(m_device->CreateShaderResourceView(gs.tex.Get(), nullptr, gs.srv.GetAddressOf()))) {
        gs.size         = cpu_size;
        gs.generation   = cpu_gen;
        gs.bytes        = bytes;
        m_vram_used_bytes += bytes;
        m_last_lut_slot = slot;
        *out_srv        = gs.srv.Get();
        out_size        = static_cast<uint32_t>(cpu_size);
    } else {
        gs.srv.Reset();
        gs.tex.Reset();
        gs.size       = 0;
        gs.generation = 0;
        gs.bytes      = 0;
    }
}

bool GpuEngine::run_agx_spectral_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
    uint32_t w, uint32_t h, int frame, const AgxSpectralParams& p,
    ID3D11ShaderResourceView* hal_inner_srv,
    ID3D11ShaderResourceView* hal_outer_srv) {
    if (!src_srv || !dst_uav) return false;

    ID3D11ShaderResourceView* lut_srv = m_dummy_lut3d_srv.Get();
    uint32_t lut_size = 0u;
    if (p.lut_strength > 1e-5f) {
        ensure_lut3d_uploaded_locked(p.lut_slot, &lut_srv, lut_size);
    }

    // Build dedicated highlight pyramid for Halation when bloom mips were not reused
    ScopedTex local_hal_in, local_hal_out;
    const float hal_strength = clamp_f(p.halation, 0.0f, 4.0f);
    const float hal_thresh   = clamp_f(p.halation_threshold, 0.0f, 16.0f);
    const float hal_radius   = clamp_f(p.halation_radius, 0.25f, 4.0f);
    if (hal_strength > 1e-5f && (!hal_inner_srv || !hal_outer_srv)) {
        const int qual = clamp_i(g_gfxcore_bloom_quality.load(std::memory_order_relaxed), 0, 2);
        const int hal_mips = halation_mip_count_for_quality(qual);
        const DXGI_FORMAT color_fmt = gfxcore_hdr_color_format();
        std::vector<ScopedTex> hmips;
        uint32_t mw = w, mh = h;
        for (int i = 0; i < hal_mips; ++i) {
            mw = (std::max)(1u, mw >> 1u);
            mh = (std::max)(1u, mh >> 1u);
            ScopedTex t = acquire_tex_locked(mw, mh, color_fmt);
            if (!t) break;
            CBKawaseDown cbd{};
            cbd.dst_w      = mw;
            cbd.dst_h      = mh;
            cbd.src_w      = (i == 0) ? w : hmips[static_cast<size_t>(i - 1)]->width;
            cbd.src_h      = (i == 0) ? h : hmips[static_cast<size_t>(i - 1)]->height;
            cbd.pass_index = static_cast<uint32_t>(i);
            cbd.threshold  = hal_thresh;
            cbd.soft_knee  = 0.50f;
            cbd.radius     = hal_radius;
            ID3D11ShaderResourceView*  ds[1] = { (i == 0) ? src_srv : hmips[static_cast<size_t>(i - 1)]->srv.Get() };
            ID3D11UnorderedAccessView* du[1] = { t->uav.Get() };
            if (!dispatch_cs_locked(ctx, guard, m_cs_kawase_down.Get(), &cbd, sizeof(cbd), ds, 1, du, 1, mw, mh, true)) {
                return false;
            }
            hmips.push_back(std::move(t));
            if (mw <= 2u && mh <= 2u) break;
        }
        if (!hmips.empty()) {
            size_t i_in = 0u, i_out = 0u;
            select_halation_mip_indices(qual, hmips.size(), i_in, i_out);
            local_hal_in = std::move(hmips[i_in]);
            if (i_out != i_in && hmips[i_out]) {
                local_hal_out = std::move(hmips[i_out]);
            }
            if (local_hal_in) hal_inner_srv = local_hal_in->srv.Get();
            hal_outer_srv = local_hal_out ? local_hal_out->srv.Get() : hal_inner_srv;
        }
    }

    ID3D11ShaderResourceView* hi_srv = hal_inner_srv ? hal_inner_srv : m_dummy_black_2d_srv.Get();
    ID3D11ShaderResourceView* ho_srv = hal_outer_srv ? hal_outer_srv : hi_srv;
    const bool stbn_on = g_gfxcore_stbn_dither.load(std::memory_order_relaxed) && (m_stbn_srv != nullptr);
    ID3D11ShaderResourceView* stbn   = stbn_on ? m_stbn_srv.Get() : m_dummy_lut3d_srv.Get();

    CBAgxSpectral cb{};
    cb.width            = w;
    cb.height           = h;
    cb.enable_agx       = static_cast<uint32_t>(clamp_i(p.enable_agx, 0, 3));
    cb.lut_size         = lut_size;
    cb.exposure_ev      = clamp_f(p.exposure_ev, -12.0f, 12.0f);
    cb.dispersion       = clamp_f(p.dispersion, -0.25f, 0.25f);
    cb.contrast         = clamp_f(p.contrast, 0.1f, 4.0f);
    cb.saturation       = clamp_f(p.saturation, 0.0f, 4.0f);
    cb.vignette         = clamp_f(p.vignette, 0.0f, 4.0f);
    cb.grain            = clamp_f(p.grain, 0.0f, 1.0f);
    cb.lut_strength     = (lut_size >= 2u) ? clamp_f(p.lut_strength, 0.0f, 1.0f) : 0.0f;
    cb.frame_seed       = static_cast<float>(frame & 4095);
    cb.halation         = hal_strength;
    cb.halation_tail    = clamp_f(p.halation_tail, 0.0f, 2.0f);
    cb.frame_idx        = static_cast<uint32_t>(frame >= 0 ? frame : 0);
    cb.has_stbn         = stbn_on ? 1u : 0u;
    cb.halation_tint[0] = clamp_f(p.halation_tint_r, 0.0f, 4.0f);
    cb.halation_tint[1] = clamp_f(p.halation_tint_g, 0.0f, 4.0f);
    cb.halation_tint[2] = clamp_f(p.halation_tint_b, 0.0f, 4.0f);
    cb.halation_tint[3] = hal_radius;
    cb.film_stock       = static_cast<uint32_t>(clamp_i(p.film_stock, 0, 3));
    cb.gate_weave       = clamp_f(p.gate_weave, 0.0f, 1.0f);
    cb.halation_thresh  = hal_thresh;
    cb.pad0             = 0.0f;

    ID3D11ShaderResourceView*  srvs[5] = { src_srv, lut_srv, hi_srv, ho_srv, stbn };
    ID3D11UnorderedAccessView* uavs[1] = { dst_uav };
    return dispatch_cs_locked(ctx, guard, m_cs_agx_spectral.Get(), &cb, sizeof(cb), srvs, 5, uavs, 1, w, h, true);
}

bool GpuEngine::gpu_history_push(uint64_t key_u64, int64_t frame_idx, uint32_t max_frames, ID3D11Texture2D* src_tex) {
    if (!src_tex || key_u64 == 0ULL || frame_idx < 0) return false;
    ensure_bus_registered();
    ComPtr<ID3D11Device> dev;
    src_tex->GetDevice(dev.GetAddressOf());
    if (!dev || FAILED(dev->GetDeviceRemovedReason())) return false;
    ComPtr<ID3D11DeviceContext> ctx;
    dev->GetImmediateContext(ctx.GetAddressOf());
    if (!ctx) return false;

    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    D3D11StateGuard state_guard(ctx.Get());
    if (m_pending_flush.exchange(false, std::memory_order_acq_rel)) {
        state_guard.flush_vram_reclaim();
    }
    state_guard.unbind_hazards();
    return m_history_ring.push(dev.Get(), ctx.Get(), key_u64, frame_idx, max_frames, src_tex);
}

bool GpuEngine::gpu_history_fetch(uint64_t key_u64, int64_t target_frame_idx, ID3D11Texture2D* dst_tex) {
    if (!dst_tex || key_u64 == 0ULL || target_frame_idx < 0) return false;
    ensure_bus_registered();
    ComPtr<ID3D11Device> dev;
    dst_tex->GetDevice(dev.GetAddressOf());
    if (!dev || FAILED(dev->GetDeviceRemovedReason())) return false;
    ComPtr<ID3D11DeviceContext> ctx;
    dev->GetImmediateContext(ctx.GetAddressOf());
    if (!ctx) return false;

    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    D3D11StateGuard state_guard(ctx.Get());
    state_guard.unbind_hazards();
    return m_history_ring.fetch(dev.Get(), ctx.Get(), key_u64, target_frame_idx, dst_tex);
}

bool GpuEngine::gpu_history_has(uint64_t key_u64, int64_t target_frame_idx, uint32_t w, uint32_t h) const {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    return m_history_ring.has(key_u64, target_frame_idx, w, h);
}

bool GpuEngine::param_cache_store(uint64_t shader_hash, uint64_t input_hash,
                                  const void* cb_data, size_t cb_size, ID3D11Texture2D* src_tex) {
    if (!src_tex || shader_hash == 0ULL) return false;
    ensure_bus_registered();
    ComPtr<ID3D11Device> dev;
    src_tex->GetDevice(dev.GetAddressOf());
    if (!dev || FAILED(dev->GetDeviceRemovedReason())) return false;
    ComPtr<ID3D11DeviceContext> ctx;
    dev->GetImmediateContext(ctx.GetAddressOf());
    if (!ctx) return false;

    D3D11_TEXTURE2D_DESC desc{};
    src_tex->GetDesc(&desc);
    const ParamCacheKey key = ParamHashTextureCache::make_key(
        shader_hash, desc.Width, desc.Height, desc.Format, input_hash, cb_data, cb_size);

    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    D3D11StateGuard state_guard(ctx.Get());
    if (m_pending_flush.exchange(false, std::memory_order_acq_rel)) {
        state_guard.flush_vram_reclaim();
    }
    state_guard.unbind_hazards();
    return m_param_cache.store(dev.Get(), ctx.Get(), key, cb_data, cb_size, src_tex);
}

bool GpuEngine::param_cache_fetch(uint64_t shader_hash, uint64_t input_hash,
                                  const void* cb_data, size_t cb_size, ID3D11Texture2D* dst_tex) {
    if (!dst_tex || shader_hash == 0ULL) return false;
    ensure_bus_registered();
    ComPtr<ID3D11Device> dev;
    dst_tex->GetDevice(dev.GetAddressOf());
    if (!dev || FAILED(dev->GetDeviceRemovedReason())) return false;
    ComPtr<ID3D11DeviceContext> ctx;
    dev->GetImmediateContext(ctx.GetAddressOf());
    if (!ctx) return false;

    D3D11_TEXTURE2D_DESC desc{};
    dst_tex->GetDesc(&desc);
    const ParamCacheKey key = ParamHashTextureCache::make_key(
        shader_hash, desc.Width, desc.Height, desc.Format, input_hash, cb_data, cb_size);

    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    D3D11StateGuard state_guard(ctx.Get());
    state_guard.unbind_hazards();
    return m_param_cache.lookup(dev.Get(), ctx.Get(), key, cb_data, cb_size, dst_tex);
}

ParamCacheStats GpuEngine::param_cache_stats() const noexcept {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    return m_param_cache.stats();
}

uint64_t GpuEngine::clear_param_cache(bool reset_stats) {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    const uint64_t freed = m_param_cache.purge(reset_stats);
    if (freed > 0) m_pending_flush.store(true, std::memory_order_release);
    return freed;
}

bool GpuEngine::execute_command(ID3D11Texture2D* obj_tex, int frame, const GpuCommand& cmd) {
    if (!g_gfxcore_enabled.load(std::memory_order_relaxed)) return false;
    if (!obj_tex || cmd.op == GpuOp::None) return true;
    if (cmd.op == kOpHistoryPush) {
        const uint64_t key = static_cast<uint64_t>(cmd.fluid.sim_id);
        const int64_t  fidx = (cmd.draw.owner >= 0) ? cmd.draw.owner : static_cast<int64_t>(frame);
        const uint32_t max_f = static_cast<uint32_t>(clamp_i(static_cast<int>(cmd.border_x), 1, 64));
        return gpu_history_push(key, fidx, max_f, obj_tex);
    }
    if (cmd.op == kOpHistoryFetch) {
        const uint64_t key = static_cast<uint64_t>(cmd.fluid.sim_id);
        const int64_t  fidx = (cmd.draw.owner >= 0) ? cmd.draw.owner : static_cast<int64_t>(frame);
        return gpu_history_fetch(key, fidx, obj_tex);
    }
    if (cmd.op == kOpParamCacheStore) {
        const uint64_t sh = static_cast<uint64_t>(cmd.fluid.sim_id);
        const uint64_t ih = static_cast<uint64_t>(cmd.draw.owner);
        const void* cb = (cmd.shader && !cmd.shader->constants.empty()) ? cmd.shader->constants.data() : nullptr;
        const size_t cb_sz = cmd.shader ? (cmd.shader->constants.size() * sizeof(float)) : 0u;
        return param_cache_store(sh, ih, cb, cb_sz, obj_tex);
    }
    if (cmd.op == kOpParamCacheFetch) {
        const uint64_t sh = static_cast<uint64_t>(cmd.fluid.sim_id);
        const uint64_t ih = static_cast<uint64_t>(cmd.draw.owner);
        const void* cb = (cmd.shader && !cmd.shader->constants.empty()) ? cmd.shader->constants.data() : nullptr;
        const size_t cb_sz = cmd.shader ? (cmd.shader->constants.size() * sizeof(float)) : 0u;
        return param_cache_fetch(sh, ih, cb, cb_sz, obj_tex);
    }

    ensure_bus_registered();
    const double t0_us = qpc_now_us();

    D3D11_TEXTURE2D_DESC desc{};
    obj_tex->GetDesc(&desc);
    if (desc.Width == 0 || desc.Height == 0 || desc.Width > kMaxTextureDim || desc.Height > kMaxTextureDim) {
        return false;
    }
    if (desc.SampleDesc.Count != 1 || desc.ArraySize != 1) {
        log_warn(L"[GfxCore.aux2] Unsupported MSAA or Texture2DArray host texture; skipping safely.");
        return false;
    }
    uint64_t pixels = 0;
    if (!checked_mul_u64(desc.Width, desc.Height, pixels) || pixels > kMaxTexturePixels) {
        return false;
    }

    DXGI_FORMAT work_fmt = DXGI_FORMAT_UNKNOWN;
    switch (desc.Format) {
        case DXGI_FORMAT_R16G16B16A16_FLOAT:
        case DXGI_FORMAT_R16G16B16A16_TYPELESS:
            work_fmt = DXGI_FORMAT_R16G16B16A16_FLOAT;
            break;
        case DXGI_FORMAT_R32G32B32A32_FLOAT:
        case DXGI_FORMAT_R32G32B32A32_TYPELESS:
            work_fmt = DXGI_FORMAT_R32G32B32A32_FLOAT;
            break;
        case DXGI_FORMAT_R16G16B16A16_UNORM:
            work_fmt = DXGI_FORMAT_R16G16B16A16_UNORM;
            break;
        case DXGI_FORMAT_R8G8B8A8_UNORM:
        case DXGI_FORMAT_R8G8B8A8_TYPELESS:
            work_fmt = DXGI_FORMAT_R8G8B8A8_UNORM;
            break;
        case DXGI_FORMAT_R10G10B10A2_UNORM:
        case DXGI_FORMAT_R10G10B10A2_TYPELESS:
            work_fmt = DXGI_FORMAT_R10G10B10A2_UNORM;
            break;
        default:
            log_warn(L"[GfxCore.aux2] Unsupported host texture DXGI_FORMAT; skipping GPU dispatch safely.");
            return false;
    }

    ComPtr<ID3D11Device> dev;
    obj_tex->GetDevice(dev.GetAddressOf());
    if (!dev) return false;

    UINT fmt_support = 0;
    if (FAILED(dev->CheckFormatSupport(work_fmt, &fmt_support)) ||
        (fmt_support & (D3D11_FORMAT_SUPPORT_TEXTURE2D | D3D11_FORMAT_SUPPORT_SHADER_SAMPLE |
                        D3D11_FORMAT_SUPPORT_TYPED_UNORDERED_ACCESS_VIEW)) !=
                       (D3D11_FORMAT_SUPPORT_TEXTURE2D | D3D11_FORMAT_SUPPORT_SHADER_SAMPLE |
                        D3D11_FORMAT_SUPPORT_TYPED_UNORDERED_ACCESS_VIEW)) {
        log_warn(L"[GfxCore.aux2] Host texture DXGI_FORMAT lacks CS SRV/UAV hardware support; skipping safely.");
        return false;
    }

    ComPtr<ID3D11DeviceContext> ctx;
    dev->GetImmediateContext(ctx.GetAddressOf());
    if (!ctx) return false;

    bool   ok         = false;
    double gpu_ms     = 0.0;
    double vram_kb    = 0.0;
    int    dispatches = 0;

    {
        std::lock_guard<std::mutex> lk(m_gpu_mtx);
        if (!ensure_device_locked(dev.Get())) {
            return false;
        }

        m_frame_dispatches = 0;

        // Canonical PublicSDK RAII Guard saves/restores all pipeline stages & unbinds hazards!
        D3D11StateGuard state_guard(ctx.Get());

        if (m_pending_flush.exchange(false, std::memory_order_acq_rel)) {
            state_guard.flush_vram_reclaim();
        }

        const bool gpu_timer_active = m_gpu_timer.begin(dev.Get(), ctx.Get());

        if (cmd.op==GpuOp::Spectrum && !cmd.chain) {
            state_guard.unbind_hazards();
            ok=spectrum_pass(dev.Get(),ctx.Get(),obj_tex,nullptr,nullptr,desc.Width,desc.Height,cmd);
        } else {
            const auto pass = cmd.chain || (cmd.op == GpuOp::CinematicPost && cmd.cinematic.bloom.intensity > 1e-4f)
                ? aul2box::TexturePass::SeparateReadWrite : aul2box::TexturePass::Filter;
            aul2box::FrameGraph io(dev.Get(), ctx.Get(), obj_tex, desc, work_fmt, pass);
            ScopedTex src_copy, fallback_dst;
            if (!io.input) src_copy = acquire_tex_locked(desc.Width, desc.Height, work_fmt);
            if (!io.output) fallback_dst = acquire_tex_locked(desc.Width, desc.Height, work_fmt);
            if ((!io.input && !src_copy) || (!io.output && !fallback_dst)) {
                if (gpu_timer_active) m_gpu_timer.end(ctx.Get());
                return false;
            }
            if (src_copy)
                ctx->CopySubresourceRegion(src_copy->tex.Get(), 0, 0, 0, 0, obj_tex, 0, nullptr);
            auto* src_srv = io.input ? io.input : src_copy->srv.Get();
            auto* dst_uav = io.output ? io.output : fallback_dst->uav.Get();

            auto execute_pass = [&](const GpuCommand& node, ID3D11ShaderResourceView* source,
                                    ID3D11UnorderedAccessView* destination) {
                ok=false;
                switch (node.op) {
                    case GpuOp::Spectrum:
                        state_guard.unbind_hazards();
                        ok=spectrum_pass(dev.Get(),ctx.Get(),nullptr,source,destination,desc.Width,desc.Height,node);
                        if (ok) ++m_frame_dispatches;
                        break;
                    case GpuOp::JfaSdf: {
                        ScopedTex sdf_tmp = acquire_tex_locked(desc.Width, desc.Height, DXGI_FORMAT_R16_FLOAT);
                        if (sdf_tmp) {
                            ok = run_jfa_sdf_internal(ctx.Get(), state_guard, source, destination,
                                                      sdf_tmp.get(), desc.Width, desc.Height, node.jfa, 0.0f, /*need_interior=*/true);
                        }
                        break;
                    }
                    case GpuOp::RadianceCascades:
                        ok = run_radiance_cascades_locked(ctx.Get(), state_guard, source, destination,
                                                          desc.Width, desc.Height, node.rc);
                        break;
                    case GpuOp::KawaseBloom:
                        ok = run_kawase_bloom_locked(ctx.Get(), state_guard, source, destination,
                                                     desc.Width, desc.Height, node.bloom);
                        break;
                    case GpuOp::Kuwahara:
                        ok = run_kuwahara_locked(ctx.Get(), state_guard, source, destination,
                                                 desc.Width, desc.Height, node.kuwahara);
                        break;
                    case GpuOp::FluidStep:
                        ok = run_fluid_step_locked(ctx.Get(), state_guard, source, destination,
                                                   desc.Width, desc.Height, frame, node.fluid);
                        break;
                    case GpuOp::AgxLut3dSpectral:
                        ok = run_agx_spectral_locked(ctx.Get(), state_guard, source, destination,
                                                     desc.Width, desc.Height, frame, node.agx);
                        break;
                    case GpuOp::CinematicPost: {
                        if (node.cinematic.bloom.intensity > 1e-4f) {
                            const DXGI_FORMAT color_fmt = gfxcore_hdr_color_format();
                            ScopedTex bloom_mid = acquire_tex_locked(desc.Width, desc.Height, color_fmt);
                            ScopedTex hal_in, hal_out;
                            const int qual = clamp_i(g_gfxcore_bloom_quality.load(std::memory_order_relaxed), 0, 2);
                            const int base_levels = clamp_i(node.cinematic.bloom.mip_levels, 2, 7);
                            const int bloom_levels = (qual == 0) ? clamp_i(base_levels - 2, 2, 4)
                                                   : (qual == 2) ? clamp_i(base_levels + 2, 5, 7)
                                                                 : base_levels;
                            const int hal_mips = halation_mip_count_for_quality(qual);
                            const float hal_strength = clamp_f(node.cinematic.post.halation, 0.0f, 4.0f);
                            const float bloom_thresh = clamp_f(node.cinematic.bloom.threshold, 0.0f, 65000.0f);
                            const float bloom_knee   = clamp_f(node.cinematic.bloom.soft_knee, 0.01f, 2.0f);
                            const float bloom_radius = clamp_f(node.cinematic.bloom.radius, 0.25f, 4.0f);
                            const float hal_thresh   = clamp_f(node.cinematic.post.halation_threshold, 0.0f, 16.0f);
                            const float hal_radius   = clamp_f(node.cinematic.post.halation_radius, 0.25f, 4.0f);
                            const bool reuse_bloom_hal =
                                (hal_strength > 1e-5f) &&
                                (bloom_levels >= hal_mips) &&
                                (std::abs(hal_thresh - bloom_thresh) < 0.02f) &&
                                (std::abs(hal_radius - bloom_radius) < 0.05f) &&
                                (std::abs(bloom_knee - 0.50f) <= 0.02f);
                            if (bloom_mid) {
                                ok = run_kawase_bloom_locked(
                                    ctx.Get(), state_guard, source, bloom_mid->uav.Get(),
                                    desc.Width, desc.Height, node.cinematic.bloom,
                                    reuse_bloom_hal ? &hal_in : nullptr,
                                    reuse_bloom_hal ? &hal_out : nullptr);
                                if (ok && hal_strength > 1e-5f && !reuse_bloom_hal) {
                                    // Build dedicated halation pyramid from original pre-bloom `source`
                                    // with the exact same mip levels as reused bloom halation.
                                    std::vector<ScopedTex> hmips;
                                    uint32_t mw = desc.Width, mh = desc.Height;
                                    for (int i = 0; i < hal_mips; ++i) {
                                        mw = (std::max)(1u, mw >> 1u);
                                        mh = (std::max)(1u, mh >> 1u);
                                        ScopedTex t = acquire_tex_locked(mw, mh, color_fmt);
                                        if (!t) break;
                                        CBKawaseDown cbd{};
                                        cbd.dst_w      = mw;
                                        cbd.dst_h      = mh;
                                        cbd.src_w      = (i == 0) ? desc.Width : hmips[static_cast<size_t>(i - 1)]->width;
                                        cbd.src_h      = (i == 0) ? desc.Height : hmips[static_cast<size_t>(i - 1)]->height;
                                        cbd.pass_index = static_cast<uint32_t>(i);
                                        cbd.threshold  = hal_thresh;
                                        cbd.soft_knee  = 0.50f;
                                        cbd.radius     = hal_radius;
                                        ID3D11ShaderResourceView*  ds[1] = { (i == 0) ? source : hmips[static_cast<size_t>(i - 1)]->srv.Get() };
                                        ID3D11UnorderedAccessView* du[1] = { t->uav.Get() };
                                        if (!dispatch_cs_locked(ctx.Get(), state_guard, m_cs_kawase_down.Get(), &cbd, sizeof(cbd), ds, 1, du, 1, mw, mh, true)) {
                                            ok = false;
                                            break;
                                        }
                                        hmips.push_back(std::move(t));
                                        if (mw <= 2u && mh <= 2u) break;
                                    }
                                    if (!hmips.empty()) {
                                        size_t i_in = 0u, i_out = 0u;
                                        select_halation_mip_indices(qual, hmips.size(), i_in, i_out);
                                        hal_in = std::move(hmips[i_in]);
                                        if (i_out != i_in && hmips[i_out]) {
                                            hal_out = std::move(hmips[i_out]);
                                        }
                                    }
                                }
                                if (ok) {
                                    ok = run_agx_spectral_locked(
                                        ctx.Get(), state_guard, bloom_mid->srv.Get(), destination,
                                        desc.Width, desc.Height, frame, node.cinematic.post,
                                        hal_in ? hal_in->srv.Get() : nullptr,
                                        hal_out ? hal_out->srv.Get() : (hal_in ? hal_in->srv.Get() : nullptr));
                                }
                            }
                        } else {
                            ok = run_agx_spectral_locked(ctx.Get(), state_guard, source, destination,
                                                         desc.Width, desc.Height, frame, node.cinematic.post);
                        }
                        break;
                    }
                    default:
                        ok = false;
                        break;
                }
                return ok;
            };
            if (!cmd.chain) {
                execute_pass(cmd,src_srv,dst_uav);
            } else {
                // Adjacent passes alternate between two textures. When the host
                // has a UAV, an even-length chain can end directly in its image.
                auto* result_srv = fallback_dst ? fallback_dst->srv.Get() : io.result_srv();
                aul2box::SurfaceLease shared[2];
                ScopedTex middle[2];
                auto* current=src_srv;
                const auto n=cmd.chain->size();
                for (size_t i=0; i<n; ++i) {
                    const bool use_result = i+1==n || (result_srv && ((n-i)&1u));
                    const auto index=result_srv ? 0u : i%2u;
                    auto& tmp=middle[index];
                    auto& slot=shared[index];
                    if (!use_result && !tmp && !slot->texture &&
                        !slot.acquire(dev.Get(),desc.Width,desc.Height,work_fmt)) {
                        tmp=acquire_tex_locked(desc.Width,desc.Height,work_fmt);
                        if (!tmp) { ok=false; break; }
                    }
                    auto* dest=use_result ? dst_uav : (tmp ? tmp->uav.Get() : slot->uav);
                    if (!execute_pass((*cmd.chain)[i],current,dest)) break;
                    state_guard.unbind_compute_io();
                    current=use_result ? result_srv : (tmp ? tmp->srv.Get() : slot->srv);
                }
            }

            if (ok) io.commit(state_guard, fallback_dst ? fallback_dst->tex.Get() : nullptr);
        }

        gpu_ms          = gpu_timer_active ? m_gpu_timer.end(ctx.Get()) : m_gpu_timer.poll(ctx.Get());
        m_last_gpu_ms   = gpu_ms;
        m_last_frame_id = static_cast<uint64_t>(frame >= 0 ? frame : 0);
        vram_kb         = static_cast<double>(m_vram_used_bytes + frame_pool.resident()) / 1024.0;
        dispatches      = (m_frame_dispatches > 0) ? m_frame_dispatches : 1;

        if (m_pending_flush.exchange(false, std::memory_order_acq_rel)) {
            state_guard.flush_vram_reclaim();
        }
    }

    const double cpu_us = qpc_now_us() - t0_us;
    aul2box_bus::report_gpu_metrics(cmd.chain ? (cmd.op==GpuOp::Spectrum ? "AudioKit::SpectrumBloom" : "GfxCore::Chain") : op_metric_name(cmd.op), cpu_us, gpu_ms, vram_kb, dispatches, 0);
    return ok;
}

}
