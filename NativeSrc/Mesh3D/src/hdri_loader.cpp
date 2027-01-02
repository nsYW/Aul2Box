#include "hdri_loader.hpp"

namespace mesh3d {

namespace {

constexpr uint32_t kMaxHdriDim = 8192u;
constexpr uint32_t kExrMagic   = 0x01312F76u;

inline uint16_t float_to_half_hdr(float f) noexcept {
    if (!std::isfinite(f) || f < 0.0f) f = 0.0f;
    f = (std::min)(f, 65000.0f);
    uint32_t x = 0;
    std::memcpy(&x, &f, sizeof(x));
    const uint32_t sign = (x >> 16) & 0x8000u;
    const uint32_t exp  = (x >> 23) & 0xFFu;
    uint32_t mant       = x & 0x7FFFFFu;
    if (exp == 0xFFu) return static_cast<uint16_t>(sign | 0x7BFFu);
    int new_exp = static_cast<int>(exp) - 127 + 15;
    if (new_exp >= 31) return static_cast<uint16_t>(sign | 0x7BFFu);
    if (new_exp <= 0) {
        if (new_exp < -10) return static_cast<uint16_t>(sign);
        mant |= 0x800000u;
        const uint32_t shift = static_cast<uint32_t>(14 - new_exp);
        return static_cast<uint16_t>(sign | (mant >> shift));
    }
    return static_cast<uint16_t>(sign | (static_cast<uint32_t>(new_exp) << 10) | (mant >> 13));
}

inline float half_to_float_hdr(uint16_t h) noexcept {
    const uint32_t sign = static_cast<uint32_t>(h & 0x8000u) << 16;
    uint32_t exp        = (h >> 10) & 0x1Fu;
    uint32_t mant       = h & 0x03FFu;
    uint32_t out        = 0;
    if (exp == 0u) {
        if (mant == 0u) out = sign;
        else {
            exp = 127u - 14u;
            while ((mant & 0x0400u) == 0u) { mant <<= 1; --exp; }
            mant &= 0x03FFu;
            out = sign | (exp << 23) | (mant << 13);
        }
    } else if (exp == 31u) {
        return 0.0f;
    } else {
        out = sign | ((exp + 127u - 15u) << 23) | (mant << 13);
    }
    float f = 0.0f;
    std::memcpy(&f, &out, sizeof(f));
    return std::isfinite(f) ? f : 0.0f;
}

// Self-contained RFC-1950/1951 inflate for OpenEXR ZIPS/ZIP HDRIs
struct InflateBR {
    const uint8_t* data = nullptr;
    size_t         size = 0;
    size_t         pos  = 0;
    uint64_t       buf  = 0;
    int            cnt  = 0;

    bool bits(int n, uint32_t& out) noexcept {
        if (n == 0) { out = 0; return true; }
        while (cnt < n) {
            if (pos >= size) return false;
            buf |= static_cast<uint64_t>(data[pos++]) << cnt;
            cnt += 8;
        }
        out = static_cast<uint32_t>(buf & ((1ULL << n) - 1ULL));
        buf >>= n;
        cnt -= n;
        return true;
    }
    bool bit(uint32_t& out) noexcept {
        if (cnt == 0) {
            if (pos >= size) return false;
            buf = data[pos++];
            cnt = 8;
        }
        out = static_cast<uint32_t>(buf & 1ULL);
        buf >>= 1;
        --cnt;
        return true;
    }
    void align() noexcept { int d = cnt & 7; buf >>= d; cnt -= d; }
    bool bytes(uint8_t* dst, size_t n) noexcept {
        align();
        while (n > 0 && cnt >= 8) {
            *dst++ = static_cast<uint8_t>(buf & 0xFFu);
            buf >>= 8; cnt -= 8; --n;
        }
        if (n > size - pos) return false;
        if (n > 0) { std::memcpy(dst, data + pos, n); pos += n; }
        return true;
    }
};

struct InflateHuff {
    std::array<uint16_t, 16> count{};
    std::vector<uint16_t>    syms;
    bool build(const uint8_t* lens, size_t n) {
        count.fill(0);
        for (size_t i = 0; i < n; ++i) { if (lens[i] > 15) return false; ++count[lens[i]]; }
        if (count[0] == n) { syms.clear(); return true; }
        int left = 1;
        for (int l = 1; l <= 15; ++l) { left = (left << 1) - count[l]; if (left < 0) return false; }
        std::array<uint16_t, 16> offs{};
        uint16_t tot = 0;
        for (int l = 1; l <= 15; ++l) { offs[l] = tot; tot = static_cast<uint16_t>(tot + count[l]); }
        syms.assign(tot, 0);
        for (size_t i = 0; i < n; ++i) if (lens[i]) syms[offs[lens[i]]++] = static_cast<uint16_t>(i);
        return true;
    }
    bool dec(InflateBR& br, uint32_t& out) const noexcept {
        int code = 0, first = 0, idx = 0;
        for (int l = 1; l <= 15; ++l) {
            uint32_t b = 0;
            if (!br.bit(b)) return false;
            code |= static_cast<int>(b);
            int c = count[l];
            if (code - c < first) {
                int i = idx + (code - first);
                if (i < 0 || static_cast<size_t>(i) >= syms.size()) return false;
                out = syms[static_cast<size_t>(i)];
                return true;
            }
            idx += c; first = (first + c) << 1; code <<= 1;
        }
        return false;
    }
};

bool zlib_inflate_exr(const uint8_t* in, size_t in_len, uint8_t* out, size_t out_len) {
    if (!in || in_len < 6) return false;
    if ((in[0] & 0x0Fu) != 8u || (((static_cast<uint32_t>(in[0]) << 8u) | in[1]) % 31u) != 0u || (in[1] & 0x20u)) return false;

    static constexpr uint16_t kLB[29] = { 3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258 };
    static constexpr uint8_t  kLE[29] = { 0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0 };
    static constexpr uint16_t kDB[30] = { 1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577 };
    static constexpr uint8_t  kDE[30] = { 0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13 };
    static constexpr uint8_t  kCO[19] = { 16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15 };

    InflateBR br{ in + 2, in_len - 2, 0, 0, 0 };
    size_t dst = 0;
    InflateHuff flit, fdist;
    bool fready = false;

    uint32_t bfinal = 0;
    do {
        uint32_t btype = 0;
        if (!br.bit(bfinal) || !br.bits(2, btype)) return false;
        if (btype == 0u) {
            uint8_t h[4]{};
            if (!br.bytes(h, 4)) return false;
            uint16_t l = static_cast<uint16_t>(h[0] | (h[1] << 8));
            uint16_t nl = static_cast<uint16_t>(h[2] | (h[3] << 8));
            if (static_cast<uint16_t>(l ^ 0xFFFFu) != nl || dst + l > out_len) return false;
            if (l && !br.bytes(out + dst, l)) return false;
            dst += l;
        } else if (btype == 1u || btype == 2u) {
            const InflateHuff* lt = nullptr;
            const InflateHuff* dt = nullptr;
            InflateHuff dlit, ddist;
            if (btype == 1u) {
                if (!fready) {
                    uint8_t ll[288]; for (int i = 0; i <= 143; ++i) ll[i] = 8; for (int i = 144; i <= 255; ++i) ll[i] = 9;
                    for (int i = 256; i <= 279; ++i) ll[i] = 7; for (int i = 280; i <= 287; ++i) ll[i] = 8;
                    uint8_t dl[32]; for (int i = 0; i < 32; ++i) dl[i] = 5;
                    if (!flit.build(ll, 288) || !fdist.build(dl, 32)) return false;
                    fready = true;
                }
                lt = &flit; dt = &fdist;
            } else {
                uint32_t hl = 0, hd = 0, hc = 0;
                if (!br.bits(5, hl) || !br.bits(5, hd) || !br.bits(4, hc)) return false;
                hl += 257; hd += 1; hc += 4;
                if (hl > 286 || hd > 30) return false;
                uint8_t cl[19]{};
                for (uint32_t i = 0; i < hc; ++i) { uint32_t v = 0; if (!br.bits(3, v)) return false; cl[kCO[i]] = static_cast<uint8_t>(v); }
                InflateHuff ct; if (!ct.build(cl, 19)) return false;
                std::vector<uint8_t> lens(hl + hd, 0);
                size_t k = 0;
                while (k < lens.size()) {
                    uint32_t s = 0; if (!ct.dec(br, s)) return false;
                    if (s < 16u) lens[k++] = static_cast<uint8_t>(s);
                    else if (s == 16u) { uint32_t r = 0; if (k == 0 || !br.bits(2, r) || k + r + 3 > lens.size()) return false; uint8_t p = lens[k - 1]; for (uint32_t j = 0; j < r + 3; ++j) lens[k++] = p; }
                    else if (s == 17u) { uint32_t r = 0; if (!br.bits(3, r) || k + r + 3 > lens.size()) return false; k += r + 3; }
                    else if (s == 18u) { uint32_t r = 0; if (!br.bits(7, r) || k + r + 11 > lens.size()) return false; k += r + 11; }
                    else return false;
                }
                if (!dlit.build(lens.data(), hl) || !ddist.build(lens.data() + hl, hd)) return false;
                lt = &dlit; dt = &ddist;
            }
            for (;;) {
                uint32_t s = 0; if (!lt->dec(br, s)) return false;
                if (s < 256u) { if (dst >= out_len) return false; out[dst++] = static_cast<uint8_t>(s); }
                else if (s == 256u) break;
                else if (s <= 285u) {
                    uint32_t li = s - 257u, le = 0; if (!br.bits(kLE[li], le)) return false;
                    size_t mlen = kLB[li] + le;
                    uint32_t ds = 0, de = 0; if (!dt->dec(br, ds) || ds >= 30u || !br.bits(kDE[ds], de)) return false;
                    size_t dist = kDB[ds] + de;
                    if (dist == 0 || dist > dst || dst + mlen > out_len) return false;
                    for (size_t j = 0; j < mlen; ++j) { out[dst] = out[dst - dist]; ++dst; }
                } else return false;
            }
        } else return false;
    } while (bfinal == 0u);
    return dst == out_len;
}

bool decode_radiance_hdr(const std::vector<uint8_t>& data, HdriImageFP16& out) {
    if (data.size() < 20) return false;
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
            if (std::isfinite(e) && e > 1e-6 && e < 1e6) exposure = std::clamp(exposure * e, 1e-12, 1e12);
        }
    }

    if (!read_line(line)) return false;
    char s0 = 0, a0 = 0, s1 = 0, a1 = 0;
    int d0 = 0, d1 = 0;
    if (sscanf_s(line.c_str(), " %c%c %d %c%c %d", &s0, 1u, &a0, 1u, &d0, &s1, 1u, &a1, 1u, &d1) != 6) return false;
    if (!((a0 == 'Y' || a0 == 'y') && (a1 == 'X' || a1 == 'x'))) return false;

    const int32_t height = d0, width = d1;
    if (width <= 0 || height <= 0 || static_cast<uint32_t>(width) > kMaxHdriDim || static_cast<uint32_t>(height) > kMaxHdriDim) return false;
    const bool flip_y = (s0 == '+');
    const bool flip_x = (s1 == '-');

    out.width  = static_cast<uint32_t>(width);
    out.height = static_cast<uint32_t>(height);
    out.rgba16f.assign(static_cast<size_t>(width) * static_cast<size_t>(height) * 4u, 0u);
    const uint16_t h_one = float_to_half_hdr(1.0f);
    const float inv_exp  = static_cast<float>(1.0 / exposure);

    std::vector<uint8_t> scan(static_cast<size_t>(width) * 4u);
    for (int32_t sy = 0; sy < height; ++sy) {
        if (pos + 4 > data.size()) return false;
        const bool adaptive_rle = (width >= 8 && width <= 32767) && (data[pos] == 2u && data[pos + 1] == 2u && (data[pos + 2] & 0x80u) == 0u);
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
                        for (int32_t k = 0; k < cnt; ++k) scan[static_cast<size_t>(x++) * 4u + static_cast<size_t>(ch)] = val;
                    } else {
                        const int32_t cnt = static_cast<int32_t>(code);
                        if (cnt == 0 || pos + static_cast<size_t>(cnt) > data.size() || x + cnt > width) return false;
                        for (int32_t k = 0; k < cnt; ++k) scan[static_cast<size_t>(x++) * 4u + static_cast<size_t>(ch)] = data[pos++];
                    }
                }
            }
        } else {
            int32_t x = 0, rshift = 0;
            while (x < width) {
                if (pos + 4 > data.size()) return false;
                uint8_t p[4] = { data[pos], data[pos + 1], data[pos + 2], data[pos + 3] };
                pos += 4;
                if (p[0] == 1u && p[1] == 1u && p[2] == 1u && x > 0) {
                    if (rshift >= 24) return false;
                    const int32_t cnt = static_cast<int32_t>(p[3]) << rshift;
                    if (cnt <= 0 || x + cnt > width) return false;
                    const uint8_t* prev = &scan[static_cast<size_t>(x - 1) * 4u];
                    for (int32_t k = 0; k < cnt; ++k) std::memcpy(&scan[static_cast<size_t>(x++) * 4u], prev, 4u);
                    rshift += 8;
                } else {
                    std::memcpy(&scan[static_cast<size_t>(x++) * 4u], p, 4u);
                    rshift = 0;
                }
            }
        }

        const int32_t dst_y = flip_y ? (height - 1 - sy) : sy;
        uint16_t* dst_row = out.rgba16f.data() + static_cast<size_t>(dst_y) * static_cast<size_t>(width) * 4u;
        for (int32_t x = 0; x < width; ++x) {
            const int32_t dst_x = flip_x ? (width - 1 - x) : x;
            const uint8_t* rgbe = &scan[static_cast<size_t>(x) * 4u];
            float r = 0.0f, g = 0.0f, b = 0.0f;
            if (rgbe[3] != 0u) {
                const float f = std::ldexp(1.0f, static_cast<int>(rgbe[3]) - (128 + 8)) * inv_exp;
                r = static_cast<float>(rgbe[0]) * f;
                g = static_cast<float>(rgbe[1]) * f;
                b = static_cast<float>(rgbe[2]) * f;
            }
            dst_row[dst_x * 4 + 0] = float_to_half_hdr(r);
            dst_row[dst_x * 4 + 1] = float_to_half_hdr(g);
            dst_row[dst_x * 4 + 2] = float_to_half_hdr(b);
            dst_row[dst_x * 4 + 3] = h_one;
        }
    }
    out.valid = true;
    return true;
}

template <typename T>
bool read_le_v(const std::vector<uint8_t>& b, size_t& off, T& v) noexcept {
    if (off > b.size() || b.size() - off < sizeof(T)) return false;
    std::memcpy(&v, b.data() + off, sizeof(T));
    off += sizeof(T);
    return true;
}

bool read_cstr_v(const std::vector<uint8_t>& b, size_t& off, std::string& s) {
    s.clear();
    const size_t start = off;
    while (off < b.size() && (off - start) < 256u) {
        uint8_t c = b[off++];
        if (c == 0) return true;
        s.push_back(static_cast<char>(c));
    }
    return false;
}

bool decode_openexr_hdri(const std::vector<uint8_t>& data, HdriImageFP16& out) {
    if (data.size() < 32) return false;
    size_t off = 0;
    uint32_t magic = 0, ver = 0;
    if (!read_le_v(data, off, magic) || magic != kExrMagic || !read_le_v(data, off, ver)) return false;
    if ((ver & 0x1A00u) != 0u) return false; // scanline EXR HDRI

    struct Ch { std::string name; int32_t pt = 1; size_t bps() const noexcept { return pt == 1 ? 2u : 4u; } };
    std::vector<Ch> chs;
    uint8_t comp = 255;
    int32_t xmin = 0, ymin = 0, xmax = -1, ymax = -1;
    bool has_dw = false;

    bool header_end = false;
    while (off < data.size()) {
        if (data[off] == 0) { ++off; header_end = true; break; }
        std::string an, at;
        int32_t asz = 0;
        if (!read_cstr_v(data, off, an) || !read_cstr_v(data, off, at) || !read_le_v(data, off, asz)) return false;
        if (asz < 0 || static_cast<size_t>(asz) > data.size() - off) return false;
        const size_t vs = off, ve = off + static_cast<size_t>(asz);
        if (an == "channels" && at == "chlist") {
            size_t c = vs;
            while (c < ve && data[c] != 0) {
                if (chs.size() >= 64u) return false;
                Ch ch{};
                uint8_t pl = 0, res[3]{};
                int32_t xs = 0, ys = 0;
                if (!read_cstr_v(data, c, ch.name) || c > ve ||
                    !read_le_v(data, c, ch.pt) || !read_le_v(data, c, pl) ||
                    !read_le_v(data, c, res) || !read_le_v(data, c, xs) || !read_le_v(data, c, ys) || c > ve) return false;
                if (xs != 1 || ys != 1 || ch.pt < 0 || ch.pt > 2) return false;
                chs.push_back(std::move(ch));
            }
            if (c >= ve || data[c] != 0) return false;
        } else if (an == "compression" && asz == 1) {
            comp = data[vs];
        } else if (an == "dataWindow" && asz == 16) {
            size_t b = vs;
            read_le_v(data, b, xmin); read_le_v(data, b, ymin); read_le_v(data, b, xmax); read_le_v(data, b, ymax);
            has_dw = true;
        }
        off = ve;
    }

    if (!header_end || !has_dw || chs.empty() || comp > 3u) return false;
    const int64_t w64 = static_cast<int64_t>(xmax) - static_cast<int64_t>(xmin) + 1;
    const int64_t h64 = static_cast<int64_t>(ymax) - static_cast<int64_t>(ymin) + 1;
    if (w64 <= 0 || h64 <= 0 || w64 > kMaxHdriDim || h64 > kMaxHdriDim) return false;
    const int32_t width = static_cast<int32_t>(w64), height = static_cast<int32_t>(h64);

    int ir = -1, ig = -1, ib = -1, iy = -1;
    size_t row_bytes = 0;
    std::vector<size_t> choffs(chs.size(), 0);
    for (size_t i = 0; i < chs.size(); ++i) {
        choffs[i] = row_bytes;
        const size_t ch_bytes = static_cast<size_t>(width) * chs[i].bps();
        if (ch_bytes > (64ULL * 1024ULL * 1024ULL) - row_bytes) return false;
        row_bytes += ch_bytes;
        if (chs[i].name == "R" || chs[i].name == "r") ir = static_cast<int>(i);
        else if (chs[i].name == "G" || chs[i].name == "g") ig = static_cast<int>(i);
        else if (chs[i].name == "B" || chs[i].name == "b") ib = static_cast<int>(i);
        else if (chs[i].name == "Y" || chs[i].name == "y") iy = static_cast<int>(i);
    }
    if (ir < 0 && ig < 0 && ib < 0 && iy < 0) return false;

    const int32_t lpb = (comp == 3u) ? 16 : 1;
    if (row_bytes > (64ULL * 1024ULL * 1024ULL) / static_cast<size_t>(lpb)) return false;
    const int32_t nchunks = (height + lpb - 1) / lpb;
    std::vector<uint64_t> offs(static_cast<size_t>(nchunks), 0);
    for (int32_t i = 0; i < nchunks; ++i) if (!read_le_v(data, off, offs[static_cast<size_t>(i)])) return false;

    out.width  = static_cast<uint32_t>(width);
    out.height = static_cast<uint32_t>(height);
    out.rgba16f.assign(static_cast<size_t>(width) * static_cast<size_t>(height) * 4u, 0u);
    const uint16_t h_one = float_to_half_hdr(1.0f);

    std::vector<uint8_t> raw, tmp;
    auto unpred = [&](std::vector<uint8_t>& t, uint8_t* dst, size_t n) {
        for (size_t i = 1; i < n; ++i) t[i] = static_cast<uint8_t>((static_cast<int>(t[i - 1]) + static_cast<int>(t[i]) - 128) & 0xFF);
        const size_t half = (n + 1u) / 2u;
        size_t i1 = 0, i2 = half;
        for (size_t i = 0; i < n; ++i) dst[i] = ((i & 1u) == 0u) ? t[i1++] : t[i2++];
    };

    auto rd_s = [&](int ci, const uint8_t* line, int32_t x) -> uint16_t {
        if (ci < 0) return 0u;
        const uint8_t* p = line + choffs[static_cast<size_t>(ci)];
        const int32_t pt = chs[static_cast<size_t>(ci)].pt;
        if (pt == 1) {
            uint16_t hv = 0; std::memcpy(&hv, p + static_cast<size_t>(x) * 2u, 2u);
            return float_to_half_hdr(half_to_float_hdr(hv));
        }
        if (pt == 0) {
            uint32_t uv = 0; std::memcpy(&uv, p + static_cast<size_t>(x) * 4u, 4u);
            return float_to_half_hdr(static_cast<float>(uv));
        }
        float fv = 0.0f; std::memcpy(&fv, p + static_cast<size_t>(x) * 4u, 4u);
        return float_to_half_hdr(fv);
    };

    for (int32_t ci = 0; ci < nchunks; ++ci) {
        const uint64_t off64 = offs[static_cast<size_t>(ci)];
        if (off64 >= data.size()) return false;
        size_t pos = static_cast<size_t>(off64);
        int32_t y0 = 0, psz = 0;
        if (!read_le_v(data, pos, y0) || !read_le_v(data, pos, psz)) return false;
        if (psz < 0 || static_cast<size_t>(psz) > data.size() - pos) return false;
        const int64_t row0_64 = static_cast<int64_t>(y0) - static_cast<int64_t>(ymin);
        if (row0_64 < 0 || row0_64 >= height) return false;
        const int32_t row0 = static_cast<int32_t>(row0_64);
        const int32_t nl = (std::min)(lpb, height - row0);
        const size_t blen = row_bytes * static_cast<size_t>(nl);
        raw.resize(blen);

        if (comp == 0u || static_cast<size_t>(psz) == blen) {
            if (static_cast<size_t>(psz) != blen) return false;
            std::memcpy(raw.data(), data.data() + pos, blen);
        } else if (comp == 1u) {
            tmp.resize(blen);
            size_t s = 0, d = 0;
            const uint8_t* in = data.data() + pos;
            while (s < static_cast<size_t>(psz) && d < blen) {
                int8_t h = static_cast<int8_t>(in[s++]);
                if (h < 0) {
                    size_t c = static_cast<size_t>(-static_cast<int>(h));
                    if (s + c > static_cast<size_t>(psz) || d + c > blen) return false;
                    std::memcpy(tmp.data() + d, in + s, c); s += c; d += c;
                } else {
                    size_t c = static_cast<size_t>(h) + 1u;
                    if (s >= static_cast<size_t>(psz) || d + c > blen) return false;
                    std::memset(tmp.data() + d, in[s++], c); d += c;
                }
            }
            if (d != blen) return false;
            unpred(tmp, raw.data(), blen);
        } else {
            tmp.resize(blen);
            if (!zlib_inflate_exr(data.data() + pos, static_cast<size_t>(psz), tmp.data(), blen)) return false;
            unpred(tmp, raw.data(), blen);
        }

        for (int32_t ly = 0; ly < nl; ++ly) {
            const uint8_t* lptr = raw.data() + static_cast<size_t>(ly) * row_bytes;
            uint16_t* dst_row = out.rgba16f.data() + static_cast<size_t>(row0 + ly) * static_cast<size_t>(width) * 4u;
            for (int32_t x = 0; x < width; ++x) {
                if (ir >= 0 || ig >= 0 || ib >= 0) {
                    dst_row[x * 4 + 0] = rd_s(ir, lptr, x);
                    dst_row[x * 4 + 1] = rd_s(ig, lptr, x);
                    dst_row[x * 4 + 2] = rd_s(ib, lptr, x);
                    dst_row[x * 4 + 3] = h_one;
                } else if (iy >= 0) {
                    uint16_t yv = rd_s(iy, lptr, x);
                    dst_row[x * 4 + 0] = yv; dst_row[x * 4 + 1] = yv; dst_row[x * 4 + 2] = yv; dst_row[x * 4 + 3] = h_one;
                }
            }
        }
    }
    out.valid = true;
    return true;
}

} // namespace

bool load_hdri_equirect_fp16(const std::wstring& path, HdriImageFP16& out) {
    out = HdriImageFP16{};
    if (path.empty()) return false;
    std::vector<uint8_t> bytes;
    if (!read_file_bytes_w(path, bytes) || bytes.size() < 16) return false;

    const std::wstring ext = get_lower_ext_w(path);
    if (ext == L".exr") return decode_openexr_hdri(bytes, out);
    if (ext == L".hdr" || ext == L".pic") return decode_radiance_hdr(bytes, out);
    if (decode_radiance_hdr(bytes, out)) return true;
    return decode_openexr_hdri(bytes, out);
}

} // namespace mesh3d
