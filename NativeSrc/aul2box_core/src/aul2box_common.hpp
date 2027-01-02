#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <intrin.h>
#include <bcrypt.h>

#include <cstdint>
#include <cstddef>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <cstdio>
#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "module2.h"
#include "logger2.h"
#include "config2.h"
#include "cache2.h"
#include "filter2.h"

namespace sgfx {

static constexpr uint32_t AUL2BOX_VERSION_NUM  = 20000;
static constexpr DWORD    AUL2BOX_REQ_HOST_VER = 2003500;
static constexpr int      MAX_IMG_DIM         = 16384;
static constexpr uint64_t MAX_IMG_PIXELS      = 67108864ULL;
static constexpr uint32_t MAX_PARTICLES       = 1000000U;
static constexpr double   PI_D                = 3.14159265358979323846;
static constexpr double   TAU_D               = 6.28318530717958647692;
static constexpr float    PI_F                = 3.14159265358979323846f;
static constexpr float    TAU_F               = 6.28318530717958647692f;

extern std::atomic<DWORD>          g_host_ver;
extern std::atomic<LOG_HANDLE*>    g_logger;
extern std::atomic<CONFIG_HANDLE*> g_config;
extern std::atomic<CACHE_HANDLE*>  g_cache;
extern std::atomic<size_t>         g_ram_budget_bytes;
extern std::atomic<size_t>         g_total_ram_bytes;
extern std::atomic<uint64_t>       g_salt53;
extern std::atomic<bool>           g_force_sse2;

inline bool host_has_meta_table(const SCRIPT_MODULE_PARAM* p) noexcept {
    return g_host_ver.load(std::memory_order_acquire) >= 2005200 && p != nullptr && p->push_result_meta_table != nullptr;
}

inline bool host_has_param_type(const SCRIPT_MODULE_PARAM* p) noexcept {
    return g_host_ver.load(std::memory_order_acquire) >= 2005300 && p != nullptr && p->get_param_type != nullptr;
}

inline void log_info(const wchar_t* msg) noexcept {
    if (auto* l = g_logger.load(std::memory_order_acquire); l && l->info && msg) {
        l->info(l, msg);
    }
}

inline void log_warn(const wchar_t* msg) noexcept {
    if (auto* l = g_logger.load(std::memory_order_acquire); l && l->warn && msg) {
        l->warn(l, msg);
    }
}

#define AU2_ABI_BEGIN try {
#define AU2_ABI_END(param)                                                                  \
    } catch (const std::bad_alloc&) {                                                       \
        if ((param) && (param)->set_error)                                                  \
            (param)->set_error("aul2box_core: out of memory (RAM budget or heap exceeded)"); \
    } catch (const std::exception& _e) {                                                    \
        if ((param) && (param)->set_error)                                                  \
            (param)->set_error(_e.what() ? _e.what() : "aul2box_core: exception");           \
    } catch (...) {                                                                         \
        if ((param) && (param)->set_error)                                                  \
            (param)->set_error("aul2box_core: internal error");                              \
    }

inline double safe_finite(double v, double def = 0.0) noexcept {
    return std::isfinite(v) ? v : def;
}

inline float safe_finite_f(float v, float def = 0.0f) noexcept {
    return std::isfinite(v) ? v : def;
}

inline double safe_clamp(double v, double lo, double hi, double def = 0.0) noexcept {
    if (!std::isfinite(v)) return def;
    return v < lo ? lo : (v > hi ? hi : v);
}

inline float safe_clamp_f(float v, float lo, float hi, float def = 0.0f) noexcept {
    if (!std::isfinite(v)) return def;
    return v < lo ? lo : (v > hi ? hi : v);
}

inline bool checked_mul_u64(uint64_t a, uint64_t b, uint64_t& out) noexcept {
    if (a == 0 || b == 0) { out = 0; return true; }
    if (a > (std::numeric_limits<uint64_t>::max)() / b) return false;
    out = a * b;
    return true;
}

inline bool validate_image_dims(int w, int h) noexcept {
    if (w <= 0 || h <= 0 || w > MAX_IMG_DIM || h > MAX_IMG_DIM) return false;
    uint64_t px = 0;
    if (!checked_mul_u64(static_cast<uint64_t>(w), static_cast<uint64_t>(h), px)) return false;
    return px <= MAX_IMG_PIXELS;
}

inline bool validate_image_ptr_dims(const void* ptr, int w, int h) noexcept {
    return ptr != nullptr && validate_image_dims(w, h);
}

inline double param_dbl(SCRIPT_MODULE_PARAM* p, int idx, double def = 0.0) noexcept {
    if (!p || !p->get_param_num || idx < 0 || idx >= p->get_param_num()) return def;
    if (host_has_param_type(p)) {
        PARAM_TYPE t = p->get_param_type(idx);
        if (t == PARAM_TYPE::NIL || t == PARAM_TYPE::NONE) return def;
    }
    return safe_finite(p->get_param_double(idx), def);
}

inline int param_int(SCRIPT_MODULE_PARAM* p, int idx, int def = 0) noexcept {
    if (!p || !p->get_param_num || idx < 0 || idx >= p->get_param_num()) return def;
    if (host_has_param_type(p)) {
        PARAM_TYPE t = p->get_param_type(idx);
        if (t == PARAM_TYPE::NIL || t == PARAM_TYPE::NONE) return def;
    }
    return p->get_param_int(idx);
}

inline bool param_bool(SCRIPT_MODULE_PARAM* p, int idx, bool def = false) noexcept {
    if (!p || !p->get_param_num || idx < 0 || idx >= p->get_param_num()) return def;
    if (host_has_param_type(p)) {
        PARAM_TYPE t = p->get_param_type(idx);
        if (t == PARAM_TYPE::NIL || t == PARAM_TYPE::NONE) return def;
        if (t == PARAM_TYPE::BOOLEAN) return p->get_param_boolean ? p->get_param_boolean(idx) : (p->get_param_int(idx) != 0);
        if (t == PARAM_TYPE::NUMBER) return p->get_param_int(idx) != 0;
    }
    if (p->get_param_boolean) return p->get_param_boolean(idx);
    return p->get_param_int(idx) != 0;
}

inline const char* param_str(SCRIPT_MODULE_PARAM* p, int idx, const char* def = "") noexcept {
    if (!p || !p->get_param_num || idx < 0 || idx >= p->get_param_num()) return def;
    const char* s = p->get_param_string ? p->get_param_string(idx) : nullptr;
    return s ? s : def;
}

inline std::vector<double> param_array_doubles(SCRIPT_MODULE_PARAM* p, int idx, int max_count = 4000000) {
    std::vector<double> out;
    if (!p || !p->get_param_array_num || !p->get_param_array_double) return out;
    if (idx < 0 || idx >= p->get_param_num()) return out;
    int n = p->get_param_array_num(idx);
    if (n <= 0) return out;
    if (n > max_count) throw std::runtime_error("aul2box_core: input array exceeds safety limit");
    out.resize(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) {
        out[static_cast<size_t>(i)] = safe_finite(p->get_param_array_double(idx, i), 0.0);
    }
    return out;
}

inline std::vector<int> param_array_ints(SCRIPT_MODULE_PARAM* p, int idx, int max_count = 4000000) {
    std::vector<int> out;
    if (!p || !p->get_param_array_num || !p->get_param_array_int) return out;
    if (idx < 0 || idx >= p->get_param_num()) return out;
    int n = p->get_param_array_num(idx);
    if (n <= 0) return out;
    if (n > max_count) throw std::runtime_error("aul2box_core: input int array exceeds safety limit");
    out.resize(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) {
        out[static_cast<size_t>(i)] = p->get_param_array_int(idx, i);
    }
    return out;
}

inline double param_tbl_dbl(SCRIPT_MODULE_PARAM* p, int idx, const char* key, double def = 0.0) noexcept {
    if (!p || !p->get_param_table_double || !key || idx < 0 || idx >= p->get_param_num()) return def;
    return safe_finite(p->get_param_table_double(idx, key), def);
}

inline std::wstring utf8_to_wide_path(const char* utf8) {
    if (!utf8 || !*utf8) return {};
    int len = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8, -1, nullptr, 0);
    if (len > 1) {
        std::wstring out(static_cast<size_t>(len - 1), L'\0');
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8, -1, out.data(), len);
        return out;
    }
    len = MultiByteToWideChar(CP_ACP, 0, utf8, -1, nullptr, 0);
    if (len <= 1) return {};
    std::wstring out(static_cast<size_t>(len - 1), L'\0');
    MultiByteToWideChar(CP_ACP, 0, utf8, -1, out.data(), len);
    return out;
}

inline std::string wide_to_utf8_str(const wchar_t* wstr) {
    if (!wstr || !*wstr) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, wstr, -1, nullptr, 0, nullptr, nullptr);
    if (len <= 1) return {};
    std::string out(static_cast<size_t>(len - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wstr, -1, out.data(), len, nullptr, nullptr);
    return out;
}

inline bool read_file_utf8_path(const char* path_utf8, std::string& out_text,
                                size_t max_bytes = 64ULL * 1024ULL * 1024ULL) {
    out_text.clear();
    std::wstring wpath = utf8_to_wide_path(path_utf8);
    if (wpath.empty()) return false;
    FILE* raw_fp = nullptr;
    if (_wfopen_s(&raw_fp, wpath.c_str(), L"rb") != 0 || !raw_fp) return false;
    struct FileCloser {
        void operator()(FILE* f) const noexcept {
            if (f) std::fclose(f);
        }
    };
    std::unique_ptr<FILE, FileCloser> fp(raw_fp);
    if (_fseeki64(fp.get(), 0, SEEK_END) != 0) return false;
    int64_t sz = _ftelli64(fp.get());
    if (sz < 0 || static_cast<uint64_t>(sz) > max_bytes) return false;
    if (_fseeki64(fp.get(), 0, SEEK_SET) != 0) return false;
    const size_t total = static_cast<size_t>(sz);
    out_text.resize(total);
    size_t offset = 0;
    while (offset < total) {
        size_t got = std::fread(out_text.data() + offset, 1, total - offset, fp.get());
        if (got == 0) {
            out_text.clear();
            return false;
        }
        offset += got;
    }
    if (std::ferror(fp.get())) {
        out_text.clear();
        return false;
    }
    return true;
}

inline bool ram_try_reserve(size_t bytes) noexcept {
    size_t budget = g_ram_budget_bytes.load(std::memory_order_acquire);
    size_t cur = g_total_ram_bytes.load(std::memory_order_relaxed);
    while (true) {
        if (bytes > budget || cur > budget - bytes) return false;
        if (g_total_ram_bytes.compare_exchange_weak(cur, cur + bytes, std::memory_order_acq_rel)) return true;
    }
}

inline void ram_release(size_t bytes) noexcept {
    size_t cur = g_total_ram_bytes.load(std::memory_order_relaxed);
    while (true) {
        size_t next = (bytes >= cur) ? 0 : (cur - bytes);
        if (g_total_ram_bytes.compare_exchange_weak(cur, next, std::memory_order_acq_rel)) return;
    }
}

template <typename T>
struct AlignedBuffer64 {
    T*     ptr = nullptr;
    size_t count = 0;
    size_t tracked_bytes = 0;

    AlignedBuffer64() = default;
    ~AlignedBuffer64() { reset(); }
    AlignedBuffer64(const AlignedBuffer64&) = delete;
    AlignedBuffer64& operator=(const AlignedBuffer64&) = delete;
    AlignedBuffer64(AlignedBuffer64&& o) noexcept
        : ptr(o.ptr), count(o.count), tracked_bytes(o.tracked_bytes) {
        o.ptr = nullptr; o.count = 0; o.tracked_bytes = 0;
    }
    AlignedBuffer64& operator=(AlignedBuffer64&& o) noexcept {
        if (this != &o) {
            reset();
            ptr = o.ptr; count = o.count; tracked_bytes = o.tracked_bytes;
            o.ptr = nullptr; o.count = 0; o.tracked_bytes = 0;
        }
        return *this;
    }

    void reset() noexcept {
        if (ptr) {
            _aligned_free(ptr);
            ptr = nullptr;
        }
        if (tracked_bytes) {
            ram_release(tracked_bytes);
            tracked_bytes = 0;
        }
        count = 0;
    }

    bool allocate(size_t n) {
        reset();
        if (n == 0) return true;
        uint64_t bytes64 = 0;
        if (!checked_mul_u64(static_cast<uint64_t>(n), sizeof(T), bytes64)) return false;
        size_t bytes = static_cast<size_t>((bytes64 + 63ULL) & ~63ULL);
        if (!ram_try_reserve(bytes)) return false;
        void* p = _aligned_malloc(bytes, 64);
        if (!p) {
            ram_release(bytes);
            return false;
        }
        std::memset(p, 0, bytes);
        ptr = static_cast<T*>(p);
        count = n;
        tracked_bytes = bytes;
        return true;
    }
};

struct CpuFeatures {
    bool     avx2       = false;
    bool     fma3       = false;
    bool     avx512     = false;
    uint32_t hw_threads = 1;
};

struct SimdKernels {
    void (*simplex2s_2d_batch)(const float* x, const float* y, int n, uint32_t seed,
                               float* out_v, float* out_dx, float* out_dy) noexcept = nullptr;
    void (*simplex2s_3d_batch)(const float* x, const float* y, const float* z, int n, uint32_t seed,
                               float* out_v, float* out_dx, float* out_dy, float* out_dz) noexcept = nullptr;
    void (*curl_noise_3d_batch)(const float* x, const float* y, const float* z, int n, uint32_t seed,
                                float freq, float amp, float* out_vx, float* out_vy, float* out_vz) noexcept = nullptr;
    void (*particle_step_soa)(int n, float dt, float gx, float gy, float gz, float drag,
                              float curl_freq, float curl_amp, uint32_t curl_seed,
                              float* px, float* py, float* pz,
                              float* vx, float* vy, float* vz,
                              float* age, const float* inv_life) noexcept = nullptr;
    void (*rgba_to_oklab_batch)(const PIXEL_RGBA* src, int n, float* out_L, float* out_a, float* out_b) noexcept = nullptr;
    void (*oklab_to_rgba_batch)(const float* L, const float* a, const float* b, const PIXEL_RGBA* orig_alpha,
                                int n, PIXEL_RGBA* dst) noexcept = nullptr;
    void (*agx_tonemap_rgba_batch)(const float* lin_r, const float* lin_g, const float* lin_b, const float* alpha,
                                   int n, float exposure, float punchy, PIXEL_RGBA* dst) noexcept = nullptr;
    void (*fft_radix2_stage)(float* re, float* im, int n, int half_len,
                             const float* tw_re, const float* tw_im) noexcept = nullptr;
    void (*raster_shade_span)(int x_start, int count,
                              float e0, float de0, float e1, float de1, float e2, float de2,
                              float inv_area, float z0, float z1, float z2,
                              float* tile_z, float* tile_r, float* tile_g, float* tile_b, float* tile_a,
                              float cr, float cg, float cb, float ca) noexcept = nullptr;
    void (*pixel_sort_luma_mask)(const uint8_t* rgba_bytes, size_t n,
                                 float lo_lum, float hi_lum, bool write_luma_key,
                                 uint8_t* mask_out, uint16_t* key_out) noexcept = nullptr;
    void (*pixel_sort_oklab_keys)(const uint8_t* rgba_bytes, size_t n, const float* srgb_to_lin,
                                  bool is_lightness, uint16_t* key_out) noexcept = nullptr;
    void (*resize_vert_accum)(float* dst_row, const float* src_row, int floats, float w) noexcept = nullptr;
    void (*pga_batch_transform)(const float m8[8], const float* in_xyz, float* out_xyz, int count) noexcept = nullptr;
    void (*mpm_polar_jelly_batch)(const float* f00, const float* f01, const float* f10, const float* f11,
                                  int n, float mu0, float lam0, float stress_scale,
                                  float* s00, float* s01, float* s10, float* s11) noexcept = nullptr;
};

extern CpuFeatures g_cpu;
extern SimdKernels g_simd_sse2;
extern SimdKernels g_simd_avx2;
extern std::atomic<const SimdKernels*> g_simd_ptr;

inline const SimdKernels& active_simd() noexcept {
    const SimdKernels* k = g_simd_ptr.load(std::memory_order_acquire);
    return k ? *k : g_simd_sse2;
}

void init_simd_dispatch() noexcept;
void refresh_simd_dispatch() noexcept;

// Isolated /arch:AVX2 TU only (aul2box_avx2.cpp)
void register_avx2_kernels(SimdKernels& k) noexcept;

// Base SSE2 TUs
void register_sse2_kernels(SimdKernels& k) noexcept;
void register_sse2_extra_kernels(SimdKernels& k) noexcept;

enum class HandleKind : uint8_t {
    Invalid     = 0,
    ParticleSim = 1,
    FluidSim    = 2,
    XPBDWorld   = 3,
    PBRScene    = 4,
    BVH         = 5,
    Mesh        = 6,
    ARAPSolver  = 7,
    LUT3D       = 8,
    AudioMIR    = 9,
    OpticalFlow = 10,
    Kalman      = 11,
    SecondOrder = 12,
    OneEuro     = 13,
    GlyphAtlas  = 14,
    EDTField    = 15,
    Spline      = 16,
    Phys2DWorld = 17,
    VmdCamera   = 18,
    MpmSim      = 19,
    MAX_KIND    = 19
};

struct OpaqueHandle {
    uint64_t raw = 0;
    static constexpr uint64_t MASK_53 = (1ULL << 53) - 1ULL;
    static constexpr uint64_t MASK_48 = (1ULL << 48) - 1ULL;

    static inline uint8_t crc5(uint64_t payload48) noexcept {
        uint64_t h = (payload48 ^ 0xA5A5A5A5A5A5ULL) * 0x9E3779B97F4A7C15ULL;
        h ^= (h >> 29);
        return static_cast<uint8_t>((h >> 59) & 0x1FULL);
    }

    static inline OpaqueHandle pack(uint32_t slot, uint32_t gen, HandleKind kind) noexcept {
        uint64_t salt = g_salt53.load(std::memory_order_acquire);
        uint64_t p48 = (uint64_t(slot & 0xFFFFFu))
                     | (uint64_t(gen  & 0xFFFFFu) << 20)
                     | (uint64_t(static_cast<uint8_t>(kind)) << 40);
        uint64_t raw53 = p48 | (uint64_t(crc5(p48)) << 48);
        return { (raw53 ^ salt) & MASK_53 };
    }

    static inline bool unpack_raw(uint64_t v, HandleKind& out_kind, uint32_t& out_slot, uint32_t& out_gen) noexcept {
        if (v > MASK_53) return false;
        uint64_t salt = g_salt53.load(std::memory_order_acquire);
        uint64_t raw53 = (v ^ salt) & MASK_53;
        uint64_t p48 = raw53 & MASK_48;
        if (((raw53 >> 48) & 0x1FULL) != crc5(p48)) return false;
        uint8_t k = static_cast<uint8_t>((p48 >> 40) & 0xFFu);
        if (k == 0 || k > static_cast<uint8_t>(HandleKind::MAX_KIND)) return false;
        out_kind = static_cast<HandleKind>(k);
        out_slot = static_cast<uint32_t>(p48 & 0xFFFFFu);
        out_gen  = static_cast<uint32_t>((p48 >> 20) & 0xFFFFFu);
        return out_gen != 0;
    }

    static inline bool unpack_double(double lua_num, HandleKind expected_kind,
                                     uint32_t& out_slot, uint32_t& out_gen) noexcept {
        if (!std::isfinite(lua_num) || lua_num < 0.0 || lua_num > static_cast<double>(MASK_53)) return false;
        uint64_t v = static_cast<uint64_t>(lua_num);
        if (static_cast<double>(v) != lua_num) return false;
        HandleKind k = HandleKind::Invalid;
        if (!unpack_raw(v, k, out_slot, out_gen)) return false;
        return expected_kind == HandleKind::Invalid || k == expected_kind;
    }

    double to_double() const noexcept { return static_cast<double>(raw); }
};

struct IManagedResource {
    mutable std::mutex mtx;
    virtual ~IManagedResource() = default;
    virtual size_t approx_bytes() const noexcept = 0;
};

class ShardedHandleManager {
public:
    static constexpr size_t NUM_SHARDS = 16;
    static constexpr uint32_t MAX_SLOTS_PER_SHARD = 2048;

    struct Slot {
        uint32_t gen = 1;
        uint32_t wrap_refs = 0;
        HandleKind kind = HandleKind::Invalid;
        size_t bytes = 0;
        std::shared_ptr<IManagedResource> obj;
    };

#pragma warning(push)
#pragma warning(disable: 4324)
    struct alignas(64) Shard {
        mutable std::shared_mutex mtx;
        std::vector<Slot> slots;
        std::vector<uint32_t> free_list;
    };
#pragma warning(pop)

    std::array<Shard, NUM_SHARDS> shards_;
    std::atomic<uint32_t> rr_cursor_{0};

    template <typename T>
    OpaqueHandle insert(HandleKind kind, std::shared_ptr<T> res) {
        if (!res) throw std::runtime_error("aul2box_core: null resource insert");
        size_t bytes = res->approx_bytes();
        if (bytes > 0 && !ram_try_reserve(bytes)) {
            throw std::bad_alloc();
        }
        struct BudgetGuard {
            size_t reserved = 0;
            ~BudgetGuard() noexcept {
                if (reserved > 0) ram_release(reserved);
            }
            void commit() noexcept { reserved = 0; }
        } budget_guard{bytes};

        uint32_t shard_idx = rr_cursor_.fetch_add(1, std::memory_order_relaxed) & (NUM_SHARDS - 1);
        Shard& sh = shards_[shard_idx];
        std::unique_lock lk(sh.mtx);

        uint32_t local_idx = 0;
        if (!sh.free_list.empty()) {
            local_idx = sh.free_list.back();
            sh.free_list.pop_back();
        } else {
            if (sh.slots.size() >= MAX_SLOTS_PER_SHARD) {
                throw std::runtime_error("aul2box_core: handle pool shard capacity exceeded");
            }
            // Pre-reserve free_list capacity to >= slots.size() + 1 so destroy()/purge()
            // never allocate or throw inside noexcept paths.
            if (sh.free_list.capacity() < sh.slots.size() + 1) {
                sh.free_list.reserve(sh.slots.size() + 1);
            }
            local_idx = static_cast<uint32_t>(sh.slots.size());
            sh.slots.push_back(Slot{});
        }
        Slot& s = sh.slots[local_idx];
        if (s.gen == 0) s.gen = 1;
        s.wrap_refs = 0;
        s.kind = kind;
        s.bytes = bytes;
        s.obj = std::move(res);
        budget_guard.commit();
        uint32_t global_slot = (local_idx << 4) | shard_idx;
        return OpaqueHandle::pack(global_slot, s.gen, kind);
    }

    template <typename T>
    std::shared_ptr<T> get(double lua_num, HandleKind kind) const noexcept {
        uint32_t gslot = 0, gen = 0;
        if (!OpaqueHandle::unpack_double(lua_num, kind, gslot, gen)) return nullptr;
        uint32_t shard_idx = gslot & (NUM_SHARDS - 1);
        uint32_t local_idx = gslot >> 4;
        const Shard& sh = shards_[shard_idx];
        std::shared_lock lk(sh.mtx);
        if (local_idx >= sh.slots.size()) return nullptr;
        const Slot& s = sh.slots[local_idx];
        if (!s.obj || s.gen != gen || s.kind != kind) return nullptr;
        return std::static_pointer_cast<T>(s.obj);
    }

    bool is_valid(double lua_num) const noexcept {
        uint32_t gslot = 0, gen = 0;
        if (!OpaqueHandle::unpack_double(lua_num, HandleKind::Invalid, gslot, gen)) return false;
        HandleKind k = HandleKind::Invalid;
        OpaqueHandle::unpack_raw(static_cast<uint64_t>(lua_num), k, gslot, gen);
        uint32_t shard_idx = gslot & (NUM_SHARDS - 1);
        uint32_t local_idx = gslot >> 4;
        const Shard& sh = shards_[shard_idx];
        std::shared_lock lk(sh.mtx);
        if (local_idx >= sh.slots.size()) return false;
        const Slot& s = sh.slots[local_idx];
        return s.obj != nullptr && s.gen == gen && s.kind == k;
    }

    bool add_wrap_ref(double lua_num) noexcept {
        uint32_t gslot = 0, gen = 0;
        if (!OpaqueHandle::unpack_double(lua_num, HandleKind::Invalid, gslot, gen)) return false;
        HandleKind k = HandleKind::Invalid;
        OpaqueHandle::unpack_raw(static_cast<uint64_t>(lua_num), k, gslot, gen);
        uint32_t shard_idx = gslot & (NUM_SHARDS - 1);
        uint32_t local_idx = gslot >> 4;
        Shard& sh = shards_[shard_idx];
        std::unique_lock lk(sh.mtx);
        if (local_idx >= sh.slots.size()) return false;
        Slot& s = sh.slots[local_idx];
        if (!s.obj || s.gen != gen || s.kind != k) return false;
        if (s.wrap_refs == (std::numeric_limits<uint32_t>::max)()) return false;
        ++s.wrap_refs;
        return true;
    }

    bool release_wrap_ref(double lua_num) noexcept {
        uint32_t gslot = 0, gen = 0;
        if (!OpaqueHandle::unpack_double(lua_num, HandleKind::Invalid, gslot, gen)) return false;
        HandleKind k = HandleKind::Invalid;
        OpaqueHandle::unpack_raw(static_cast<uint64_t>(lua_num), k, gslot, gen);
        uint32_t shard_idx = gslot & (NUM_SHARDS - 1);
        uint32_t local_idx = gslot >> 4;
        Shard& sh = shards_[shard_idx];
        std::shared_ptr<IManagedResource> to_drop;
        size_t freed = 0;
        {
            std::unique_lock lk(sh.mtx);
            if (local_idx >= sh.slots.size()) return false;
            Slot& s = sh.slots[local_idx];
            if (!s.obj || s.gen != gen || s.kind != k) return false;
            if (s.wrap_refs > 1u) {
                --s.wrap_refs;
                return false;
            }
            s.wrap_refs = 0;
            to_drop = std::move(s.obj);
            freed = s.bytes;
            s.bytes = 0;
            s.kind = HandleKind::Invalid;
            s.gen = (s.gen + 1u) & 0xFFFFFu;
            if (s.gen == 0) s.gen = 1;
            if (sh.free_list.size() < sh.free_list.capacity()) {
                sh.free_list.push_back(local_idx);
            }
        }
        to_drop.reset();
        if (freed) ram_release(freed);
        return true;
    }

    bool destroy(double lua_num) noexcept {
        uint32_t gslot = 0, gen = 0;
        if (!OpaqueHandle::unpack_double(lua_num, HandleKind::Invalid, gslot, gen)) return false;
        HandleKind k = HandleKind::Invalid;
        OpaqueHandle::unpack_raw(static_cast<uint64_t>(lua_num), k, gslot, gen);
        uint32_t shard_idx = gslot & (NUM_SHARDS - 1);
        uint32_t local_idx = gslot >> 4;
        Shard& sh = shards_[shard_idx];
        std::shared_ptr<IManagedResource> to_drop;
        size_t freed = 0;
        {
            std::unique_lock lk(sh.mtx);
            if (local_idx >= sh.slots.size()) return false;
            Slot& s = sh.slots[local_idx];
            if (!s.obj || s.gen != gen || s.kind != k) return false;
            to_drop = std::move(s.obj);
            freed = s.bytes;
            s.bytes = 0;
            s.wrap_refs = 0;
            s.kind = HandleKind::Invalid;
            s.gen = (s.gen + 1u) & 0xFFFFFu;
            if (s.gen == 0) s.gen = 1;
            if (sh.free_list.size() < sh.free_list.capacity()) {
                sh.free_list.push_back(local_idx);
            }
        }
        to_drop.reset();
        if (freed) ram_release(freed);
        return true;
    }

    size_t purge() noexcept {
        return purge_impl(HandleKind::Invalid, true);
    }

    size_t purge(HandleKind filter_kind) noexcept {
        const uint8_t raw_k = static_cast<uint8_t>(filter_kind);
        if (raw_k == 0 || raw_k > static_cast<uint8_t>(HandleKind::MAX_KIND)) {
            return 0;
        }
        return purge_impl(filter_kind, false);
    }

private:
    size_t purge_impl(HandleKind filter_kind, bool purge_all) noexcept {
        size_t total_freed = 0;
        for (size_t i = 0; i < NUM_SHARDS; ++i) {
            Shard& sh = shards_[i];
            std::array<std::shared_ptr<IManagedResource>, 64> batch;
            uint32_t cursor = 0;
            while (true) {
                size_t batch_cnt = 0;
                {
                    std::unique_lock lk(sh.mtx);
                    const uint32_t sz = static_cast<uint32_t>(sh.slots.size());
                    for (; cursor < sz && batch_cnt < batch.size(); ++cursor) {
                        Slot& s = sh.slots[cursor];
                        if (s.obj && (purge_all || s.kind == filter_kind)) {
                            batch[batch_cnt++] = std::move(s.obj);
                            total_freed += s.bytes;
                            s.bytes = 0;
                            s.wrap_refs = 0;
                            s.kind = HandleKind::Invalid;
                            s.gen = (s.gen + 1u) & 0xFFFFFu;
                            if (s.gen == 0) s.gen = 1;
                            if (sh.free_list.size() < sh.free_list.capacity()) {
                                sh.free_list.push_back(cursor);
                            }
                        }
                    }
                }
                for (size_t b = 0; b < batch_cnt; ++b) {
                    batch[b].reset();
                }
                if (batch_cnt < batch.size()) break;
            }
        }
        if (total_freed) ram_release(total_freed);
        return total_freed;
    }

public:

    size_t live_count() const noexcept {
        size_t cnt = 0;
        for (size_t i = 0; i < NUM_SHARDS; ++i) {
            std::shared_lock lk(shards_[i].mtx);
            for (const auto& s : shards_[i].slots) {
                if (s.obj) ++cnt;
            }
        }
        return cnt;
    }
};

extern ShardedHandleManager g_handles;

class ThreadPool {
public:
    ~ThreadPool() noexcept { stop(); }
    void start(uint32_t num_threads);
    void stop() noexcept;
    void parallel_for(int count, int grain, const std::function<void(int, int)>& fn);
    uint32_t worker_count() const noexcept { return worker_count_.load(std::memory_order_acquire); }

private:
    struct Job {
        const std::function<void(int, int)>* fn = nullptr;
        int count = 0;
        int grain = 1;
        std::atomic<int> next{0};
        int active_workers = 0; // guarded by mtx_
        bool in_queue = false;  // guarded by mtx_
        std::mutex err_mtx;
        std::exception_ptr err;
    };

    void stop_locked() noexcept;
    Job* pick_job_locked() noexcept;
    void run_job(Job* job) noexcept;

    std::mutex lifecycle_mtx_;
    std::vector<std::thread> workers_;
    std::atomic<uint32_t> worker_count_{0};
    std::mutex mtx_;
    std::condition_variable cv_work_;
    std::condition_variable cv_done_;
    std::deque<Job*> queue_;
    int waiting_helpers_ = 0;
    bool stopping_ = false;
};

extern ThreadPool g_pool;

struct Vec2 {
    float x = 0, y = 0;
    Vec2() = default;
    Vec2(float xx, float yy) : x(xx), y(yy) {}
    Vec2 operator+(const Vec2& o) const noexcept { return {x + o.x, y + o.y}; }
    Vec2 operator-(const Vec2& o) const noexcept { return {x - o.x, y - o.y}; }
    Vec2 operator*(float s) const noexcept { return {x * s, y * s}; }
};

struct Vec3 {
    float x = 0, y = 0, z = 0;
    Vec3() = default;
    Vec3(float xx, float yy, float zz) : x(xx), y(yy), z(zz) {}
    Vec3 operator+(const Vec3& o) const noexcept { return {x + o.x, y + o.y, z + o.z}; }
    Vec3 operator-(const Vec3& o) const noexcept { return {x - o.x, y - o.y, z - o.z}; }
    Vec3 operator-() const noexcept { return {-x, -y, -z}; }
    Vec3 operator*(float s) const noexcept { return {x * s, y * s, z * s}; }
    Vec3 operator*(const Vec3& o) const noexcept { return {x * o.x, y * o.y, z * o.z}; }
    Vec3& operator+=(const Vec3& o) noexcept { x += o.x; y += o.y; z += o.z; return *this; }
    Vec3& operator-=(const Vec3& o) noexcept { x -= o.x; y -= o.y; z -= o.z; return *this; }
    Vec3& operator*=(float s) noexcept { x *= s; y *= s; z *= s; return *this; }
};

struct Vec4 {
    float x = 0, y = 0, z = 0, w = 0;
    Vec4() = default;
    Vec4(float xx, float yy, float zz, float ww) : x(xx), y(yy), z(zz), w(ww) {}
};

inline float dot(const Vec2& a, const Vec2& b) noexcept { return a.x * b.x + a.y * b.y; }
inline float dot(const Vec3& a, const Vec3& b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(const Vec3& a, const Vec3& b) noexcept {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline float length(const Vec3& v) noexcept { return std::sqrt(dot(v, v)); }
inline Vec3 normalize(const Vec3& v) noexcept {
    float l = length(v);
    return (l > 1e-8f) ? (v * (1.0f / l)) : Vec3{0.0f, 0.0f, 1.0f};
}
inline Vec3 lerp(const Vec3& a, const Vec3& b, float t) noexcept {
    return a + (b - a) * t;
}

struct Quat {
    float x = 0, y = 0, z = 0, w = 1;
    Quat() = default;
    Quat(float xx, float yy, float zz, float ww) : x(xx), y(yy), z(zz), w(ww) {}
    float norm() const noexcept { return std::sqrt(x * x + y * y + z * z + w * w); }
    Quat normalized() const noexcept {
        float n = norm();
        if (n < 1e-8f) return {0, 0, 0, 1};
        float inv = 1.0f / n;
        return {x * inv, y * inv, z * inv, w * inv};
    }
    Quat conj() const noexcept { return {-x, -y, -z, w}; }
    Quat operator*(const Quat& b) const noexcept {
        return {
            w * b.x + x * b.w + y * b.z - z * b.y,
            w * b.y - x * b.z + y * b.w + z * b.x,
            w * b.z + x * b.y - y * b.x + z * b.w,
            w * b.w - x * b.x - y * b.y - z * b.z
        };
    }
    Vec3 rotate(const Vec3& v) const noexcept {
        Vec3 u{x, y, z};
        Vec3 t = cross(u, v) * 2.0f;
        return v + t * w + cross(u, t);
    }
};

struct DualQuat {
    Quat r{0, 0, 0, 1};
    Quat d{0, 0, 0, 0};

    static DualQuat from_rot_trans(const Quat& rot, const Vec3& t) noexcept {
        Quat qr = rot.normalized();
        Quat qt{t.x, t.y, t.z, 0.0f};
        Quat qd = qt * qr;
        qd.x *= 0.5f; qd.y *= 0.5f; qd.z *= 0.5f; qd.w *= 0.5f;
        return {qr, qd};
    }

    DualQuat normalized() const noexcept {
        float n = r.norm();
        if (n < 1e-8f) return {};
        float inv = 1.0f / n;
        Quat nr{r.x * inv, r.y * inv, r.z * inv, r.w * inv};
        Quat nd{d.x * inv, d.y * inv, d.z * inv, d.w * inv};
        float dp = nr.x * nd.x + nr.y * nd.y + nr.z * nd.z + nr.w * nd.w;
        nd.x -= nr.x * dp; nd.y -= nr.y * dp; nd.z -= nr.z * dp; nd.w -= nr.w * dp;
        return {nr, nd};
    }

    Vec3 translation() const noexcept {
        Quat tq = d * r.conj();
        return {tq.x * 2.0f, tq.y * 2.0f, tq.z * 2.0f};
    }

    Vec3 transform_point(const Vec3& p) const noexcept {
        return r.rotate(p) + translation();
    }
};

struct Mat4 {
    float m[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    static Mat4 identity() noexcept { return Mat4{}; }
    Vec4 mul(const Vec4& v) const noexcept {
        return {
            m[0] * v.x + m[4] * v.y + m[8]  * v.z + m[12] * v.w,
            m[1] * v.x + m[5] * v.y + m[9]  * v.z + m[13] * v.w,
            m[2] * v.x + m[6] * v.y + m[10] * v.z + m[14] * v.w,
            m[3] * v.x + m[7] * v.y + m[11] * v.z + m[15] * v.w
        };
    }
    Mat4 operator*(const Mat4& b) const noexcept {
        Mat4 r{};
        for (int c = 0; c < 4; ++c) {
            for (int row = 0; row < 4; ++row) {
                r.m[c * 4 + row] =
                    m[0 * 4 + row] * b.m[c * 4 + 0] +
                    m[1 * 4 + row] * b.m[c * 4 + 1] +
                    m[2 * 4 + row] * b.m[c * 4 + 2] +
                    m[3 * 4 + row] * b.m[c * 4 + 3];
            }
        }
        return r;
    }
    static Mat4 look_at(const Vec3& eye, const Vec3& target, const Vec3& up) noexcept {
        Vec3 f = normalize(target - eye);
        Vec3 s = normalize(cross(f, up));
        Vec3 u = cross(s, f);
        Mat4 r = identity();
        r.m[0] = s.x;  r.m[4] = s.y;  r.m[8]  = s.z;  r.m[12] = -dot(s, eye);
        r.m[1] = u.x;  r.m[5] = u.y;  r.m[9]  = u.z;  r.m[13] = -dot(u, eye);
        r.m[2] = -f.x; r.m[6] = -f.y; r.m[10] = -f.z; r.m[14] =  dot(f, eye);
        return r;
    }
    static Mat4 perspective(float fov_rad, float aspect, float zn, float zf) noexcept {
        float t = std::tan(fov_rad * 0.5f);
        if (t < 1e-5f) t = 1e-5f;
        Mat4 r{};
        std::memset(r.m, 0, sizeof(r.m));
        r.m[0]  = 1.0f / (aspect * t);
        r.m[5]  = 1.0f / t;
        r.m[10] = -(zf + zn) / (zf - zn);
        r.m[11] = -1.0f;
        r.m[14] = -(2.0f * zf * zn) / (zf - zn);
        return r;
    }
    static Mat4 ortho(float l, float r_, float b, float t, float zn, float zf) noexcept {
        Mat4 res = identity();
        res.m[0]  = 2.0f / (r_ - l);
        res.m[5]  = 2.0f / (t - b);
        res.m[10] = -2.0f / (zf - zn);
        res.m[12] = -(r_ + l) / (r_ - l);
        res.m[13] = -(t + b) / (t - b);
        res.m[14] = -(zf + zn) / (zf - zn);
        return res;
    }
};

inline void philox4x32_10(uint32_t c0, uint32_t c1, uint32_t c2, uint32_t c3,
                          uint32_t k0, uint32_t k1, uint32_t out[4]) noexcept {
    constexpr uint32_t M0 = 0xD2511F53u;
    constexpr uint32_t M1 = 0xCD9E8D57u;
    constexpr uint32_t W0 = 0x9E3779B9u;
    constexpr uint32_t W1 = 0xBB67AE85u;
    for (int r = 0; r < 10; ++r) {
        uint64_t p0 = uint64_t(M0) * uint64_t(c0);
        uint64_t p1 = uint64_t(M1) * uint64_t(c2);
        uint32_t nc0 = static_cast<uint32_t>(p1 >> 32) ^ c1 ^ k0;
        uint32_t nc1 = static_cast<uint32_t>(p1);
        uint32_t nc2 = static_cast<uint32_t>(p0 >> 32) ^ c3 ^ k1;
        uint32_t nc3 = static_cast<uint32_t>(p0);
        c0 = nc0; c1 = nc1; c2 = nc2; c3 = nc3;
        k0 += W0; k1 += W1;
    }
    out[0] = c0; out[1] = c1; out[2] = c2; out[3] = c3;
}

inline uint32_t pcg32_next(uint64_t& state, uint64_t inc = 1442695040888963407ULL) noexcept {
    uint64_t old = state;
    state = old * 6364136223846793005ULL + (inc | 1ULL);
    uint32_t xorshifted = static_cast<uint32_t>(((old >> 18u) ^ old) >> 27u);
    uint32_t rot = static_cast<uint32_t>(old >> 59u);
    return (xorshifted >> rot) | (xorshifted << ((0u - rot) & 31u));
}

inline uint64_t splitmix64(uint64_t x) noexcept {
    x += 0x9E3779B97F4A7C15ULL;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
    return x ^ (x >> 31);
}

inline uint64_t fnv1a_64(const void* data, size_t len, uint64_t h = 14695981039346656037ULL) noexcept {
    const uint8_t* p = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < len; ++i) {
        h ^= p[i];
        h *= 1099511628211ULL;
    }
    return h;
}

inline uint32_t morton3d_part1by2(uint32_t x) noexcept {
    x &= 0x000003FFu;
    x = (x ^ (x << 16)) & 0xFF0000FFu;
    x = (x ^ (x << 8))  & 0x0300F00Fu;
    x = (x ^ (x << 4))  & 0x030C30C3u;
    x = (x ^ (x << 2))  & 0x09249249u;
    return x;
}

inline uint32_t morton3d_encode(uint32_t x, uint32_t y, uint32_t z) noexcept {
    return (morton3d_part1by2(z) << 2) | (morton3d_part1by2(y) << 1) | morton3d_part1by2(x);
}

inline uint32_t hilbert3d_encode(uint32_t x, uint32_t y, uint32_t z) noexcept {
    uint32_t X[3] = { x & 0x3FFu, y & 0x3FFu, z & 0x3FFu };
    uint32_t M = 1u << 9;
    for (uint32_t Q = M; Q > 1u; Q >>= 1) {
        uint32_t P = Q - 1u;
        for (int i = 0; i < 3; ++i) {
            if (X[i] & Q) {
                X[0] ^= P;
            } else {
                uint32_t t = (X[0] ^ X[i]) & P;
                X[0] ^= t;
                X[i] ^= t;
            }
        }
    }
    for (int i = 1; i < 3; ++i) X[i] ^= X[i - 1];
    uint32_t t = 0;
    for (uint32_t Q = M; Q > 1u; Q >>= 1) {
        if (X[2] & Q) t ^= (Q - 1u);
    }
    for (int i = 0; i < 3; ++i) X[i] ^= t;
    uint32_t code = 0;
    for (int b = 9; b >= 0; --b) {
        code = (code << 3) | (((X[0] >> b) & 1u) << 2) | (((X[1] >> b) & 1u) << 1) | ((X[2] >> b) & 1u);
    }
    return code;
}

inline float srgb_to_linear_f(float c) noexcept {
    c = safe_finite_f(c, 0.0f);
    if (c <= 0.0f) return 0.0f;
    return (c <= 0.04045f) ? (c / 12.92f) : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

inline float linear_to_srgb_f(float c) noexcept {
    c = safe_finite_f(c, 0.0f);
    if (c <= 0.0f) return 0.0f;
    if (c >= 1.0f) return 1.0f;
    return (c <= 0.0031308f) ? (12.92f * c) : (1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f);
}

inline uint8_t float_to_u8(float v) noexcept {
    v = safe_clamp_f(v, 0.0f, 1.0f, 0.0f);
    return static_cast<uint8_t>(v * 255.0f + 0.5f);
}

inline Vec3 agx_tonemap_vec3(Vec3 lin, float punchy_sat = 0.0f, bool output_linear = false) noexcept {
    lin.x = std::clamp(safe_finite_f(lin.x, 0.0f), 0.0f, 65000.0f);
    lin.y = std::clamp(safe_finite_f(lin.y, 0.0f), 0.0f, 65000.0f);
    lin.z = std::clamp(safe_finite_f(lin.z, 0.0f), 0.0f, 65000.0f);
    // Exact non-transposed AgX matrices matching NativeSrc/PublicSDK/aul2_frontier_common.hlsli
    float vr = 0.842479062253094f  * lin.x + 0.0784335999999992f * lin.y + 0.0792237451477643f * lin.z;
    float vg = 0.0423282422610123f * lin.x + 0.878468636469772f  * lin.y + 0.0791661274605434f * lin.z;
    float vb = 0.0423756549057051f * lin.x + 0.0784336f          * lin.y + 0.879142973793104f  * lin.z;
    auto log_norm = [](float x) noexcept {
        constexpr float min_ev = -12.47393f;
        constexpr float max_ev =   4.026069f;
        float l = std::log2(std::max(x, 1e-10f));
        l = std::clamp(l, min_ev, max_ev);
        float t = (l - min_ev) / (max_ev - min_ev);
        float t2 = t * t;
        float t4 = t2 * t2;
        return 15.5f * t4 * t2 - 40.14f * t4 * t + 31.96f * t4 - 6.868f * t2 * t + 0.4298f * t2 + 0.1191f * t - 0.00232f;
    };
    vr = log_norm(vr); vg = log_norm(vg); vb = log_norm(vb);
    if (punchy_sat > 0.0f) {
        float luma = 0.2126f * std::max(vr, 0.0f) + 0.7152f * std::max(vg, 0.0f) + 0.0722f * std::max(vb, 0.0f);
        float ps = std::clamp(punchy_sat, 0.0f, 1.0f);
        auto punch = [&](float c) noexcept {
            float p = std::pow(std::max(c, 0.0f), 1.35f);
            p = std::max(luma + 1.35f * (p - luma), 0.0f);
            return c + (p - c) * ps;
        };
        vr = punch(vr); vg = punch(vg); vb = punch(vb);
    }
    float or_ = std::clamp( 1.19687900512017f   * vr - 0.0980208811401368f * vg - 0.0990297440797205f * vb, 0.0f, 1.0f);
    float og_ = std::clamp(-0.0528968517574562f * vr + 1.15190312990417f   * vg - 0.0989611768448433f * vb, 0.0f, 1.0f);
    float ob_ = std::clamp(-0.0529716355144438f * vr - 0.0980434501171241f * vg + 1.15107367264116f   * vb, 0.0f, 1.0f);
    if (output_linear) {
        or_ = std::pow(or_, 2.2f);
        og_ = std::pow(og_, 2.2f);
        ob_ = std::pow(ob_, 2.2f);
    }
    return {or_, og_, ob_};
}

struct EDTFieldResource : IManagedResource {
    int width = 0, height = 0;
    std::vector<float> sdf;
    size_t approx_bytes() const noexcept override { return sdf.size() * sizeof(float) + sizeof(*this); }
    void sample(float x, float y, float& out_d, float& out_nx, float& out_ny) const noexcept;
};

void simplex2s_2d_eval(float x, float y, uint32_t seed, float& v, float& dx, float& dy) noexcept;
void simplex2s_3d_eval(float x, float y, float z, uint32_t seed, float& v, float& dx, float& dy, float& dz) noexcept;
void simplex2s_4d_eval(float x, float y, float z, float w, uint32_t seed, float& v, float& dx, float& dy, float& dz, float& dw) noexcept;
void curl_noise_3d_eval(float x, float y, float z, uint32_t seed, float freq, float& vx, float& vy, float& vz) noexcept;

void eigen_sym_3x3(const double A[9], double evals[3], double evecs[9]) noexcept;
void svd_3x3(const double A[9], double U[9], double S[3], double V[9]) noexcept;
void svd_2x2_signed(float f00, float f01, float f10, float f11,
                    float U[4], float sig[2], float V[4]) noexcept;

std::vector<int> earcut_triangulate_2d(const std::vector<double>& outer_xy,
                                       const std::vector<std::vector<double>>& holes_xy);

void compute_bishop_rmf(const std::vector<Vec3>& pts, const Vec3& init_up,
                        std::vector<Vec3>& out_t, std::vector<Vec3>& out_n, std::vector<Vec3>& out_b);

void fft_radix2_inplace(float* re, float* im, int n, bool inverse);
void fft2d_arbitrary_inplace(float* re, float* im, int w, int h, bool inverse);
double shewchuk_orient2d(double ax, double ay, double bx, double by, double cx, double cy) noexcept;
double shewchuk_incircle(double ax, double ay, double bx, double by, double cx, double cy, double dx, double dy) noexcept;

// Group A: Runtime, Safety, Handles & Diagnostics
void mod_info(SCRIPT_MODULE_PARAM* p);
void mod_stats(SCRIPT_MODULE_PARAM* p);
void mod_set_force_sse2(SCRIPT_MODULE_PARAM* p);
void mod_set_ram_budget(SCRIPT_MODULE_PARAM* p);
void mod_purge_cache(SCRIPT_MODULE_PARAM* p);
void mod_destroy(SCRIPT_MODULE_PARAM* p);
void mod_is_valid(SCRIPT_MODULE_PARAM* p);
void mod_handle_count(SCRIPT_MODULE_PARAM* p);
void mod_wrap_handle(SCRIPT_MODULE_PARAM* p);

// Group B: PBR, Geometry & BVH
void mod_pbr_scene_create(SCRIPT_MODULE_PARAM* p);
void mod_pbr_set_camera(SCRIPT_MODULE_PARAM* p);
void mod_pbr_add_light(SCRIPT_MODULE_PARAM* p);
void mod_pbr_set_ibl_sh(SCRIPT_MODULE_PARAM* p);
void mod_pbr_bake_sh_from_env(SCRIPT_MODULE_PARAM* p);
void mod_pbr_add_primitive(SCRIPT_MODULE_PARAM* p);
void mod_pbr_add_mesh(SCRIPT_MODULE_PARAM* p);
void mod_pbr_load_obj(SCRIPT_MODULE_PARAM* p);
void mod_pbr_set_material(SCRIPT_MODULE_PARAM* p);
void mod_pbr_skin_dq(SCRIPT_MODULE_PARAM* p);
void mod_pbr_render(SCRIPT_MODULE_PARAM* p);
void mod_geom_earcut(SCRIPT_MODULE_PARAM* p);
void mod_geom_extrude_bevel(SCRIPT_MODULE_PARAM* p);
void mod_geom_subdivide_loop(SCRIPT_MODULE_PARAM* p);
void mod_geom_marching_squares(SCRIPT_MODULE_PARAM* p);
void mod_geom_poisson_disk(SCRIPT_MODULE_PARAM* p);
void mod_geom_fibonacci_sphere(SCRIPT_MODULE_PARAM* p);
void mod_bvh_build(SCRIPT_MODULE_PARAM* p);
void mod_bvh_raycast(SCRIPT_MODULE_PARAM* p);

// Group C: Particles, Fluid, XPBD
void mod_particle_create(SCRIPT_MODULE_PARAM* p);
void mod_particle_emit(SCRIPT_MODULE_PARAM* p);
void mod_particle_add_field(SCRIPT_MODULE_PARAM* p);
void mod_particle_clear_fields(SCRIPT_MODULE_PARAM* p);
void mod_particle_set_sdf_collider(SCRIPT_MODULE_PARAM* p);
void mod_particle_step_frame(SCRIPT_MODULE_PARAM* p);
void mod_particle_boids_step(SCRIPT_MODULE_PARAM* p);
void mod_particle_sph_step(SCRIPT_MODULE_PARAM* p);
void mod_particle_sort_depth(SCRIPT_MODULE_PARAM* p);
void mod_particle_build_ribbons(SCRIPT_MODULE_PARAM* p);
void mod_particle_get_stats(SCRIPT_MODULE_PARAM* p);
void mod_particle_state_hash(SCRIPT_MODULE_PARAM* p);
void mod_particle_render_rgba(SCRIPT_MODULE_PARAM* p);
void mod_fluid_create(SCRIPT_MODULE_PARAM* p);
void mod_fluid_inject(SCRIPT_MODULE_PARAM* p);
void mod_fluid_set_obstacle(SCRIPT_MODULE_PARAM* p);
void mod_fluid_step_frame(SCRIPT_MODULE_PARAM* p);
void mod_fluid_export_rgba(SCRIPT_MODULE_PARAM* p);
void mod_fluid_get_stats(SCRIPT_MODULE_PARAM* p);
void mod_xpbd_create(SCRIPT_MODULE_PARAM* p);
void mod_xpbd_add_rigid(SCRIPT_MODULE_PARAM* p);
void mod_xpbd_add_cloth(SCRIPT_MODULE_PARAM* p);
void mod_xpbd_add_softbody(SCRIPT_MODULE_PARAM* p);
void mod_xpbd_fracture_voronoi(SCRIPT_MODULE_PARAM* p);
void mod_xpbd_step_frame(SCRIPT_MODULE_PARAM* p);
void mod_xpbd_get_rigid(SCRIPT_MODULE_PARAM* p);
void mod_xpbd_get_rigid_poly(SCRIPT_MODULE_PARAM* p);
void mod_xpbd_get_cloth_verts(SCRIPT_MODULE_PARAM* p);
void mod_xpbd_state_hash(SCRIPT_MODULE_PARAM* p);

// Group D: Color, LUT, OptFlow, Deform, EDT, Dither
void mod_srgb_to_linear(SCRIPT_MODULE_PARAM* p);
void mod_linear_to_srgb(SCRIPT_MODULE_PARAM* p);
void mod_rgb_to_oklab(SCRIPT_MODULE_PARAM* p);
void mod_oklab_to_rgb(SCRIPT_MODULE_PARAM* p);
void mod_rgb_to_oklch(SCRIPT_MODULE_PARAM* p);
void mod_oklch_to_rgb(SCRIPT_MODULE_PARAM* p);
void mod_rgb_to_jzazbz(SCRIPT_MODULE_PARAM* p);
void mod_jzazbz_to_rgb(SCRIPT_MODULE_PARAM* p);
void mod_ciede2000(SCRIPT_MODULE_PARAM* p);
void mod_tonemap_agx(SCRIPT_MODULE_PARAM* p);
void mod_tonemap_pbr_neutral(SCRIPT_MODULE_PARAM* p);
void mod_tonemap_aces(SCRIPT_MODULE_PARAM* p);
void mod_tonemap_rgba_batch(SCRIPT_MODULE_PARAM* p);
void mod_lut3d_load_cube(SCRIPT_MODULE_PARAM* p);
void mod_lut3d_create_identity(SCRIPT_MODULE_PARAM* p);
void mod_lut3d_eval(SCRIPT_MODULE_PARAM* p);
void mod_lut3d_apply_rgba(SCRIPT_MODULE_PARAM* p);
void mod_lut3d_export_strip(SCRIPT_MODULE_PARAM* p);
void mod_lut3d_fill_strip(SCRIPT_MODULE_PARAM* p);
void mod_color_transfer_wasserstein(SCRIPT_MODULE_PARAM* p);
void mod_flow_dis_compute(SCRIPT_MODULE_PARAM* p);
void mod_flow_sample(SCRIPT_MODULE_PARAM* p);
void mod_flow_stats(SCRIPT_MODULE_PARAM* p);
void mod_flow_warp_rgba(SCRIPT_MODULE_PARAM* p);
void mod_mls_deform_points(SCRIPT_MODULE_PARAM* p);
void mod_mls_warp_rgba(SCRIPT_MODULE_PARAM* p);
void mod_arap_create(SCRIPT_MODULE_PARAM* p);
void mod_arap_solve(SCRIPT_MODULE_PARAM* p);
void mod_ewa_warp_rgba(SCRIPT_MODULE_PARAM* p);
void mod_lanczos3_resize_rgba(SCRIPT_MODULE_PARAM* p);
void mod_edt_exact(SCRIPT_MODULE_PARAM* p);
void mod_sdf_sample(SCRIPT_MODULE_PARAM* p);
void mod_dither_ostromoukhov(SCRIPT_MODULE_PARAM* p);

// Group E-I: Noise, Motion, Linear Algebra, MIR, Typo, Layout
void mod_simplex2s_2d(SCRIPT_MODULE_PARAM* p);
void mod_simplex2s_3d(SCRIPT_MODULE_PARAM* p);
void mod_simplex2s_4d(SCRIPT_MODULE_PARAM* p);
void mod_simplex2s_2d_batch(SCRIPT_MODULE_PARAM* p);
void mod_simplex2s_3d_batch(SCRIPT_MODULE_PARAM* p);
void mod_curl_noise_2d(SCRIPT_MODULE_PARAM* p);
void mod_curl_noise_3d(SCRIPT_MODULE_PARAM* p);
void mod_curl_noise_3d_batch(SCRIPT_MODULE_PARAM* p);
void mod_perlin_worley(SCRIPT_MODULE_PARAM* p);
void mod_worley_smin(SCRIPT_MODULE_PARAM* p);
void mod_gabor_noise(SCRIPT_MODULE_PARAM* p);
void mod_phasor_noise(SCRIPT_MODULE_PARAM* p);
void mod_turb_swiss(SCRIPT_MODULE_PARAM* p);
void mod_turb_jordan(SCRIPT_MODULE_PARAM* p);
void mod_vortex_biot_savart(SCRIPT_MODULE_PARAM* p);
void mod_prng_philox(SCRIPT_MODULE_PARAM* p);
void mod_prng_pcg32(SCRIPT_MODULE_PARAM* p);
void mod_ign(SCRIPT_MODULE_PARAM* p);
void mod_r2_seq(SCRIPT_MODULE_PARAM* p);
void mod_cubic_bezier(SCRIPT_MODULE_PARAM* p);
void mod_spline_create(SCRIPT_MODULE_PARAM* p);
void mod_spline_eval_arclen(SCRIPT_MODULE_PARAM* p);
void mod_rmf_bishop_frames(SCRIPT_MODULE_PARAM* p);
void mod_dynamics2_create(SCRIPT_MODULE_PARAM* p);
void mod_dynamics2_step(SCRIPT_MODULE_PARAM* p);
void mod_one_euro_create(SCRIPT_MODULE_PARAM* p);
void mod_one_euro_step(SCRIPT_MODULE_PARAM* p);
void mod_fabrik_solve(SCRIPT_MODULE_PARAM* p);
void mod_ot_sinkhorn(SCRIPT_MODULE_PARAM* p);
void mod_morph_hilbert_match(SCRIPT_MODULE_PARAM* p);
void mod_morton3d_encode(SCRIPT_MODULE_PARAM* p);
void mod_hilbert3d_encode(SCRIPT_MODULE_PARAM* p);
void mod_quat_slerp(SCRIPT_MODULE_PARAM* p);
void mod_quat_squad(SCRIPT_MODULE_PARAM* p);
void mod_dual_quat_sclerp(SCRIPT_MODULE_PARAM* p);
void mod_dual_num_eval(SCRIPT_MODULE_PARAM* p);
void mod_svd3x3(SCRIPT_MODULE_PARAM* p);
void mod_eigen_sym3x3(SCRIPT_MODULE_PARAM* p);
void mod_homography_dlt(SCRIPT_MODULE_PARAM* p);
void mod_kabsch_align(SCRIPT_MODULE_PARAM* p);
void mod_kalman_create(SCRIPT_MODULE_PARAM* p);
void mod_kalman_update(SCRIPT_MODULE_PARAM* p);
void mod_savgol_filter(SCRIPT_MODULE_PARAM* p);
void mod_audio_fft(SCRIPT_MODULE_PARAM* p);
void mod_audio_mir_create(SCRIPT_MODULE_PARAM* p);
void mod_audio_cqt(SCRIPT_MODULE_PARAM* p);
void mod_audio_analyze(SCRIPT_MODULE_PARAM* p);
void mod_font_outline(SCRIPT_MODULE_PARAM* p);
void mod_font_msdf_generate(SCRIPT_MODULE_PARAM* p);
void mod_layout_circle_pack(SCRIPT_MODULE_PARAM* p);
void mod_layout_lloyd_voronoi(SCRIPT_MODULE_PARAM* p);
void mod_layout_graph_fr(SCRIPT_MODULE_PARAM* p);
void mod_proximity_links(SCRIPT_MODULE_PARAM* p);

// Group J: Consolidated Best-of-Breed (consolidated_best.cpp)
void mod_glyph_extract(SCRIPT_MODULE_PARAM* p);
void mod_earcut_triangulate(SCRIPT_MODULE_PARAM* p);
void mod_phys2d_create(SCRIPT_MODULE_PARAM* p);
void mod_phys2d_add_body(SCRIPT_MODULE_PARAM* p);
void mod_phys2d_add_plane(SCRIPT_MODULE_PARAM* p);
void mod_phys2d_step(SCRIPT_MODULE_PARAM* p);
void mod_phys2d_get_bodies(SCRIPT_MODULE_PARAM* p);
void mod_phys2d_destroy(SCRIPT_MODULE_PARAM* p);
void mod_pixel_sort(SCRIPT_MODULE_PARAM* p);
void mod_resize_into(SCRIPT_MODULE_PARAM* p);
void mod_morph_2d(SCRIPT_MODULE_PARAM* p);
void mod_puppet_deform(SCRIPT_MODULE_PARAM* p);
void mod_extrude_3d(SCRIPT_MODULE_PARAM* p);
void mod_vmd_load(SCRIPT_MODULE_PARAM* p);
void mod_vmd_get_camera(SCRIPT_MODULE_PARAM* p);
void mod_vmd_free(SCRIPT_MODULE_PARAM* p);
void mod_dir_list(SCRIPT_MODULE_PARAM* p);
void mod_save_png(SCRIPT_MODULE_PARAM* p);
void mod_load_image_wic(SCRIPT_MODULE_PARAM* p);
void mod_prime_sieve(SCRIPT_MODULE_PARAM* p);
void mod_clipboard_get(SCRIPT_MODULE_PARAM* p);
void mod_clipboard_set(SCRIPT_MODULE_PARAM* p);
void mod_ccl_label(SCRIPT_MODULE_PARAM* p);
void mod_palette_quantize(SCRIPT_MODULE_PARAM* p);
void mod_classic_filter(SCRIPT_MODULE_PARAM* p);
void mod_kmeans_oklab(SCRIPT_MODULE_PARAM* p);

// Group K: Frontier 2D MLS-MPM Continuum Physics (frontier_mpm.cpp)
void mod_mpm_create(SCRIPT_MODULE_PARAM* p);
void mod_mpm_clear(SCRIPT_MODULE_PARAM* p);
void mod_mpm_add_rect(SCRIPT_MODULE_PARAM* p);
void mod_mpm_add_image(SCRIPT_MODULE_PARAM* p);
void mod_mpm_step(SCRIPT_MODULE_PARAM* p);
void mod_mpm_render(SCRIPT_MODULE_PARAM* p);
void mod_mpm_info(SCRIPT_MODULE_PARAM* p);
void mod_svd2x2(SCRIPT_MODULE_PARAM* p);

// Group L: Frontier Geometry, Topology & PDEs (frontier_geom_topo.cpp)
void mod_pga_sclerp(SCRIPT_MODULE_PARAM* p);
void mod_pga_batch_transform(SCRIPT_MODULE_PARAM* p);
void mod_orient2d(SCRIPT_MODULE_PARAM* p);
void mod_incircle(SCRIPT_MODULE_PARAM* p);
void mod_winding_2d(SCRIPT_MODULE_PARAM* p);
void mod_winding_3d(SCRIPT_MODULE_PARAM* p);
void mod_persistence_filter_2d(SCRIPT_MODULE_PARAM* p);
void mod_geodesic_heat_2d(SCRIPT_MODULE_PARAM* p);
void mod_helmholtz_decompose_2d(SCRIPT_MODULE_PARAM* p);
void mod_poisson_blend_2d(SCRIPT_MODULE_PARAM* p);

// Group M: Frontier 2D Vector, Polygons & Curves (frontier_2d_vector.cpp)
void mod_poly2d_boolean(SCRIPT_MODULE_PARAM* p);
void mod_poly2d_offset(SCRIPT_MODULE_PARAM* p);
void mod_poly2d_simplify_rdp(SCRIPT_MODULE_PARAM* p);
void mod_poly2d_convex_hull(SCRIPT_MODULE_PARAM* p);
void mod_poly2d_clipped_voronoi(SCRIPT_MODULE_PARAM* p);
void mod_poly2d_straight_skeleton_inset(SCRIPT_MODULE_PARAM* p);
void mod_svg_path_parse(SCRIPT_MODULE_PARAM* p);
void mod_stroke_expand_2d(SCRIPT_MODULE_PARAM* p);
void mod_shape_morph_match_2d(SCRIPT_MODULE_PARAM* p);
void mod_cdt_triangulate_2d(SCRIPT_MODULE_PARAM* p);

// Group N: Frontier 2D Image Processing & Computer Vision (frontier_2d_vision.cpp)
void mod_fft2d_forward(SCRIPT_MODULE_PARAM* p);
void mod_fft2d_inverse(SCRIPT_MODULE_PARAM* p);
void mod_phase_corr_2d(SCRIPT_MODULE_PARAM* p);
void mod_guided_filter_2d(SCRIPT_MODULE_PARAM* p);
void mod_canny_edges_2d(SCRIPT_MODULE_PARAM* p);
void mod_detect_features_2d(SCRIPT_MODULE_PARAM* p);
void mod_ransac_homography_2d(SCRIPT_MODULE_PARAM* p);
void mod_inpaint_2d(SCRIPT_MODULE_PARAM* p);
void mod_skeleton_2d(SCRIPT_MODULE_PARAM* p);
void mod_seam_carve_2d(SCRIPT_MODULE_PARAM* p);

// Group O: Frontier 2D Physics, IK, Pathfinding & Generative (frontier_2d_phys_gen.cpp)
void mod_phys2d_add_joint(SCRIPT_MODULE_PARAM* p);
void mod_phys2d_raycast(SCRIPT_MODULE_PARAM* p);
void mod_ik2d_two_bone(SCRIPT_MODULE_PARAM* p);
void mod_ik2d_fabrik_limited(SCRIPT_MODULE_PARAM* p);
void mod_path2d_astar(SCRIPT_MODULE_PARAM* p);
void mod_crowd2d_orca_step(SCRIPT_MODULE_PARAM* p);
void mod_blue_noise_2d(SCRIPT_MODULE_PARAM* p);
void mod_wfc_2d(SCRIPT_MODULE_PARAM* p);

void shutdown_typo_subsystem() noexcept;

}
