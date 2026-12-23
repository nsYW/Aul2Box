#include "hdr_codecs.hpp"

namespace scio {

namespace {

constexpr uint64_t kMaxHdrFileBytes = 512ULL * 1024ULL * 1024ULL; // 512 MB safety ceiling
constexpr uint32_t kExrMagic        = 0x01312F76u;

bool read_entire_file_w(LPCWSTR path, std::vector<uint8_t>& out) {
    if (!path || path[0] == L'\0') return false;
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;

    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart <= 0 || static_cast<uint64_t>(sz.QuadPart) > kMaxHdrFileBytes) {
        CloseHandle(h);
        return false;
    }

    const size_t total = static_cast<size_t>(sz.QuadPart);
    out.resize(total);
    size_t pos = 0;
    while (pos < total) {
        const DWORD chunk = static_cast<DWORD>((std::min)(total - pos, static_cast<size_t>(0x40000000u)));
        DWORD got = 0;
        if (!ReadFile(h, out.data() + pos, chunk, &got, nullptr) || got == 0) {
            CloseHandle(h);
            out.clear();
            return false;
        }
        pos += got;
    }
    CloseHandle(h);
    return true;
}

bool write_entire_file_w(LPCWSTR path, const uint8_t* data, size_t size) {
    if (!path || path[0] == L'\0' || (!data && size > 0)) return false;
    HANDLE h = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;

    size_t pos = 0;
    while (pos < size) {
        const DWORD chunk = static_cast<DWORD>((std::min)(size - pos, static_cast<size_t>(0x40000000u)));
        DWORD written = 0;
        if (!WriteFile(h, data + pos, chunk, &written, nullptr) || written != chunk) {
            CloseHandle(h);
            return false;
        }
        pos += written;
    }
    CloseHandle(h);
    return true;
}

template <typename T>
bool read_le(const std::vector<uint8_t>& buf, size_t& off, T& val) noexcept {
    if (off > buf.size() || buf.size() - off < sizeof(T)) return false;
    std::memcpy(&val, buf.data() + off, sizeof(T));
    off += sizeof(T);
    return true;
}

bool read_cstr(const std::vector<uint8_t>& buf, size_t& off, std::string& out, size_t max_len = 512) {
    out.clear();
    const size_t start = off;
    while (off < buf.size() && (off - start) < max_len) {
        uint8_t c = buf[off++];
        if (c == 0) return true;
        out.push_back(static_cast<char>(c));
    }
    return false;
}

template <typename T>
void append_le(std::vector<uint8_t>& dst, const T& v) {
    const size_t cur = dst.size();
    dst.resize(cur + sizeof(T));
    std::memcpy(dst.data() + cur, &v, sizeof(T));
}

void append_cstr(std::vector<uint8_t>& dst, const char* s) {
    const size_t n = std::strlen(s) + 1;
    dst.insert(dst.end(), reinterpret_cast<const uint8_t*>(s), reinterpret_cast<const uint8_t*>(s) + n);
}

void append_exr_attr(std::vector<uint8_t>& dst, const char* name, const char* type, const void* payload, uint32_t sz) {
    append_cstr(dst, name);
    append_cstr(dst, type);
    append_le<int32_t>(dst, static_cast<int32_t>(sz));
    const auto* p = static_cast<const uint8_t*>(payload);
    dst.insert(dst.end(), p, p + sz);
}

uint32_t bswap32(uint32_t v) noexcept {
    return ((v & 0x000000FFu) << 24) |
           ((v & 0x0000FF00u) << 8)  |
           ((v & 0x00FF0000u) >> 8)  |
           ((v & 0xFF000000u) >> 24);
}

size_t exr_rle_compress(const uint8_t* raw, size_t n, std::vector<uint8_t>& out) {
    out.clear();
    if (n == 0) return 0;

    std::vector<uint8_t> tmp(n);
    const size_t half = (n + 1) / 2;
    size_t i1 = 0;
    size_t i2 = half;
    for (size_t i = 0; i < n; ++i) {
        if ((i & 1u) == 0u) tmp[i1++] = raw[i];
        else                tmp[i2++] = raw[i];
    }

    for (size_t i = n - 1; i >= 1; --i) {
        int d = static_cast<int>(tmp[i]) - static_cast<int>(tmp[i - 1]) + (128 + 256);
        tmp[i] = static_cast<uint8_t>(d & 0xFF);
    }

    out.reserve(n + (n / 127) + 8);
    size_t pos = 0;
    while (pos < n) {
        size_t run = 1;
        while (pos + run < n && run < 128 && tmp[pos + run] == tmp[pos]) {
            ++run;
        }
        if (run >= 3) {
            out.push_back(static_cast<uint8_t>(static_cast<int8_t>(run - 1)));
            out.push_back(tmp[pos]);
            pos += run;
        } else {
            size_t lit_start = pos;
            size_t lit_len = 0;
            while (pos < n && lit_len < 127) {
                if (pos + 2 < n && tmp[pos] == tmp[pos + 1] && tmp[pos] == tmp[pos + 2]) {
                    break;
                }
                ++pos;
                ++lit_len;
            }
            if (lit_len == 0) {
                lit_len = 1;
                ++pos;
            }
            out.push_back(static_cast<uint8_t>(static_cast<int8_t>(-static_cast<int>(lit_len))));
            out.insert(out.end(), tmp.data() + lit_start, tmp.data() + lit_start + lit_len);
        }
    }
    return out.size();
}

bool exr_rle_decompress(const uint8_t* in, size_t in_len, uint8_t* out, size_t out_len) {
    if (out_len == 0) return true;
    std::vector<uint8_t> tmp(out_len);

    size_t src = 0;
    size_t dst = 0;
    while (src < in_len && dst < out_len) {
        int8_t hdr = static_cast<int8_t>(in[src++]);
        if (hdr < 0) {
            const size_t count = static_cast<size_t>(-static_cast<int>(hdr));
            if (src + count > in_len || dst + count > out_len) return false;
            std::memcpy(tmp.data() + dst, in + src, count);
            src += count;
            dst += count;
        } else {
            const size_t count = static_cast<size_t>(hdr) + 1u;
            if (src >= in_len || dst + count > out_len) return false;
            const uint8_t v = in[src++];
            std::memset(tmp.data() + dst, v, count);
            dst += count;
        }
    }
    if (dst != out_len) return false;

    for (size_t i = 1; i < out_len; ++i) {
        int d = static_cast<int>(tmp[i - 1]) + static_cast<int>(tmp[i]) - 128;
        tmp[i] = static_cast<uint8_t>(d & 0xFF);
    }

    const size_t half = (out_len + 1) / 2;
    size_t i1 = 0;
    size_t i2 = half;
    for (size_t i = 0; i < out_len; ++i) {
        if ((i & 1u) == 0u) out[i] = tmp[i1++];
        else                out[i] = tmp[i2++];
    }
    return true;
}

void float_to_rgbe(float r, float g, float b, uint8_t rgbe[4]) noexcept {
    r = (std::isfinite(r) && r > 0.0f) ? r : 0.0f;
    g = (std::isfinite(g) && g > 0.0f) ? g : 0.0f;
    b = (std::isfinite(b) && b > 0.0f) ? b : 0.0f;
    const float v = (std::max)(r, (std::max)(g, b));
    if (v < 1e-32f) {
        rgbe[0] = rgbe[1] = rgbe[2] = rgbe[3] = 0u;
        return;
    }
    int e = 0;
    const float m = std::frexp(v, &e) * 256.0f / v;
    const int e_biased = std::clamp(e + 128, 1, 255);
    rgbe[0] = static_cast<uint8_t>(std::clamp(static_cast<int>(std::floor(r * m + 0.5f)), 0, 255));
    rgbe[1] = static_cast<uint8_t>(std::clamp(static_cast<int>(std::floor(g * m + 0.5f)), 0, 255));
    rgbe[2] = static_cast<uint8_t>(std::clamp(static_cast<int>(std::floor(b * m + 0.5f)), 0, 255));
    rgbe[3] = static_cast<uint8_t>(e_biased);
}

void rgbe_to_float(const uint8_t rgbe[4], float& r, float& g, float& b) noexcept {
    if (rgbe[3] == 0u) {
        r = g = b = 0.0f;
        return;
    }
    const float f = std::ldexp(1.0f, static_cast<int>(rgbe[3]) - (128 + 8));
    r = static_cast<float>(rgbe[0]) * f;
    g = static_cast<float>(rgbe[1]) * f;
    b = static_cast<float>(rgbe[2]) * f;
}

void encode_rgbe_rle_channel(const uint8_t* ch, size_t w, std::vector<uint8_t>& dst) {
    size_t pos = 0;
    while (pos < w) {
        size_t run = 1;
        while (pos + run < w && run < 127 && ch[pos + run] == ch[pos]) {
            ++run;
        }
        if (run >= 4) {
            dst.push_back(static_cast<uint8_t>(128u + run));
            dst.push_back(ch[pos]);
            pos += run;
        } else {
            size_t lit_start = pos;
            size_t lit_len = 0;
            while (pos < w && lit_len < 128) {
                if (pos + 3 < w && ch[pos] == ch[pos + 1] && ch[pos] == ch[pos + 2] && ch[pos] == ch[pos + 3]) {
                    break;
                }
                ++pos;
                ++lit_len;
            }
            if (lit_len == 0) {
                lit_len = 1;
                ++pos;
            }
            dst.push_back(static_cast<uint8_t>(lit_len));
            dst.insert(dst.end(), ch + lit_start, ch + lit_start + lit_len);
        }
    }
}

void unpremul_hf64_pixel(const uint16_t* px, float& r, float& g, float& b) noexcept {
    const float pr = (std::max)(half_to_float_safe(px[0]), 0.0f);
    const float pg = (std::max)(half_to_float_safe(px[1]), 0.0f);
    const float pb = (std::max)(half_to_float_safe(px[2]), 0.0f);
    const float a  = std::clamp(half_to_float_safe(px[3]), 0.0f, 1.0f);
    if (a > 1e-5f && a < 0.9999f) {
        const float inv_a = 1.0f / a;
        r = pr * inv_a;
        g = pg * inv_a;
        b = pb * inv_a;
    } else {
        r = pr;
        g = pg;
        b = pb;
    }
}

}

HdrFileFormat detect_hdr_format_from_path(LPCWSTR path) noexcept {
    if (!path) return HdrFileFormat::Unknown;
    const wchar_t* dot = std::wcsrchr(path, L'.');
    if (!dot || dot[1] == L'\0') return HdrFileFormat::Unknown;

    std::wstring ext;
    for (const wchar_t* p = dot + 1; *p != L'\0' && ext.size() < 12; ++p) {
        ext.push_back(static_cast<wchar_t>(std::towlower(*p)));
    }
    if (ext == L"exr") return HdrFileFormat::OpenEXR;
    if (ext == L"hdr" || ext == L"pic") return HdrFileFormat::RadianceHDR;
    if (ext == L"pfm") return HdrFileFormat::PortableFloatMap;
    return HdrFileFormat::Unknown;
}

bool read_exr_hf64(LPCWSTR path, HdrImageHF64& out) {
    std::vector<uint8_t> data;
    if (!read_entire_file_w(path, data) || data.size() < 32) return false;

    size_t off = 0;
    uint32_t magic = 0;
    uint32_t ver_flags = 0;
    if (!read_le(data, off, magic) || magic != kExrMagic) return false;
    if (!read_le(data, off, ver_flags)) return false;

    // Reject tiled (0x200), non-image/deep (0x800), multipart (0x1000) cleanly
    if ((ver_flags & 0x1A00u) != 0u) return false;

    struct ExrChannel {
        std::string name;
        int32_t     pixel_type = 1;
        int32_t     x_sampling = 1;
        int32_t     y_sampling = 1;
        size_t      bytes_per_sample() const noexcept { return (pixel_type == 1) ? 2u : 4u; }
    };

    std::vector<ExrChannel> channels;
    uint8_t compression = 255;
    bool has_data_win = false;
    int32_t xmin = 0, ymin = 0, xmax = -1, ymax = -1;

    while (off < data.size()) {
        if (data[off] == 0) {
            ++off;
            break;
        }
        std::string attr_name, attr_type;
        int32_t attr_sz = 0;
        if (!read_cstr(data, off, attr_name) || !read_cstr(data, off, attr_type) || !read_le(data, off, attr_sz)) {
            return false;
        }
        if (attr_sz < 0 || static_cast<size_t>(attr_sz) > data.size() - off) return false;
        const size_t val_start = off;
        const size_t val_end   = off + static_cast<size_t>(attr_sz);

        if (attr_name == "channels" && attr_type == "chlist") {
            if (!channels.empty()) return false; // reject duplicate channels attribute
            size_t c = val_start;
            while (c < val_end) {
                if (data[c] == 0) {
                    ++c;
                    break;
                }
                if (channels.size() >= 64u) return false;
                ExrChannel ch{};
                uint8_t plinear = 0;
                uint8_t reserved[3]{};
                if (!read_cstr(data, c, ch.name) ||
                    !read_le(data, c, ch.pixel_type) ||
                    !read_le(data, c, plinear) ||
                    !read_le(data, c, reserved) ||
                    !read_le(data, c, ch.x_sampling) ||
                    !read_le(data, c, ch.y_sampling)) {
                    return false;
                }
                if (ch.pixel_type < 0 || ch.pixel_type > 2 || ch.x_sampling != 1 || ch.y_sampling != 1) {
                    return false;
                }
                channels.push_back(std::move(ch));
            }
        } else if (attr_name == "compression" && attr_sz == 1) {
            compression = data[val_start];
        } else if (attr_name == "dataWindow" && attr_sz == 16) {
            size_t b = val_start;
            read_le(data, b, xmin);
            read_le(data, b, ymin);
            read_le(data, b, xmax);
            read_le(data, b, ymax);
            has_data_win = true;
        }
        off = val_end;
    }

    if (!has_data_win || channels.empty() || (compression != 0u && compression != 1u)) {
        return false;
    }

    const int64_t w64 = static_cast<int64_t>(xmax) - static_cast<int64_t>(xmin) + 1;
    const int64_t h64 = static_cast<int64_t>(ymax) - static_cast<int64_t>(ymin) + 1;
    if (w64 <= 0 || h64 <= 0 || w64 > kMaxTextureDim || h64 > kMaxTextureDim) return false;
    uint64_t total_px = 0;
    if (!checked_mul_u64(static_cast<uint64_t>(w64), static_cast<uint64_t>(h64), total_px) || total_px > kMaxTexturePixels) {
        return false;
    }

    const int32_t width  = static_cast<int32_t>(w64);
    const int32_t height = static_cast<int32_t>(h64);

    int idx_r = -1, idx_g = -1, idx_b = -1, idx_a = -1, idx_y = -1;
    constexpr uint64_t kMaxExrRowBytes = 256ULL * 1024ULL * 1024ULL;
    uint64_t row_bytes64 = 0;
    std::vector<size_t> ch_offsets(channels.size(), 0);
    for (size_t i = 0; i < channels.size(); ++i) {
        ch_offsets[i] = static_cast<size_t>(row_bytes64);
        uint64_t ch_b = 0;
        if (!checked_mul_u64(static_cast<uint64_t>(width), channels[i].bytes_per_sample(), ch_b) ||
            ch_b > kMaxExrRowBytes ||
            row_bytes64 > kMaxExrRowBytes - ch_b) {
            return false;
        }
        row_bytes64 += ch_b;

        const std::string& nm = channels[i].name;
        if (nm == "R" || nm == "r") idx_r = static_cast<int>(i);
        else if (nm == "G" || nm == "g") idx_g = static_cast<int>(i);
        else if (nm == "B" || nm == "b") idx_b = static_cast<int>(i);
        else if (nm == "A" || nm == "a") idx_a = static_cast<int>(i);
        else if (nm == "Y" || nm == "y") idx_y = static_cast<int>(i);
    }
    const size_t row_bytes = static_cast<size_t>(row_bytes64);

    std::vector<uint64_t> line_offsets(static_cast<size_t>(height), 0);
    for (int32_t y = 0; y < height; ++y) {
        if (!read_le(data, off, line_offsets[static_cast<size_t>(y)])) return false;
    }

    out.width  = width;
    out.height = height;
    out.pixels.assign(static_cast<size_t>(total_px) * 4u, 0u);
    const uint16_t h_one = float_to_half_safe(1.0f);

    std::vector<uint8_t> scanline_raw(row_bytes);

    auto read_sample = [&](int ch_idx, const uint8_t* line_ptr, int32_t x) -> uint16_t {
        if (ch_idx < 0) return 0u;
        const ExrChannel& ch = channels[static_cast<size_t>(ch_idx)];
        const uint8_t* p = line_ptr + ch_offsets[static_cast<size_t>(ch_idx)];
        if (ch.pixel_type == 1) {
            uint16_t hv = 0;
            std::memcpy(&hv, p + static_cast<size_t>(x) * 2u, 2u);
            return float_to_half_safe(half_to_float_safe(hv));
        }
        if (ch.pixel_type == 2) {
            float fv = 0.0f;
            std::memcpy(&fv, p + static_cast<size_t>(x) * 4u, 4u);
            return float_to_half_safe(fv);
        }
        uint32_t uv = 0;
        std::memcpy(&uv, p + static_cast<size_t>(x) * 4u, 4u);
        return float_to_half_safe(static_cast<float>(uv));
    };

    for (int32_t i = 0; i < height; ++i) {
        size_t pos = static_cast<size_t>(line_offsets[static_cast<size_t>(i)]);
        int32_t y_coord = 0;
        int32_t packed_sz = 0;
        if (!read_le(data, pos, y_coord) || !read_le(data, pos, packed_sz)) return false;
        if (packed_sz < 0 || static_cast<size_t>(packed_sz) > data.size() - pos) return false;
        const int64_t row64 = static_cast<int64_t>(y_coord) - static_cast<int64_t>(ymin);
        if (row64 < 0 || row64 >= static_cast<int64_t>(height)) return false;
        const int32_t row = static_cast<int32_t>(row64);

        const uint8_t* line_ptr = nullptr;
        if (compression == 0u || static_cast<size_t>(packed_sz) == row_bytes) {
            if (static_cast<size_t>(packed_sz) != row_bytes) return false;
            line_ptr = data.data() + pos;
        } else {
            if (!exr_rle_decompress(data.data() + pos, static_cast<size_t>(packed_sz), scanline_raw.data(), row_bytes)) {
                return false;
            }
            line_ptr = scanline_raw.data();
        }

        uint16_t* dst_row = out.pixels.data() + static_cast<size_t>(row) * static_cast<size_t>(width) * 4u;
        for (int32_t x = 0; x < width; ++x) {
            if (idx_r >= 0 || idx_g >= 0 || idx_b >= 0) {
                dst_row[x * 4 + 0] = (idx_r >= 0) ? read_sample(idx_r, line_ptr, x) : 0u;
                dst_row[x * 4 + 1] = (idx_g >= 0) ? read_sample(idx_g, line_ptr, x) : 0u;
                dst_row[x * 4 + 2] = (idx_b >= 0) ? read_sample(idx_b, line_ptr, x) : 0u;
                dst_row[x * 4 + 3] = (idx_a >= 0) ? read_sample(idx_a, line_ptr, x) : h_one;
            } else if (idx_y >= 0) {
                uint16_t yv = read_sample(idx_y, line_ptr, x);
                dst_row[x * 4 + 0] = yv;
                dst_row[x * 4 + 1] = yv;
                dst_row[x * 4 + 2] = yv;
                dst_row[x * 4 + 3] = (idx_a >= 0) ? read_sample(idx_a, line_ptr, x) : h_one;
            } else {
                dst_row[x * 4 + 0] = 0u;
                dst_row[x * 4 + 1] = 0u;
                dst_row[x * 4 + 2] = 0u;
                dst_row[x * 4 + 3] = h_one;
            }
        }
    }
    return true;
}

bool write_exr_hf64(LPCWSTR path, int width, int height, const uint16_t* hf64_rgba, bool use_rle, bool half_float) {
    if (!path || !hf64_rgba || width <= 0 || height <= 0 || width > static_cast<int>(kMaxTextureDim) || height > static_cast<int>(kMaxTextureDim)) {
        return false;
    }
    uint64_t total_px = 0;
    if (!checked_mul_u64(static_cast<uint64_t>(width), static_cast<uint64_t>(height), total_px) || total_px > kMaxTexturePixels) {
        return false;
    }

    std::vector<uint8_t> out;
    out.reserve(static_cast<size_t>(width) * static_cast<size_t>(height) * (half_float ? 8u : 16u) + 4096u);

    append_le<uint32_t>(out, kExrMagic);
    append_le<uint32_t>(out, 2u);

    {
        std::vector<uint8_t> chlist;
        static const char* kNames[4] = { "A", "B", "G", "R" };
        const int32_t ptype = half_float ? 1 : 2;
        for (int i = 0; i < 4; ++i) {
            append_cstr(chlist, kNames[i]);
            append_le<int32_t>(chlist, ptype);
            chlist.push_back(0u);
            chlist.push_back(0u); chlist.push_back(0u); chlist.push_back(0u);
            append_le<int32_t>(chlist, 1);
            append_le<int32_t>(chlist, 1);
        }
        chlist.push_back(0u);
        append_exr_attr(out, "channels", "chlist", chlist.data(), static_cast<uint32_t>(chlist.size()));
    }

    const uint8_t comp = use_rle ? 1u : 0u;
    append_exr_attr(out, "compression", "compression", &comp, 1u);

    int32_t box[4] = { 0, 0, width - 1, height - 1 };
    append_exr_attr(out, "dataWindow", "box2i", box, 16u);
    append_exr_attr(out, "displayWindow", "box2i", box, 16u);

    const uint8_t line_order = 0u;
    append_exr_attr(out, "lineOrder", "lineOrder", &line_order, 1u);

    const float aspect = 1.0f;
    append_exr_attr(out, "pixelAspectRatio", "float", &aspect, 4u);

    const float center[2] = { 0.0f, 0.0f };
    append_exr_attr(out, "screenWindowCenter", "v2f", center, 8u);

    const float sw_width = 1.0f;
    append_exr_attr(out, "screenWindowWidth", "float", &sw_width, 4u);

    out.push_back(0u);

    const size_t offset_table_pos = out.size();
    out.resize(offset_table_pos + static_cast<size_t>(height) * sizeof(uint64_t), 0u);

    const size_t bps       = half_float ? 2u : 4u;
    const size_t ch_bytes  = static_cast<size_t>(width) * bps;
    const size_t row_bytes = ch_bytes * 4u;
    std::vector<uint8_t> raw_line(row_bytes);
    std::vector<uint8_t> rle_line;

    static constexpr int kSrcChan[4] = { 3, 2, 1, 0 };

    for (int y = 0; y < height; ++y) {
        const uint64_t chunk_off = static_cast<uint64_t>(out.size());
        std::memcpy(out.data() + offset_table_pos + static_cast<size_t>(y) * sizeof(uint64_t), &chunk_off, sizeof(uint64_t));

        const uint16_t* src_row = hf64_rgba + static_cast<size_t>(y) * static_cast<size_t>(width) * 4u;
        for (int c = 0; c < 4; ++c) {
            const int sc = kSrcChan[c];
            uint8_t* dst_ch = raw_line.data() + static_cast<size_t>(c) * ch_bytes;
            if (half_float) {
                for (int x = 0; x < width; ++x) {
                    uint16_t hv = float_to_half_safe(half_to_float_safe(src_row[x * 4 + sc]));
                    std::memcpy(dst_ch + static_cast<size_t>(x) * 2u, &hv, 2u);
                }
            } else {
                for (int x = 0; x < width; ++x) {
                    float fv = half_to_float_safe(src_row[x * 4 + sc]);
                    std::memcpy(dst_ch + static_cast<size_t>(x) * 4u, &fv, 4u);
                }
            }
        }

        const uint8_t* payload_ptr = raw_line.data();
        size_t payload_sz          = row_bytes;
        if (use_rle) {
            exr_rle_compress(raw_line.data(), row_bytes, rle_line);
            if (rle_line.size() < row_bytes) {
                payload_ptr = rle_line.data();
                payload_sz  = rle_line.size();
            }
        }

        append_le<int32_t>(out, static_cast<int32_t>(y));
        append_le<int32_t>(out, static_cast<int32_t>(payload_sz));
        out.insert(out.end(), payload_ptr, payload_ptr + payload_sz);
    }

    return write_entire_file_w(path, out.data(), out.size());
}

bool read_hdr_rgbe_hf64(LPCWSTR path, HdrImageHF64& out) {
    std::vector<uint8_t> data;
    if (!read_entire_file_w(path, data) || data.size() < 20) return false;

    size_t pos = 0;
    auto read_line = [&](std::string& line) -> bool {
        line.clear();
        if (pos >= data.size()) return false;
        while (pos < data.size()) {
            char c = static_cast<char>(data[pos++]);
            if (c == '\n') break;
            if (c != '\r') line.push_back(c);
            if (line.size() > 1024) return false;
        }
        return true;
    };

    std::string line;
    if (!read_line(line)) return false;
    if (line.rfind("#?RADIANCE", 0) != 0 && line.rfind("#?RGBE", 0) != 0) return false;

    double exposure = 1.0;
    while (read_line(line)) {
        if (line.empty()) break;
        if (line.rfind("EXPOSURE=", 0) == 0) {
            double e = std::strtod(line.c_str() + 9, nullptr);
            if (std::isfinite(e) && e > 1e-6 && e < 1e6) {
                exposure = std::clamp(exposure * e, 1e-12, 1e12);
            }
        }
    }

    if (!read_line(line)) return false;
    char s0 = 0, a0 = 0, s1 = 0, a1 = 0;
    int d0 = 0, d1 = 0;
    if (sscanf_s(line.c_str(), " %c%c %d %c%c %d", &s0, 1u, &a0, 1u, &d0, &s1, 1u, &a1, 1u, &d1) != 6) {
        return false;
    }
    if (!((a0 == 'Y' || a0 == 'y') && (a1 == 'X' || a1 == 'x'))) return false;
    const int32_t height = d0;
    const int32_t width  = d1;
    const bool flip_y    = (s0 == '+');
    const bool flip_x    = (s1 == '-');

    if (width <= 0 || height <= 0 || width > static_cast<int32_t>(kMaxTextureDim) || height > static_cast<int32_t>(kMaxTextureDim)) {
        return false;
    }
    uint64_t total_px = 0;
    if (!checked_mul_u64(static_cast<uint64_t>(width), static_cast<uint64_t>(height), total_px) || total_px > kMaxTexturePixels) {
        return false;
    }

    out.width  = width;
    out.height = height;
    out.pixels.assign(static_cast<size_t>(total_px) * 4u, 0u);
    const uint16_t h_one = float_to_half_safe(1.0f);
    const float inv_exp  = static_cast<float>(1.0 / std::clamp(exposure, 1e-12, 1e12));

    std::vector<uint8_t> scan(static_cast<size_t>(width) * 4u);

    for (int32_t sy = 0; sy < height; ++sy) {
        if (pos + 4 > data.size()) return false;

        const bool adaptive_rle =
            (width >= 8 && width <= 32767) &&
            (data[pos] == 2u && data[pos + 1] == 2u && (data[pos + 2] & 0x80u) == 0u);

        if (adaptive_rle) {
            const int32_t rle_w = (static_cast<int32_t>(data[pos + 2]) << 8) | static_cast<int32_t>(data[pos + 3]);
            if (rle_w != width) return false;
            pos += 4;

            for (int ch = 0; ch < 4; ++ch) {
                int32_t x = 0;
                while (x < width) {
                    if (pos >= data.size()) return false;
                    const uint8_t code = data[pos++];
                    if (code > 128u) {
                        const int32_t cnt = static_cast<int32_t>(code) - 128;
                        if (pos >= data.size() || x + cnt > width) return false;
                        const uint8_t val = data[pos++];
                        for (int32_t k = 0; k < cnt; ++k) {
                            scan[static_cast<size_t>(x++) * 4u + static_cast<size_t>(ch)] = val;
                        }
                    } else {
                        const int32_t cnt = static_cast<int32_t>(code);
                        if (cnt == 0 || pos + static_cast<size_t>(cnt) > data.size() || x + cnt > width) return false;
                        for (int32_t k = 0; k < cnt; ++k) {
                            scan[static_cast<size_t>(x++) * 4u + static_cast<size_t>(ch)] = data[pos++];
                        }
                    }
                }
            }
        } else {
            int32_t x = 0;
            int rshift = 0;
            while (x < width) {
                if (pos + 4 > data.size()) return false;
                uint8_t p[4] = { data[pos], data[pos + 1], data[pos + 2], data[pos + 3] };
                pos += 4;
                if (p[0] == 1u && p[1] == 1u && p[2] == 1u && x > 0) {
                    if (rshift >= 24) return false;
                    const int32_t cnt = static_cast<int32_t>(p[3]) << rshift;
                    if (cnt <= 0 || x + cnt > width) return false;
                    const uint8_t* prev = &scan[static_cast<size_t>(x - 1) * 4u];
                    for (int32_t k = 0; k < cnt; ++k) {
                        std::memcpy(&scan[static_cast<size_t>(x++) * 4u], prev, 4u);
                    }
                    rshift += 8;
                } else {
                    std::memcpy(&scan[static_cast<size_t>(x++) * 4u], p, 4u);
                    rshift = 0;
                }
            }
        }

        const int32_t dst_y = flip_y ? (height - 1 - sy) : sy;
        uint16_t* dst_row = out.pixels.data() + static_cast<size_t>(dst_y) * static_cast<size_t>(width) * 4u;
        for (int32_t x = 0; x < width; ++x) {
            const int32_t dst_x = flip_x ? (width - 1 - x) : x;
            float r = 0.0f, g = 0.0f, b = 0.0f;
            rgbe_to_float(&scan[static_cast<size_t>(x) * 4u], r, g, b);
            dst_row[dst_x * 4 + 0] = float_to_half_safe(r * inv_exp);
            dst_row[dst_x * 4 + 1] = float_to_half_safe(g * inv_exp);
            dst_row[dst_x * 4 + 2] = float_to_half_safe(b * inv_exp);
            dst_row[dst_x * 4 + 3] = h_one;
        }
    }
    return true;
}

bool write_hdr_rgbe_hf64(LPCWSTR path, int width, int height, const uint16_t* hf64_rgba) {
    if (!path || !hf64_rgba || width <= 0 || height <= 0 || width > static_cast<int>(kMaxTextureDim) || height > static_cast<int>(kMaxTextureDim)) {
        return false;
    }
    uint64_t total_px = 0;
    if (!checked_mul_u64(static_cast<uint64_t>(width), static_cast<uint64_t>(height), total_px) || total_px > kMaxTexturePixels) {
        return false;
    }

    char header[192];
    int hlen = std::snprintf(
        header, sizeof(header),
        "#?RADIANCE\nSOFTWARE=ColorIO\nFORMAT=32-bit_rle_rgbe\n\n-Y %d +X %d\n",
        height, width);
    if (hlen <= 0) return false;

    std::vector<uint8_t> out;
    out.reserve(static_cast<size_t>(hlen) + static_cast<size_t>(width) * static_cast<size_t>(height) * 4u);
    out.insert(out.end(), reinterpret_cast<const uint8_t*>(header), reinterpret_cast<const uint8_t*>(header) + hlen);

    const bool use_rle = (width >= 8 && width <= 32767);
    std::vector<uint8_t> ch_r(static_cast<size_t>(width));
    std::vector<uint8_t> ch_g(static_cast<size_t>(width));
    std::vector<uint8_t> ch_b(static_cast<size_t>(width));
    std::vector<uint8_t> ch_e(static_cast<size_t>(width));

    for (int y = 0; y < height; ++y) {
        const uint16_t* src_row = hf64_rgba + static_cast<size_t>(y) * static_cast<size_t>(width) * 4u;
        if (use_rle) {
            for (int x = 0; x < width; ++x) {
                float r = 0.0f, g = 0.0f, b = 0.0f;
                unpremul_hf64_pixel(src_row + static_cast<size_t>(x) * 4u, r, g, b);
                uint8_t rgbe[4];
                float_to_rgbe(r, g, b, rgbe);
                ch_r[static_cast<size_t>(x)] = rgbe[0];
                ch_g[static_cast<size_t>(x)] = rgbe[1];
                ch_b[static_cast<size_t>(x)] = rgbe[2];
                ch_e[static_cast<size_t>(x)] = rgbe[3];
            }
            out.push_back(2u);
            out.push_back(2u);
            out.push_back(static_cast<uint8_t>((width >> 8) & 0xFF));
            out.push_back(static_cast<uint8_t>(width & 0xFF));
            encode_rgbe_rle_channel(ch_r.data(), static_cast<size_t>(width), out);
            encode_rgbe_rle_channel(ch_g.data(), static_cast<size_t>(width), out);
            encode_rgbe_rle_channel(ch_b.data(), static_cast<size_t>(width), out);
            encode_rgbe_rle_channel(ch_e.data(), static_cast<size_t>(width), out);
        } else {
            for (int x = 0; x < width; ++x) {
                float r = 0.0f, g = 0.0f, b = 0.0f;
                unpremul_hf64_pixel(src_row + static_cast<size_t>(x) * 4u, r, g, b);
                uint8_t rgbe[4];
                float_to_rgbe(r, g, b, rgbe);
                out.insert(out.end(), rgbe, rgbe + 4);
            }
        }
    }
    return write_entire_file_w(path, out.data(), out.size());
}

bool read_pfm_hf64(LPCWSTR path, HdrImageHF64& out) {
    std::vector<uint8_t> data;
    if (!read_entire_file_w(path, data) || data.size() < 12) return false;

    size_t pos = 0;
    auto next_token = [&](std::string& tok) -> bool {
        tok.clear();
        while (pos < data.size()) {
            uint8_t c = data[pos];
            if (c == '#') {
                while (pos < data.size() && data[pos] != '\n') ++pos;
                continue;
            }
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                ++pos;
                continue;
            }
            break;
        }
        if (pos >= data.size()) return false;
        while (pos < data.size()) {
            uint8_t c = data[pos];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') break;
            tok.push_back(static_cast<char>(c));
            ++pos;
            if (tok.size() > 64) return false;
        }
        return !tok.empty();
    };

    std::string magic, tok_w, tok_h, tok_scale;
    if (!next_token(magic) || !next_token(tok_w) || !next_token(tok_h) || !next_token(tok_scale)) {
        return false;
    }
    if (magic != "PF" && magic != "Pf") return false;
    const bool is_rgb = (magic == "PF");

    if (pos < data.size() && data[pos] == '\r') ++pos;
    if (pos < data.size() && (data[pos] == '\n' || data[pos] == ' ' || data[pos] == '\t')) ++pos;

    const int32_t width  = std::atoi(tok_w.c_str());
    const int32_t height = std::atoi(tok_h.c_str());
    const float   scale  = std::strtof(tok_scale.c_str(), nullptr);
    if (width <= 0 || height <= 0 || width > static_cast<int32_t>(kMaxTextureDim) || height > static_cast<int32_t>(kMaxTextureDim)) {
        return false;
    }
    if (!std::isfinite(scale) || std::abs(scale) < 1e-12f) return false;

    const bool big_endian = (scale > 0.0f);
    const float gain      = std::abs(scale);
    const uint32_t ch_cnt = is_rgb ? 3u : 1u;

    uint64_t total_px = 0;
    uint64_t need_bytes = 0;
    if (!checked_mul_u64(static_cast<uint64_t>(width), static_cast<uint64_t>(height), total_px) ||
        total_px > kMaxTexturePixels ||
        !checked_mul_u64(total_px, static_cast<uint64_t>(ch_cnt) * 4ULL, need_bytes)) {
        return false;
    }
    if (data.size() - pos < need_bytes) return false;

    out.width  = width;
    out.height = height;
    out.pixels.assign(static_cast<size_t>(total_px) * 4u, 0u);
    const uint16_t h_one = float_to_half_safe(1.0f);

    auto load_f32 = [&](const uint8_t* p) -> float {
        uint32_t u = 0;
        std::memcpy(&u, p, 4u);
        if (big_endian) u = bswap32(u);
        float f = 0.0f;
        std::memcpy(&f, &u, 4u);
        return (std::isfinite(f) ? f : 0.0f) * gain;
    };

    const uint8_t* base = data.data() + pos;
    const size_t src_row_bytes = static_cast<size_t>(width) * ch_cnt * 4u;

    for (int32_t sy = 0; sy < height; ++sy) {
        const int32_t dst_y = height - 1 - sy;
        const uint8_t* srow = base + static_cast<size_t>(sy) * src_row_bytes;
        uint16_t* drow      = out.pixels.data() + static_cast<size_t>(dst_y) * static_cast<size_t>(width) * 4u;

        if (is_rgb) {
            for (int32_t x = 0; x < width; ++x) {
                const uint8_t* p = srow + static_cast<size_t>(x) * 12u;
                drow[x * 4 + 0] = float_to_half_safe(load_f32(p + 0));
                drow[x * 4 + 1] = float_to_half_safe(load_f32(p + 4));
                drow[x * 4 + 2] = float_to_half_safe(load_f32(p + 8));
                drow[x * 4 + 3] = h_one;
            }
        } else {
            for (int32_t x = 0; x < width; ++x) {
                uint16_t hv = float_to_half_safe(load_f32(srow + static_cast<size_t>(x) * 4u));
                drow[x * 4 + 0] = hv;
                drow[x * 4 + 1] = hv;
                drow[x * 4 + 2] = hv;
                drow[x * 4 + 3] = h_one;
            }
        }
    }
    return true;
}

bool write_pfm_hf64(LPCWSTR path, int width, int height, const uint16_t* hf64_rgba) {
    if (!path || !hf64_rgba || width <= 0 || height <= 0 || width > static_cast<int>(kMaxTextureDim) || height > static_cast<int>(kMaxTextureDim)) {
        return false;
    }
    uint64_t total_px = 0;
    if (!checked_mul_u64(static_cast<uint64_t>(width), static_cast<uint64_t>(height), total_px) || total_px > kMaxTexturePixels) {
        return false;
    }

    char header[96];
    int hlen = std::snprintf(header, sizeof(header), "PF\n%d %d\n-1.000000\n", width, height);
    if (hlen <= 0) return false;

    const size_t data_bytes = static_cast<size_t>(total_px) * 12u;
    std::vector<uint8_t> out(static_cast<size_t>(hlen) + data_bytes);
    std::memcpy(out.data(), header, static_cast<size_t>(hlen));

    uint8_t* dst = out.data() + hlen;
    for (int sy = 0; sy < height; ++sy) {
        const int src_y = height - 1 - sy;
        const uint16_t* srow = hf64_rgba + static_cast<size_t>(src_y) * static_cast<size_t>(width) * 4u;
        uint8_t* drow = dst + static_cast<size_t>(sy) * static_cast<size_t>(width) * 12u;
        for (int x = 0; x < width; ++x) {
            float rgb[3] = { 0.0f, 0.0f, 0.0f };
            unpremul_hf64_pixel(srow + static_cast<size_t>(x) * 4u, rgb[0], rgb[1], rgb[2]);
            std::memcpy(drow + static_cast<size_t>(x) * 12u, rgb, sizeof(rgb));
        }
    }
    return write_entire_file_w(path, out.data(), out.size());
}

bool read_hdr_auto_hf64(LPCWSTR path, HdrImageHF64& out) {
    HdrFileFormat fmt = detect_hdr_format_from_path(path);
    if (fmt == HdrFileFormat::OpenEXR)          return read_exr_hf64(path, out);
    if (fmt == HdrFileFormat::RadianceHDR)      return read_hdr_rgbe_hf64(path, out);
    if (fmt == HdrFileFormat::PortableFloatMap) return read_pfm_hf64(path, out);
    if (read_exr_hf64(path, out))      return true;
    if (read_hdr_rgbe_hf64(path, out)) return true;
    return read_pfm_hf64(path, out);
}

namespace {

struct HdrInputHandle {
    HdrImageHF64     img;
    BITMAPINFOHEADER bih{};
};

INPUT_HANDLE hdr_func_open(LPCWSTR file) {
    try {
        if (!file || file[0] == L'\0') return nullptr;
        auto h = std::make_unique<HdrInputHandle>();
        if (!read_hdr_auto_hf64(file, h->img)) {
            return nullptr;
        }
        h->bih.biSize        = sizeof(BITMAPINFOHEADER);
        h->bih.biWidth       = h->img.width;
        h->bih.biHeight      = h->img.height;
        h->bih.biPlanes      = 1;
        h->bih.biBitCount    = 64;
        h->bih.biCompression = kFourCC_HF64;
        h->bih.biSizeImage   = static_cast<DWORD>(h->img.pixels.size() * sizeof(uint16_t));
        return h.release();
    } catch (...) {
        return nullptr;
    }
}

bool hdr_func_close(INPUT_HANDLE ih) {
    try {
        auto* h = static_cast<HdrInputHandle*>(ih);
        delete h;
        return true;
    } catch (...) {
        return false;
    }
}

bool hdr_func_info_get(INPUT_HANDLE ih, INPUT_INFO* iip) {
    try {
        auto* h = static_cast<HdrInputHandle*>(ih);
        if (!h || !iip) return false;
        std::memset(iip, 0, sizeof(INPUT_INFO));
        iip->flag        = INPUT_INFO::FLAG_VIDEO;
        iip->rate        = 1;
        iip->scale       = 1;
        iip->n           = 1;
        iip->format      = &h->bih;
        iip->format_size = sizeof(BITMAPINFOHEADER);
        return true;
    } catch (...) {
        return false;
    }
}

int hdr_func_read_video(INPUT_HANDLE ih, int , void* buf) {
    try {
        auto* h = static_cast<HdrInputHandle*>(ih);
        if (!h || !buf || h->img.pixels.empty()) return 0;
        const size_t bytes = h->img.pixels.size() * sizeof(uint16_t);
        std::memcpy(buf, h->img.pixels.data(), bytes);
        return static_cast<int>(bytes);
    } catch (...) {
        return 0;
    }
}

int hdr_func_read_audio(INPUT_HANDLE , int , int , void* ) {
    return 0;
}

bool hdr_func_output(OUTPUT_INFO* oip) {
    try {
        if (!oip || !oip->savefile || !oip->func_get_video || oip->w <= 0 || oip->h <= 0) {
            return false;
        }
        if (oip->func_is_abort && oip->func_is_abort()) {
            return false;
        }

        void* raw = oip->func_get_video(0, kFourCC_HF64);
        if (!raw) {
            log_error(L"ColorIO Output: host returned nullptr for HF64 frame");
            return false;
        }

        const auto* hf64 = static_cast<const uint16_t*>(raw);
        const ProjectColorPrefs prefs = get_project_prefs();
        HdrFileFormat fmt = detect_hdr_format_from_path(oip->savefile);

        bool ok = false;
        if (fmt == HdrFileFormat::RadianceHDR) {
            ok = write_hdr_rgbe_hf64(oip->savefile, oip->w, oip->h, hf64);
        } else if (fmt == HdrFileFormat::PortableFloatMap) {
            ok = write_pfm_hf64(oip->savefile, oip->w, oip->h, hf64);
        } else {
            ok = write_exr_hf64(oip->savefile, oip->w, oip->h, hf64, prefs.exr_compression != 0, prefs.exr_half_float);
        }
        if (oip->func_rest_time_disp) {
            oip->func_rest_time_disp(1, 1);
        }
        return ok;
    } catch (...) {
        log_error(L"ColorIO Output: unexpected exception");
        return false;
    }
}

LPCWSTR hdr_func_get_config_text() {
    try {
        const ProjectColorPrefs prefs = get_project_prefs();
        if (prefs.exr_compression != 0) {
            return prefs.exr_half_float
                ? L"HF64 Linear HDR | EXR: RLE HALF16 | HDR: Adaptive RGBE | PFM: FP32"
                : L"HF64 Linear HDR | EXR: RLE FLOAT32 | HDR: Adaptive RGBE | PFM: FP32";
        }
        return prefs.exr_half_float
            ? L"HF64 Linear HDR | EXR: Uncompressed HALF16 | HDR: Adaptive RGBE | PFM: FP32"
            : L"HF64 Linear HDR | EXR: Uncompressed FLOAT32 | HDR: Adaptive RGBE | PFM: FP32";
    } catch (...) {
        return L"HF64 Linear HDR";
    }
}

bool hdr_func_load_project_config(PROJECT_FILE* project) {
    try {
        if (!project || !project->get_param_string) return true;
        ProjectColorPrefs prefs = get_project_prefs();
        if (LPCSTR s = project->get_param_string("exr_compression")) {
            prefs.exr_compression = clamp_i(std::atoi(s), 0, 1);
        }
        if (LPCSTR s = project->get_param_string("exr_half_float")) {
            prefs.exr_half_float = (std::atoi(s) != 0);
        }
        set_project_prefs(prefs);
        return true;
    } catch (...) {
        return false;
    }
}

bool hdr_func_save_project_config(PROJECT_FILE* project) {
    try {
        if (!project || !project->set_param_string) return true;
        const ProjectColorPrefs prefs = get_project_prefs();
        project->set_param_string("exr_compression", prefs.exr_compression ? "1" : "0");
        project->set_param_string("exr_half_float",  prefs.exr_half_float  ? "1" : "0");
        return true;
    } catch (...) {
        return false;
    }
}

}

INPUT_PLUGIN_TABLE g_hdr_input_table = {
    INPUT_PLUGIN_TABLE::FLAG_VIDEO | INPUT_PLUGIN_TABLE::FLAG_CONCURRENT,
    L"ColorIO Native HDR Image Reader (EXR/HDR/PFM)",
    L"HDR Image (*.exr;*.hdr;*.pic;*.pfm)\0*.exr;*.hdr;*.pic;*.pfm\0OpenEXR (*.exr)\0*.exr\0Radiance HDR (*.hdr;*.pic)\0*.hdr;*.pic\0Portable FloatMap (*.pfm)\0*.pfm\0",
    L"ColorIO Zero-Dependency Native HF64 Linear HDR Reader (.exr/.hdr/.pfm) v1.0.0",
    &hdr_func_open,
    &hdr_func_close,
    &hdr_func_info_get,
    &hdr_func_read_video,
    &hdr_func_read_audio,
    nullptr,
    nullptr,
    nullptr
};

OUTPUT_PLUGIN_TABLE g_hdr_output_table = {
    OUTPUT_PLUGIN_TABLE::FLAG_VIDEO | OUTPUT_PLUGIN_TABLE::FLAG_IMAGE,
    L"ColorIO Native HDR Image Exporter (EXR/HDR/PFM)",
    L"OpenEXR (*.exr)\0*.exr\0Radiance HDR (*.hdr)\0*.hdr\0Portable FloatMap (*.pfm)\0*.pfm\0HDR Image (*.exr;*.hdr;*.pfm)\0*.exr;*.hdr;*.pfm\0",
    L"ColorIO Zero-Dependency Native HF64 Linear HDR Still Exporter (.exr/.hdr/.pfm) v1.0.0",
    &hdr_func_output,
    nullptr,
    &hdr_func_get_config_text,
    &hdr_func_load_project_config,
    &hdr_func_save_project_config
};

}
