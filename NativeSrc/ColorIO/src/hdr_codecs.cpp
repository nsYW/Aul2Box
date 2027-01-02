#include "hdr_codecs.hpp"
#include "exr_zlib.hpp"

#include <set>

namespace scio {

namespace {

constexpr uint64_t kMaxHdrFileBytes = 512ULL * 1024ULL * 1024ULL;
constexpr uint32_t kExrMagic        = 0x01312F76u;

struct ScopedWinHandle {
    HANDLE h = INVALID_HANDLE_VALUE;
    explicit ScopedWinHandle(HANDLE handle) noexcept : h(handle) {}
    ~ScopedWinHandle() {
        if (h != INVALID_HANDLE_VALUE && h != nullptr) {
            CloseHandle(h);
        }
    }
    ScopedWinHandle(const ScopedWinHandle&) = delete;
    ScopedWinHandle& operator=(const ScopedWinHandle&) = delete;
    bool valid() const noexcept { return h != INVALID_HANDLE_VALUE && h != nullptr; }
};

bool read_entire_file_w(LPCWSTR path, std::vector<uint8_t>& out) {
    out.clear();
    if (!path || path[0] == L'\0') return false;
    ScopedWinHandle file(CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!file.valid()) return false;

    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(file.h, &sz) || sz.QuadPart <= 0 || static_cast<uint64_t>(sz.QuadPart) > kMaxHdrFileBytes) {
        return false;
    }

    const size_t total = static_cast<size_t>(sz.QuadPart);
    out.resize(total);
    size_t pos = 0;
    while (pos < total) {
        const DWORD chunk = static_cast<DWORD>((std::min)(total - pos, static_cast<size_t>(0x40000000u)));
        DWORD got = 0;
        if (!ReadFile(file.h, out.data() + pos, chunk, &got, nullptr) || got == 0) {
            out.clear();
            return false;
        }
        pos += got;
    }
    return true;
}

bool write_entire_file_w(LPCWSTR path, const uint8_t* data, size_t size) {
    if (!path || path[0] == L'\0' || (!data && size > 0)) return false;
    ScopedWinHandle file(CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!file.valid()) return false;

    size_t pos = 0;
    while (pos < size) {
        const DWORD chunk = static_cast<DWORD>((std::min)(size - pos, static_cast<size_t>(0x40000000u)));
        DWORD written = 0;
        if (!WriteFile(file.h, data + pos, chunk, &written, nullptr) || written != chunk) {
            return false;
        }
        pos += written;
    }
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

std::string to_lower_ascii(const std::string& s) {
    std::string out = s;
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

// OpenEXR exact byte-interleave + predictor delta (shared by RLE, ZIPS, ZIP)
void exr_reorder_and_predict(const uint8_t* raw, size_t n, std::vector<uint8_t>& tmp) {
    tmp.resize(n);
    if (n == 0) return;
    const size_t half = (n + 1u) / 2u;
    size_t i1 = 0;
    size_t i2 = half;
    for (size_t i = 0; i < n; ++i) {
        if ((i & 1u) == 0u) tmp[i1++] = raw[i];
        else                tmp[i2++] = raw[i];
    }
    for (size_t i = n - 1u; i >= 1u; --i) {
        const int d = static_cast<int>(tmp[i]) - static_cast<int>(tmp[i - 1u]) + (128 + 256);
        tmp[i] = static_cast<uint8_t>(d & 0xFF);
    }
}

void exr_unpredict_and_unreorder(std::vector<uint8_t>& tmp, uint8_t* out, size_t n) {
    if (n == 0) return;
    for (size_t i = 1u; i < n; ++i) {
        const int d = static_cast<int>(tmp[i - 1u]) + static_cast<int>(tmp[i]) - 128;
        tmp[i] = static_cast<uint8_t>(d & 0xFF);
    }
    const size_t half = (n + 1u) / 2u;
    size_t i1 = 0;
    size_t i2 = half;
    for (size_t i = 0; i < n; ++i) {
        if ((i & 1u) == 0u) out[i] = tmp[i1++];
        else                out[i] = tmp[i2++];
    }
}

size_t exr_rle_compress(const uint8_t* raw, size_t n, std::vector<uint8_t>& out) {
    out.clear();
    if (n == 0) return 0;

    std::vector<uint8_t> tmp;
    exr_reorder_and_predict(raw, n, tmp);

    out.reserve(n + (n / 127u) + 8u);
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
            if (count > in_len - src || count > out_len - dst) return false;
            std::memcpy(tmp.data() + dst, in + src, count);
            src += count;
            dst += count;
        } else {
            const size_t count = static_cast<size_t>(hdr) + 1u;
            if (src >= in_len || count > out_len - dst) return false;
            const uint8_t v = in[src++];
            std::memset(tmp.data() + dst, v, count);
            dst += count;
        }
    }
    if (dst != out_len) return false;

    exr_unpredict_and_unreorder(tmp, out, out_len);
    return true;
}

bool exr_zip_compress(const uint8_t* raw, size_t n, std::vector<uint8_t>& out) {
    out.clear();
    if (n == 0) return true;
    std::vector<uint8_t> tmp;
    exr_reorder_and_predict(raw, n, tmp);
    return exr_zlib::zlib_deflate(tmp.data(), tmp.size(), out);
}

bool exr_zip_decompress(const uint8_t* in, size_t in_len, uint8_t* out, size_t out_len) {
    if (out_len == 0) return true;
    std::vector<uint8_t> tmp(out_len);
    size_t got = 0;
    if (!exr_zlib::zlib_inflate(in, in_len, tmp.data(), out_len, &got) || got != out_len) {
        return false;
    }
    exr_unpredict_and_unreorder(tmp, out, out_len);
    return true;
}

bool exr_decompress_chunk(uint8_t compression, const uint8_t* in, size_t in_len, uint8_t* out, size_t out_len) {
    if (compression == 0u || in_len == out_len) {
        if (in_len != out_len) return false;
        if (out_len > 0) std::memcpy(out, in, out_len);
        return true;
    }
    if (compression == 1u) {
        return exr_rle_decompress(in, in_len, out, out_len);
    }
    if (compression == 2u || compression == 3u) {
        return exr_zip_decompress(in, in_len, out, out_len);
    }
    return false;
}

void exr_compress_chunk(int compression_mode, const uint8_t* raw, size_t raw_len, std::vector<uint8_t>& work, const uint8_t*& out_ptr, size_t& out_len) {
    out_ptr = raw;
    out_len = raw_len;
    if (compression_mode == 1) {
        exr_rle_compress(raw, raw_len, work);
        if (!work.empty() && work.size() < raw_len) {
            out_ptr = work.data();
            out_len = work.size();
        }
    } else if (compression_mode == 2 || compression_mode == 3) {
        if (exr_zip_compress(raw, raw_len, work) && !work.empty() && work.size() < raw_len) {
            out_ptr = work.data();
            out_len = work.size();
        }
    }
}

struct ExrChannel {
    std::string name;
    int32_t     pixel_type = 1; // 0=UINT, 1=HALF, 2=FLOAT
    int32_t     x_sampling = 1;
    int32_t     y_sampling = 1;
    size_t      bytes_per_sample() const noexcept { return (pixel_type == 1) ? 2u : 4u; }
};

struct ExrHeaderParsed {
    bool                    is_tiled    = false;
    uint8_t                 compression = 255;
    int32_t                 xmin = 0, ymin = 0, xmax = -1, ymax = -1;
    int32_t                 width = 0, height = 0;
    uint32_t                tile_w = 0, tile_h = 0;
    uint8_t                 tile_level_mode = 0;
    std::vector<ExrChannel> channels;
    size_t                  offset_table_pos = 0;
};

bool parse_exr_header(const std::vector<uint8_t>& data, ExrHeaderParsed& hdr) {
    hdr = ExrHeaderParsed{};
    if (data.size() < 32) return false;
    size_t off = 0;
    uint32_t magic = 0, ver_flags = 0;
    if (!read_le(data, off, magic) || magic != kExrMagic) return false;
    if (!read_le(data, off, ver_flags)) return false;

    // Reject deep (0x800) and multipart (0x1000); allow single-part scanline & tiled (0x200)
    if ((ver_flags & 0x1800u) != 0u) return false;
    hdr.is_tiled = (ver_flags & 0x200u) != 0u;

    bool has_data_win      = false;
    bool has_tiles         = false;
    bool header_terminated = false;

    while (off < data.size()) {
        if (data[off] == 0) {
            ++off;
            header_terminated = true;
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
            if (!hdr.channels.empty()) return false;
            size_t c = val_start;
            bool ch_terminated = false;
            while (c < val_end) {
                if (data[c] == 0) {
                    ++c;
                    ch_terminated = true;
                    break;
                }
                if (hdr.channels.size() >= 256u) return false;
                ExrChannel ch{};
                uint8_t plinear = 0;
                uint8_t reserved[3]{};
                if (!read_cstr(data, c, ch.name) ||
                    ch.name.empty() ||
                    !read_le(data, c, ch.pixel_type) ||
                    !read_le(data, c, plinear) ||
                    !read_le(data, c, reserved) ||
                    !read_le(data, c, ch.x_sampling) ||
                    !read_le(data, c, ch.y_sampling) ||
                    c > val_end) {
                    return false;
                }
                if (ch.pixel_type < 0 || ch.pixel_type > 2 || ch.x_sampling != 1 || ch.y_sampling != 1) {
                    return false;
                }
                hdr.channels.push_back(std::move(ch));
            }
            if (!ch_terminated) return false;
        } else if (attr_name == "compression" && attr_sz == 1) {
            hdr.compression = data[val_start];
        } else if (attr_name == "dataWindow" && attr_sz == 16) {
            size_t b = val_start;
            if (!read_le(data, b, hdr.xmin) || !read_le(data, b, hdr.ymin) ||
                !read_le(data, b, hdr.xmax) || !read_le(data, b, hdr.ymax)) {
                return false;
            }
            has_data_win = true;
        } else if (attr_name == "tiles" && attr_type == "tiledesc" && attr_sz == 9) {
            size_t b = val_start;
            uint8_t mode = 0;
            if (!read_le(data, b, hdr.tile_w) || !read_le(data, b, hdr.tile_h) || !read_le(data, b, mode)) {
                return false;
            }
            hdr.tile_level_mode = mode & 0x0Fu;
            has_tiles = true;
        }
        off = val_end;
    }

    if (!header_terminated || !has_data_win || hdr.channels.empty()) return false;
    if (hdr.compression > 3u) return false; // NONE(0), RLE(1), ZIPS(2), ZIP(3)
    if (hdr.is_tiled && (!has_tiles || hdr.tile_level_mode > 2u ||
        hdr.tile_w == 0 || hdr.tile_h == 0 || hdr.tile_w > kMaxTextureDim || hdr.tile_h > kMaxTextureDim)) {
        return false;
    }

    const int64_t w64 = static_cast<int64_t>(hdr.xmax) - static_cast<int64_t>(hdr.xmin) + 1;
    const int64_t h64 = static_cast<int64_t>(hdr.ymax) - static_cast<int64_t>(hdr.ymin) + 1;
    if (w64 <= 0 || h64 <= 0 || w64 > kMaxTextureDim || h64 > kMaxTextureDim) return false;
    uint64_t total_px = 0;
    if (!checked_mul_u64(static_cast<uint64_t>(w64), static_cast<uint64_t>(h64), total_px) || total_px > kMaxTexturePixels) {
        return false;
    }

    hdr.width            = static_cast<int32_t>(w64);
    hdr.height           = static_cast<int32_t>(h64);
    hdr.offset_table_pos = off;
    return true;
}

struct ExrSelectedChannels {
    int  r = -1;
    int  g = -1;
    int  b = -1;
    int  a = -1;
    int  mono = -1;
    bool is_mono = false;
};

ExrSelectedChannels select_default_rgb_channels(const std::vector<ExrChannel>& channels) {
    ExrSelectedChannels sel{};
    if (channels.empty()) return sel;
    for (size_t i = 0; i < channels.size(); ++i) {
        const std::string lo = to_lower_ascii(channels[i].name);
        if (lo == "r") sel.r = static_cast<int>(i);
        else if (lo == "g") sel.g = static_cast<int>(i);
        else if (lo == "b") sel.b = static_cast<int>(i);
        else if (lo == "a") sel.a = static_cast<int>(i);
        else if (lo == "y") sel.mono = static_cast<int>(i);
    }
    if (sel.r >= 0 || sel.g >= 0 || sel.b >= 0) return sel;
    if (sel.mono >= 0) { sel.is_mono = true; return sel; }
    // Fallback: look for ViewLayer.Combined.* or first *.R/G/B layer
    for (size_t i = 0; i < channels.size(); ++i) {
        const std::string& nm = channels[i].name;
        size_t dot = nm.rfind('.');
        if (dot != std::string::npos) {
            std::string suf = to_lower_ascii(nm.substr(dot + 1));
            if (suf == "r" || suf == "g" || suf == "b") {
                std::string prefix = to_lower_ascii(nm.substr(0, dot + 1));
                for (size_t j = 0; j < channels.size(); ++j) {
                    std::string lo = to_lower_ascii(channels[j].name);
                    if (lo == prefix + "r") sel.r = static_cast<int>(j);
                    else if (lo == prefix + "g") sel.g = static_cast<int>(j);
                    else if (lo == prefix + "b") sel.b = static_cast<int>(j);
                    else if (lo == prefix + "a") sel.a = static_cast<int>(j);
                }
                return sel;
            }
        }
    }
    sel.mono = 0;
    sel.is_mono = true;
    return sel;
}

ExrSelectedChannels select_exr_aov_channels(const std::vector<ExrChannel>& channels, const char* req_layer) {
    if (channels.empty()) return ExrSelectedChannels{};
    std::string req = req_layer ? to_lower_ascii(req_layer) : "";
    if (req.empty() || req == "rgb" || req == "rgba" || req == "beauty") {
        return select_default_rgb_channels(channels);
    }
    ExrSelectedChannels sel{};

    // Special semantic AOV aliases: Depth/Z, Normal/N, Emission, Cryptomatte
    if (req == "z" || req == "depth" || req == "depth (z)") {
        // Pass 1: exact 'Z' or 'depth' channel
        for (size_t i = 0; i < channels.size(); ++i) {
            std::string lo = to_lower_ascii(channels[i].name);
            if (lo == "z" || lo == "depth" || lo == "depth.z" || lo == "depth.v" || lo == "zdepth") {
                sel.mono = static_cast<int>(i);
                sel.is_mono = true;
                return sel;
            }
        }
        // Pass 2: prefixed depth layer (e.g. "ViewLayer.Depth.Z"), never matching Normal "N.Z"
        for (size_t i = 0; i < channels.size(); ++i) {
            std::string lo = to_lower_ascii(channels[i].name);
            if (lo.find("depth") != std::string::npos || lo.find("zbuf") != std::string::npos) {
                sel.mono = static_cast<int>(i);
                sel.is_mono = true;
                return sel;
            }
        }
    }

    if (req == "n" || req == "normal" || req == "normal (n)") {
        for (size_t i = 0; i < channels.size(); ++i) {
            std::string lo = to_lower_ascii(channels[i].name);
            if (lo == "n.x" || lo == "n.r" || lo == "normal.x" || lo == "normal.r" ||
                (lo.size() >= 4 && (lo.compare(lo.size() - 4, 4, ".n.x") == 0 || lo.compare(lo.size() - 4, 4, ".n.r") == 0))) {
                sel.r = static_cast<int>(i);
            } else if (lo == "n.y" || lo == "n.g" || lo == "normal.y" || lo == "normal.g" ||
                (lo.size() >= 4 && (lo.compare(lo.size() - 4, 4, ".n.y") == 0 || lo.compare(lo.size() - 4, 4, ".n.g") == 0))) {
                sel.g = static_cast<int>(i);
            } else if (lo == "n.z" || lo == "n.b" || lo == "normal.z" || lo == "normal.b" ||
                (lo.size() >= 4 && (lo.compare(lo.size() - 4, 4, ".n.z") == 0 || lo.compare(lo.size() - 4, 4, ".n.b") == 0))) {
                sel.b = static_cast<int>(i);
            }
        }
        if (sel.r >= 0 || sel.g >= 0 || sel.b >= 0) return sel;
    }

    if (req == "cryptomatte" || req == "crypto") {
        std::string first_prefix;
        for (size_t i = 0; i < channels.size(); ++i) {
            std::string lo = to_lower_ascii(channels[i].name);
            size_t dot = lo.rfind('.');
            if (lo.find("crypto") != std::string::npos && dot != std::string::npos) {
                first_prefix = lo.substr(0, dot + 1);
                break;
            }
        }
        if (!first_prefix.empty()) {
            for (size_t i = 0; i < channels.size(); ++i) {
                std::string lo = to_lower_ascii(channels[i].name);
                if (lo == first_prefix + "r") sel.r = static_cast<int>(i);
                else if (lo == first_prefix + "g") sel.g = static_cast<int>(i);
                else if (lo == first_prefix + "b") sel.b = static_cast<int>(i);
                else if (lo == first_prefix + "a") sel.a = static_cast<int>(i);
            }
            if (sel.r >= 0 || sel.g >= 0 || sel.b >= 0) return sel;
        }
    }

    if (req == "emission" || req == "emit") {
        std::string first_prefix;
        for (size_t i = 0; i < channels.size(); ++i) {
            std::string lo = to_lower_ascii(channels[i].name);
            size_t dot = lo.rfind('.');
            if ((lo.find("emit") != std::string::npos || lo.find("emission") != std::string::npos) && dot != std::string::npos) {
                first_prefix = lo.substr(0, dot + 1);
                break;
            }
        }
        if (!first_prefix.empty()) {
            for (size_t i = 0; i < channels.size(); ++i) {
                std::string lo = to_lower_ascii(channels[i].name);
                if (lo == first_prefix + "r") sel.r = static_cast<int>(i);
                else if (lo == first_prefix + "g") sel.g = static_cast<int>(i);
                else if (lo == first_prefix + "b") sel.b = static_cast<int>(i);
                else if (lo == first_prefix + "a") sel.a = static_cast<int>(i);
            }
            if (sel.r >= 0 || sel.g >= 0 || sel.b >= 0) return sel;
        }
    }

    // Generic prefix match: "<layer>.R/G/B/A" or "<layer>.X/Y/Z" or exact channel name "<layer>"
    std::string pref = req + ".";
    for (size_t i = 0; i < channels.size(); ++i) {
        std::string lo = to_lower_ascii(channels[i].name);
        if (lo == req) {
            sel.mono = static_cast<int>(i);
            sel.is_mono = true;
            return sel;
        }
        if (lo.rfind(pref, 0) == 0) {
            std::string sub = lo.substr(pref.size());
            if (sub == "r" || sub == "x" || sub == "u") sel.r = static_cast<int>(i);
            else if (sub == "g" || sub == "y" || sub == "v") sel.g = static_cast<int>(i);
            else if (sub == "b" || sub == "z" || sub == "w") sel.b = static_cast<int>(i);
            else if (sub == "a") sel.a = static_cast<int>(i);
        }
    }
    if (sel.r >= 0 || sel.g >= 0 || sel.b >= 0) return sel;

    // Fallback to default RGB
    return select_default_rgb_channels(channels);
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
    if (a <= 1e-5f) {
        r = g = b = 0.0f;
    } else if (a < 0.9999f) {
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

} // namespace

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

bool list_exr_layers(LPCWSTR path, std::vector<std::string>& out_layers) {
    out_layers.clear();
    std::vector<uint8_t> data;
    if (!read_entire_file_w(path, data)) return false;
    ExrHeaderParsed hdr{};
    if (!parse_exr_header(data, hdr)) return false;

    std::set<std::string> seen;
    bool has_root_rgb = false;
    bool has_root_z   = false;
    for (const auto& ch : hdr.channels) {
        const size_t dot = ch.name.rfind('.');
        if (dot == std::string::npos) {
            std::string lo = to_lower_ascii(ch.name);
            if (lo == "r" || lo == "g" || lo == "b" || lo == "y") has_root_rgb = true;
            else if (lo == "z") has_root_z = true;
            else if (lo != "a") seen.insert(ch.name);
        } else {
            seen.insert(ch.name.substr(0, dot));
        }
    }
    if (has_root_rgb) out_layers.emplace_back("RGB");
    if (has_root_z)   out_layers.emplace_back("Z");
    for (const auto& l : seen) {
        out_layers.push_back(l);
    }
    return !out_layers.empty();
}

bool read_exr_hf64(LPCWSTR path, HdrImageHF64& out, const char* layer_name) {
    out = HdrImageHF64{};
    std::vector<uint8_t> data;
    if (!read_entire_file_w(path, data)) return false;

    ExrHeaderParsed hdr{};
    if (!parse_exr_header(data, hdr)) return false;

    const int32_t width  = hdr.width;
    const int32_t height = hdr.height;
    const uint64_t total_px = static_cast<uint64_t>(width) * static_cast<uint64_t>(height);

    const ExrSelectedChannels sel = select_exr_aov_channels(hdr.channels, layer_name);

    HdrImageHF64 decoded{};
    decoded.width  = width;
    decoded.height = height;
    decoded.pixels.assign(static_cast<size_t>(total_px) * 4u, 0u);
    const uint16_t h_one = float_to_half_safe(1.0f);

    auto read_sample = [&](int ch_idx, const uint8_t* ch_base, int32_t x) -> uint16_t {
        if (ch_idx < 0) return 0u;
        const ExrChannel& ch = hdr.channels[static_cast<size_t>(ch_idx)];
        if (ch.pixel_type == 1) {
            uint16_t hv = 0;
            std::memcpy(&hv, ch_base + static_cast<size_t>(x) * 2u, 2u);
            return float_to_half_safe(half_to_float_safe(hv));
        }
        if (ch.pixel_type == 2) {
            float fv = 0.0f;
            std::memcpy(&fv, ch_base + static_cast<size_t>(x) * 4u, 4u);
            return float_to_half_safe(fv);
        }
        uint32_t uv = 0;
        std::memcpy(&uv, ch_base + static_cast<size_t>(x) * 4u, 4u);
        return float_to_half_safe(static_cast<float>(uv));
    };

    auto unpack_row_segment = [&](const uint8_t* line_ptr, int32_t seg_w, const std::vector<size_t>& seg_ch_off, uint16_t* dst_row, int32_t dst_x0) {
        for (int32_t x = 0; x < seg_w; ++x) {
            uint16_t* px = dst_row + static_cast<size_t>(dst_x0 + x) * 4u;
            if (!sel.is_mono && (sel.r >= 0 || sel.g >= 0 || sel.b >= 0)) {
                px[0] = (sel.r >= 0) ? read_sample(sel.r, line_ptr + seg_ch_off[static_cast<size_t>(sel.r)], x) : 0u;
                px[1] = (sel.g >= 0) ? read_sample(sel.g, line_ptr + seg_ch_off[static_cast<size_t>(sel.g)], x) : 0u;
                px[2] = (sel.b >= 0) ? read_sample(sel.b, line_ptr + seg_ch_off[static_cast<size_t>(sel.b)], x) : 0u;
                px[3] = (sel.a >= 0) ? read_sample(sel.a, line_ptr + seg_ch_off[static_cast<size_t>(sel.a)], x) : h_one;
            } else if (sel.mono >= 0) {
                uint16_t mv = read_sample(sel.mono, line_ptr + seg_ch_off[static_cast<size_t>(sel.mono)], x);
                px[0] = mv;
                px[1] = mv;
                px[2] = mv;
                px[3] = (sel.a >= 0) ? read_sample(sel.a, line_ptr + seg_ch_off[static_cast<size_t>(sel.a)], x) : h_one;
            } else {
                px[0] = 0u; px[1] = 0u; px[2] = 0u; px[3] = h_one;
            }
        }
    };

    size_t off = hdr.offset_table_pos;
    constexpr uint64_t kMaxChunkBytes = 256ULL * 1024ULL * 1024ULL;

    if (hdr.is_tiled) {
        const uint32_t num_tx = div_ceil_u32(static_cast<uint32_t>(width), hdr.tile_w);
        const uint32_t num_ty = div_ceil_u32(static_cast<uint32_t>(height), hdr.tile_h);
        uint64_t num_tiles64 = 0;
        if (!checked_mul_u64(num_tx, num_ty, num_tiles64) || num_tiles64 == 0 || num_tiles64 > 1048576ULL) {
            return false;
        }
        const size_t num_tiles_lvl0 = static_cast<size_t>(num_tiles64);
        std::vector<uint64_t> tile_offsets(num_tiles_lvl0, 0);
        for (size_t i = 0; i < num_tiles_lvl0; ++i) {
            if (!read_le(data, off, tile_offsets[i])) return false;
        }

        std::vector<uint8_t> tile_raw;
        std::vector<size_t>  ch_offs(hdr.channels.size(), 0);
        for (size_t i = 0; i < num_tiles_lvl0; ++i) {
            if (tile_offsets[i] >= static_cast<uint64_t>(data.size())) return false;
            size_t pos = static_cast<size_t>(tile_offsets[i]);
            int32_t tx = 0, ty = 0, lx = 0, ly = 0, packed_sz = 0;
            if (!read_le(data, pos, tx) || !read_le(data, pos, ty) ||
                !read_le(data, pos, lx) || !read_le(data, pos, ly) ||
                !read_le(data, pos, packed_sz)) {
                return false;
            }
            if (packed_sz < 0 || static_cast<size_t>(packed_sz) > data.size() - pos) return false;
            if (lx != 0 || ly != 0) continue; // Only decode base resolution level 0
            if (tx < 0 || ty < 0 || static_cast<uint32_t>(tx) >= num_tx || static_cast<uint32_t>(ty) >= num_ty) {
                return false;
            }

            const int32_t x0 = static_cast<int32_t>(static_cast<uint32_t>(tx) * hdr.tile_w);
            const int32_t y0 = static_cast<int32_t>(static_cast<uint32_t>(ty) * hdr.tile_h);
            const int32_t tw = (std::min)(static_cast<int32_t>(hdr.tile_w), width - x0);
            const int32_t th = (std::min)(static_cast<int32_t>(hdr.tile_h), height - y0);
            if (tw <= 0 || th <= 0) continue;

            uint64_t row_bytes64 = 0;
            for (size_t c = 0; c < hdr.channels.size(); ++c) {
                ch_offs[c] = static_cast<size_t>(row_bytes64);
                uint64_t ch_b = 0;
                if (!checked_mul_u64(static_cast<uint64_t>(tw), hdr.channels[c].bytes_per_sample(), ch_b) ||
                    ch_b > kMaxChunkBytes ||
                    row_bytes64 > kMaxChunkBytes - ch_b) {
                    return false;
                }
                row_bytes64 += ch_b;
            }
            uint64_t tile_bytes64 = 0;
            if (!checked_mul_u64(row_bytes64, static_cast<uint64_t>(th), tile_bytes64) || tile_bytes64 > kMaxChunkBytes) {
                return false;
            }
            const size_t row_bytes  = static_cast<size_t>(row_bytes64);
            const size_t tile_bytes = static_cast<size_t>(tile_bytes64);
            tile_raw.resize(tile_bytes);
            if (!exr_decompress_chunk(hdr.compression, data.data() + pos, static_cast<size_t>(packed_sz), tile_raw.data(), tile_bytes)) {
                return false;
            }

            for (int32_t ry = 0; ry < th; ++ry) {
                uint16_t* dst_row = decoded.pixels.data() + static_cast<size_t>(y0 + ry) * static_cast<size_t>(width) * 4u;
                unpack_row_segment(tile_raw.data() + static_cast<size_t>(ry) * row_bytes, tw, ch_offs, dst_row, x0);
            }
        }
        out = std::move(decoded);
        return true;
    }

    // Scanline EXR: 1 line per chunk for NONE/RLE/ZIPS, 16 lines per chunk for ZIP (compression == 3)
    const int32_t lines_per_block = (hdr.compression == 3u) ? 16 : 1;
    const int32_t num_chunks = static_cast<int32_t>(div_ceil_u32(static_cast<uint32_t>(height), static_cast<uint32_t>(lines_per_block)));

    uint64_t row_bytes64 = 0;
    std::vector<size_t> ch_offsets(hdr.channels.size(), 0);
    for (size_t i = 0; i < hdr.channels.size(); ++i) {
        ch_offsets[i] = static_cast<size_t>(row_bytes64);
        uint64_t ch_b = 0;
        if (!checked_mul_u64(static_cast<uint64_t>(width), hdr.channels[i].bytes_per_sample(), ch_b) ||
            ch_b > kMaxChunkBytes ||
            row_bytes64 > kMaxChunkBytes - ch_b) {
            return false;
        }
        row_bytes64 += ch_b;
    }
    const size_t row_bytes = static_cast<size_t>(row_bytes64);

    std::vector<uint64_t> chunk_offsets(static_cast<size_t>(num_chunks), 0);
    for (int32_t c = 0; c < num_chunks; ++c) {
        if (!read_le(data, off, chunk_offsets[static_cast<size_t>(c)])) return false;
    }

    std::vector<uint8_t> block_raw;
    for (int32_t c = 0; c < num_chunks; ++c) {
        const uint64_t chunk_off = chunk_offsets[static_cast<size_t>(c)];
        if (chunk_off >= static_cast<uint64_t>(data.size())) return false;
        size_t pos = static_cast<size_t>(chunk_off);
        int32_t y_coord = 0, packed_sz = 0;
        if (!read_le(data, pos, y_coord) || !read_le(data, pos, packed_sz)) return false;
        if (packed_sz < 0 || static_cast<size_t>(packed_sz) > data.size() - pos) return false;

        const int64_t row0_64 = static_cast<int64_t>(y_coord) - static_cast<int64_t>(hdr.ymin);
        if (row0_64 < 0 || row0_64 >= static_cast<int64_t>(height)) return false;
        const int32_t row0 = static_cast<int32_t>(row0_64);
        const int32_t nlines = (std::min)(lines_per_block, height - row0);

        uint64_t block_bytes64 = 0;
        if (!checked_mul_u64(row_bytes64, static_cast<uint64_t>(nlines), block_bytes64) || block_bytes64 > kMaxChunkBytes) {
            return false;
        }
        const size_t block_bytes = static_cast<size_t>(block_bytes64);
        block_raw.resize(block_bytes);
        if (!exr_decompress_chunk(hdr.compression, data.data() + pos, static_cast<size_t>(packed_sz), block_raw.data(), block_bytes)) {
            return false;
        }

        for (int32_t ly = 0; ly < nlines; ++ly) {
            uint16_t* dst_row = decoded.pixels.data() + static_cast<size_t>(row0 + ly) * static_cast<size_t>(width) * 4u;
            unpack_row_segment(block_raw.data() + static_cast<size_t>(ly) * row_bytes, width, ch_offsets, dst_row, 0);
        }
    }
    out = std::move(decoded);
    return true;
}

bool write_exr_hf64(LPCWSTR path, int width, int height, const uint16_t* hf64_rgba, int compression_mode, bool half_float) {
    if (!path || !hf64_rgba || width <= 0 || height <= 0 ||
        width > static_cast<int>(kMaxTextureDim) || height > static_cast<int>(kMaxTextureDim)) {
        return false;
    }
    uint64_t total_px = 0;
    if (!checked_mul_u64(static_cast<uint64_t>(width), static_cast<uint64_t>(height), total_px) || total_px > kMaxTexturePixels) {
        return false;
    }

    const int comp = clamp_i(compression_mode, 0, 3);
    const int lines_per_block = (comp == 3) ? 16 : 1;
    const int num_chunks = static_cast<int>(div_ceil_u32(static_cast<uint32_t>(height), static_cast<uint32_t>(lines_per_block)));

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

    const uint8_t comp_b = static_cast<uint8_t>(comp);
    append_exr_attr(out, "compression", "compression", &comp_b, 1u);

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
    out.resize(offset_table_pos + static_cast<size_t>(num_chunks) * sizeof(uint64_t), 0u);

    const size_t bps       = half_float ? 2u : 4u;
    const size_t ch_bytes  = static_cast<size_t>(width) * bps;
    const size_t row_bytes = ch_bytes * 4u;
    std::vector<uint8_t> block_raw;
    std::vector<uint8_t> comp_buf;

    static constexpr int kSrcChan[4] = { 3, 2, 1, 0 }; // A, B, G, R

    for (int ci = 0; ci < num_chunks; ++ci) {
        const int y0     = ci * lines_per_block;
        const int nlines = (std::min)(lines_per_block, height - y0);
        const size_t blk_bytes = row_bytes * static_cast<size_t>(nlines);
        block_raw.resize(blk_bytes);

        for (int ly = 0; ly < nlines; ++ly) {
            const uint16_t* src_row = hf64_rgba + static_cast<size_t>(y0 + ly) * static_cast<size_t>(width) * 4u;
            uint8_t* dst_line = block_raw.data() + static_cast<size_t>(ly) * row_bytes;
            for (int c = 0; c < 4; ++c) {
                const int sc = kSrcChan[c];
                uint8_t* dst_ch = dst_line + static_cast<size_t>(c) * ch_bytes;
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
        }

        const uint64_t chunk_off = static_cast<uint64_t>(out.size());
        std::memcpy(out.data() + offset_table_pos + static_cast<size_t>(ci) * sizeof(uint64_t), &chunk_off, sizeof(uint64_t));

        const uint8_t* payload_ptr = nullptr;
        size_t         payload_sz  = 0;
        exr_compress_chunk(comp, block_raw.data(), blk_bytes, comp_buf, payload_ptr, payload_sz);

        append_le<int32_t>(out, static_cast<int32_t>(y0));
        append_le<int32_t>(out, static_cast<int32_t>(payload_sz));
        out.insert(out.end(), payload_ptr, payload_ptr + payload_sz);
    }

    return write_entire_file_w(path, out.data(), out.size());
}

bool write_exr_hf64_tiled(LPCWSTR path, int width, int height, const uint16_t* hf64_rgba, int compression_mode, uint32_t tile_w, uint32_t tile_h, bool half_float) {
    if (!path || !hf64_rgba || width <= 0 || height <= 0 ||
        width > static_cast<int>(kMaxTextureDim) || height > static_cast<int>(kMaxTextureDim) ||
        tile_w == 0 || tile_h == 0 || tile_w > kMaxTextureDim || tile_h > kMaxTextureDim) {
        return false;
    }
    uint64_t total_px = 0;
    if (!checked_mul_u64(static_cast<uint64_t>(width), static_cast<uint64_t>(height), total_px) || total_px > kMaxTexturePixels) {
        return false;
    }
    const int comp = clamp_i(compression_mode, 0, 3);
    const uint32_t num_tx = div_ceil_u32(static_cast<uint32_t>(width), tile_w);
    const uint32_t num_ty = div_ceil_u32(static_cast<uint32_t>(height), tile_h);
    uint64_t num_tiles64 = 0;
    if (!checked_mul_u64(num_tx, num_ty, num_tiles64) || num_tiles64 == 0 || num_tiles64 > 1048576ULL) {
        return false;
    }
    const size_t num_tiles = static_cast<size_t>(num_tiles64);

    std::vector<uint8_t> out;
    append_le<uint32_t>(out, kExrMagic);
    append_le<uint32_t>(out, 2u | 0x200u); // version 2 + tiled bit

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
    const uint8_t comp_b = static_cast<uint8_t>(comp);
    append_exr_attr(out, "compression", "compression", &comp_b, 1u);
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
    {
        uint8_t td[9]{};
        std::memcpy(td + 0, &tile_w, 4);
        std::memcpy(td + 4, &tile_h, 4);
        td[8] = 0u; // ONE_LEVEL
        append_exr_attr(out, "tiles", "tiledesc", td, 9u);
    }
    out.push_back(0u);

    const size_t offset_table_pos = out.size();
    out.resize(offset_table_pos + num_tiles * sizeof(uint64_t), 0u);

    const size_t bps = half_float ? 2u : 4u;
    static constexpr int kSrcChan[4] = { 3, 2, 1, 0 };
    std::vector<uint8_t> tile_raw, comp_buf;
    size_t ti = 0;

    for (uint32_t ty = 0; ty < num_ty; ++ty) {
        for (uint32_t tx = 0; tx < num_tx; ++tx) {
            const int x0 = static_cast<int>(tx * tile_w);
            const int y0 = static_cast<int>(ty * tile_h);
            const int tw = (std::min)(static_cast<int>(tile_w), width - x0);
            const int th = (std::min)(static_cast<int>(tile_h), height - y0);
            const size_t ch_b  = static_cast<size_t>(tw) * bps;
            const size_t row_b = ch_b * 4u;
            const size_t tot_b = row_b * static_cast<size_t>(th);
            tile_raw.resize(tot_b);

            for (int ry = 0; ry < th; ++ry) {
                const uint16_t* src_row = hf64_rgba + static_cast<size_t>(y0 + ry) * static_cast<size_t>(width) * 4u;
                uint8_t* dst_line = tile_raw.data() + static_cast<size_t>(ry) * row_b;
                for (int c = 0; c < 4; ++c) {
                    const int sc = kSrcChan[c];
                    uint8_t* dst_ch = dst_line + static_cast<size_t>(c) * ch_b;
                    for (int rx = 0; rx < tw; ++rx) {
                        const uint16_t raw_h = src_row[static_cast<size_t>(x0 + rx) * 4u + static_cast<size_t>(sc)];
                        if (half_float) {
                            uint16_t hv = float_to_half_safe(half_to_float_safe(raw_h));
                            std::memcpy(dst_ch + static_cast<size_t>(rx) * 2u, &hv, 2u);
                        } else {
                            float fv = half_to_float_safe(raw_h);
                            std::memcpy(dst_ch + static_cast<size_t>(rx) * 4u, &fv, 4u);
                        }
                    }
                }
            }

            const uint64_t chunk_off = static_cast<uint64_t>(out.size());
            std::memcpy(out.data() + offset_table_pos + ti * sizeof(uint64_t), &chunk_off, sizeof(uint64_t));
            ++ti;

            const uint8_t* payload_ptr = nullptr;
            size_t payload_sz = 0;
            exr_compress_chunk(comp, tile_raw.data(), tot_b, comp_buf, payload_ptr, payload_sz);

            append_le<int32_t>(out, static_cast<int32_t>(tx));
            append_le<int32_t>(out, static_cast<int32_t>(ty));
            append_le<int32_t>(out, 0);
            append_le<int32_t>(out, 0);
            append_le<int32_t>(out, static_cast<int32_t>(payload_sz));
            out.insert(out.end(), payload_ptr, payload_ptr + payload_sz);
        }
    }
    return write_entire_file_w(path, out.data(), out.size());
}

bool write_exr_multilayer(LPCWSTR path, int width, int height, const std::vector<ExrLayerChannelWrite>& channels, int compression_mode) {
    if (!path || width <= 0 || height <= 0 ||
        width > static_cast<int>(kMaxTextureDim) || height > static_cast<int>(kMaxTextureDim) ||
        channels.empty() || channels.size() > 256u) {
        return false;
    }
    uint64_t total_px64 = 0;
    if (!checked_mul_u64(static_cast<uint64_t>(width), static_cast<uint64_t>(height), total_px64) || total_px64 > kMaxTexturePixels) {
        return false;
    }
    const size_t total_px = static_cast<size_t>(total_px64);

    // OpenEXR spec requires channels sorted lexicographically by ASCII name
    std::vector<size_t> order(channels.size());
    for (size_t i = 0; i < channels.size(); ++i) {
        if (channels[i].name.empty() || channels[i].samples.size() < total_px) return false;
        order[i] = i;
    }
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        return channels[a].name < channels[b].name;
    });

    const int comp = clamp_i(compression_mode, 0, 3);
    const int lines_per_block = (comp == 3) ? 16 : 1;
    const int num_chunks = static_cast<int>(div_ceil_u32(static_cast<uint32_t>(height), static_cast<uint32_t>(lines_per_block)));

    std::vector<uint8_t> out;
    append_le<uint32_t>(out, kExrMagic);
    append_le<uint32_t>(out, 2u);

    size_t row_bytes = 0;
    std::vector<size_t> ch_offs(order.size(), 0);
    {
        std::vector<uint8_t> chlist;
        for (size_t idx = 0; idx < order.size(); ++idx) {
            const auto& ch = channels[order[idx]];
            ch_offs[idx] = row_bytes;
            const size_t bps = ch.half_float ? 2u : 4u;
            row_bytes += static_cast<size_t>(width) * bps;

            append_cstr(chlist, ch.name.c_str());
            append_le<int32_t>(chlist, ch.half_float ? 1 : 2);
            chlist.push_back(0u);
            chlist.push_back(0u); chlist.push_back(0u); chlist.push_back(0u);
            append_le<int32_t>(chlist, 1);
            append_le<int32_t>(chlist, 1);
        }
        chlist.push_back(0u);
        append_exr_attr(out, "channels", "chlist", chlist.data(), static_cast<uint32_t>(chlist.size()));
    }

    const uint8_t comp_b = static_cast<uint8_t>(comp);
    append_exr_attr(out, "compression", "compression", &comp_b, 1u);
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
    out.resize(offset_table_pos + static_cast<size_t>(num_chunks) * sizeof(uint64_t), 0u);

    std::vector<uint8_t> block_raw, comp_buf;
    for (int ci = 0; ci < num_chunks; ++ci) {
        const int y0     = ci * lines_per_block;
        const int nlines = (std::min)(lines_per_block, height - y0);
        const size_t blk_bytes = row_bytes * static_cast<size_t>(nlines);
        block_raw.resize(blk_bytes);

        for (int ly = 0; ly < nlines; ++ly) {
            uint8_t* dst_line = block_raw.data() + static_cast<size_t>(ly) * row_bytes;
            const size_t row_px = static_cast<size_t>(y0 + ly) * static_cast<size_t>(width);
            for (size_t idx = 0; idx < order.size(); ++idx) {
                const auto& ch = channels[order[idx]];
                uint8_t* dst_ch = dst_line + ch_offs[idx];
                if (ch.half_float) {
                    for (int x = 0; x < width; ++x) {
                        uint16_t hv = float_to_half_safe(ch.samples[row_px + static_cast<size_t>(x)]);
                        std::memcpy(dst_ch + static_cast<size_t>(x) * 2u, &hv, 2u);
                    }
                } else {
                    for (int x = 0; x < width; ++x) {
                        float fv = ch.samples[row_px + static_cast<size_t>(x)];
                        if (!std::isfinite(fv)) fv = 0.0f;
                        std::memcpy(dst_ch + static_cast<size_t>(x) * 4u, &fv, 4u);
                    }
                }
            }
        }

        const uint64_t chunk_off = static_cast<uint64_t>(out.size());
        std::memcpy(out.data() + offset_table_pos + static_cast<size_t>(ci) * sizeof(uint64_t), &chunk_off, sizeof(uint64_t));

        const uint8_t* payload_ptr = nullptr;
        size_t payload_sz = 0;
        exr_compress_chunk(comp, block_raw.data(), blk_bytes, comp_buf, payload_ptr, payload_sz);

        append_le<int32_t>(out, static_cast<int32_t>(y0));
        append_le<int32_t>(out, static_cast<int32_t>(payload_sz));
        out.insert(out.end(), payload_ptr, payload_ptr + payload_sz);
    }
    return write_entire_file_w(path, out.data(), out.size());
}

bool read_hdr_rgbe_hf64(LPCWSTR path, HdrImageHF64& out) {
    out = HdrImageHF64{};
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
    if ((s0 != '+' && s0 != '-') || (s1 != '+' && s1 != '-')) return false;
    if ((a0 != 'Y' && a0 != 'y') || (a1 != 'X' && a1 != 'x')) return false;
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

    HdrImageHF64 decoded{};
    decoded.width  = width;
    decoded.height = height;
    decoded.pixels.assign(static_cast<size_t>(total_px) * 4u, 0u);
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
                        if (pos >= data.size() || cnt > width - x) return false;
                        const uint8_t val = data[pos++];
                        for (int32_t k = 0; k < cnt; ++k) {
                            scan[static_cast<size_t>(x++) * 4u + static_cast<size_t>(ch)] = val;
                        }
                    } else {
                        const int32_t cnt = static_cast<int32_t>(code);
                        if (cnt == 0 || static_cast<size_t>(cnt) > data.size() - pos || cnt > width - x) return false;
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
                    if (cnt <= 0 || cnt > width - x) return false;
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
        uint16_t* dst_row = decoded.pixels.data() + static_cast<size_t>(dst_y) * static_cast<size_t>(width) * 4u;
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
    out = std::move(decoded);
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
    if (hlen <= 0 || static_cast<size_t>(hlen) >= sizeof(header)) return false;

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
    out = HdrImageHF64{};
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

    char* w_end = nullptr;
    char* h_end = nullptr;
    char* s_end = nullptr;
    const long  w_long = std::strtol(tok_w.c_str(), &w_end, 10);
    const long  h_long = std::strtol(tok_h.c_str(), &h_end, 10);
    const float scale  = std::strtof(tok_scale.c_str(), &s_end);
    if (w_end == tok_w.c_str() || *w_end != '\0' ||
        h_end == tok_h.c_str() || *h_end != '\0' ||
        s_end == tok_scale.c_str() || *s_end != '\0') {
        return false;
    }
    if (w_long <= 0 || h_long <= 0 || w_long > static_cast<long>(kMaxTextureDim) || h_long > static_cast<long>(kMaxTextureDim)) {
        return false;
    }
    const int32_t width  = static_cast<int32_t>(w_long);
    const int32_t height = static_cast<int32_t>(h_long);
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
    if (hlen <= 0 || static_cast<size_t>(hlen) >= sizeof(header)) return false;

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
    const ProjectColorPrefs prefs = get_project_prefs();
    const char* layer = prefs.exr_aov_layer.empty() ? nullptr : prefs.exr_aov_layer.c_str();
    HdrFileFormat fmt = detect_hdr_format_from_path(path);
    if (fmt == HdrFileFormat::OpenEXR)          return read_exr_hf64(path, out, layer);
    if (fmt == HdrFileFormat::RadianceHDR)      return read_hdr_rgbe_hf64(path, out);
    if (fmt == HdrFileFormat::PortableFloatMap) return read_pfm_hf64(path, out);
    if (read_exr_hf64(path, out, layer)) return true;
    if (read_hdr_rgbe_hf64(path, out))   return true;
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
            ok = write_exr_hf64(oip->savefile, oip->w, oip->h, hf64, prefs.exr_compression, prefs.exr_half_float);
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
        if (prefs.exr_compression == 3) {
            return prefs.exr_half_float
                ? L"HF64 Linear HDR | EXR: ZIP16 HALF16 | HDR: Adaptive RGBE | PFM: FP32"
                : L"HF64 Linear HDR | EXR: ZIP16 FLOAT32 | HDR: Adaptive RGBE | PFM: FP32";
        }
        if (prefs.exr_compression == 2) {
            return prefs.exr_half_float
                ? L"HF64 Linear HDR | EXR: ZIPS HALF16 | HDR: Adaptive RGBE | PFM: FP32"
                : L"HF64 Linear HDR | EXR: ZIPS FLOAT32 | HDR: Adaptive RGBE | PFM: FP32";
        }
        if (prefs.exr_compression == 1) {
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
            prefs.exr_compression = clamp_i(std::atoi(s), 0, 3);
        }
        if (LPCSTR s = project->get_param_string("exr_half_float")) {
            prefs.exr_half_float = (std::atoi(s) != 0);
        }
        if (LPCSTR s = project->get_param_string("exr_aov_layer")) {
            if (s[0] != '\0') prefs.exr_aov_layer = s;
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
        char cbuf[16];
        std::snprintf(cbuf, sizeof(cbuf), "%d", clamp_i(prefs.exr_compression, 0, 3));
        project->set_param_string("exr_compression", cbuf);
        project->set_param_string("exr_half_float",  prefs.exr_half_float ? "1" : "0");
        project->set_param_string("exr_aov_layer",   prefs.exr_aov_layer.empty() ? "RGB" : prefs.exr_aov_layer.c_str());
        return true;
    } catch (...) {
        return false;
    }
}

} // namespace

INPUT_PLUGIN_TABLE g_hdr_input_table = {
    INPUT_PLUGIN_TABLE::FLAG_VIDEO | INPUT_PLUGIN_TABLE::FLAG_CONCURRENT,
    L"ColorIO Native HDR Image Reader (EXR ZIP/Tiled/AOV, HDR, PFM)",
    L"HDR Image (*.exr;*.hdr;*.pic;*.pfm)\0*.exr;*.hdr;*.pic;*.pfm\0OpenEXR (*.exr)\0*.exr\0Radiance HDR (*.hdr;*.pic)\0*.hdr;*.pic\0Portable FloatMap (*.pfm)\0*.pfm\0",
    L"ColorIO Zero-Dependency Native HF64 Linear HDR Reader (EXR NONE/RLE/ZIPS/ZIP + Tiled + Multi-Layer AOV / HDR / PFM) v1.0.0",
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
    L"ColorIO Native HDR Image Exporter (EXR ZIP/ZIPS/RLE, HDR, PFM)",
    L"OpenEXR (*.exr)\0*.exr\0Radiance HDR (*.hdr)\0*.hdr\0Portable FloatMap (*.pfm)\0*.pfm\0HDR Image (*.exr;*.hdr;*.pfm)\0*.exr;*.hdr;*.pfm\0",
    L"ColorIO Zero-Dependency Native HF64 Linear HDR Still Exporter (EXR NONE/RLE/ZIPS/ZIP / HDR / PFM) v1.0.0",
    &hdr_func_output,
    nullptr,
    &hdr_func_get_config_text,
    &hdr_func_load_project_config,
    &hdr_func_save_project_config
};

} // namespace scio
