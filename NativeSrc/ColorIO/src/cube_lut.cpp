#include "cube_lut.hpp"

namespace scio {

namespace {

constexpr uint64_t kMaxCubeFileBytes = 64ULL * 1024ULL * 1024ULL;
constexpr uint32_t kMinLut3DSize     = 2u;
constexpr uint32_t kMaxLut3DSize     = 65u;
constexpr uint32_t kMaxLut1DSize     = 65536u;

inline bool is_ws(char c) noexcept {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

inline bool starts_with_ci(const char* s, size_t len, const char* kw) noexcept {
    size_t kw_len = std::strlen(kw);
    if (len < kw_len) return false;
    for (size_t i = 0; i < kw_len; ++i) {
        char a = s[i];
        char b = kw[i];
        if (a >= 'a' && a <= 'z') a = static_cast<char>(a - 'a' + 'A');
        if (b >= 'a' && b <= 'z') b = static_cast<char>(b - 'a' + 'A');
        if (a != b) return false;
    }
    return (len == kw_len) || is_ws(s[kw_len]);
}

inline float sample_1d_table(const std::vector<float>& lut1d, uint32_t n1d, int ch, float u) noexcept {
    if (n1d < 2u || lut1d.size() < static_cast<size_t>(n1d) * 3u) return u;
    float t  = std::clamp(u, 0.0f, 1.0f) * static_cast<float>(n1d - 1u);
    uint32_t i0 = static_cast<uint32_t>(std::floor(t));
    if (i0 >= n1d - 1u) {
        return lut1d[static_cast<size_t>(n1d - 1u) * 3u + static_cast<size_t>(ch)];
    }
    float f = t - static_cast<float>(i0);
    float v0 = lut1d[static_cast<size_t>(i0) * 3u + static_cast<size_t>(ch)];
    float v1 = lut1d[static_cast<size_t>(i0 + 1u) * 3u + static_cast<size_t>(ch)];
    return v0 + (v1 - v0) * f;
}

inline void sample_3d_tetrahedral_cpu(
    const std::vector<float>& lut3d,
    uint32_t n,
    float r, float g, float b,
    float out_rgb[3]) noexcept
{
    const float scale = static_cast<float>(n - 1u);
    const float fx_all = std::clamp(r, 0.0f, 1.0f) * scale;
    const float fy_all = std::clamp(g, 0.0f, 1.0f) * scale;
    const float fz_all = std::clamp(b, 0.0f, 1.0f) * scale;

    uint32_t x0 = (std::min)(static_cast<uint32_t>(std::floor(fx_all)), n - 2u);
    uint32_t y0 = (std::min)(static_cast<uint32_t>(std::floor(fy_all)), n - 2u);
    uint32_t z0 = (std::min)(static_cast<uint32_t>(std::floor(fz_all)), n - 2u);
    uint32_t x1 = x0 + 1u;
    uint32_t y1 = y0 + 1u;
    uint32_t z1 = z0 + 1u;

    const float fx = fx_all - static_cast<float>(x0);
    const float fy = fy_all - static_cast<float>(y0);
    const float fz = fz_all - static_cast<float>(z0);

    auto at = [&](uint32_t x, uint32_t y, uint32_t z, int c) noexcept -> float {
        const size_t idx = (static_cast<size_t>(z) * n * n + static_cast<size_t>(y) * n + static_cast<size_t>(x)) * 3u;
        return lut3d[idx + static_cast<size_t>(c)];
    };

    for (int c = 0; c < 3; ++c) {
        const float c000 = at(x0, y0, z0, c);
        const float c111 = at(x1, y1, z1, c);
        if (fx >= fy) {
            if (fy >= fz) {
                const float c100 = at(x1, y0, z0, c);
                const float c110 = at(x1, y1, z0, c);
                out_rgb[c] = (1.0f - fx) * c000 + (fx - fy) * c100 + (fy - fz) * c110 + fz * c111;
            } else if (fx >= fz) {
                const float c100 = at(x1, y0, z0, c);
                const float c101 = at(x1, y0, z1, c);
                out_rgb[c] = (1.0f - fx) * c000 + (fx - fz) * c100 + (fz - fy) * c101 + fy * c111;
            } else {
                const float c001 = at(x0, y0, z1, c);
                const float c101 = at(x1, y0, z1, c);
                out_rgb[c] = (1.0f - fz) * c000 + (fz - fx) * c001 + (fx - fy) * c101 + fy * c111;
            }
        } else {
            if (fz > fy) {
                const float c001 = at(x0, y0, z1, c);
                const float c011 = at(x0, y1, z1, c);
                out_rgb[c] = (1.0f - fz) * c000 + (fz - fy) * c001 + (fy - fx) * c011 + fx * c111;
            } else if (fz > fx) {
                const float c010 = at(x0, y1, z0, c);
                const float c011 = at(x0, y1, z1, c);
                out_rgb[c] = (1.0f - fy) * c000 + (fy - fz) * c010 + (fz - fx) * c011 + fx * c111;
            } else {
                const float c010 = at(x0, y1, z0, c);
                const float c110 = at(x1, y1, z0, c);
                out_rgb[c] = (1.0f - fy) * c000 + (fy - fx) * c010 + (fx - fz) * c110 + fz * c111;
            }
        }
    }
}

bool parse_3_floats(const char* p, const char* end, float out[3]) noexcept {
    std::string line(p, static_cast<size_t>(end - p));
    char* cur = line.data();
    for (int i = 0; i < 3; ++i) {
        char* next = nullptr;
        float v = std::strtof(cur, &next);
        if (next == cur || !std::isfinite(v)) return false;
        out[i] = v;
        cur = next;
    }
    return true;
}

bool parse_2_floats(const char* p, const char* end, float out[2]) noexcept {
    std::string line(p, static_cast<size_t>(end - p));
    char* cur = line.data();
    for (int i = 0; i < 2; ++i) {
        char* next = nullptr;
        float v = std::strtof(cur, &next);
        if (next == cur || !std::isfinite(v)) return false;
        out[i] = v;
        cur = next;
    }
    return true;
}

} // namespace

bool parse_cube_lut_memory(const uint8_t* data, size_t size, CubeLutData& out, uint32_t target_grid_size) {
    out = CubeLutData{};
    if (!data || size == 0 || size > kMaxCubeFileBytes) return false;
    const uint32_t eff_target_grid = (target_grid_size >= kMinLut3DSize && target_grid_size <= kMaxLut3DSize)
        ? target_grid_size
        : static_cast<uint32_t>(std::clamp(get_lut_grid_size(), static_cast<int>(kMinLut3DSize), static_cast<int>(kMaxLut3DSize)));

    const char* p   = reinterpret_cast<const char*>(data);
    const char* end = p + size;
    if (size >= 3 && data[0] == 0xEF && data[1] == 0xBB && data[2] == 0xBF) {
        p += 3;
    }

    uint32_t size_1d = 0;
    uint32_t size_3d = 0;
    float dom_min[3] = { 0.0f, 0.0f, 0.0f };
    float dom_max[3] = { 1.0f, 1.0f, 1.0f };
    float shaper_min = 0.0f;
    float shaper_max = 1.0f;
    bool  has_shaper_range = false;

    std::vector<float> raw_triplets;
    raw_triplets.reserve(33u * 33u * 33u * 3u);

    while (p < end) {
        const char* nl = p;
        while (nl < end && *nl != '\n') ++nl;
        const char* lstart = p;
        const char* lend   = nl;
        p = (nl < end) ? (nl + 1) : end;

        // Strip '#' inline comments
        for (const char* c = lstart; c < lend; ++c) {
            if (*c == '#') {
                lend = c;
                break;
            }
        }
        while (lstart < lend && is_ws(*lstart)) ++lstart;
        while (lend > lstart && is_ws(*(lend - 1))) --lend;
        const size_t len = static_cast<size_t>(lend - lstart);
        if (len == 0) continue;

        if (starts_with_ci(lstart, len, "TITLE")) {
            const char* q = lstart + 5;
            while (q < lend && is_ws(*q)) ++q;
            if (q < lend && *q == '"') ++q;
            const char* qend = lend;
            if (qend > q && *(qend - 1) == '"') --qend;
            out.title.assign(q, static_cast<size_t>(qend - q));
            continue;
        }
        if (starts_with_ci(lstart, len, "LUT_3D_SIZE")) {
            std::string arg(lstart + 11, static_cast<size_t>(lend - (lstart + 11)));
            long n = std::strtol(arg.c_str(), nullptr, 10);
            if (n < static_cast<long>(kMinLut3DSize) || n > static_cast<long>(kMaxLut3DSize)) return false;
            size_3d = static_cast<uint32_t>(n);
            continue;
        }
        if (starts_with_ci(lstart, len, "LUT_1D_SIZE")) {
            std::string arg(lstart + 11, static_cast<size_t>(lend - (lstart + 11)));
            long n = std::strtol(arg.c_str(), nullptr, 10);
            if (n < 2 || n > static_cast<long>(kMaxLut1DSize)) return false;
            size_1d = static_cast<uint32_t>(n);
            continue;
        }
        if (starts_with_ci(lstart, len, "DOMAIN_MIN")) {
            float v[3]{};
            if (!parse_3_floats(lstart + 10, lend, v)) return false;
            dom_min[0] = v[0]; dom_min[1] = v[1]; dom_min[2] = v[2];
            continue;
        }
        if (starts_with_ci(lstart, len, "DOMAIN_MAX")) {
            float v[3]{};
            if (!parse_3_floats(lstart + 10, lend, v)) return false;
            dom_max[0] = v[0]; dom_max[1] = v[1]; dom_max[2] = v[2];
            continue;
        }
        if (starts_with_ci(lstart, len, "LUT_1D_INPUT_RANGE")) {
            float v[2]{};
            if (parse_2_floats(lstart + 18, lend, v) && v[1] > v[0]) {
                shaper_min = v[0];
                shaper_max = v[1];
                has_shaper_range = true;
            }
            continue;
        }
        if (starts_with_ci(lstart, len, "LUT_3D_INPUT_RANGE")) {
            float v[2]{};
            if (parse_2_floats(lstart + 18, lend, v) && v[1] > v[0]) {
                dom_min[0] = dom_min[1] = dom_min[2] = v[0];
                dom_max[0] = dom_max[1] = dom_max[2] = v[1];
            }
            continue;
        }

        // Parse RGB float triplet line (skip unknown metadata directives cleanly)
        char c0 = *lstart;
        if ((c0 >= '0' && c0 <= '9') || c0 == '-' || c0 == '+' || c0 == '.') {
            float rgb[3]{};
            if (!parse_3_floats(lstart, lend, rgb)) return false;
            raw_triplets.push_back(rgb[0]);
            raw_triplets.push_back(rgb[1]);
            raw_triplets.push_back(rgb[2]);
        }
    }

    for (int i = 0; i < 3; ++i) {
        if (!(dom_max[i] > dom_min[i])) {
            dom_min[i] = 0.0f;
            dom_max[i] = 1.0f;
        }
    }

    const size_t total_entries = raw_triplets.size() / 3u;
    if (total_entries == 0) return false;

    std::vector<float> lut1d;
    std::vector<float> lut3d;

    if (size_3d >= kMinLut3DSize && size_1d >= 2u) {
        const size_t need_3d = static_cast<size_t>(size_3d) * size_3d * size_3d;
        if (total_entries != static_cast<size_t>(size_1d) + need_3d) return false;
        lut1d.assign(raw_triplets.begin(), raw_triplets.begin() + static_cast<ptrdiff_t>(size_1d) * 3);
        lut3d.assign(raw_triplets.begin() + static_cast<ptrdiff_t>(size_1d) * 3, raw_triplets.end());
        out.has_shaper_1d = true;
    } else if (size_3d >= kMinLut3DSize) {
        const size_t need_3d = static_cast<size_t>(size_3d) * size_3d * size_3d;
        if (total_entries != need_3d) return false;
        lut3d = std::move(raw_triplets);
    } else if (size_1d >= 2u) {
        if (total_entries != static_cast<size_t>(size_1d)) return false;
        lut1d = std::move(raw_triplets);
        // Bake standalone 1D .cube into configured 3D LUT grid (17/33/65) for unified GPU tetrahedral path
        size_3d = eff_target_grid;
        lut3d.resize(static_cast<size_t>(size_3d) * size_3d * size_3d * 3u);
        const float inv = 1.0f / static_cast<float>(size_3d - 1u);
        for (uint32_t b = 0; b < size_3d; ++b) {
            const float fb = sample_1d_table(lut1d, size_1d, 2, static_cast<float>(b) * inv);
            for (uint32_t g = 0; g < size_3d; ++g) {
                const float fg = sample_1d_table(lut1d, size_1d, 1, static_cast<float>(g) * inv);
                for (uint32_t r = 0; r < size_3d; ++r) {
                    const float fr = sample_1d_table(lut1d, size_1d, 0, static_cast<float>(r) * inv);
                    const size_t idx = (static_cast<size_t>(b) * size_3d * size_3d +
                                        static_cast<size_t>(g) * size_3d +
                                        static_cast<size_t>(r)) * 3u;
                    lut3d[idx + 0] = fr;
                    lut3d[idx + 1] = fg;
                    lut3d[idx + 2] = fb;
                }
            }
        }
        lut1d.clear();
        out.has_shaper_1d = true;
    } else {
        return false;
    }

    // If a combined 1D shaper + 3D LUT was provided, fold 1D shaper into the 3D LUT
    if (!lut1d.empty() && size_1d >= 2u) {
        std::vector<float> composed(lut3d.size());
        const float inv = 1.0f / static_cast<float>(size_3d - 1u);
        for (uint32_t b = 0; b < size_3d; ++b) {
            const float ub = sample_1d_table(lut1d, size_1d, 2, static_cast<float>(b) * inv);
            for (uint32_t g = 0; g < size_3d; ++g) {
                const float ug = sample_1d_table(lut1d, size_1d, 1, static_cast<float>(g) * inv);
                for (uint32_t r = 0; r < size_3d; ++r) {
                    const float ur = sample_1d_table(lut1d, size_1d, 0, static_cast<float>(r) * inv);
                    float res[3]{};
                    sample_3d_tetrahedral_cpu(lut3d, size_3d, ur, ug, ub, res);
                    const size_t idx = (static_cast<size_t>(b) * size_3d * size_3d +
                                        static_cast<size_t>(g) * size_3d +
                                        static_cast<size_t>(r)) * 3u;
                    composed[idx + 0] = res[0];
                    composed[idx + 1] = res[1];
                    composed[idx + 2] = res[2];
                }
            }
        }
        lut3d = std::move(composed);
        if (has_shaper_range) {
            dom_min[0] = dom_min[1] = dom_min[2] = shaper_min;
            dom_max[0] = dom_max[1] = dom_max[2] = shaper_max;
        }
    }

    // Honor configured LUT grid precision ceiling (e.g., 17pt / 33pt / 65pt) via tetrahedral resampling
    if (size_3d > eff_target_grid && eff_target_grid >= kMinLut3DSize) {
        const uint32_t dst_n = eff_target_grid;
        std::vector<float> resampled(static_cast<size_t>(dst_n) * dst_n * dst_n * 3u);
        const float inv = 1.0f / static_cast<float>(dst_n - 1u);
        for (uint32_t b = 0; b < dst_n; ++b) {
            const float ub = static_cast<float>(b) * inv;
            for (uint32_t g = 0; g < dst_n; ++g) {
                const float ug = static_cast<float>(g) * inv;
                for (uint32_t r = 0; r < dst_n; ++r) {
                    const float ur = static_cast<float>(r) * inv;
                    float rgb[3]{};
                    sample_3d_tetrahedral_cpu(lut3d, size_3d, ur, ug, ub, rgb);
                    const size_t idx = (static_cast<size_t>(b) * dst_n * dst_n +
                                        static_cast<size_t>(g) * dst_n +
                                        static_cast<size_t>(r)) * 3u;
                    resampled[idx + 0] = rgb[0];
                    resampled[idx + 1] = rgb[1];
                    resampled[idx + 2] = rgb[2];
                }
            }
        }
        lut3d   = std::move(resampled);
        size_3d = dst_n;
    }

    const size_t voxel_count = static_cast<size_t>(size_3d) * size_3d * size_3d;
    out.size_3d = size_3d;
    for (int i = 0; i < 3; ++i) {
        out.domain_min[i] = dom_min[i];
        out.domain_max[i] = dom_max[i];
    }
    out.rgba16f.resize(voxel_count * 4u);
    const uint16_t h_one = float_to_half_safe(1.0f);
    for (size_t i = 0; i < voxel_count; ++i) {
        out.rgba16f[i * 4u + 0u] = float_to_half_safe(lut3d[i * 3u + 0u]);
        out.rgba16f[i * 4u + 1u] = float_to_half_safe(lut3d[i * 3u + 1u]);
        out.rgba16f[i * 4u + 2u] = float_to_half_safe(lut3d[i * 3u + 2u]);
        out.rgba16f[i * 4u + 3u] = h_one;
    }
    out.valid = true;
    return true;
}

bool load_cube_lut_file(LPCWSTR path, CubeLutData& out, uint32_t target_grid_size) {
    out = CubeLutData{};
    if (!path || path[0] == L'\0') return false;
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;

    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart <= 0 || static_cast<uint64_t>(sz.QuadPart) > kMaxCubeFileBytes) {
        CloseHandle(h);
        return false;
    }

    const size_t total = static_cast<size_t>(sz.QuadPart);
    std::vector<uint8_t> buf(total);
    size_t pos = 0;
    while (pos < total) {
        const DWORD chunk = static_cast<DWORD>((std::min)(total - pos, static_cast<size_t>(0x40000000u)));
        DWORD got = 0;
        if (!ReadFile(h, buf.data() + pos, chunk, &got, nullptr) || got == 0) {
            CloseHandle(h);
            return false;
        }
        pos += got;
    }
    CloseHandle(h);
    return parse_cube_lut_memory(buf.data(), buf.size(), out, target_grid_size);
}

} // namespace scio
