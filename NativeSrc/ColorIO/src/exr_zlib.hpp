#pragma once

// Zero-dependency Pure C++20 RFC-1950 (zlib) + RFC-1951 (DEFLATE) Inflate & Deflate
// Supports Stored (BTYPE=0), Fixed Huffman (BTYPE=1), Dynamic Huffman (BTYPE=2) + Adler-32.

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace scio::exr_zlib {

inline uint32_t adler32(const uint8_t* data, size_t len) noexcept {
    constexpr uint32_t kMod = 65521u;
    uint32_t s1 = 1u;
    uint32_t s2 = 0u;
    size_t i = 0;
    while (i < len) {
        const size_t chunk = (std::min)(len - i, static_cast<size_t>(5552u));
        for (size_t k = 0; k < chunk; ++k) {
            s1 += data[i + k];
            s2 += s1;
        }
        s1 %= kMod;
        s2 %= kMod;
        i += chunk;
    }
    return (s2 << 16u) | s1;
}

namespace detail {

inline constexpr uint16_t kLenBase[29] = {
    3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
    35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
};
inline constexpr uint8_t kLenExtra[29] = {
    0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
    3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0
};
inline constexpr uint16_t kDistBase[30] = {
    1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
    257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577
};
inline constexpr uint8_t kDistExtra[30] = {
    0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
    7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13
};
inline constexpr uint8_t kCodeLenOrder[19] = {
    16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
};

struct BitReader {
    const uint8_t* data = nullptr;
    size_t         size = 0;
    size_t         pos  = 0;
    uint64_t       buf  = 0;
    int            cnt  = 0;

    bool read_bits(int n, uint32_t& out) noexcept {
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

    bool read_bit(uint32_t& out) noexcept {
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

    void align_byte() noexcept {
        int drop = cnt & 7;
        buf >>= drop;
        cnt -= drop;
    }

    bool read_aligned_bytes(uint8_t* dst, size_t n) noexcept {
        align_byte();
        while (n > 0 && cnt >= 8) {
            *dst++ = static_cast<uint8_t>(buf & 0xFFu);
            buf >>= 8;
            cnt -= 8;
            --n;
        }
        if (n > size - pos) return false;
        if (n > 0) {
            std::memcpy(dst, data + pos, n);
            pos += n;
        }
        return true;
    }
};

struct HuffTree {
    static constexpr int kMaxBits = 15;
    std::array<uint16_t, kMaxBits + 1> count{};
    std::vector<uint16_t>              symbols;

    bool build(const uint8_t* lengths, size_t n) {
        count.fill(0);
        for (size_t i = 0; i < n; ++i) {
            if (lengths[i] > kMaxBits) return false;
            ++count[lengths[i]];
        }
        if (count[0] == n) {
            symbols.clear();
            return true;
        }
        int left = 1;
        for (int len = 1; len <= kMaxBits; ++len) {
            left <<= 1;
            left -= static_cast<int>(count[len]);
            if (left < 0) return false; // oversubscribed
        }

        std::array<uint16_t, kMaxBits + 1> offs{};
        uint16_t total = 0;
        for (int len = 1; len <= kMaxBits; ++len) {
            offs[len] = total;
            total = static_cast<uint16_t>(total + count[len]);
        }
        symbols.assign(total, 0);
        for (size_t i = 0; i < n; ++i) {
            if (lengths[i] != 0) {
                symbols[offs[lengths[i]]++] = static_cast<uint16_t>(i);
            }
        }
        return true;
    }

    bool decode(BitReader& br, uint32_t& out_sym) const noexcept {
        int code  = 0;
        int first = 0;
        int index = 0;
        for (int len = 1; len <= kMaxBits; ++len) {
            uint32_t bit = 0;
            if (!br.read_bit(bit)) return false;
            code |= static_cast<int>(bit);
            const int c = static_cast<int>(count[len]);
            if (code - c < first) {
                const int idx = index + (code - first);
                if (idx < 0 || static_cast<size_t>(idx) >= symbols.size()) return false;
                out_sym = symbols[static_cast<size_t>(idx)];
                return true;
            }
            index += c;
            first += c;
            first <<= 1;
            code  <<= 1;
        }
        return false;
    }
};

struct BitWriter {
    std::vector<uint8_t>& out;
    uint64_t              buf = 0;
    int                   cnt = 0;

    explicit BitWriter(std::vector<uint8_t>& dst) noexcept : out(dst) {}

    void put_bits(uint32_t val, int n) {
        buf |= (static_cast<uint64_t>(val) & ((1ULL << n) - 1ULL)) << cnt;
        cnt += n;
        while (cnt >= 8) {
            out.push_back(static_cast<uint8_t>(buf & 0xFFu));
            buf >>= 8;
            cnt -= 8;
        }
    }

    void put_huff(uint32_t msb_code, int len) {
        uint32_t rev = 0;
        for (int i = 0; i < len; ++i) {
            rev = (rev << 1u) | ((msb_code >> i) & 1u);
        }
        put_bits(rev, len);
    }

    void flush() {
        if (cnt > 0) {
            out.push_back(static_cast<uint8_t>(buf & 0xFFu));
            buf = 0;
            cnt = 0;
        }
    }
};

inline void emit_fixed_litlen(BitWriter& bw, uint32_t sym) {
    if (sym <= 143u) {
        bw.put_huff(0x30u + sym, 8);
    } else if (sym <= 255u) {
        bw.put_huff(0x190u + (sym - 144u), 9);
    } else if (sym <= 279u) {
        bw.put_huff(sym - 256u, 7);
    } else {
        bw.put_huff(0xC0u + (sym - 280u), 8);
    }
}

inline void emit_fixed_match(BitWriter& bw, uint32_t length, uint32_t dist) {
    int li = 28;
    for (int i = 0; i < 28; ++i) {
        if (length < kLenBase[i + 1]) {
            li = i;
            break;
        }
    }
    emit_fixed_litlen(bw, 257u + static_cast<uint32_t>(li));
    if (kLenExtra[li] > 0) {
        bw.put_bits(length - kLenBase[li], kLenExtra[li]);
    }

    int di = 29;
    for (int i = 0; i < 29; ++i) {
        if (dist < kDistBase[i + 1]) {
            di = i;
            break;
        }
    }
    bw.put_huff(static_cast<uint32_t>(di), 5);
    if (kDistExtra[di] > 0) {
        bw.put_bits(dist - kDistBase[di], kDistExtra[di]);
    }
}

} // namespace detail

inline bool zlib_inflate(const uint8_t* in, size_t in_len, uint8_t* out, size_t out_cap, size_t* out_written = nullptr) {
    if (out_written) *out_written = 0;
    if (!in || in_len < 6 || (!out && out_cap > 0)) return false;

    const uint8_t cmf = in[0];
    const uint8_t flg = in[1];
    if ((cmf & 0x0Fu) != 8u || (cmf >> 4u) > 7u) return false;
    if (((static_cast<uint32_t>(cmf) << 8u) | flg) % 31u != 0u) return false;
    if ((flg & 0x20u) != 0u) return false; // preset dictionary not supported by OpenEXR

    detail::BitReader br{ in + 2, in_len - 2, 0, 0, 0 };
    size_t dst_pos = 0;

    // Prebuild fixed Huffman trees once per call (tiny)
    detail::HuffTree fixed_lit, fixed_dist;
    bool fixed_ready = false;
    auto ensure_fixed = [&]() -> bool {
        if (fixed_ready) return true;
        uint8_t ll[288];
        for (int i = 0; i <= 143; ++i) ll[i] = 8;
        for (int i = 144; i <= 255; ++i) ll[i] = 9;
        for (int i = 256; i <= 279; ++i) ll[i] = 7;
        for (int i = 280; i <= 287; ++i) ll[i] = 8;
        uint8_t dl[32];
        for (int i = 0; i < 32; ++i) dl[i] = 5;
        if (!fixed_lit.build(ll, 288) || !fixed_dist.build(dl, 32)) return false;
        fixed_ready = true;
        return true;
    };

    uint32_t bfinal = 0;
    do {
        uint32_t btype = 0;
        if (!br.read_bit(bfinal) || !br.read_bits(2, btype)) return false;

        if (btype == 0u) {
            uint8_t hdr[4]{};
            if (!br.read_aligned_bytes(hdr, 4)) return false;
            const uint16_t len  = static_cast<uint16_t>(hdr[0] | (static_cast<uint16_t>(hdr[1]) << 8u));
            const uint16_t nlen = static_cast<uint16_t>(hdr[2] | (static_cast<uint16_t>(hdr[3]) << 8u));
            if (static_cast<uint16_t>(len ^ 0xFFFFu) != nlen) return false;
            if (static_cast<size_t>(len) > out_cap - dst_pos) return false;
            if (len > 0 && !br.read_aligned_bytes(out + dst_pos, len)) return false;
            dst_pos += len;
        } else if (btype == 1u || btype == 2u) {
            const detail::HuffTree* lit_tree  = nullptr;
            const detail::HuffTree* dist_tree = nullptr;
            detail::HuffTree dyn_lit, dyn_dist;

            if (btype == 1u) {
                if (!ensure_fixed()) return false;
                lit_tree  = &fixed_lit;
                dist_tree = &fixed_dist;
            } else {
                uint32_t hlit_r = 0, hdist_r = 0, hclen_r = 0;
                if (!br.read_bits(5, hlit_r) || !br.read_bits(5, hdist_r) || !br.read_bits(4, hclen_r)) {
                    return false;
                }
                const size_t hlit  = static_cast<size_t>(hlit_r) + 257u;
                const size_t hdist = static_cast<size_t>(hdist_r) + 1u;
                const size_t hclen = static_cast<size_t>(hclen_r) + 4u;
                if (hlit > 286u || hdist > 30u) return false;

                uint8_t cl_lens[19]{};
                for (size_t i = 0; i < hclen; ++i) {
                    uint32_t v = 0;
                    if (!br.read_bits(3, v)) return false;
                    cl_lens[detail::kCodeLenOrder[i]] = static_cast<uint8_t>(v);
                }
                detail::HuffTree cl_tree;
                if (!cl_tree.build(cl_lens, 19)) return false;

                std::vector<uint8_t> lengths(hlit + hdist, 0);
                size_t idx = 0;
                while (idx < lengths.size()) {
                    uint32_t sym = 0;
                    if (!cl_tree.decode(br, sym)) return false;
                    if (sym < 16u) {
                        lengths[idx++] = static_cast<uint8_t>(sym);
                    } else if (sym == 16u) {
                        if (idx == 0) return false;
                        uint32_t rep = 0;
                        if (!br.read_bits(2, rep)) return false;
                        const size_t nrep = static_cast<size_t>(rep) + 3u;
                        if (idx + nrep > lengths.size()) return false;
                        const uint8_t prev = lengths[idx - 1u];
                        for (size_t k = 0; k < nrep; ++k) lengths[idx++] = prev;
                    } else if (sym == 17u) {
                        uint32_t rep = 0;
                        if (!br.read_bits(3, rep)) return false;
                        const size_t nrep = static_cast<size_t>(rep) + 3u;
                        if (idx + nrep > lengths.size()) return false;
                        for (size_t k = 0; k < nrep; ++k) lengths[idx++] = 0;
                    } else if (sym == 18u) {
                        uint32_t rep = 0;
                        if (!br.read_bits(7, rep)) return false;
                        const size_t nrep = static_cast<size_t>(rep) + 11u;
                        if (idx + nrep > lengths.size()) return false;
                        for (size_t k = 0; k < nrep; ++k) lengths[idx++] = 0;
                    } else {
                        return false;
                    }
                }
                if (lengths[256] == 0) return false; // EOB must exist
                if (!dyn_lit.build(lengths.data(), hlit) || !dyn_dist.build(lengths.data() + hlit, hdist)) {
                    return false;
                }
                lit_tree  = &dyn_lit;
                dist_tree = &dyn_dist;
            }

            for (;;) {
                uint32_t sym = 0;
                if (!lit_tree->decode(br, sym)) return false;
                if (sym < 256u) {
                    if (dst_pos >= out_cap) return false;
                    out[dst_pos++] = static_cast<uint8_t>(sym);
                } else if (sym == 256u) {
                    break;
                } else if (sym <= 285u) {
                    const uint32_t li = sym - 257u;
                    uint32_t lextra = 0;
                    if (!br.read_bits(detail::kLenExtra[li], lextra)) return false;
                    const size_t match_len = static_cast<size_t>(detail::kLenBase[li]) + lextra;

                    uint32_t dsym = 0;
                    if (!dist_tree->decode(br, dsym) || dsym >= 30u) return false;
                    uint32_t dextra = 0;
                    if (!br.read_bits(detail::kDistExtra[dsym], dextra)) return false;
                    const size_t dist = static_cast<size_t>(detail::kDistBase[dsym]) + dextra;

                    if (dist == 0 || dist > dst_pos || match_len > out_cap - dst_pos) return false;
                    for (size_t k = 0; k < match_len; ++k) {
                        out[dst_pos] = out[dst_pos - dist];
                        ++dst_pos;
                    }
                } else {
                    return false;
                }
            }
        } else {
            return false; // reserved BTYPE=3
        }
    } while (bfinal == 0u);

    uint8_t adler_bytes[4]{};
    if (!br.read_aligned_bytes(adler_bytes, 4)) return false;
    const uint32_t expected_adler =
        (static_cast<uint32_t>(adler_bytes[0]) << 24u) |
        (static_cast<uint32_t>(adler_bytes[1]) << 16u) |
        (static_cast<uint32_t>(adler_bytes[2]) <<  8u) |
         static_cast<uint32_t>(adler_bytes[3]);
    if (adler32(out, dst_pos) != expected_adler) return false;

    if (out_written) *out_written = dst_pos;
    return true;
}

inline bool zlib_deflate(const uint8_t* in, size_t in_len, std::vector<uint8_t>& out) {
    out.clear();
    if ((!in && in_len > 0) || in_len > 0x7FFFFFFFu) return false;

    const uint32_t csum = adler32(in, in_len);

    // Attempt LZ77 + Fixed Huffman (BTYPE=01) into temporary stream
    std::vector<uint8_t> comp;
    comp.reserve(in_len + 64u);
    comp.push_back(0x78u);
    comp.push_back(0x9Cu);

    {
        detail::BitWriter bw(comp);
        bw.put_bits(1u, 1); // BFINAL = 1
        bw.put_bits(1u, 2); // BTYPE  = 01 (Fixed Huffman)

        constexpr uint32_t kHashBits = 12u;
        constexpr uint32_t kHashSize = 1u << kHashBits;
        constexpr uint32_t kHashMask = kHashSize - 1u;
        constexpr uint32_t kWinSize  = 32768u;
        constexpr uint32_t kWinMask  = kWinSize - 1u;

        std::array<int32_t, kHashSize> head;
        head.fill(-1);
        std::vector<int32_t> prev(kWinSize, -1);

        auto hash3 = [&](size_t p) noexcept -> uint32_t {
            uint32_t h = (static_cast<uint32_t>(in[p]) << 10u) ^
                         (static_cast<uint32_t>(in[p + 1u]) << 5u) ^
                          static_cast<uint32_t>(in[p + 2u]);
            return (h * 2654435761u) >> (32u - kHashBits);
        };

        auto insert_hash = [&](size_t p) noexcept {
            if (p + 2u >= in_len) return;
            const uint32_t h = hash3(p) & kHashMask;
            prev[p & kWinMask] = head[h];
            head[h] = static_cast<int32_t>(p);
        };

        size_t pos = 0;
        while (pos < in_len) {
            uint32_t best_len  = 0;
            uint32_t best_dist = 0;

            if (pos + 2u < in_len) {
                const uint32_t h = hash3(pos) & kHashMask;
                int32_t cand = head[h];
                const size_t max_len = (std::min)(static_cast<size_t>(258u), in_len - pos);
                int steps = 0;
                while (cand >= 0 && steps < 16) {
                    const size_t dist = pos - static_cast<size_t>(cand);
                    if (dist == 0 || dist > kWinSize) break;
                    if (in[cand] == in[pos] && in[cand + 1] == in[pos + 1] && in[cand + 2] == in[pos + 2]) {
                        size_t ml = 3;
                        while (ml < max_len && in[static_cast<size_t>(cand) + ml] == in[pos + ml]) {
                            ++ml;
                        }
                        if (ml > best_len) {
                            best_len  = static_cast<uint32_t>(ml);
                            best_dist = static_cast<uint32_t>(dist);
                            if (best_len >= 64u) break;
                        }
                    }
                    cand = prev[static_cast<size_t>(cand) & kWinMask];
                    ++steps;
                }
            }

            if (best_len >= 3u) {
                detail::emit_fixed_match(bw, best_len, best_dist);
                for (uint32_t k = 0; k < best_len; ++k) {
                    insert_hash(pos + k);
                }
                pos += best_len;
            } else {
                detail::emit_fixed_litlen(bw, in[pos]);
                insert_hash(pos);
                ++pos;
            }
        }

        detail::emit_fixed_litlen(bw, 256u); // End-of-block
        bw.flush();
    }

    // Fallback to RFC-1951 Stored blocks if Fixed Huffman expanded incompressible data
    const size_t stored_est = 2u + in_len + ((in_len / 65535u) + 1u) * 5u;
    if (comp.size() > stored_est) {
        out.reserve(stored_est + 4u);
        out.push_back(0x78u);
        out.push_back(0x01u);
        size_t pos = 0;
        do {
            const size_t blk = (std::min)(in_len - pos, static_cast<size_t>(65535u));
            const bool last = (pos + blk >= in_len);
            out.push_back(last ? 0x01u : 0x00u);
            const uint16_t len  = static_cast<uint16_t>(blk);
            const uint16_t nlen = static_cast<uint16_t>(~len);
            out.push_back(static_cast<uint8_t>(len & 0xFFu));
            out.push_back(static_cast<uint8_t>(len >> 8u));
            out.push_back(static_cast<uint8_t>(nlen & 0xFFu));
            out.push_back(static_cast<uint8_t>(nlen >> 8u));
            if (blk > 0) out.insert(out.end(), in + pos, in + pos + blk);
            pos += blk;
        } while (pos < in_len);
    } else {
        out = std::move(comp);
    }

    out.push_back(static_cast<uint8_t>((csum >> 24u) & 0xFFu));
    out.push_back(static_cast<uint8_t>((csum >> 16u) & 0xFFu));
    out.push_back(static_cast<uint8_t>((csum >>  8u) & 0xFFu));
    out.push_back(static_cast<uint8_t>( csum         & 0xFFu));
    return true;
}

} // namespace scio::exr_zlib
