#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <DirectXMath.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <limits>
#include <string>
#include <unordered_map>
#include <vector>

#include "logger2.h"
#include "config2.h"
#include "cache2.h"
#include "module2.h"
#include "filter2.h"
#include "plugin2.h"
#include "../../PublicSDK/automatic_output.hpp"
#include "../../PublicSDK/host_camera.hpp"
#include "../src/camera_view.hpp"
#include "../../PublicSDK/aul2box_control.hpp"
#include "../src/scene_types.hpp"
#include "../../PublicSDK/tests/d3d11_test_device.hpp"

#include "pbr_main_vs_dxbc.hpp"
#include "pbr_main_ps_dxbc.hpp"

using Microsoft::WRL::ComPtr;
using namespace DirectX;

namespace {

int g_failures = 0;
#define CHECK(cond, msg) do { \
    if (!(cond)) { \
        std::printf("  [FAIL] %s\n", msg); \
        ++g_failures; \
    } else { \
        std::printf("  [PASS] %s\n", msg); \
    } \
} while (0)

float half_to_float(uint16_t h) {
    uint32_t sign = static_cast<uint32_t>(h & 0x8000u) << 16;
    uint32_t exp  = (h >> 10) & 0x1Fu;
    uint32_t mant = h & 0x03FFu;
    uint32_t out  = 0;
    if (exp == 0) {
        if (mant == 0) out = sign;
        else {
            exp = 127 - 14;
            while ((mant & 0x0400u) == 0) { mant <<= 1; --exp; }
            mant &= 0x03FFu;
            out = sign | (exp << 23) | (mant << 13);
        }
    } else if (exp == 31) {
        out = sign | 0x7F800000u | (mant << 13);
    } else {
        out = sign | ((exp + 127 - 15) << 23) | (mant << 13);
    }
    float f = 0.0f;
    std::memcpy(&f, &out, sizeof(f));
    return f;
}

struct Pixel4f { float r, g, b, a; };

std::vector<Pixel4f> readback_fp16(ID3D11DeviceContext* ctx, ID3D11Texture2D* tex, ID3D11Texture2D* staging, uint32_t w, uint32_t h) {
    ctx->CopyResource(staging, tex);
    D3D11_MAPPED_SUBRESOURCE map{};
    std::vector<Pixel4f> out(static_cast<size_t>(w) * h);
    if (SUCCEEDED(ctx->Map(staging, 0, D3D11_MAP_READ, 0, &map))) {
        const auto* base = static_cast<const uint8_t*>(map.pData);
        for (uint32_t y = 0; y < h; ++y) {
            const auto* row = reinterpret_cast<const uint16_t*>(base + static_cast<size_t>(y) * map.RowPitch);
            for (uint32_t x = 0; x < w; ++x) {
                out[static_cast<size_t>(y) * w + x] = {
                    half_to_float(row[x * 4 + 0]),
                    half_to_float(row[x * 4 + 1]),
                    half_to_float(row[x * 4 + 2]),
                    half_to_float(row[x * 4 + 3])
                };
            }
        }
        ctx->Unmap(staging, 0);
    }
    return out;
}

std::vector<float> readback_r32f(ID3D11Device* dev, ID3D11DeviceContext* ctx, ID3D11Texture2D* src_tex) {
    D3D11_TEXTURE2D_DESC td{};
    src_tex->GetDesc(&td);
    D3D11_TEXTURE2D_DESC sd = td;
    sd.Usage = D3D11_USAGE_STAGING;
    sd.BindFlags = 0;
    sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    sd.MiscFlags = 0;
    ComPtr<ID3D11Texture2D> stg;
    if (FAILED(dev->CreateTexture2D(&sd, nullptr, stg.GetAddressOf()))) return {};
    ctx->CopyResource(stg.Get(), src_tex);
    std::vector<float> out(static_cast<size_t>(td.Width) * td.Height, 0.0f);
    D3D11_MAPPED_SUBRESOURCE map{};
    if (SUCCEEDED(ctx->Map(stg.Get(), 0, D3D11_MAP_READ, 0, &map))) {
        const auto* base = static_cast<const uint8_t*>(map.pData);
        for (uint32_t y = 0; y < td.Height; ++y) {
            const auto* row = reinterpret_cast<const float*>(base + static_cast<size_t>(y) * map.RowPitch);
            std::memcpy(out.data() + static_cast<size_t>(y) * td.Width, row, td.Width * sizeof(float));
        }
        ctx->Unmap(stg.Get(), 0);
    }
    return out;
}

struct FrameStats {
    int    non_finite = 0;
    int    lit_pixels = 0;
    int    opaque_px  = 0;
    int    transp_px  = 0;
    double mean_luma  = 0.0;
    float  max_rgb    = 0.0f;
};

FrameStats analyze_frame(const std::vector<Pixel4f>& img) {
    FrameStats st{};
    double lsum = 0.0;
    for (const auto& p : img) {
        if (!std::isfinite(p.r) || !std::isfinite(p.g) || !std::isfinite(p.b) || !std::isfinite(p.a)) {
            ++st.non_finite;
            continue;
        }
        if (p.a > 0.99f) ++st.opaque_px;
        if (p.a < 0.01f) ++st.transp_px;
        float l = 0.2126f * p.r + 0.7152f * p.g + 0.0722f * p.b;
        if (p.a > 0.5f && l > 0.005f) ++st.lit_pixels;
        lsum += l;
        st.max_rgb = (std::max)(st.max_rgb, (std::max)(p.r, (std::max)(p.g, p.b)));
    }
    st.mean_luma = img.empty() ? 0.0 : (lsum / static_cast<double>(img.size()));
    return st;
}

uint32_t crc32_png(const uint8_t* data, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b) {
            crc = (crc & 1u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
        }
    }
    return ~crc;
}

void push_be32(std::vector<uint8_t>& v, uint32_t x) {
    v.push_back(static_cast<uint8_t>((x >> 24) & 0xFFu));
    v.push_back(static_cast<uint8_t>((x >> 16) & 0xFFu));
    v.push_back(static_cast<uint8_t>((x >>  8) & 0xFFu));
    v.push_back(static_cast<uint8_t>( x        & 0xFFu));
}

void push_png_chunk(std::vector<uint8_t>& png, const char type[4], const std::vector<uint8_t>& payload) {
    push_be32(png, static_cast<uint32_t>(payload.size()));
    size_t start = png.size();
    png.insert(png.end(), type, type + 4);
    png.insert(png.end(), payload.begin(), payload.end());
    uint32_t crc = crc32_png(png.data() + start, png.size() - start);
    push_be32(png, crc);
}

std::vector<uint8_t> make_png_rgba(uint32_t w, uint32_t h, const std::vector<uint8_t>& rgba) {
    std::vector<uint8_t> png = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
    std::vector<uint8_t> ihdr;
    push_be32(ihdr, w);
    push_be32(ihdr, h);
    ihdr.push_back(8);
    ihdr.push_back(6);
    ihdr.push_back(0); ihdr.push_back(0); ihdr.push_back(0);
    push_png_chunk(png, "IHDR", ihdr);

    std::vector<uint8_t> raw;
    raw.reserve(static_cast<size_t>(h) * (1u + static_cast<size_t>(w) * 4u));
    for (uint32_t y = 0; y < h; ++y) {
        raw.push_back(0);
        const uint8_t* row = rgba.data() + static_cast<size_t>(y) * w * 4u;
        raw.insert(raw.end(), row, row + static_cast<size_t>(w) * 4u);
    }

    uint32_t s1 = 1, s2 = 0;
    for (uint8_t b : raw) {
        s1 = (s1 + b) % 65521u;
        s2 = (s2 + s1) % 65521u;
    }
    uint32_t adler = (s2 << 16) | s1;
    uint16_t len16 = static_cast<uint16_t>(raw.size());
    uint16_t nlen16 = static_cast<uint16_t>(~len16);
    std::vector<uint8_t> idat = {
        0x78, 0x01, 0x01,
        static_cast<uint8_t>(len16 & 0xFFu), static_cast<uint8_t>(len16 >> 8),
        static_cast<uint8_t>(nlen16 & 0xFFu), static_cast<uint8_t>(nlen16 >> 8)
    };
    idat.insert(idat.end(), raw.begin(), raw.end());
    push_be32(idat, adler);
    push_png_chunk(png, "IDAT", idat);
    push_png_chunk(png, "IEND", {});
    return png;
}

std::vector<uint8_t> make_valid_2x2_png() {
    std::vector<uint8_t> px = {
        240, 120,  60, 255,   60, 200, 240, 255,
         80, 230, 110, 255,  245, 220,  90, 255
    };
    return make_png_rgba(2, 2, px);
}

// 4x4 alpha-cutout frame PNG: opaque border (a=255), transparent 2x2 center hole (a=0)
std::vector<uint8_t> make_cutout_4x4_png() {
    std::vector<uint8_t> px(4 * 4 * 4, 255);
    for (int y = 1; y <= 2; ++y) {
        for (int x = 1; x <= 2; ++x) {
            size_t i = static_cast<size_t>(y * 4 + x) * 4u;
            px[i + 0] = 255; px[i + 1] = 255; px[i + 2] = 255; px[i + 3] = 0;
        }
    }
    return make_png_rgba(4, 4, px);
}

bool write_binary_w(const std::wstring& path, const void* data, size_t size) {
    FILE* fp = nullptr;
    if (_wfopen_s(&fp, path.c_str(), L"wb") != 0 || !fp) return false;
    bool ok = (size == 0) || (std::fwrite(data, 1, size, fp) == size);
    std::fclose(fp);
    return ok;
}

std::string wide_to_utf8(const std::wstring& w) {
    if (w.empty()) return {};
    int need = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (need <= 0) return {};
    std::string s(static_cast<size_t>(need), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), need, nullptr, nullptr);
    return s;
}

// Write a valid Radiance RGBE (.hdr) equirectangular environment map with intense cyan-emerald sky
bool write_synthetic_hdr(const std::wstring& path) {
    const uint32_t w = 64, h = 32;
    std::string hdr = "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 32 +X 64\n";
    std::vector<uint8_t> out(hdr.begin(), hdr.end());

    auto float3_to_rgbe = [](float r, float g, float b, uint8_t rgbe[4]) {
        float v = (std::max)(r, (std::max)(g, b));
        if (v < 1e-32f) {
            rgbe[0] = rgbe[1] = rgbe[2] = rgbe[3] = 0;
            return;
        }
        int e = 0;
        float m = std::frexp(v, &e) * 256.0f / v;
        rgbe[0] = static_cast<uint8_t>(std::clamp(r * m, 0.0f, 255.0f));
        rgbe[1] = static_cast<uint8_t>(std::clamp(g * m, 0.0f, 255.0f));
        rgbe[2] = static_cast<uint8_t>(std::clamp(b * m, 0.0f, 255.0f));
        rgbe[3] = static_cast<uint8_t>(e + 128);
    };

    for (uint32_t y = 0; y < h; ++y) {
        const bool upper = (y < h / 2);
        uint8_t rgbe[4];
        if (upper) float3_to_rgbe(0.10f, 4.50f, 3.20f, rgbe);
        else       float3_to_rgbe(0.08f, 2.20f, 1.80f, rgbe);
        for (uint32_t x = 0; x < w; ++x) {
            out.insert(out.end(), rgbe, rgbe + 4);
        }
    }
    return write_binary_w(path, out.data(), out.size());
}

// Synthetic binary .glb with embedded PNG, 2-bone skin, rotation animation, AND Morph Target (POSITION delta)
bool write_synthetic_glb(const std::wstring& path) {
    const float pos[5 * 3] = {
        -1.0f, -0.8f,  1.0f,
         1.0f, -0.8f,  1.0f,
         1.0f, -0.8f, -1.0f,
        -1.0f, -0.8f, -1.0f,
         0.0f,  0.4f,  0.0f
    };
    const float nrm[5 * 3] = {
        -0.577f, -0.577f,  0.577f,
         0.577f, -0.577f,  0.577f,
         0.577f, -0.577f, -0.577f,
        -0.577f, -0.577f, -0.577f,
         0.0f,    1.0f,    0.0f
    };
    const float uv[5 * 2] = { 0,0, 1,0, 1,1, 0,1, 0.5f,0.5f };
    const uint8_t joints[5 * 4] = {
        0,0,0,0,  0,0,0,0,  0,0,0,0,  0,0,0,0,  1,0,0,0
    };
    const float weights[5 * 4] = {
        1,0,0,0,  1,0,0,0,  1,0,0,0,  1,0,0,0,  1,0,0,0
    };
    const float morph_dp[5 * 3] = {
        -0.6f, 0.0f, 0.0f,
         0.6f, 0.0f, 0.0f,
         0.6f, 0.0f, 0.0f,
        -0.6f, 0.0f, 0.0f,
         0.0f, 1.4f, 0.0f
    };
    const uint16_t idx[18] = {
        0,1,4,  1,2,4,  2,3,4,  3,0,4,
        0,3,2,  0,2,1
    };
    const float ibms[2 * 16] = {
        1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1,
        1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1
    };
    const float anim_t[2] = { 0.0f, 1.0f };
    const float anim_r[8] = {
        0.0f, 0.0f, 0.0f, 1.0f,
        0.0f, 0.3826834f, 0.0f, 0.9238795f
    };
    std::vector<uint8_t> png = make_valid_2x2_png();

    std::vector<uint8_t> bin;
    auto append_bin = [&](const void* src, size_t n) -> size_t {
        while ((bin.size() & 3u) != 0u) bin.push_back(0);
        size_t off = bin.size();
        const auto* b = static_cast<const uint8_t*>(src);
        bin.insert(bin.end(), b, b + n);
        return off;
    };

    size_t off_pos  = append_bin(pos, sizeof(pos));
    size_t off_nrm  = append_bin(nrm, sizeof(nrm));
    size_t off_uv   = append_bin(uv, sizeof(uv));
    size_t off_jnt  = append_bin(joints, sizeof(joints));
    size_t off_wgt  = append_bin(weights, sizeof(weights));
    size_t off_idx  = append_bin(idx, sizeof(idx));
    size_t off_ibm  = append_bin(ibms, sizeof(ibms));
    size_t off_at   = append_bin(anim_t, sizeof(anim_t));
    size_t off_ar   = append_bin(anim_r, sizeof(anim_r));
    size_t off_png  = append_bin(png.data(), png.size());
    size_t off_mdp  = append_bin(morph_dp, sizeof(morph_dp));
    while ((bin.size() & 3u) != 0u) bin.push_back(0);

    char jbuf[4096];
    std::snprintf(jbuf, sizeof(jbuf),
        "{"
        "\"asset\":{\"version\":\"2.0\"},"
        "\"buffers\":[{\"byteLength\":%zu}],"
        "\"bufferViews\":["
          "{\"buffer\":0,\"byteOffset\":%zu,\"byteLength\":%zu},"
          "{\"buffer\":0,\"byteOffset\":%zu,\"byteLength\":%zu},"
          "{\"buffer\":0,\"byteOffset\":%zu,\"byteLength\":%zu},"
          "{\"buffer\":0,\"byteOffset\":%zu,\"byteLength\":%zu},"
          "{\"buffer\":0,\"byteOffset\":%zu,\"byteLength\":%zu},"
          "{\"buffer\":0,\"byteOffset\":%zu,\"byteLength\":%zu},"
          "{\"buffer\":0,\"byteOffset\":%zu,\"byteLength\":%zu},"
          "{\"buffer\":0,\"byteOffset\":%zu,\"byteLength\":%zu},"
          "{\"buffer\":0,\"byteOffset\":%zu,\"byteLength\":%zu},"
          "{\"buffer\":0,\"byteOffset\":%zu,\"byteLength\":%zu},"
          "{\"buffer\":0,\"byteOffset\":%zu,\"byteLength\":%zu}"
        "],"
        "\"accessors\":["
          "{\"bufferView\":0,\"componentType\":5126,\"count\":5,\"type\":\"VEC3\"},"
          "{\"bufferView\":1,\"componentType\":5126,\"count\":5,\"type\":\"VEC3\"},"
          "{\"bufferView\":2,\"componentType\":5126,\"count\":5,\"type\":\"VEC2\"},"
          "{\"bufferView\":3,\"componentType\":5121,\"count\":5,\"type\":\"VEC4\"},"
          "{\"bufferView\":4,\"componentType\":5126,\"count\":5,\"type\":\"VEC4\"},"
          "{\"bufferView\":5,\"componentType\":5123,\"count\":18,\"type\":\"SCALAR\"},"
          "{\"bufferView\":6,\"componentType\":5126,\"count\":2,\"type\":\"MAT4\"},"
          "{\"bufferView\":7,\"componentType\":5126,\"count\":2,\"type\":\"SCALAR\"},"
          "{\"bufferView\":8,\"componentType\":5126,\"count\":2,\"type\":\"VEC4\"},"
          "{\"bufferView\":10,\"componentType\":5126,\"count\":5,\"type\":\"VEC3\"}"
        "],"
        "\"images\":[{\"bufferView\":9,\"mimeType\":\"image/png\"}],"
        "\"textures\":[{\"source\":0}],"
        "\"materials\":[{\"pbrMetallicRoughness\":{\"baseColorFactor\":[1,1,1,1],\"baseColorTexture\":{\"index\":0},\"metallicFactor\":0.4,\"roughnessFactor\":0.3}}],"
        "\"meshes\":[{\"weights\":[0.0],\"extras\":{\"targetNames\":[\"stretch\"]},\"primitives\":[{\"attributes\":{\"POSITION\":0,\"NORMAL\":1,\"TEXCOORD_0\":2,\"JOINTS_0\":3,\"WEIGHTS_0\":4},\"indices\":5,\"material\":0,\"targets\":[{\"POSITION\":9}]}]}],"
        "\"nodes\":[{\"name\":\"Root\",\"mesh\":0,\"skin\":0,\"children\":[1]},{\"name\":\"Bone0\",\"children\":[2]},{\"name\":\"Bone1\",\"translation\":[0,0.2,0]}],"
        "\"skins\":[{\"joints\":[1,2],\"inverseBindMatrices\":6}],"
        "\"animations\":[{\"name\":\"twist\",\"samplers\":[{\"input\":7,\"output\":8,\"interpolation\":\"LINEAR\"}],\"channels\":[{\"sampler\":0,\"target\":{\"node\":2,\"path\":\"rotation\"}}]}]"
        "}",
        bin.size(),
        off_pos, sizeof(pos),
        off_nrm, sizeof(nrm),
        off_uv,  sizeof(uv),
        off_jnt, sizeof(joints),
        off_wgt, sizeof(weights),
        off_idx, sizeof(idx),
        off_ibm, sizeof(ibms),
        off_at,  sizeof(anim_t),
        off_ar,  sizeof(anim_r),
        off_png, png.size(),
        off_mdp, sizeof(morph_dp));

    std::string json(jbuf);
    while ((json.size() & 3u) != 0u) json.push_back(' ');

    std::vector<uint8_t> glb;
    auto push_u32 = [&](uint32_t v) {
        const auto* b = reinterpret_cast<const uint8_t*>(&v);
        glb.insert(glb.end(), b, b + 4);
    };
    uint32_t total = static_cast<uint32_t>(12u + 8u + json.size() + 8u + bin.size());
    push_u32(0x46546C67u);
    push_u32(2u);
    push_u32(total);
    push_u32(static_cast<uint32_t>(json.size()));
    push_u32(0x4E4F534Au);
    glb.insert(glb.end(), json.begin(), json.end());
    push_u32(static_cast<uint32_t>(bin.size()));
    push_u32(0x004E4942u);
    glb.insert(glb.end(), bin.begin(), bin.end());
    return write_binary_w(path, glb.data(), glb.size());
}

// Synthetic Alpha-Cutout MASK glTF quad (horizontal square at y=+0.5 with transparent 2x2 center hole)
bool write_cutout_caster_glb(const std::wstring& path) {
    const float pos[4 * 3] = {
        -1.5f, 0.5f, -1.5f,
         1.5f, 0.5f, -1.5f,
         1.5f, 0.5f,  1.5f,
        -1.5f, 0.5f,  1.5f
    };
    const float nrm[4 * 3] = { 0,1,0, 0,1,0, 0,1,0, 0,1,0 };
    const float uv[4 * 2]  = { 0,0, 1,0, 1,1, 0,1 };
    const uint16_t idx[6]  = { 0,2,1, 0,3,2 };
    std::vector<uint8_t> png = make_cutout_4x4_png();

    std::vector<uint8_t> bin;
    auto append_bin = [&](const void* src, size_t n) -> size_t {
        while ((bin.size() & 3u) != 0u) bin.push_back(0);
        size_t off = bin.size();
        const auto* b = static_cast<const uint8_t*>(src);
        bin.insert(bin.end(), b, b + n);
        return off;
    };
    size_t off_pos = append_bin(pos, sizeof(pos));
    size_t off_nrm = append_bin(nrm, sizeof(nrm));
    size_t off_uv  = append_bin(uv, sizeof(uv));
    size_t off_idx = append_bin(idx, sizeof(idx));
    size_t off_png = append_bin(png.data(), png.size());
    while ((bin.size() & 3u) != 0u) bin.push_back(0);

    char jbuf[2048];
    std::snprintf(jbuf, sizeof(jbuf),
        "{"
        "\"asset\":{\"version\":\"2.0\"},"
        "\"buffers\":[{\"byteLength\":%zu}],"
        "\"bufferViews\":["
          "{\"buffer\":0,\"byteOffset\":%zu,\"byteLength\":%zu},"
          "{\"buffer\":0,\"byteOffset\":%zu,\"byteLength\":%zu},"
          "{\"buffer\":0,\"byteOffset\":%zu,\"byteLength\":%zu},"
          "{\"buffer\":0,\"byteOffset\":%zu,\"byteLength\":%zu},"
          "{\"buffer\":0,\"byteOffset\":%zu,\"byteLength\":%zu}"
        "],"
        "\"accessors\":["
          "{\"bufferView\":0,\"componentType\":5126,\"count\":4,\"type\":\"VEC3\"},"
          "{\"bufferView\":1,\"componentType\":5126,\"count\":4,\"type\":\"VEC3\"},"
          "{\"bufferView\":2,\"componentType\":5126,\"count\":4,\"type\":\"VEC2\"},"
          "{\"bufferView\":3,\"componentType\":5123,\"count\":6,\"type\":\"SCALAR\"}"
        "],"
        "\"images\":[{\"bufferView\":4,\"mimeType\":\"image/png\"}],"
        "\"textures\":[{\"source\":0}],"
        "\"materials\":[{\"alphaMode\":\"MASK\",\"alphaCutoff\":0.5,\"doubleSided\":true,\"pbrMetallicRoughness\":{\"baseColorFactor\":[0.9,0.9,0.9,1],\"baseColorTexture\":{\"index\":0},\"metallicFactor\":0.0,\"roughnessFactor\":0.8}}],"
        "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0,\"NORMAL\":1,\"TEXCOORD_0\":2},\"indices\":3,\"material\":0}]}],"
        "\"nodes\":[{\"mesh\":0}]"
        "}",
        bin.size(),
        off_pos, sizeof(pos),
        off_nrm, sizeof(nrm),
        off_uv,  sizeof(uv),
        off_idx, sizeof(idx),
        off_png, png.size());

    std::string json(jbuf);
    while ((json.size() & 3u) != 0u) json.push_back(' ');

    std::vector<uint8_t> glb;
    auto push_u32 = [&](uint32_t v) {
        const auto* b = reinterpret_cast<const uint8_t*>(&v);
        glb.insert(glb.end(), b, b + 4);
    };
    uint32_t total = static_cast<uint32_t>(12u + 8u + json.size() + 8u + bin.size());
    push_u32(0x46546C67u);
    push_u32(2u);
    push_u32(total);
    push_u32(static_cast<uint32_t>(json.size()));
    push_u32(0x4E4F534Au);
    glb.insert(glb.end(), json.begin(), json.end());
    push_u32(static_cast<uint32_t>(bin.size()));
    push_u32(0x004E4942u);
    glb.insert(glb.end(), bin.begin(), bin.end());
    return write_binary_w(path, glb.data(), glb.size());
}

// Build UTF-8 Chinese-path .obj + .mtl + PNG texture
bool write_synthetic_obj(const std::wstring& dir, std::wstring& out_obj_path) {
    std::wstring png_path = dir + L"\\贴图_材质.png";
    std::wstring mtl_path = dir + L"\\测试材质.mtl";
    out_obj_path          = dir + L"\\测试模型_汉字.obj";

    auto png = make_valid_2x2_png();
    if (!write_binary_w(png_path, png.data(), png.size())) return false;

    const char* mtl_txt =
        "newmtl Au2Mat\n"
        "Kd 0.90 0.72 0.35\n"
        "Pm 0.65\n"
        "Pr 0.28\n"
        "map_Kd \xE8\xB4\xB4\xE5\x9B\xBE_\xE6\x9D\x90\xE8\xB4\xA8.png\n";
    if (!write_binary_w(mtl_path, mtl_txt, std::strlen(mtl_txt))) return false;

    const char* obj_txt =
        "mtllib \xE6\xB5\x8B\xE8\xAF\x95\xE6\x9D\x90\xE8\xB4\xA8.mtl\n"
        "usemtl Au2Mat\n"
        "v -1.0 -1.0  1.0\n"
        "v  1.0 -1.0  1.0\n"
        "v  1.0  1.0  1.0\n"
        "v -1.0  1.0  1.0\n"
        "v -1.0 -1.0 -1.0\n"
        "v  1.0 -1.0 -1.0\n"
        "v  1.0  1.0 -1.0\n"
        "v -1.0  1.0 -1.0\n"
        "vt 0.0 0.0\n"
        "vt 1.0 0.0\n"
        "vt 1.0 1.0\n"
        "vt 0.0 1.0\n"
        "f 1/1 2/2 3/3 4/4\n"
        "f 6/1 5/2 8/3 7/4\n"
        "f 2/1 6/2 7/3 3/4\n"
        "f 5/1 1/2 4/3 8/4\n"
        "f 4/1 3/2 7/3 8/4\n"
        "f 5/1 6/2 2/3 1/4\n";
    return write_binary_w(out_obj_path, obj_txt, std::strlen(obj_txt));
}

// Synthetic MMD .pmx v2.0 with 300 bones (vertices skinned to bone #290!) + 1 Vertex Morph ("あ")
bool write_synthetic_pmx_300bones(const std::wstring& path) {
    std::vector<uint8_t> b;
    auto put = [&](const void* src, size_t n) {
        const auto* p = static_cast<const uint8_t*>(src);
        b.insert(b.end(), p, p + n);
    };
    auto put_i32 = [&](int32_t v) { put(&v, 4); };
    auto put_u16 = [&](uint16_t v) { put(&v, 2); };
    auto put_u8  = [&](uint8_t v) { b.push_back(v); };
    auto put_f32 = [&](float v) { put(&v, 4); };
    auto put_wstr = [&](const std::wstring& s) {
        int32_t bytes = static_cast<int32_t>(s.size() * 2u);
        put_i32(bytes);
        if (bytes > 0) put(s.data(), static_cast<size_t>(bytes));
    };

    put("PMX ", 4);
    put_f32(2.0f);
    put_u8(8);
    const uint8_t globals[8] = { 0, 0, 2, 1, 1, 2, 1, 1 };
    put(globals, 8);
    put_wstr(L"テストPMX300"); put_wstr(L"TestPMX300"); put_wstr(L""); put_wstr(L"");

    // 4 vertices bound 100% to bone #290 (tests > 255 16-bit joint indices & 512-bone StructuredBuffer!)
    put_i32(4);
    const float vpos[4][3] = { {-0.7f,-0.7f,0}, {0.7f,-0.7f,0}, {0.7f,0.7f,0}, {-0.7f,0.7f,0} };
    const float vuv[4][2]  = { {0,1}, {1,1}, {1,0}, {0,0} };
    for (int i = 0; i < 4; ++i) {
        put(vpos[i], 12);
        const float n[3] = { 0, 0, -1 };
        put(n, 12);
        put(vuv[i], 8);
        put_u8(0); // BDEF1
        put_u16(290);
        put_f32(1.0f);
    }

    put_i32(6);
    const uint16_t faces[6] = { 0, 2, 1,  0, 3, 2 };
    put(faces, sizeof(faces));

    put_i32(0); // 0 textures

    put_i32(1); // 1 material
    put_wstr(L"材質1"); put_wstr(L"Mat1");
    const float diff[4] = { 0.35f, 0.85f, 0.92f, 1.0f };
    const float spec[3] = { 0.8f, 0.8f, 0.8f };
    const float amb[3]  = { 0.2f, 0.2f, 0.2f };
    const float ecol[4] = { 0, 0, 0, 1 };
    put(diff, 16); put(spec, 12); put_f32(32.0f); put(amb, 12);
    put_u8(0x01); // double sided
    put(ecol, 16); put_f32(1.0f);
    put_u8(0xFF); put_u8(0xFF); put_u8(0); put_u8(1); put_u8(0);
    put_wstr(L"");
    put_i32(6);

    // 300 bones
    put_i32(300);
    for (int bi = 0; bi < 300; ++bi) {
        std::wstring jname = (bi == 290) ? L"Arm290" : (L"B" + std::to_wstring(bi));
        put_wstr(jname);
        put_wstr(jname);
        const float bp[3] = { 0.0f, 0.0f, 0.0f };
        put(bp, 12);
        int16_t par = (bi == 0) ? static_cast<int16_t>(-1) : static_cast<int16_t>(0);
        put(&par, 2);
        put_i32(0);
        put_u16(0);
        const float tail[3] = { 0, 1, 0 };
        put(tail, 12);
    }

    // 1 Vertex Morph ("MouthA") shifting top vertices upward by +0.6
    put_i32(1);
    put_wstr(L"MouthA");
    put_wstr(L"MouthA");
    put_u8(3); // panel
    put_u8(1); // Vertex Morph
    put_i32(2);
    put_u16(2); const float d2[3] = { 0.0f, 0.6f, 0.0f }; put(d2, 12);
    put_u16(3); const float d3[3] = { 0.0f, 0.6f, 0.0f }; put(d3, 12);

    return write_binary_w(path, b.data(), b.size());
}

// Synthetic .vmd (Vocaloid Motion Data 0002) animating bone "Arm290" + morph "MouthA"
bool write_synthetic_vmd(const std::wstring& path) {
    std::vector<uint8_t> b;
    auto put = [&](const void* src, size_t n) {
        const auto* p = static_cast<const uint8_t*>(src);
        b.insert(b.end(), p, p + n);
    };
    auto put_u32 = [&](uint32_t v) { put(&v, 4); };

    char hdr[30] = {};
    std::memcpy(hdr, "Vocaloid Motion Data 0002", 25);
    put(hdr, 30);
    char model_name[20] = {};
    std::memcpy(model_name, "TestPMX300", 10);
    put(model_name, 20);

    // 2 bone keyframes for "Arm290" (frame 0 -> frame 30 = 1.0s)
    put_u32(2);
    for (int k = 0; k < 2; ++k) {
        char bname[15] = {};
        std::memcpy(bname, "Arm290", 6);
        put(bname, 15);
        put_u32(k == 0 ? 0u : 30u);
        const float pos[3] = { k == 0 ? 0.0f : 1.1f, k == 0 ? 0.0f : 0.35f, 0.0f };
        const float rot[4] = { 0.0f, 0.0f, k == 0 ? 0.0f : 0.258819f, k == 0 ? 1.0f : 0.965926f };
        put(pos, 12);
        put(rot, 16);
        // 64-byte cubic Bezier interpolation block (ease-in-out)
        uint8_t interp[64] = {};
        for (int c = 0; c < 4; ++c) {
            interp[0 + c]  = 40;  // x1
            interp[4 + c]  = 0;   // y1
            interp[8 + c]  = 87;  // x2
            interp[12 + c] = 127; // y2
        }
        put(interp, 64);
    }

    // 2 morph keyframes for "MouthA" (frame 0: 0.0 -> frame 30: 1.0)
    put_u32(2);
    for (int k = 0; k < 2; ++k) {
        char mname[15] = {};
        std::memcpy(mname, "MouthA", 6);
        put(mname, 15);
        put_u32(k == 0 ? 0u : 30u);
        float w = (k == 0) ? 0.0f : 1.0f;
        put(&w, 4);
    }

    return write_binary_w(path, b.data(), b.size());
}

struct MockHostState {
    std::wstring                      plugin_info;
    std::wstring                      mod_name;
    SCRIPT_MODULE_TABLE*              mod_table = nullptr;
    std::vector<FILTER_PLUGIN_TABLE*> filters;
    void (*clear_cache_fn)(EDIT_SECTION*) = nullptr;
} g_host_state;

void mock_log_msg(LOG_HANDLE*, LPCWSTR msg) {
    if (msg) std::wprintf(L"  [PluginLog] %ls\n", msg);
}
void mock_set_info(LPCWSTR info) { if (info) g_host_state.plugin_info = info; }
void mock_reg_filter(FILTER_PLUGIN_TABLE* ft) { if (ft) g_host_state.filters.push_back(ft); }
void mock_reg_mod(SCRIPT_MODULE_TABLE* mt) { g_host_state.mod_table = mt; g_host_state.mod_name = L"Mesh3D"; }
void mock_reg_mod_name(SCRIPT_MODULE_TABLE* mt, LPCWSTR name) { g_host_state.mod_table = mt; g_host_state.mod_name = name ? name : L""; }
void (*project_loaded)(PROJECT_FILE*)=nullptr;
std::wstring scene_file;
void mock_reg_clear_cache(void (*fn)(EDIT_SECTION*)) { g_host_state.clear_cache_fn = fn; }

// Exercise the registered host events rather than calling the scene manager
// directly. Object handles and effect handles intentionally use different ids.
namespace bridge_test {
EDIT_HANDLE editor{};
EDIT_INFO info{};
EDIT_SECTION section{};
OBJECT_HANDLE group=reinterpret_cast<OBJECT_HANDLE>(7);
OBJECT_HANDLE media=reinterpret_cast<OBJECT_HANDLE>(9);
OBJECT_HANDLE existing=reinterpret_cast<OBJECT_HANDLE>(11);
EFFECT_HANDLE control=reinterpret_cast<EFFECT_HANDLE>(11);
EFFECT_HANDLE output=reinterpret_cast<EFFECT_HANDLE>(12);
EFFECT_HANDLE input=reinterpret_cast<EFFECT_HANDLE>(4);
EFFECT_HANDLE standard=reinterpret_cast<EFFECT_HANDLE>(2);
void (*events[6])(void*){};
bool locked=false,enabled=true,eligible=true,fail=false,extra=false,disabled=false;
bool occupied=false,created=false,changed=false;
int edits=0,rollbacks=0,end=-1,mediaEnd=85,editState=0,classifications=0;
int state_queries=0;
HWND main_window=nullptr;

void bind(HOST_APP_TABLE& host) {
    info.layer_max=1;
    info.scene_id=10;
    section.get_layer_enable=[](int layer){return layer>0 || enabled;};
    section.get_layer_lock=[](int){return locked;};
    section.find_object=[](int layer,int frame)->OBJECT_HANDLE{
        if (layer==1 && frame<=mediaEnd) return media;
        if (layer==0 && created && frame<=end) return group;
        return layer==0 && occupied && frame<=900 ? existing : nullptr;
    };
    section.get_object_layer_frame=[](OBJECT_HANDLE h){
        if (h==group) return OBJECT_LAYER_FRAME{0,0,end};
        if (h==existing) return OBJECT_LAYER_FRAME{0,800,900};
        return OBJECT_LAYER_FRAME{1,0,mediaEnd};
    };
    section.get_object_flag=[](OBJECT_HANDLE h,OBJECT_FLAG_TYPE f){
        return h==media && f==OBJECT_FLAG_TYPE::ENABLE_GROUP && eligible;
    };
    section.get_object_section_num=[](OBJECT_HANDLE){return 1;};
    section.get_object_id=[](OBJECT_HANDLE h)->int64_t{return h==media?99:77;};
    section.find_effect=[](OBJECT_HANDLE h,LPCWSTR n)->EFFECT_HANDLE {
        if (h==media && !wcscmp(n,L"標準描画")) return standard;
        if (h==group && created) {
            if (!wcscmp(n,L"グループ制御")) return control;
            if (!wcscmp(n,L"GfxCore Layer Output")) return output;
        }
        return nullptr;
    };
    section.get_effect_name=[](EFFECT_HANDLE h){return h==input ? L"図形" : L"Other";};
    section.get_effect_type_flag=[](EFFECT_HANDLE h,int* t,int* f){
        *t=h==input?EDIT_HANDLE::EFFECT_TYPE_INPUT:EDIT_HANDLE::EFFECT_TYPE_FILTER;
        *f=EDIT_HANDLE::EFFECT_FLAG_VIDEO;return true;
    };
    section.get_effect_item_value=[](EFFECT_HANDLE,LPCWSTR){return "通常";};
    section.get_effect_list=[](OBJECT_HANDLE h,EFFECT_HANDLE* list,int size) {
        if (h==media) ++classifications;
        if (size<3) return 0;
        list[0]=h==group?control:input;
        list[1]=h==group?output:standard;
        list[2]=reinterpret_cast<EFFECT_HANDLE>(15);
        return (h==group?changed:extra)?3:2;
    };
    section.get_effect_enable=[](EFFECT_HANDLE h){return !disabled || h!=output;};
    section.create_object=[](LPCWSTR n,int layer,int start,int length)->OBJECT_HANDLE {
        if (wcscmp(n,L"グループ制御") || layer || start || created || occupied || length<=0) return nullptr;
        end=length-1;
        created=true;
        return group;
    };
    section.create_effect=[](OBJECT_HANDLE h,LPCWSTR n)->EFFECT_HANDLE {
        return h==group && !fail && !wcscmp(n,L"GfxCore Layer Output") ? output : nullptr;
    };
    section.delete_object=[](OBJECT_HANDLE h){if (h==group) {created=false;++rollbacks;}};
    section.move_object_section=[](OBJECT_HANDLE h,int k,int pos) {
        if (h!=group || k!=1) return false;
        end=pos;
        return true;
    };
    editor.get_edit_state=[](){++state_queries;return editState;};
    editor.get_edit_info=[](EDIT_INFO* dest,int){*dest=info;};
    editor.call_read_section_param=[](void* arg,void (*callback)(void*,EDIT_SECTION*)){
        section.info=nullptr;
        callback(arg,&section);
        return true;
    };
    editor.call_edit_section_param=[](void* arg,void (*callback)(void*,EDIT_SECTION*)){
        section.info=&info;
        ++edits;
        callback(arg,&section);
        return true;
    };
    host.create_edit_handle=[](){return &editor;};
    host.register_event_listener=[](EVENT_TYPE id,void*,void (*fn)(void*)){
        if (unsigned(id)<6) events[unsigned(id)]=fn;
    };
}

void drain(unsigned duration=235) {
    const auto finish=GetTickCount64()+duration;
    while (GetTickCount64()<finish) {
        MSG m{};
        while (PeekMessageW(&m,nullptr,0,0,PM_REMOVE)) DispatchMessageW(&m);
        MsgWaitForMultipleObjects(0,nullptr,FALSE,12,QS_ALLINPUT);
    }
}

void pump(EVENT_TYPE id=EVENT_TYPE::UPDATE_OBJECT) {
    if (auto fn=events[unsigned(id)]) fn(nullptr);
    drain();
}

void check_startup() {
    // A startup dialog can pump messages long before the edit context exists.
    occupied=true;
    drain();
    CHECK(!state_queries && !edits,"Registration alone never queries the editor");
    editor.get_host_app_window=[](){return main_window;};
    state_queries=0;
    if (project_loaded) project_loaded(nullptr);
    drain();
    CHECK(!state_queries && !edits,"Project notification waits for a main window");
    main_window=CreateWindowExW(0,L"STATIC",L"",WS_POPUP|WS_DISABLED,0,0,1,1,
                                nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    CHECK(main_window!=nullptr,"Created disabled host window");
    state_queries=0;
    pump();
    CHECK(!state_queries && !edits,"Modal startup does not touch the edit context");
    state_queries=0;
    EnableWindow(main_window,TRUE);
    drain(600);
    CHECK(state_queries==1 && !edits,"Pending update resumes once after the dialog closes");
    editor.get_host_app_window=nullptr;
    DestroyWindow(main_window);
    main_window=nullptr;
    occupied=false;
}

void check_events() {
    CHECK(events[1] && events[3] && events[5],"Registered scene graph event listeners for export invalidation");
    occupied=true;
    pump();
    occupied=false;
    locked=true;
    pump();
    locked=false;
    enabled=false;
    pump();
    enabled=true;
    eligible=false;
    pump();
    eligible=true;
    extra=true;
    pump();
    extra=false;
    editState=EDIT_HANDLE::EDIT_STATE_SAVE;
    pump();
    editState=0;
    // With Layer 1 empty, visible, unlocked and eligible media on Layer 2+,
    // automatic Layer-1 Group Control insertion MUST stay disabled by default.
    pump(EVENT_TYPE::CHANGE_EDIT_STATE);
    pump(EVENT_TYPE::UPDATE_OBJECT);
    ++info.scene_id;
    if (events[1]) for (int i=0;i<20;++i) events[1](nullptr);
    pump(EVENT_TYPE::CHANGE_EDIT_SCENE);
    pump(EVENT_TYPE::UPDATE_OBJECT);
    mediaEnd=150;
    pump(EVENT_TYPE::UPDATE_OBJECT);
    CHECK(!created && edits==0 && rollbacks==0,
          "Automatic Layer-1 Group Control insertion is disabled by default (never spawns unsolicited Group Control)");
    // Simulate a user manually adding a Group Control on Layer 1 for the
    // downstream manual group-output and export-cache tests.
    created=true;
    end=mediaEnd;
}
} // namespace bridge_test

struct MockModCall {
    std::string                                  str_arg0;
    void*                                        data_arg0 = nullptr;
    bool                                         has_data_arg0 = false;
    std::vector<double>                          pos_nums;
    std::unordered_map<std::string, double>      tbl_num;
    std::unordered_map<std::string, std::string> tbl_str;
    std::unordered_map<std::string, bool>        tbl_bool;
    bool                                         arg0_is_table = false;
    int                                          table_arg_idx = 0;

    int                                  res_int  = 0;
    bool                                 res_bool = false;
    std::string                          last_error;
    std::unordered_map<std::string, int> res_table_int;
} g_call;

int mock_get_param_num() {
    if (g_call.has_data_arg0) {
        if (g_call.arg0_is_table && g_call.table_arg_idx == 3) return 4;
        return 1 + static_cast<int>(g_call.pos_nums.size());
    }
    return (g_call.arg0_is_table || !g_call.str_arg0.empty()) ? 1 : 0;
}
void* mock_get_param_data(int idx) { return (idx == 0 && g_call.has_data_arg0) ? g_call.data_arg0 : nullptr; }
int mock_get_param_int(int idx) {
    if (idx >= 1 && static_cast<size_t>(idx - 1) < g_call.pos_nums.size()) {
        return static_cast<int>(std::llround(g_call.pos_nums[static_cast<size_t>(idx - 1)]));
    }
    return 0;
}
double mock_get_param_double(int idx) {
    if (idx >= 1 && static_cast<size_t>(idx - 1) < g_call.pos_nums.size()) {
        return g_call.pos_nums[static_cast<size_t>(idx - 1)];
    }
    return 0.0;
}
bool mock_get_param_boolean(int idx) {
    if (idx >= 1 && static_cast<size_t>(idx - 1) < g_call.pos_nums.size()) {
        return g_call.pos_nums[static_cast<size_t>(idx - 1)] != 0.0;
    }
    return false;
}
LPCSTR mock_get_param_string(int idx) { return (idx == 0) ? g_call.str_arg0.c_str() : nullptr; }
int mock_get_param_table_int(int idx, LPCSTR key) {
    if (idx != g_call.table_arg_idx || !key) return 0;
    auto it = g_call.tbl_num.find(key);
    return (it != g_call.tbl_num.end()) ? static_cast<int>(it->second) : 0;
}
double mock_get_param_table_double(int idx, LPCSTR key) {
    if (idx != g_call.table_arg_idx || !key) return 0.0;
    auto it = g_call.tbl_num.find(key);
    return (it != g_call.tbl_num.end()) ? it->second : 0.0;
}
LPCSTR mock_get_param_table_string(int idx, LPCSTR key) {
    if (idx != g_call.table_arg_idx || !key) return nullptr;
    auto it = g_call.tbl_str.find(key);
    return (it != g_call.tbl_str.end()) ? it->second.c_str() : nullptr;
}
bool mock_get_param_table_boolean(int idx, LPCSTR key) {
    if (idx != g_call.table_arg_idx || !key) return false;
    auto it = g_call.tbl_bool.find(key);
    if (it != g_call.tbl_bool.end()) return it->second;
    auto itn = g_call.tbl_num.find(key);
    return (itn != g_call.tbl_num.end()) ? (itn->second != 0.0) : false;
}
PARAM_TYPE mock_get_param_type(int idx) {
    if (g_call.has_data_arg0) {
        if (idx == 0) return PARAM_TYPE::LIGHTUSERDATA;
        if (g_call.arg0_is_table && idx == g_call.table_arg_idx) return PARAM_TYPE::TABLE;
        if (idx >= 1 && static_cast<size_t>(idx - 1) < g_call.pos_nums.size()) return PARAM_TYPE::NUMBER;
        return PARAM_TYPE::NONE;
    }
    if (idx == 0 && g_call.arg0_is_table) return PARAM_TYPE::TABLE;
    if (idx == 0 && !g_call.str_arg0.empty()) return PARAM_TYPE::STRING;
    return PARAM_TYPE::NONE;
}
void mock_push_result_int(int v) { g_call.res_int = v; }
void mock_push_result_boolean(bool v) { g_call.res_bool = v; }
void mock_push_result_table_int(LPCSTR* keys, int* vals, int num) {
    g_call.res_table_int.clear();
    for (int i = 0; i < num; ++i) g_call.res_table_int[keys[i]] = vals[i];
}
void mock_set_error(LPCSTR msg) { g_call.last_error = msg ? msg : "unknown"; }

SCRIPT_MODULE_PARAM make_mock_mod_param() {
    SCRIPT_MODULE_PARAM p{};
    p.get_param_num           = &mock_get_param_num;
    p.get_param_int           = &mock_get_param_int;
    p.get_param_double        = &mock_get_param_double;
    p.get_param_boolean       = &mock_get_param_boolean;
    p.get_param_data          = &mock_get_param_data;
    p.get_param_string        = &mock_get_param_string;
    p.get_param_table_int     = &mock_get_param_table_int;
    p.get_param_table_double  = &mock_get_param_table_double;
    p.get_param_table_string  = &mock_get_param_table_string;
    p.get_param_table_boolean = &mock_get_param_table_boolean;
    p.get_param_type          = &mock_get_param_type;
    p.push_result_int         = &mock_push_result_int;
    p.push_result_boolean     = &mock_push_result_boolean;
    p.push_result_table_int   = &mock_push_result_table_int;
    p.set_error               = &mock_set_error;
    return p;
}

void (*find_mod_fn(const wchar_t* name))(SCRIPT_MODULE_PARAM*) {
    if (!g_host_state.mod_table || !g_host_state.mod_table->functions) return nullptr;
    for (auto* f = g_host_state.mod_table->functions; f->name != nullptr; ++f) {
        if (std::wcscmp(f->name, name) == 0) return f->func;
    }
    return nullptr;
}

FILTER_PLUGIN_TABLE* find_filter(const wchar_t* name) {
    for (auto* f : g_host_state.filters) {
        if (f && f->name && std::wcscmp(f->name, name) == 0) return f;
    }
    return nullptr;
}

ID3D11Texture2D* g_active_tex = nullptr;
ID3D11Texture2D* g_scene_target = nullptr;
int g_set_image_w = 0, g_set_image_h = 0;
ID3D11Texture2D* mock_get_image_texture2d() { return g_active_tex; }
void mock_set_image_data(const PIXEL_RGBA*, int w, int h) { g_set_image_w = w; g_set_image_h = h; }

unsigned settings_menus=0, unexpected_menus=0;
bool native_continues=true;
int native_calls=0;
FILTER_PLUGIN_TABLE native_source{
    FILTER_PLUGIN_TABLE::FLAG_VIDEO, L"Native media", L"GfxCore", L"", nullptr,
    [](FILTER_PROC_VIDEO*) {++native_calls; return native_continues;}, nullptr, nullptr, nullptr
};
FILTER_ITEM_TRACK mock_token{L"token",93,0,2147483647.0,1.0};
FILTER_ITEM_STRING mock_key{L"token_str",L""};
void* mock_items[]{&mock_token,&mock_key,nullptr};
int receipt_mode=0;
FILTER_PLUGIN_TABLE mock_dispatch{
    FILTER_PLUGIN_TABLE::FLAG_VIDEO,L"Test::Dispatch",L"GfxCore",L"",mock_items,
    [](FILTER_PROC_VIDEO*) {
        if (receipt_mode==1) return true;
        aul2_dispatch::Receipt receipt(receipt_mode==2 ? 94 : 93);
        receipt.complete(receipt_mode!=3);
        return receipt_mode!=4;
    },nullptr,nullptr,nullptr
};
bool g_mock_camera_on = false;
int submitted_vertices = 0;
double submitted_position=0;
// Emulate only the output of the host vertex shader. The real plugin must
// bind a non-rasterizing stream-output target and recover the camera from it.
XMFLOAT4X4 orbit_clip;
int probes=0;
bool project_editor(VERTEX_TYPE type,const void* data,int count,LPCWSTR) {
    if (count!=6 || type!=VERTEX_TYPE::TRIANGLE_COLOR_NORM || !data) return false;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    g_scene_target->GetDevice(&device);
    device->GetImmediateContext(&ctx);
    ComPtr<ID3D11Buffer> stream;
    ctx->SOGetTargets(1,&stream);
    ComPtr<ID3D11GeometryShader> gs;
    ctx->GSGetShader(&gs,nullptr,nullptr);
    if (!stream || !gs) return false;
    const auto* v=static_cast<const VERTEX_COLOR_NORM*>(data);
    XMFLOAT4 values[6]{};
    for (int i=0;i<6;++i) {
        if (v[i].a!=0 || v[i].r!=0 || v[i].g!=0 || v[i].b!=0) return false;
        auto pos=XMVectorSet(v[i].x,v[i].y,v[i].z,1);
        XMStoreFloat4(&values[i],XMVector4Transform(pos,XMLoadFloat4x4(&orbit_clip)));
    }
    ctx->SOSetTargets(0,nullptr,nullptr);
    ctx->UpdateSubresource(stream.Get(),0,nullptr,values,0,0);
    ++probes;
    return true;
}
bool accept_geometry = true;
bool record_mesh(VERTEX_TYPE type, const void* data, int count, LPCWSTR) {
    if (!accept_geometry || !data || type!=VERTEX_TYPE::TRIANGLE_COLOR_NORM || count<3 || count%3) return false;
    const auto* v = static_cast<const VERTEX_COLOR_NORM*>(data);
    submitted_position=0;
    float lo = v->z, hi = v->z;
    double last_depth=1e30;
    const auto group=XMMatrixRotationY(0.15f) * XMMatrixTranslation(32.0f, -16.0f, 0.0f);
    for (int i=0; i<count; i+=3) {
        // Apply the host group as in mock_get_group_matrix before computing camera depth.
        double depth=0;
        for (int j=i; j<i+3; ++j) {
            const auto point=XMVector3TransformCoord(XMVectorSet(v[j].x,v[j].y,v[j].z,1), group);
            depth+=-128.*XMVectorGetX(point)+180.*XMVectorGetY(point)+1024.*XMVectorGetZ(point);
        }
        if (depth>last_depth+1.) return false;
        last_depth=depth;
    }
    for (int i=0; i<count; ++i) {
        if (!std::isfinite(v[i].x+v[i].y+v[i].z+v[i].vx+v[i].vy+v[i].vz+v[i].r+v[i].a)) return false;
        submitted_position+=(v[i].x+2.0*v[i].y+3.0*v[i].z)*(i+1);
        lo = (std::min)(lo,v[i].z);
        hi = (std::max)(hi,v[i].z);
    }
    if (hi-lo<10) return false;
    submitted_vertices = count;
    return true;
}
int  g_cam_reads = 0;
int  g_grp_reads = 0;
CAMERA_MODE mock_get_camera_mode() { return g_mock_camera_on ? CAMERA_MODE::ON : CAMERA_MODE::OFF; }
OBJECT_HANDLE mock_get_camera_control_object() { return g_mock_camera_on ? reinterpret_cast<OBJECT_HANDLE>(0x1234) : nullptr; }
bool mock_get_group_matrix(DirectX::XMMATRIX* m) {
    if (!g_mock_camera_on || !m) return false;
    ++g_grp_reads;
    *m = XMMatrixRotationY(0.15f) * XMMatrixTranslation(32.0f, -16.0f, 0.0f);
    return true;
}
bool mock_get_object_track_value(OBJECT_HANDLE obj, LPCWSTR effect, LPCWSTR item, double, double* value) {
    if (!obj || !effect || !item || !value || std::wcscmp(effect, L"カメラ制御") != 0) return false;
    ++g_cam_reads;
    if (std::wcscmp(item, L"X") == 0)      { *value = 128.0;   return true; }
    if (std::wcscmp(item, L"Y") == 0)      { *value = -180.0;  return true; }
    if (std::wcscmp(item, L"Z") == 0)      { *value = -1024.0; return true; }
    if (std::wcscmp(item, L"目標X") == 0)  { *value = 0.0;     return true; }
    if (std::wcscmp(item, L"目標Y") == 0)  { *value = 0.0;     return true; }
    if (std::wcscmp(item, L"目標Z") == 0)  { *value = 0.0;     return true; }
    if (std::wcscmp(item, L"傾き") == 0)   { *value = 5.0;     return true; }
    if (std::wcscmp(item, L"視野角") == 0) { *value = 42.0;    return true; }
    return false;
}

struct RecordedAnchor {
    int index;
    float x, y, z;
    void (*cb)(ANCHOR_SECTION*);
};
std::vector<RecordedAnchor> g_anchors;
int g_anchor_lines = 0;
int g_anchor_track_updates = 0;

void mock_set_anchor_move_point(int index, float x, float y, float z, int, void (*cb)(ANCHOR_SECTION*)) {
    g_anchors.push_back({ index, x, y, z, cb });
}
void mock_set_anchor_line_color(float, float, float, float, float, float, int, PIXEL_RGBA) {
    ++g_anchor_lines;
}
void mock_set_filter_item_track_value(void* track_ptr, int, float value) {
    if (track_ptr) {
        static_cast<FILTER_ITEM_TRACK*>(track_ptr)->value = static_cast<double>(value);
        ++g_anchor_track_updates;
    }
}

FILTER_ITEM_TRACK* find_track_item(FILTER_PLUGIN_TABLE* ft, const wchar_t* name) {
    if (!ft || !ft->items) return nullptr;
    for (int i = 0; ft->items[i] != nullptr; ++i) {
        auto* type = *static_cast<LPCWSTR*>(ft->items[i]);
        if (type && std::wcscmp(type, L"track2") == 0) {
            auto* tr = static_cast<FILTER_ITEM_TRACK*>(ft->items[i]);
            if (tr->name && std::wcscmp(tr->name, name) == 0) return tr;
        }
    }
    return nullptr;
}

FILTER_ITEM_SELECT* find_select_item(FILTER_PLUGIN_TABLE* ft, const wchar_t* name) {
    if (!ft || !ft->items) return nullptr;
    for (int i = 0; ft->items[i] != nullptr; ++i) {
        auto* type = *static_cast<LPCWSTR*>(ft->items[i]);
        if (type && std::wcscmp(type, L"select") == 0) {
            auto* sel = static_cast<FILTER_ITEM_SELECT*>(ft->items[i]);
            if (sel->name && std::wcscmp(sel->name, name) == 0) return sel;
        }
    }
    return nullptr;
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    const wchar_t* dll_path = (argc >= 2) ? argv[1] : L"Mesh3D.aux2";
    std::wprintf(L"=== Mesh3D.aux2 v1.0.0 D3D11 Verification Suite ===\n");
    std::wprintf(L"Target DLL: %ls\n", dll_path);

    const bool force_warp = argc >= 3 && std::wcscmp(argv[2], L"--warp") == 0;
    aul2::test::D3D11TestDevice test_device;
    const bool layer_bench=argc>6 && !wcscmp(argv[6],L"--layer-bench");
    const bool created = test_device.create(force_warp,!layer_bench);
    CHECK(created, "Created D3D11 device and identified adapter");
    if (!created) return 1;
    auto* raw_dev = test_device.device.Get();
    auto* raw_ctx = test_device.context.Get();

    HMODULE hmod = LoadLibraryW(dll_path);
    CHECK(hmod != nullptr, "LoadLibraryW(Mesh3D.aux2)");
    if (!hmod) return 1;

    using FnRequiredVersion = DWORD (*)();
    using FnInitLogger      = void (*)(LOG_HANDLE*);
    using FnInitConfig      = void (*)(CONFIG_HANDLE*);
    using FnInitCache       = void (*)(CACHE_HANDLE*);
    using FnInitPlugin      = bool (*)(DWORD);
    using FnUninitPlugin    = void (*)();
    using FnRegisterPlugin  = void (*)(HOST_APP_TABLE*);
    using FnGetSRV          = ID3D11ShaderResourceView* (*)();
    using FnGetAovMeta      = bool (*)(uint32_t, Aul2AovMeta*);

    auto fn_req    = reinterpret_cast<FnRequiredVersion>(GetProcAddress(hmod, "RequiredVersion"));
    auto fn_log    = reinterpret_cast<FnInitLogger>(GetProcAddress(hmod, "InitializeLogger"));
    auto fn_cfg    = reinterpret_cast<FnInitConfig>(GetProcAddress(hmod, "InitializeConfig"));
    auto fn_cache  = reinterpret_cast<FnInitCache>(GetProcAddress(hmod, "InitializeCache"));
    auto fn_init   = reinterpret_cast<FnInitPlugin>(GetProcAddress(hmod, "InitializePlugin"));
    auto fn_uninit = reinterpret_cast<FnUninitPlugin>(GetProcAddress(hmod, "UninitializePlugin"));
    auto fn_reg    = reinterpret_cast<FnRegisterPlugin>(GetProcAddress(hmod, "RegisterPlugin"));
    auto fn_depth  = reinterpret_cast<FnGetSRV>(GetProcAddress(hmod, "Mesh3D_GetLastDepthSRV"));
    auto fn_normal = reinterpret_cast<FnGetSRV>(GetProcAddress(hmod, "Mesh3D_GetLastNormalSRV"));
    auto fn_meta   = reinterpret_cast<FnGetAovMeta>(GetProcAddress(hmod, "Aul2Box_GetAovMeta"));

    CHECK(fn_req && fn_log && fn_cfg && fn_cache && fn_init && fn_uninit && fn_reg && fn_depth && fn_normal && fn_meta,
          "All 7 official .aux2 exports + DepthSRV + NormalSRV + Aul2Box_GetAovMeta resolved");
    CHECK(fn_req() == 2003500, "RequiredVersion() == 2003500 (runtime version-gated)");

    LOG_HANDLE mock_logger{ &mock_log_msg, &mock_log_msg, &mock_log_msg, &mock_log_msg, &mock_log_msg };
    CONFIG_HANDLE mock_config{};
    CACHE_HANDLE mock_cache{};
    fn_log(&mock_logger);
    fn_cfg(&mock_config);
    fn_cache(&mock_cache);
    CHECK(fn_init(2012300), "InitializePlugin(2012300) returned true");

    HOST_APP_TABLE mock_host{};
    mock_host.set_plugin_information       = &mock_set_info;
    mock_host.register_edit_menu=[](LPCWSTR name,void (*fn)(EDIT_SECTION*)) {
        if(name && fn && wcscmp(name,L"Aul2Box\\Settings\\Mesh3D Settings")==0) ++settings_menus;
        else ++unexpected_menus;
    };
    mock_host.register_filter_plugin       = &mock_reg_filter;
    mock_host.register_script_module       = &mock_reg_mod;
    mock_host.register_script_module_name  = &mock_reg_mod_name;
    mock_host.register_clear_cache_handler = &mock_reg_clear_cache;
    mock_host.register_project_load_handler = [](void (*handler)(PROJECT_FILE*)){ project_loaded=handler; };
    bridge_test::bind(mock_host);
    fn_reg(&mock_host);
    bridge_test::check_startup();

    CHECK(g_host_state.mod_table != nullptr && g_host_state.mod_name == L"Mesh3D", "Registered script module 'Mesh3D'");
    CHECK(g_host_state.filters.size() == 6, "Registered PBR, dispatch and independent scene nodes");
    CHECK(g_host_state.clear_cache_fn != nullptr, "Registered clear_cache handler");

    auto* f_pbr  = find_filter(L"Mesh3D PBR Model");
    auto* f_disp = find_filter(L"Mesh3D::Dispatch");
    CHECK(f_pbr != nullptr && f_disp != nullptr, "Found 'Mesh3D PBR Model' and 'Mesh3D::Dispatch'");
    CHECK(f_pbr && (f_pbr->flag & FILTER_PLUGIN_TABLE::FLAG_INPUT) != 0 &&
          (f_pbr->flag & FILTER_PLUGIN_TABLE::FLAG_USERDATA) != 0 && f_pbr->func_create && f_pbr->func_destroy,
          "'Mesh3D PBR Model' has FLAG_INPUT | FLAG_USERDATA + func_create/func_destroy");
    CHECK(f_disp && (f_disp->flag & FILTER_PLUGIN_TABLE::FLAG_HIDEMENU) != 0,
          "'Mesh3D::Dispatch' has FLAG_HIDEMENU set on host 2012300");

    SCRIPT_MODULE_PARAM mp = make_mock_mod_param();
    auto fn_caps    = find_mod_fn(L"get_capabilities");
    auto fn_prep    = find_mod_fn(L"prepare_render");
    auto fn_preload = find_mod_fn(L"preload_mesh");
    auto fn_info    = find_mod_fn(L"get_mesh_info");
    auto fn_clear   = find_mod_fn(L"clear_cache");
    CHECK(fn_caps && fn_prep && fn_preload && fn_info && fn_clear, "Resolved required Mesh3D script module functions");

    if (fn_caps) {
        g_call = MockModCall{};
        fn_caps(&mp);
        CHECK(g_call.res_table_int["shader_count"] == 34 &&
              g_call.res_table_int["shadow_map_size"] == 2048 &&
              g_call.res_table_int["max_bones"] == 512 &&
              g_call.res_table_int["has_hdri_ibl"] == 1 &&
              g_call.res_table_int["has_shadow_catcher"] == 1 &&
              g_call.res_table_int["has_pcss"] == 1 &&
              g_call.res_table_int["has_xegtao"] == 1 &&
              g_call.res_table_int["has_vmd"] == 1 &&
              g_call.res_table_int["has_morphs"] == 1 &&
              g_call.res_table_int["has_normal_export"] == 1 &&
              g_call.res_table_int["has_min_depth_resolve"] == 1 &&
              g_call.res_table_int["hardware_pbr"] == 1,
              "get_capabilities() reports 34 DXBC shaders, 512 bones, HDRI IBL, PCSS, Shadow Catcher, XeGTAO, VMD, Morphs, Min-Depth");
    }

    auto* disp_tok_track = static_cast<FILTER_ITEM_TRACK*>(f_disp->items[0]);

    // 1. 1920x1080 Hardware Benchmark + Linear FP16 PBR + PCSS + Min-Depth/Normal AOV Bus v2
    {
        const uint32_t kW = 1920, kH = 1080;
        ComPtr<ID3D11Texture2D> tex_1080, stg_1080;
        {
            D3D11_TEXTURE2D_DESC td{};
            td.Width = kW; td.Height = kH; td.MipLevels = 1; td.ArraySize = 1;
            td.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            td.SampleDesc.Count = 1;
            td.Usage = D3D11_USAGE_DEFAULT;
            td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET | D3D11_BIND_UNORDERED_ACCESS;
            CHECK(SUCCEEDED(raw_dev->CreateTexture2D(&td, nullptr, tex_1080.GetAddressOf())),
                  "Created 1920x1080 DXGI_FORMAT_R16G16B16A16_FLOAT HDR target texture");

            td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            CHECK(SUCCEEDED(raw_dev->CreateTexture2D(&td, nullptr, stg_1080.GetAddressOf())),
                  "Created 1920x1080 FP16 staging texture");
        }

        SCENE_INFO  sc{ static_cast<int>(kW), static_cast<int>(kH), 60, 1 };
        OBJECT_INFO ob{}; ob.width = static_cast<int>(kW); ob.height = static_cast<int>(kH);
        FILTER_PROC_VIDEO fpv{};
        fpv.scene               = &sc;
        fpv.object              = &ob;
        fpv.get_image_texture2d = &mock_get_image_texture2d;
        g_active_tex            = tex_1080.Get();

        auto render_1080 = [&](bool shadows_on, int frame_i) -> bool {
            g_call = MockModCall{};
            g_call.arg0_is_table = true;
            g_call.tbl_num["model_type"]      = 0.0;
            g_call.tbl_bool["ground_plane"]   = true;
            g_call.tbl_num["ground_y"]        = -1.20;
            g_call.tbl_num["cam_yaw"]         = 0.0;
            g_call.tbl_num["cam_pitch"]       = 22.0;
            g_call.tbl_num["cam_dist"]        = 4.6;
            g_call.tbl_num["cam_fov"]         = 45.0;
            g_call.tbl_num["metallic"]        = 0.75;
            g_call.tbl_num["roughness"]       = 0.24;
            g_call.tbl_num["anisotropy"]      = 0.30;
            g_call.tbl_num["clearcoat"]       = 0.35;
            g_call.tbl_num["iridescence"]     = 0.50;
            g_call.tbl_num["film_nm"]         = 480.0;
            g_call.tbl_num["key_azim"]        = 35.0;
            g_call.tbl_num["key_elev"]        = 48.0;
            g_call.tbl_num["key_intensity"]   = 4.2;
            g_call.tbl_num["rim_intensity"]   = 1.4;
            g_call.tbl_num["ibl_intensity"]   = 0.45;
            g_call.tbl_bool["cast_shadows"]   = shadows_on;
            g_call.tbl_num["shadow_softness"] = 0.015;
            g_call.tbl_num["ao_strength"]     = 0.65;
            g_call.tbl_num["tonemap"]         = 2.0;
            fn_prep(&mp);
            ob.frame = frame_i;
            disp_tok_track->value = static_cast<double>(g_call.res_int);
            return f_disp->func_proc_video(&fpv);
        };

        CHECK(render_1080(true, 0), "Warm-up 1920x1080 4xMSAA + GPU IBL + 2048^2 PCSS + Min-Depth + XeGTAO");
        bool rendered = render_1080(true, 1);

        ComPtr<ID3D11Query> q_ev;
        D3D11_QUERY_DESC qd{ D3D11_QUERY_EVENT, 0 };
        raw_dev->CreateQuery(&qd, q_ev.GetAddressOf());
        auto sync_gpu = [&]() {
            if (!q_ev) return;
            raw_ctx->End(q_ev.Get());
            raw_ctx->Flush();
            BOOL done = FALSE;
            while (raw_ctx->GetData(q_ev.Get(), &done, sizeof(done), 0) == S_FALSE) {
                Sleep(0);
            }
        };

        sync_gpu();
        constexpr int kBenchFrames = 20;
        auto t0 = std::chrono::high_resolution_clock::now();
        for (int i = 0; i < kBenchFrames; ++i) {
            rendered = render_1080(true, i + 2) && rendered;
        }
        sync_gpu();
        auto t1 = std::chrono::high_resolution_clock::now();
        double avg_ms = std::chrono::duration<double, std::milli>(t1 - t0).count() / static_cast<double>(kBenchFrames);
        std::printf("  [BENCH] 1920x1080 4xMSAA PBR + Cubemap IBL + 2048^2 PCSS + Min-Depth + XeGTAO: %.3f ms/frame (%.1f FPS)\n",
                    avg_ms, 1000.0 / (std::max)(avg_ms, 0.001));
        CHECK(rendered, "All 1080p full pipeline frames rendered");
        if (test_device.software) {
            std::puts("  [INFO] Software renderer: 3.0 ms hardware target is informational only");
        } else {
            CHECK(avg_ms < 3.0, "Hardware GPU 1920x1080 full pipeline frame time < 3.0 ms");
        }

        auto img_sh = readback_fp16(raw_ctx, tex_1080.Get(), stg_1080.Get(), kW, kH);
        auto st_sh  = analyze_frame(img_sh);
        Pixel4f corner = img_sh[0];
        Pixel4f center = img_sh[(kH / 2) * kW + (kW / 2)];
        std::printf("  [INFO] 1080p Linear FP16: non_finite=%d, corner=(%.3f,%.3f,%.3f,a=%.3f), center=(%.3f,%.3f,%.3f,a=%.3f), lit_px=%d\n",
                    st_sh.non_finite, corner.r, corner.g, corner.b, corner.a, center.r, center.g, center.b, center.a, st_sh.lit_pixels);
        CHECK(st_sh.non_finite == 0, "Zero non-finite (NaN/Inf) pixels across 2,073,600 1080p FP16 pixels");
        CHECK(corner.a == 0.0f && corner.r == 0.0f && corner.g == 0.0f && corner.b == 0.0f,
              "Transparent corner (0,0) has exact alpha == 0.0 and RGB == 0.0");
        CHECK(center.a > 0.99f && (center.r + center.g + center.b) > 0.05f,
              "Lit sphere center has alpha == 1.0 and valid Linear FP16 PBR radiance");

        // Verify Depth SRV + Normal SRV + Aul2Box_GetAovMeta
        ComPtr<ID3D11ShaderResourceView> dep_srv, nrm_srv;
        dep_srv.Attach(fn_depth());
        nrm_srv.Attach(fn_normal());
        bool depth_ok = false, norm_ok = false;
        if (dep_srv) {
            ComPtr<ID3D11Resource> res; dep_srv->GetResource(res.GetAddressOf());
            ComPtr<ID3D11Texture2D> dtex;
            if (res && SUCCEEDED(res.As(&dtex))) {
                D3D11_TEXTURE2D_DESC dd{}; dtex->GetDesc(&dd);
                depth_ok = (dd.Width == kW && dd.Height == kH && dd.Format == DXGI_FORMAT_R32_FLOAT);
            }
        }
        if (nrm_srv) {
            ComPtr<ID3D11Resource> res; nrm_srv->GetResource(res.GetAddressOf());
            ComPtr<ID3D11Texture2D> ntex;
            if (res && SUCCEEDED(res.As(&ntex))) {
                D3D11_TEXTURE2D_DESC nd{}; ntex->GetDesc(&nd);
                norm_ok = (nd.Width == kW && nd.Height == kH && nd.Format == DXGI_FORMAT_R16G16B16A16_FLOAT);
            }
        }
        CHECK(depth_ok, "Mesh3D_GetLastDepthSRV() returns valid 1920x1080 R32_FLOAT linear depth SRV");
        CHECK(norm_ok,  "Mesh3D_GetLastNormalSRV() returns valid 1920x1080 R16G16B16A16_FLOAT world normal SRV");

        Aul2AovMeta meta_d{}, meta_n{};
        meta_d.struct_size = sizeof(meta_d);
        meta_n.struct_size = sizeof(meta_n);
        bool ok_md = fn_meta(aul2box_bus::kAovChannelDepth, &meta_d);
        bool ok_mn = fn_meta(aul2box_bus::kAovChannelNormal, &meta_n);
        CHECK(ok_md && ok_mn && meta_d.width == kW && meta_d.height == kH &&
              (meta_d.flags & aul2box_bus::kAovFlagHasDepth) != 0 &&
              (meta_d.flags & aul2box_bus::kAovFlagHasNormal) != 0 &&
              (meta_d.flags & aul2box_bus::kAovFlagHasViewProj) != 0 &&
              meta_d.frame_id >= 20,
              "Aul2Box_GetAovMeta() exports valid Depth+Normal+ViewProj metadata & frame_id");

        // PCSS Shadow Proof onto ground plane (Linear FP16 scale)
        render_1080(false, 99);
        auto img_nosh = readback_fp16(raw_ctx, tex_1080.Get(), stg_1080.Get(), kW, kH);

        int shadow_darkened_px = 0;
        double max_shadow_drop = 0.0;
        double sum_l_on = 0.0, sum_l_off = 0.0;
        for (uint32_t y = kH / 2 + 80; y < kH - 20; ++y) {
            for (uint32_t x = 100; x < kW - 100; ++x) {
                const auto& p_on  = img_sh[static_cast<size_t>(y) * kW + x];
                const auto& p_off = img_nosh[static_cast<size_t>(y) * kW + x];
                if (p_on.a > 0.99f && p_off.a > 0.99f) {
                    double l_on  = 0.2126 * p_on.r  + 0.7152 * p_on.g  + 0.0722 * p_on.b;
                    double l_off = 0.2126 * p_off.r + 0.7152 * p_off.g + 0.0722 * p_off.b;
                    if (l_off > 0.04 && (l_off - l_on) > 0.02) {
                        ++shadow_darkened_px;
                        sum_l_on  += l_on;
                        sum_l_off += l_off;
                        if ((l_off - l_on) > max_shadow_drop) max_shadow_drop = (l_off - l_on);
                    }
                }
            }
        }
        double mean_on  = (shadow_darkened_px > 0) ? (sum_l_on  / shadow_darkened_px) : 0.0;
        double mean_off = (shadow_darkened_px > 0) ? (sum_l_off / shadow_darkened_px) : 1.0;
        std::printf("  [INFO] PCSS Ground Shadow Proof (Linear): darkened_px=%d, lit=%.4f -> shadow=%.4f, max_drop=%.4f\n",
                    shadow_darkened_px, mean_off, mean_on, max_shadow_drop);
        CHECK(shadow_darkened_px > 5000 && max_shadow_drop > 0.05 && mean_on < mean_off * 0.65,
              "2048^2 PCSS Vogel-Disk soft shadow map casts demonstrable dark shadow onto ground plane");

        // Multi-Scattering GGX Cubemap IBL Energy Conservation + Linear HDR Proof
        {
            auto render_ms_probe = [&](double metallic, double roughness, double key_int, int tonemap_mode, int fr) {
                g_call = MockModCall{};
                g_call.arg0_is_table = true;
                g_call.tbl_num["model_type"]    = 0.0;
                g_call.tbl_bool["ground_plane"] = false;
                g_call.tbl_num["cam_yaw"]       = 0.0;
                g_call.tbl_num["cam_pitch"]     = 10.0;
                g_call.tbl_num["cam_dist"]      = 3.2;
                g_call.tbl_num["metallic"]      = metallic;
                g_call.tbl_num["roughness"]     = roughness;
                g_call.tbl_bool["key_off"]      = (key_int <= 0.0);
                g_call.tbl_num["key_intensity"] = key_int;
                g_call.tbl_num["rim_intensity"] = 0.0;
                g_call.tbl_num["ibl_intensity"] = 1.0;
                g_call.tbl_num["ao_strength"]   = 0.0;
                g_call.tbl_bool["cast_shadows"] = false;
                g_call.tbl_num["tonemap"]       = static_cast<double>(tonemap_mode);
                fn_prep(&mp);
                ob.frame = fr;
                disp_tok_track->value = static_cast<double>(g_call.res_int);
                f_disp->func_proc_video(&fpv);
                return readback_fp16(raw_ctx, tex_1080.Get(), stg_1080.Get(), kW, kH);
            };
            auto img_dielec = render_ms_probe(0.0, 0.95, 0.0, 0, 101);
            auto img_metal  = render_ms_probe(1.0, 0.95, 0.0, 0, 102);
            auto img_pbrn   = render_ms_probe(0.2, 0.35, 0.0, 3, 103);
            auto img_hdr    = render_ms_probe(0.2, 0.25, 9.0, 0, 104);

            auto mean_lit_luma = [](const std::vector<Pixel4f>& img, float& peak_out) {
                double sum = 0.0; int cnt = 0; peak_out = 0.0f;
                for (const auto& p : img) {
                    if (p.a > 0.99f) {
                        double l = 0.2126 * p.r + 0.7152 * p.g + 0.0722 * p.b;
                        sum += l; ++cnt;
                        peak_out = (std::max)(peak_out, (std::max)(p.r, (std::max)(p.g, p.b)));
                    }
                }
                return cnt > 0 ? (sum / cnt) : 0.0;
            };
            float peak_d = 0.0f, peak_m = 0.0f, peak_n = 0.0f, peak_hdr = 0.0f;
            double l_d = mean_lit_luma(img_dielec, peak_d);
            double l_m = mean_lit_luma(img_metal,  peak_m);
            double l_n = mean_lit_luma(img_pbrn,   peak_n);
            (void)mean_lit_luma(img_hdr, peak_hdr);
            auto st_d = analyze_frame(img_dielec);
            auto st_m = analyze_frame(img_metal);
            auto st_n = analyze_frame(img_pbrn);
            std::printf("  [INFO] Cubemap IBL Multi-Scatter (r=0.95): dielec=%.4f, metal=%.4f, KhronosLinear peak=%.3f, UnclampedHDR peak=%.3f\n",
                        l_d, l_m, peak_n, peak_hdr);
            CHECK(st_d.non_finite == 0 && st_m.non_finite == 0 && st_n.non_finite == 0 &&
                  l_d > 0.05 && l_m > 0.05 && l_m < 4.0 && l_d < 4.0 && l_n > 0.04 && peak_n <= 1.005f,
                  "GPU Cubemap IBL + 2D Split-Sum BRDF LUT multi-scatter energy conserved & Khronos Linear ODT valid");
            CHECK(peak_hdr > 1.5f,
                  "Linear FP16 HDR Output (tonemap=0) preserves unclamped >1.0 scene radiance (no double-sRGB!)");
        }
    }

    // Create temp directory for synthetic assets
    wchar_t tmp_root[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, tmp_root);
    // Both the standalone and the integrated CTest invoke this binary.
    // Running them concurrently must not delete the other's camera files.
    std::wstring test_dir = std::wstring(tmp_root) + L"Mesh3D_测试目录_" +
        std::to_wstring(GetCurrentProcessId())+L"_"+std::to_wstring(GetTickCount64());
    if (!CreateDirectoryW(test_dir.c_str(), nullptr)) {
        CHECK(false,"Create private test asset directory");
        return 1;
    }

    const uint32_t kSW = 256, kSH = 256;
    ComPtr<ID3D11Texture2D> tex_256, stg_256;
    {
        D3D11_TEXTURE2D_DESC td{};
        td.Width = kSW; td.Height = kSH; td.MipLevels = 1; td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET | D3D11_BIND_UNORDERED_ACCESS;
        raw_dev->CreateTexture2D(&td, nullptr, tex_256.GetAddressOf());
        td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        raw_dev->CreateTexture2D(&td, nullptr, stg_256.GetAddressOf());
    }

    SCENE_INFO  sc256{ static_cast<int>(kSW), static_cast<int>(kSH), 60, 1 };
    OBJECT_INFO ob256{}; ob256.width = static_cast<int>(kSW); ob256.height = static_cast<int>(kSH);
    FILTER_PROC_VIDEO fpv256{};
    fpv256.scene               = &sc256;
    fpv256.object              = &ob256;
    fpv256.get_image_texture2d = &mock_get_image_texture2d;
    fpv256.set_image_data      = &mock_set_image_data;
    g_active_tex               = tex_256.Get();

    {
        sc256.id = 41;
        sc256.rendering_id = 7001;
        ob256.origin_frame = 123;
        auto run=[&](double opacity,double ibl) {
            g_call=MockModCall{};
            g_call.arg0_is_table=true;
            g_call.tbl_num["model_type"]=0;
            g_call.tbl_bool["ground_plane"]=false;
            g_call.tbl_num["cam_dist"]=4.2;
            g_call.tbl_num["opacity"]=opacity;
            g_call.tbl_num["ibl_intensity"]=ibl;
            g_call.tbl_num["has_opacity"]=g_call.tbl_num["has_ibl_intensity"]=1;
            fn_prep(&mp);
            disp_tok_track->value=static_cast<double>(g_call.res_int);
            CHECK(g_call.res_int>0 && f_disp->func_proc_video(&fpv256),"mesh probe");
            auto pixels=readback_fp16(raw_ctx,tex_256.Get(),stg_256.Get(),kSW,kSH);
            auto c=pixels[kSW*(kSH/2)+kSW/2];
            return c;
        };
        CHECK(run(0.,0.85).a<0.001f && run(0.01,0.85).a>0.009f, "Explicit zero opacity and fade-in");
        CHECK(run(1.,0.).r<run(1.,0.85).r, "Zero IBL stays off");
        Aul2RenderStamp wanted{7001, 0, 0, 41, 123, 0, 1};
        Aul2DepthInfo info{};
        auto depth = aul2box_bus::acquire_depth_at(aul2box_bus::kModMesh3D, raw_dev, wanted, info);
        CHECK(depth && info.encoding == 1 && info.stamp.valid && info.meta.width == kSW, "Depth with matching render stamp");
        ++wanted.rendering_id;
        CHECK(!aul2box_bus::acquire_depth_at(aul2box_bus::kModMesh3D, raw_dev, wanted, info), "Reject stale depth");
        --wanted.rendering_id;
        ++wanted.scene_id;
        CHECK(!aul2box_bus::acquire_depth_at(aul2box_bus::kModMesh3D, raw_dev, wanted, info), "Reject depth from another scene");
    }

    // 2. Custom Min-Depth MSAA Resolve Proof (ZERO averaged silhouette depth pixels!)
    {
        g_call = MockModCall{};
        g_call.arg0_is_table = true;
        g_call.tbl_num["model_type"]    = 0.0;
        g_call.tbl_bool["ground_plane"] = false;
        g_call.tbl_num["cam_dist"]      = 4.2;
        fn_prep(&mp);
        disp_tok_track->value = static_cast<double>(g_call.res_int);
        f_disp->func_proc_video(&fpv256);

        ComPtr<ID3D11ShaderResourceView> dep_srv;
        dep_srv.Attach(fn_depth());
        int fg_px = 0, bg_px = 0, averaged_corrupt_px = 0;
        if (dep_srv) {
            ComPtr<ID3D11Resource> res; dep_srv->GetResource(res.GetAddressOf());
            ComPtr<ID3D11Texture2D> dtex;
            if (res && SUCCEEDED(res.As(&dtex))) {
                auto depths = readback_r32f(raw_dev, raw_ctx, dtex.Get());
                for (float d : depths) {
                    if (d < 15.0f && d > 0.1f) ++fg_px;
                    else if (d > 9.9e5f) ++bg_px;
                    else ++averaged_corrupt_px;
                }
            }
        }
        std::printf("  [INFO] Min-Depth MSAA Resolve: fg_px=%d, bg_px=%d, averaged_silhouette_corrupt_px=%d\n",
                    fg_px, bg_px, averaged_corrupt_px);
        CHECK(fg_px > 5000 && bg_px > 5000 && averaged_corrupt_px == 0,
              "Custom Min-Depth MSAA CS Resolve eliminates 100% of silhouette depth averaging artifacts");
    }

    // 3. Real .hdr (Radiance RGBE) HDRI Cubemap Prefilter IBL Proof
    {
        std::wstring hdr_path = test_dir + L"\\cyan_sky.hdr";
        CHECK(write_synthetic_hdr(hdr_path), "Generated synthetic Radiance .hdr (RGBE) equirectangular HDRI");

        g_call = MockModCall{};
        g_call.arg0_is_table = true;
        g_call.tbl_num["model_type"]    = 0.0;
        g_call.tbl_bool["ground_plane"] = false;
        g_call.tbl_num["albedo_hex"]    = 0xFFFFFF;
        g_call.tbl_num["metallic"]      = 0.85;
        g_call.tbl_num["roughness"]     = 0.25;
        g_call.tbl_bool["key_off"]      = true;
        g_call.tbl_num["rim_intensity"] = 0.0;
        g_call.tbl_num["ibl_intensity"] = 1.0;
        g_call.tbl_num["ao_strength"]   = 0.0;
        g_call.tbl_num["tonemap"]       = 0.0;
        g_call.tbl_str["hdri_path"]     = wide_to_utf8(hdr_path);
        fn_prep(&mp);
        disp_tok_track->value = static_cast<double>(g_call.res_int);
        f_disp->func_proc_video(&fpv256);

        auto img_hdri = readback_fp16(raw_ctx, tex_256.Get(), stg_256.Get(), kSW, kSH);
        double sr = 0, sg = 0, sb = 0; int cnt = 0;
        for (const auto& p : img_hdri) {
            if (p.a > 0.99f) { sr += p.r; sg += p.g; sb += p.b; ++cnt; }
        }
        double mr = cnt ? sr / cnt : 0.0, mg = cnt ? sg / cnt : 0.0, mb = cnt ? sb / cnt : 0.0;
        std::printf("  [INFO] Custom .hdr RGBE Cubemap IBL Sphere Mean Linear RGB=(%.3f, %.3f, %.3f)\n", mr, mg, mb);
        CHECK(cnt > 5000 && mg > mr * 5.0 && mb > mr * 3.0 && mg > 0.5,
              "Custom .hdr RGBE -> GPU Cubemap Irradiance + GGX Specular Prefilter drives vivid cyan-emerald IBL");
        DeleteFileW(hdr_path.c_str());
    }

    // 4. Shadow Catcher Ground Plane Proof (Premultiplied Alpha Contact Shadow over Live Video)
    {
        g_call = MockModCall{};
        g_call.arg0_is_table = true;
        g_call.tbl_num["model_type"]             = 0.0;
        g_call.tbl_bool["ground_plane"]          = false;
        g_call.tbl_bool["shadow_catcher"]        = true;
        g_call.tbl_num["shadow_catcher_opacity"] = 0.85;
        g_call.tbl_num["ground_y"]               = -1.20;
        g_call.tbl_num["cam_yaw"]                = 0.0;
        g_call.tbl_num["cam_pitch"]              = 28.0;
        g_call.tbl_num["cam_dist"]               = 4.8;
        g_call.tbl_num["key_azim"]               = 45.0;
        g_call.tbl_num["key_elev"]               = 45.0;
        g_call.tbl_bool["cast_shadows"]          = true;
        g_call.tbl_num["ao_strength"]            = 0.0;
        fn_prep(&mp);
        disp_tok_track->value = static_cast<double>(g_call.res_int);
        f_disp->func_proc_video(&fpv256);

        auto img_sc = readback_fp16(raw_ctx, tex_256.Get(), stg_256.Get(), kSW, kSH);
        int pure_shadow_px = 0, clear_floor_px = 0;
        for (uint32_t y = kSH / 2 + 20; y < kSH - 5; ++y) {
            for (uint32_t x = 10; x < kSW - 10; ++x) {
                const auto& p = img_sc[static_cast<size_t>(y) * kSW + x];
                if (p.a < 0.01f) {
                    ++clear_floor_px;
                } else if (p.a > 0.25f && p.a < 0.92f && p.r < 0.01f && p.g < 0.01f && p.b < 0.01f) {
                    ++pure_shadow_px;
                }
            }
        }
        std::printf("  [INFO] Shadow Catcher: transparent_floor_px=%d, premul_black_shadow_px=%d\n",
                    clear_floor_px, pure_shadow_px);
        CHECK(clear_floor_px > 5000 && pure_shadow_px > 200,
              "Shadow Catcher composites clean premultiplied-alpha contact shadow with transparent unshadowed floor");
    }

    // 5. Alpha-Cutout Masked Shadow Caster Proof
    {
        std::wstring mask_glb = test_dir + L"\\cutout_caster.glb";
        CHECK(write_cutout_caster_glb(mask_glb), "Generated Alpha-Cutout MASK .glb quad with transparent 2x2 center hole");

        g_call = MockModCall{};
        g_call.arg0_is_table = true;
        g_call.tbl_str["model_path"]         = wide_to_utf8(mask_glb);
        g_call.tbl_num["no_normalize"]       = 1.0;
        g_call.tbl_bool["ground_plane"]      = true;
        g_call.tbl_num["ground_y"]           = -1.20;
        g_call.tbl_bool["override_material"] = false;
        g_call.tbl_num["cam_yaw"]            = 0.0;
        g_call.tbl_num["cam_pitch"]          = 20.0;
        g_call.tbl_num["cam_dist"]           = 5.0;
        g_call.tbl_num["key_azim"]           = 0.0;
        g_call.tbl_num["key_elev"]           = 88.0;
        g_call.tbl_num["key_intensity"]      = 5.0;
        g_call.tbl_num["ibl_intensity"]      = 0.15;
        g_call.tbl_bool["cast_shadows"]      = true;
        g_call.tbl_num["shadow_softness"]    = 0.004;
        g_call.tbl_num["ao_strength"]        = 0.0;
        g_call.tbl_num["tonemap"]            = 0.0;
        fn_prep(&mp);
        disp_tok_track->value = static_cast<double>(g_call.res_int);
        f_disp->func_proc_video(&fpv256);

        auto img_mask = readback_fp16(raw_ctx, tex_256.Get(), stg_256.Get(), kSW, kSH);
        // Sample floor center (below cutout hole) vs floor under opaque left/right frame ring
        auto luma_at = [&](uint32_t x, uint32_t y) {
            const auto& p = img_mask[static_cast<size_t>(y) * kSW + x];
            return 0.2126 * p.r + 0.7152 * p.g + 0.0722 * p.b;
        };
        double center_floor_l = luma_at(kSW / 2, 185);
        double left_ring_l    = luma_at(kSW / 2 - 62, 185);
        double right_ring_l   = luma_at(kSW / 2 + 62, 185);
        std::printf("  [INFO] Alpha-Cutout Shadow Caster: hole_center_luma=%.4f vs opaque_frame_shadow=(%.4f, %.4f)\n",
                    center_floor_l, left_ring_l, right_ring_l);
        CHECK(center_floor_l > left_ring_l * 1.5 && center_floor_l > right_ring_l * 1.5 && center_floor_l > 0.10,
              "Alpha-Cutout shadow pass clips transparent pixels (light passes through hole, border casts shadow)");
        DeleteFileW(mask_glb.c_str());
    }

    // 6. XeGTAO Ground-Truth Horizon-Based Ambient Occlusion Proof (BeveledGrid crevices)
    {
        auto render_grid = [&](double ao_str) {
            g_call = MockModCall{};
            g_call.arg0_is_table = true;
            g_call.tbl_num["model_type"]    = 4.0; // BeveledGrid (rich tile crevices)
            g_call.tbl_bool["ground_plane"] = false;
            g_call.tbl_num["cam_yaw"]       = 35.0;
            g_call.tbl_num["cam_pitch"]     = 38.0;
            g_call.tbl_num["cam_dist"]      = 3.4;
            g_call.tbl_num["metallic"]      = 0.1;
            g_call.tbl_num["roughness"]     = 0.6;
            g_call.tbl_num["key_intensity"] = 2.0;
            g_call.tbl_num["ibl_intensity"] = 1.0;
            g_call.tbl_bool["cast_shadows"] = false;
            g_call.tbl_num["ao_strength"]   = ao_str;
            g_call.tbl_num["ao_radius"]     = 0.65;
            g_call.tbl_num["tonemap"]       = 2.0;
            fn_prep(&mp);
            disp_tok_track->value = static_cast<double>(g_call.res_int);
            f_disp->func_proc_video(&fpv256);
            return readback_fp16(raw_ctx, tex_256.Get(), stg_256.Get(), kSW, kSH);
        };
        auto img_noao = render_grid(0.0);
        auto img_ao   = render_grid(1.25);
        auto st_ao    = analyze_frame(img_ao);

        int darkened_crevices = 0;
        double sum_noao = 0.0, sum_ao = 0.0;
        for (size_t i = 0; i < img_noao.size(); ++i) {
            if (img_noao[i].a > 0.99f && img_ao[i].a > 0.99f) {
                double l0 = 0.2126 * img_noao[i].r + 0.7152 * img_noao[i].g + 0.0722 * img_noao[i].b;
                double l1 = 0.2126 * img_ao[i].r   + 0.7152 * img_ao[i].g   + 0.0722 * img_ao[i].b;
                sum_noao += l0; sum_ao += l1;
                if (l0 > 0.02 && (l0 - l1) > 0.015) ++darkened_crevices;
            }
        }
        std::printf("  [INFO] XeGTAO Proof: non_finite=%d, darkened_crevice_px=%d, luma_ratio=%.3f\n",
                    st_ao.non_finite, darkened_crevices, (sum_noao > 1e-5) ? (sum_ao / sum_noao) : 1.0);
        CHECK(st_ao.non_finite == 0 && darkened_crevices > 400 && sum_ao < sum_noao * 0.97,
              "XeGTAO compute pass cleanly darkens geometric crevices with 0 NaN/Inf");
    }

    // 7. External Models: GLB (Morph Target), OBJ+MTL (CJK Path), 300-Bone PMX + Vertex Morph + VMD Motion
    auto test_external_model = [&](const char* label, const std::wstring& wpath, int expect_bones, int expect_anims, int expect_tex, int expect_morphs) {
        std::string u8 = wide_to_utf8(wpath);
        g_call = MockModCall{};
        g_call.str_arg0 = u8;
        fn_preload(&mp);
        CHECK(g_call.res_bool, (std::string(label) + ": preload_mesh() succeeded").c_str());

        g_call = MockModCall{};
        g_call.str_arg0 = u8;
        fn_info(&mp);
        std::printf("  [INFO] %s info: valid=%d, verts=%d, tris=%d, mats=%d, tex=%d, bones=%d, anims=%d, morphs=%d\n",
                    label, g_call.res_table_int["valid"], g_call.res_table_int["vertices"],
                    g_call.res_table_int["triangles"], g_call.res_table_int["materials"],
                    g_call.res_table_int["textures"], g_call.res_table_int["bones"],
                    g_call.res_table_int["animations"], g_call.res_table_int["morphs"]);
        CHECK(g_call.res_table_int["valid"] == 1 &&
              g_call.res_table_int["triangles"] >= 2 &&
              g_call.res_table_int["bones"] >= expect_bones &&
              g_call.res_table_int["animations"] >= expect_anims &&
              g_call.res_table_int["textures"] >= expect_tex &&
              g_call.res_table_int["morphs"] >= expect_morphs,
              (std::string(label) + ": get_mesh_info() validated geometry/textures/bones/animations/morphs").c_str());

        for (int fr = 0; fr < 2; ++fr) {
            g_call = MockModCall{};
            g_call.arg0_is_table = true;
            g_call.tbl_str["model_path"]         = u8;
            g_call.tbl_bool["ground_plane"]      = false;
            g_call.tbl_bool["override_material"] = false;
            g_call.tbl_num["cam_yaw"]            = 25.0;
            g_call.tbl_num["cam_pitch"]          = 18.0;
            g_call.tbl_num["cam_dist"]           = 3.8;
            g_call.tbl_num["anim_time"]          = fr * 0.5;
            g_call.tbl_bool["cast_shadows"]      = true;
            g_call.tbl_num["tonemap"]            = 2.0;
            fn_prep(&mp);
            ob256.frame = fr;
            disp_tok_track->value = static_cast<double>(g_call.res_int);
            f_disp->func_proc_video(&fpv256);
        }
        auto out = readback_fp16(raw_ctx, tex_256.Get(), stg_256.Get(), kSW, kSH);
        auto st  = analyze_frame(out);
        std::printf("  [INFO] %s render: non_finite=%d, lit_px=%d, corner_a=%.3f\n",
                    label, st.non_finite, st.lit_pixels, out[0].a);
        CHECK(st.non_finite == 0 && st.lit_pixels > 400 && out[0].a == 0.0f,
              (std::string(label) + ": uploaded to GPU cache & rendered cleanly (alpha(0,0)==0, 0 NaN/Inf)").c_str());
    };

    std::wstring glb_path = test_dir + L"\\测试_glTF模型.glb";
    CHECK(write_synthetic_glb(glb_path), "Generated synthetic .glb (mesh + PNG + 2-bone skin + anim + Morph Target)");
    test_external_model("GLB (glTF 2.0 + Morph)", glb_path, 2, 1, 1, 1);

    // Prove glTF Morph Target visibly deforms rendered silhouette
    {
        auto render_glb_morph = [&](double mw) {
            g_call = MockModCall{};
            g_call.arg0_is_table = true;
            g_call.tbl_str["model_path"]         = wide_to_utf8(glb_path);
            g_call.tbl_bool["ground_plane"]      = false;
            g_call.tbl_bool["override_material"] = false;
            g_call.tbl_num["cam_yaw"]            = 0.0;
            g_call.tbl_num["cam_pitch"]          = 10.0;
            g_call.tbl_num["cam_dist"]           = 4.2;
            g_call.tbl_num["morph_index"]        = 0.0;
            g_call.tbl_num["morph_weight"]       = mw;
            fn_prep(&mp);
            disp_tok_track->value = static_cast<double>(g_call.res_int);
            f_disp->func_proc_video(&fpv256);
            return readback_fp16(raw_ctx, tex_256.Get(), stg_256.Get(), kSW, kSH);
        };
        auto m0 = render_glb_morph(0.0);
        auto m1 = render_glb_morph(1.0);
        int sil_diff = 0;
        for (size_t i = 0; i < m0.size(); ++i) {
            if (std::abs(m0[i].a - m1[i].a) > 0.5f) ++sil_diff;
        }
        std::printf("  [INFO] glTF Morph Target Blendshape silhouette diff pixels=%d\n", sil_diff);
        CHECK(sil_diff > 500, "glTF 2.0 Morph Target (POSITION blendshape) visibly deforms GPU mesh silhouette");
    }

    std::wstring obj_path;
    CHECK(write_synthetic_obj(test_dir, obj_path), "Generated UTF-8 Chinese-path .obj + .mtl + PNG texture");
    test_external_model("OBJ+MTL (CJK Path)", obj_path, 0, 0, 1, 0);

    {
        // Identical two-layer geometry with reversed material declaration order.
        auto layers = [&](bool reverse, double yaw, bool intersect=false, int mode=0) {
            const std::wstring stem = std::to_wstring(mode)+(intersect ? (reverse ? L"cross_b" : L"cross_a") : (reverse ? L"layers_b" : L"layers_a"));
            const auto path = test_dir + L"\\" + stem;
            const std::string red = mode==5 ? "newmtl R\nKd 1 0 0\nd 1\n" : mode==4 ? "newmtl R\nKd 1 0 0\nd 0.05\n" : "newmtl R\nKd 1 0 0\nd 0.5\n";
            const std::string blue = mode==5 ? "newmtl B\nKd 0 0 1\nd 1\n" : "newmtl B\nKd 0 0 1\nd 0.5\n";
            const std::string mtl = reverse ? blue + red : red + blue;
            const std::string geometry = intersect ?
                "v -1 -1 0.5\nv 1 -1 -0.5\nv 1 1 -0.5\nv -1 1 0.5\n"
                "v -1 -1 -0.5\nv 1 -1 0.5\nv 1 1 0.5\nv -1 1 -0.5\n" :
                "v -1 -1 0.2\nv 1 -1 0.2\nv 1 1 0.2\nv -1 1 0.2\n"
                "v -1 -1 -0.2\nv 1 -1 -0.2\nv 1 1 -0.2\nv -1 1 -0.2\n";
            const std::string front="usemtl R\nf 1 2 3 4\nf 4 3 2 1\n";
            const std::string back="usemtl B\nf 5 6 7 8\nf 8 7 6 5\n";
            std::string dense="usemtl R\n";
            if(mode==4) for(int j=0;j<32;++j) dense+="f 1 2 3 4\nf 4 3 2 1\n";
            const std::string geo="mtllib "+wide_to_utf8(stem)+".mtl\n"+geometry+
                (mode==4 ? dense : mode==2 ? front : mode==3 ? back : intersect && reverse ? back+front : front+back);
            CHECK(write_binary_w(path + L".mtl", mtl.data(), mtl.size()) &&
                  write_binary_w(path + L".obj", geo.data(), geo.size()), "Write transparent planes");
            g_call = MockModCall{};
            g_call.arg0_is_table = true;
            g_call.tbl_str["model_path"] = wide_to_utf8(path + L".obj");
            g_call.tbl_bool["ground_plane"] = false;
            g_call.tbl_bool["override_material"] = false;
            g_call.tbl_bool["sort_transparent"] = !intersect;
            g_call.tbl_bool["weighted_oit"] = intersect && mode==0;
            g_call.tbl_bool["exact_oit"] = mode==1 || mode==4 || mode==5;
            if (mode==5) g_call.tbl_num["opacity"] = .997;
            g_call.tbl_num["cam_yaw"] = yaw;
            g_call.tbl_num["cam_dist"] = 4.0;
            fn_prep(&mp);
            disp_tok_track->value = static_cast<double>(g_call.res_int);
            CHECK(f_disp->func_proc_video(&fpv256), "Render transparent planes");
            auto pix = readback_fp16(raw_ctx, tex_256.Get(), stg_256.Get(), kSW, kSH);
            DeleteFileW((path + L".obj").c_str());
            DeleteFileW((path + L".mtl").c_str());
            return pix;
        };
        for (double yaw : {0., 180.}) {
            auto a = layers(false, yaw)[kSW*(kSH/2)+kSW/2], b = layers(true, yaw)[kSW*(kSH/2)+kSW/2];
            std::printf("  [INFO] Layers %.0f: %.4f %.4f %.4f vs %.4f %.4f %.4f\n", yaw, a.r,a.b,a.a,b.r,b.b,b.a);
            CHECK(a.a > 0.74f && a.a < 0.76f && std::abs(a.r-b.r)+std::abs(a.b-b.b)<0.003f,
                  "Transparent compositing independent of material declaration order");
            auto c=layers(false,yaw,true), d=layers(true,yaw,true);
            float max_diff=0;
            int overlaps=0;
            double energy=0;
            for(size_t j=0;j<c.size();++j) {
                if(std::abs(c[j].a-.75f)<.002f) { ++overlaps; energy+=c[j].r+c[j].b; }
                max_diff=(std::max)(max_diff,std::abs(c[j].r-d[j].r)+std::abs(c[j].g-d[j].g)+std::abs(c[j].b-d[j].b)+std::abs(c[j].a-d[j].a));
            }
            std::printf("  [INFO] Weighted crossing planes %.0f: pixels=%d max difference=%.6f\n",yaw,overlaps,max_diff);
            CHECK(overlaps>100 && energy>1 && max_diff<.005f,"Weighted crossing planes insensitive to face and material order");
            auto forward=layers(false,yaw,true,1), reversed=layers(true,yaw,true,1);
            auto red_only=layers(false,yaw,true,2), blue_only=layers(false,yaw,true,3);
            int red_front=0,blue_front=0,correct=0;
            float difference=0;
            for(size_t j=0;j<forward.size();++j) {
                auto v=forward[j], r=red_only[j], blue_px=blue_only[j], u=reversed[j];
                difference=(std::max)(difference,std::abs(v.r-u.r)+std::abs(v.g-u.g)+std::abs(v.b-u.b)+std::abs(v.a-u.a));
                if(std::abs(r.a-.5f)>.001f || std::abs(blue_px.a-.5f)>.001f) continue;
                auto over=[&](Pixel4f a0,Pixel4f a1) {
                    return std::abs(v.r-a0.r-.5f*a1.r)+std::abs(v.g-a0.g-.5f*a1.g)+
                           std::abs(v.b-a0.b-.5f*a1.b)+std::abs(v.a-.75f);
                };
                float rb=over(r,blue_px),br=over(blue_px,r);
                if((std::min)(rb,br)<.003f) {
                    ++correct;
                    if(rb<br) ++red_front; else ++blue_front;
                }
            }
            std::printf("  [INFO] Sorted OIT %.0f: max delta=%.7f R/B in front=%d/%d matched=%d of %d\n",
                yaw,difference,red_front,blue_front,correct,overlaps);
            CHECK(difference<.001f && red_front>500 && blue_front>500 && correct>overlaps*.96,
                  "Per-sample depth order and premultiplied source-over");
        }
        const auto near_opaque=layers(false,0.,false,5);
        CHECK(std::abs(near_opaque[kSW*kSH/2+kSW/2].a-(1.f-.003f*.003f))<.0006f,
              "Exact OIT retains the rear layer above the legacy opacity cutoff");
        const auto dense=layers(false,0.,true,4);
        const float expected=1.f-std::pow(.95f,32.f);
        int covered=0;
        for(const auto& v:dense) {
            if(std::abs(v.a-expected)<.001f) ++covered;
        }
        std::printf("  [INFO] 32 coincident layers, covered=%d alpha=%.6f expected=%.6f\n",
                    covered,dense[kSW*kSH/2+kSW/2].a,expected);
        CHECK(covered>kSW*kSH/8 && std::abs(dense[kSW*kSH/2+kSW/2].a-expected)<.001f,
              "Dense OIT tiles split without dropping coincident layers");
    }

    std::wstring pmx_path = test_dir + L"\\テストモデル_300ボーン.pmx";
    std::wstring vmd_path = test_dir + L"\\ダンス_モーション.vmd";
    CHECK(write_synthetic_pmx_300bones(pmx_path), "Generated synthetic 300-bone PMX v2.0 (bone #290 + Vertex Morph)");
    CHECK(write_synthetic_vmd(vmd_path), "Generated synthetic .vmd v2 (Cubic-Bezier track for Arm290 + MouthA morph)");
    test_external_model("PMX v2.0 (300 Bones + Morph)", pmx_path, 300, 0, 0, 1);

    // Prove 512-Bone StructuredBuffer Skinning (bone #290!) + VMD Cubic-Bezier Motion + PMX Morph
    {
        auto render_vmd_frame = [&](double anim_sec) {
            g_call = MockModCall{};
            g_call.arg0_is_table = true;
            g_call.tbl_str["model_path"]         = wide_to_utf8(pmx_path);
            g_call.tbl_str["motion_path"]        = wide_to_utf8(vmd_path);
            g_call.tbl_bool["ground_plane"]      = false;
            g_call.tbl_bool["override_material"] = false;
            g_call.tbl_num["cam_yaw"]            = 0.0;
            g_call.tbl_num["cam_pitch"]          = 0.0;
            g_call.tbl_num["cam_dist"]           = 4.5;
            g_call.tbl_num["anim_time"]          = anim_sec;
            fn_prep(&mp);
            disp_tok_track->value = static_cast<double>(g_call.res_int);
            f_disp->func_proc_video(&fpv256);
            return readback_fp16(raw_ctx, tex_256.Get(), stg_256.Get(), kSW, kSH);
        };
        auto f0 = render_vmd_frame(0.0);
        auto f1 = render_vmd_frame(1.0);
        int vmd_diff = 0;
        for (size_t i = 0; i < f0.size(); ++i) {
            if (std::abs(f0[i].a - f1[i].a) > 0.5f) ++vmd_diff;
        }
        std::printf("  [INFO] 300-Bone PMX (Bone #290) + VMD Cubic-Bezier + Morph silhouette diff pixels=%d\n", vmd_diff);
        CHECK(vmd_diff > 1000,
              "512-Bone StructuredBuffer skinning (bone #290) + .vmd Bezier motion + PMX Vertex Morph verified on GPU");
    }

    // 8. Direct "Mesh3D PBR Model" Filter (Camera Sync, Group Matrix, 3D Gizmos, RGBA8 Blit)
    {
        void* ud = f_pbr->func_create(777);
        CHECK(ud != nullptr, "Mesh3D PBR Model func_create(777) allocated userdata");

        EDIT_SECTION mock_edit{};
        mock_edit.get_object_track_value = &mock_get_object_track_value;
        ANCHOR_HANDLE mock_anchor{};
        mock_anchor.set_anchor_move_point = &mock_set_anchor_move_point;
        mock_anchor.set_anchor_line_color = &mock_set_anchor_line_color;

        g_mock_camera_on = true;
        g_cam_reads = 0; g_grp_reads = 0;
        g_anchors.clear(); g_anchor_lines = 0; g_anchor_track_updates = 0;

        fpv256.edit                      = &mock_edit;
        fpv256.userdata                  = ud;
        fpv256.get_camera_mode           = &mock_get_camera_mode;
        fpv256.get_camera_control_object = &mock_get_camera_control_object;
        fpv256.get_group_matrix          = &mock_get_group_matrix;
        fpv256.anchor                    = &mock_anchor;

        auto* tr_w    = find_track_item(f_pbr, L"Width");
        auto* tr_h    = find_track_item(f_pbr, L"Height");
        auto* sel_src = find_select_item(f_pbr, L"Model Source");
        auto* sel_shd = find_select_item(f_pbr, L"Shading Mode");
        if (tr_w) tr_w->value = 256.0;
        if (tr_h) tr_h->value = 256.0;
        if (sel_src) sel_src->value = 2;
        if (sel_shd) sel_shd->value = 0;

        CHECK(f_pbr->func_proc_video(&fpv256), "Direct 'Mesh3D PBR Model' executed with Live Camera + Group + Gizmo");
        auto out = readback_fp16(raw_ctx, tex_256.Get(), stg_256.Get(), kSW, kSH);
        auto st  = analyze_frame(out);
        CHECK(st.non_finite == 0 && st.lit_pixels > 400, "Mesh3D PBR Model (Torus) produced clean lit FP16 HDR output");
        CHECK(g_cam_reads >= 8 && g_grp_reads >= 1,
              "Live AviUtl2 Camera Control (8 tracks) & get_group_matrix() queried and synchronized");
        CHECK(g_anchors.size() == 2 && g_anchor_lines == 1,
              "ANCHOR_HANDLE registered 2 interactive 3D gizmo handles + golden key-light vector line");

        for (const auto& a : g_anchors) {
            ANCHOR_SECTION sec{};
            sec.index = a.index;
            sec.x     = a.x + 40.0f;
            sec.y     = a.y - 30.0f;
            sec.z     = a.z + 15.0f;
            sec.userdata = ud;
            sec.set_filter_item_track_value = &mock_set_filter_item_track_value;
            if (a.cb) a.cb(&sec);
        }
        CHECK(g_anchor_track_updates == 5,
              "ANCHOR_HANDLE drag callbacks updated Model X/Y/Z (3) + Key Azimuth/Elevation (2) tracks");

        constexpr float straight[]{0,0,1024,0,0,0};
        CHECK(mesh3d::camera::host_roll(straight,17,0,-1,0)==17 &&
              std::abs(mesh3d::camera::host_roll(straight,17,1,0,0)+73.f)<.001f &&
              std::abs(std::abs(mesh3d::camera::host_roll(straight,0,0,1,0))-180.f)<.001f &&
              mesh3d::camera::host_roll(straight,17,0,0,1)==17,
              "Camera up axis preserves authored bank and safely handles parallel vectors");
        static int snapshots=0;
        fpv256.get_camera_param=[](CAMERA_PARAM* dest,int bytes) {
            if (bytes!=sizeof(CAMERA_PARAM)) return false;
            ++snapshots;
            dest->pos={128,-180,-1024}; dest->up={0,-1,0};
            dest->angle=5; dest->distance=128.f/std::tan(21.f*0.01745329252f);
            dest->focus={1,2,3}; dest->bokeh=.25f;
            return true;
        };
        CAMERA_PARAM snapshot{};
        CHECK(!aul2box::host_camera::read(&fpv256,2012100,snapshot) && snapshots==0,
              "Older hosts never access the new camera slot");
        CHECK(aul2box::host_camera::read(&fpv256,2012200,snapshot) && snapshot.focus.z==3 &&
              snapshot.bokeh==.25f && snapshot.up.y==-1, "Native camera preserves focus and up vector");
        const int tracks_before=g_cam_reads;
        CHECK(f_pbr->func_proc_video(&fpv256) && snapshots==2 && g_cam_reads==tracks_before,
              "A valid native camera replaces the eight legacy track queries");
        fpv256.get_camera_param=[](CAMERA_PARAM* dest,int) {
            dest->pos.z=-1024; dest->distance=std::numeric_limits<float>::quiet_NaN();
            return true;
        };
        CHECK(f_pbr->func_proc_video(&fpv256) && g_cam_reads>=tracks_before+8,
              "Invalid native projection falls back to legacy tracks");
        fpv256.get_camera_param=nullptr;

        ComPtr<ID3D11Texture2D> tex_rgba8;
        {
            D3D11_TEXTURE2D_DESC td{};
            td.Width = kSW; td.Height = kSH; td.MipLevels = 1; td.ArraySize = 1;
            td.Format = DXGI_FORMAT_R8G8B8A8_UNORM; td.SampleDesc.Count = 1;
            td.Usage = D3D11_USAGE_DEFAULT;
            td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
            raw_dev->CreateTexture2D(&td, nullptr, tex_rgba8.GetAddressOf());
        }
        g_active_tex = tex_rgba8.Get();
        bool all_modes_ok = true;
        for (int sm = 1; sm <= 3; ++sm) {
            if (sel_shd) sel_shd->value = sm;
            if (!f_pbr->func_proc_video(&fpv256)) all_modes_ok = false;
        }
        CHECK(all_modes_ok, "Wireframe, World-Normal & Linear-Depth modes + RGBA8_UNORM format blit succeeded");

        g_active_tex = tex_256.Get();
        fpv256.draw_poly = &record_mesh;
        if (sel_shd) sel_shd->value = 3;
        CHECK(f_pbr->func_proc_video(&fpv256) && submitted_vertices==0,
              "Linear depth preview retains the diagnostic image with camera control");
        if (sel_shd) sel_shd->value = 0;
        for (int mode=0; mode<=4; ++mode) {
            if (sel_src) sel_src->value = mode;
            submitted_vertices = 0;
            CHECK(!f_pbr->func_proc_video(&fpv256) && submitted_vertices>=12,
                  "Host received XYZ triangles with normals and suppressed the image plane");
        }
        if (sel_shd) sel_shd->value = 0;
        for (bool direct : {true,false}) {
            g_call=MockModCall{};
            g_call.arg0_is_table=true;
            g_call.tbl_num["model_type"]=1;
            g_call.tbl_bool["host_mesh"]=direct;
            g_call.tbl_bool["sync_camera"]=true;
            fn_prep(&mp);
            disp_tok_track->value=double(g_call.res_int);
            submitted_vertices=0;
            g_set_image_w=g_set_image_h=0;
            const bool keep_image=f_disp->func_proc_video(&fpv256);
            CHECK(keep_image!=direct && (submitted_vertices>0)==direct &&
                  (!direct || (g_set_image_w==1 && g_set_image_h==1)),
                  "Mesh3D::Dispatch chooses a single output for script objects");
        }
        auto submit_external=[&](const std::wstring& path,double t) {
            g_call=MockModCall{};
            g_call.arg0_is_table=true;
            g_call.tbl_str["model_path"]=wide_to_utf8(path);
            if (path==pmx_path) g_call.tbl_str["motion_path"]=wide_to_utf8(vmd_path);
            g_call.tbl_bool["sync_camera"]=g_call.tbl_bool["host_mesh"]=true;
            g_call.tbl_bool["auto_normalize"]=true;
            g_call.tbl_num["ry"]=31;
            g_call.tbl_num["anim_time"]=t;
            g_call.tbl_num["morph_weight"]=t;
            fn_prep(&mp);
            disp_tok_track->value=double(g_call.res_int);
            submitted_vertices=0;
            const int expected = path == obj_path ? 36 : path == glb_path ? 18 : 6;
            CHECK(!f_disp->func_proc_video(&fpv256) && submitted_vertices == expected,
                  "Mesh3D::Dispatch submitted all imported triangles without substituting a primitive");
            std::printf("  [HOST] count=%d score=%g t=%g\n", submitted_vertices, submitted_position, t);
            return submitted_position;
        };
        submit_external(obj_path,0);
        const double rest_glb=submit_external(glb_path,0);
        CHECK(std::abs(rest_glb-submit_external(glb_path,0.5))>0.01, "GLB animation changes host vertices");
        const double rest_pmx=submit_external(pmx_path,0);
        CHECK(std::abs(rest_pmx-submit_external(pmx_path,0.5))>0.01, "PMX / VMD animation changes host vertices");
        // Two interpenetrating opaque objects must not depend on layer order,
        // including partial MSAA coverage at silhouette and intersection edges.
        {
            g_active_tex=tex_rgba8.Get();
            g_scene_target=tex_256.Get();
            fpv256.get_framebuffer_texture2d=[](){ return g_scene_target; };
            ComPtr<ID3D11RenderTargetView> framebuffer;
            raw_dev->CreateRenderTargetView(g_scene_target,nullptr,framebuffer.GetAddressOf());
            bool dispatched=true;
            auto clear_scene=[&](){
                const float bg[]={0.0625f,0.125f,0.25f,0.5f};
                raw_ctx->ClearRenderTargetView(framebuffer.Get(),bg);
                ++sc256.rendering_id;
                ob256.layer=0;
            };
            auto capture=[&](){
                return readback_fp16(raw_ctx,tex_256.Get(),stg_256.Get(),kSW,kSH);
            };
            const XMFLOAT4* camera_override=nullptr;
            XMFLOAT3 aim{};
            float camera_roll=0.f, free_roll=0.f;
            double separation=.36;
            auto draw=[&](int which, double az, double rough, double alpha=1.0) {
                ++ob256.layer;
                ob256.effect_layer=ob256.layer;
                ob256.id=which+1;
                g_call=MockModCall{};
                g_call.arg0_is_table=true;
                g_call.tbl_num={{"model_type",double(which)},{"tx",which ? separation : -separation},
                    {"ty",which ? 0.30 : -0.30},{"tz",which ? 0.2 : -0.2},{"ry",28},{"albedo_hex",which ? 0x1684ff*1. : 0xfa3d18*1.},
                    {"roughness",rough},{"key_intensity",3.8},{"key_elev",45},{"key_azim",35},
                    {"ibl_intensity",0.85},{"cam_x",4*sin(az)},{"cam_z",4*cos(az)},{"cam_y",.3},
                    {"focal_px",256},{"opacity",alpha},{"ao_strength",which ? .65 : 0.}};
                if (camera_override) {
                    g_call.tbl_num["cam_x"]=camera_override->x;
                    g_call.tbl_num["cam_y"]=camera_override->y;
                    g_call.tbl_num["cam_z"]=camera_override->z;
                    g_call.tbl_num["focal_px"]=camera_override->w;
                    g_call.tbl_num["target_x"]=aim.x;
                    g_call.tbl_num["target_y"]=aim.y;
                    g_call.tbl_num["target_z"]=aim.z;
                    g_call.tbl_num["cam_roll"]=camera_roll;
                    g_call.tbl_num["editor_roll"]=free_roll;
                }
                g_call.tbl_bool={{"host_mesh",true},{"sync_camera",true},{"script_camera",true},
                                 {"use_explicit_cam",true},{"ground_plane",false}};
                fn_prep(&mp);
                disp_tok_track->value=double(g_call.res_int);
                submitted_vertices=0;
                if (f_disp->func_proc_video(&fpv256) || submitted_vertices) dispatched=false;
            };
            auto diff=[](const auto& one,const auto& two){
                int count=0;
                for (size_t i=0; i<one.size(); ++i)
                    if (std::memcmp(&one[i],&two[i],sizeof(Pixel4f))) ++count;
                return count;
            };
            // The existing media callback presents without a project filter.
            {
                HMODULE hub=nullptr;
                FnUninitPlugin stopHub=nullptr;
                const GfxCoreRenderAPIv1* api=nullptr;
                if (argc>=6 && !wcscmp(argv[4],L"--gfxcore")) {
                    hub=LoadLibraryW(argv[5]);
                    auto startHub=hub ? reinterpret_cast<FnInitPlugin>(GetProcAddress(hub,"InitializePlugin")) : nullptr;
                    stopHub=hub ? reinterpret_cast<FnUninitPlugin>(GetProcAddress(hub,"UninitializePlugin")) : nullptr;
                    if (startHub && stopHub && startHub(2012400)) api=aul2box::render_api();
                    CHECK(api,"Resolve the live GfxCore rendering API");
                }
                auto* layer=aul2box::automatic_output<native_source>(2012300);
                auto* legacy=find_filter(L"GfxCore Layer Output");
                CHECK(settings_menus==0 && !unexpected_menus && legacy && (legacy->flag & FILTER_PLUGIN_TABLE::FLAG_HIDEMENU),
                      "Mesh3D settings unified in Control Center, no duplicate edit menu or visible layer filter");
                CHECK(aul2box::automatic_output<native_source>(2011700)==&native_source &&
                      layer!=&native_source && layer->items==native_source.items,
                      "Automatic output keeps the original table and version guard");
                const auto saved=fpv256;
                const auto savedObj=ob256;
                static OBJECT_IMAGE_PARAM pose{};
                pose={0,0,0,0,0,0,1,1,1,0,0,0,1};
                static bool later=false, clipped=false, nested=false;
                static const char* blend="通常";
                static bool maskActive=false,upperClip=false;
                static ID3D11Texture2D* alphaSource=nullptr;
                static OBJECT_IMAGE_PARAM maskPose{};
                EDIT_INFO bounds{};
                bounds.scene_id=sc256.id;
                bounds.layer_max=8;
                EDIT_SECTION edit=mock_edit;
                edit.info=&bounds;
                ob256.handle=reinterpret_cast<OBJECT_HANDLE>(9);
                ob256.effect_handle=reinterpret_cast<EFFECT_HANDLE>(1);
                edit.get_object_layer_frame=[](OBJECT_HANDLE) {return OBJECT_LAYER_FRAME{0,0,19};};
                edit.find_effect=[](OBJECT_HANDLE o,LPCWSTR n)->EFFECT_HANDLE {
                    if (maskActive && o==reinterpret_cast<OBJECT_HANDLE>(8) && !wcscmp(n,L"標準描画"))
                        return reinterpret_cast<EFFECT_HANDLE>(5);
                    if (o!=reinterpret_cast<OBJECT_HANDLE>(9)) return nullptr;
                    return !wcscmp(n,L"標準描画") ? reinterpret_cast<EFFECT_HANDLE>(2) : nullptr;
                };
                edit.get_effect_id=[](EFFECT_HANDLE)->int64_t{return 123;};
                edit.get_effect_name=[](EFFECT_HANDLE effect) {
                    return effect==reinterpret_cast<EFFECT_HANDLE>(4) ? L"図形" : nested ? L"Script" : L"Native media";
                };
                edit.get_object_flag=[](OBJECT_HANDLE obj,OBJECT_FLAG_TYPE flag){
                    if (!maskActive) return clipped;
                    return upperClip ? obj==reinterpret_cast<OBJECT_HANDLE>(9) && flag==OBJECT_FLAG_TYPE::CLIPPING_UPPER_OBJECT
                        : obj==reinterpret_cast<OBJECT_HANDLE>(8) && flag==OBJECT_FLAG_TYPE::CLIPPING_OBJECT;
                };
                fpv256.get_image_object=[](int n,double)->OBJECT_HANDLE{
                    return maskActive && n==0 ? reinterpret_cast<OBJECT_HANDLE>(8) : nullptr;
                };
                fpv256.copy_image_resource=[](LPCWSTR,LPCWSTR key){return maskActive && !wcscmp(key,L"layer:1");};
                fpv256.get_image_resource_texture2d=[](LPCWSTR){return alphaSource;};
                edit.get_effect_list=[](OBJECT_HANDLE obj,EFFECT_HANDLE* list,int) {
                    if (obj==reinterpret_cast<OBJECT_HANDLE>(8)) {
                        list[0]=reinterpret_cast<EFFECT_HANDLE>(4);
                        list[1]=reinterpret_cast<EFFECT_HANDLE>(5);
                        return 2;
                    }
                    list[0]=reinterpret_cast<EFFECT_HANDLE>(1);
                    list[1]=reinterpret_cast<EFFECT_HANDLE>(2);
                    list[2]=reinterpret_cast<EFFECT_HANDLE>(3);
                    return later ? 3 : 2;
                };
                edit.get_effect_enable=[](EFFECT_HANDLE){return true;};
                edit.get_effect_item_value=[](EFFECT_HANDLE,LPCWSTR){return blend;};
                edit.get_effect_type_flag=[](EFFECT_HANDLE effect,int* type,int* flags) {
                    *type=effect==reinterpret_cast<EFFECT_HANDLE>(4) ? EDIT_HANDLE::EFFECT_TYPE_INPUT : EDIT_HANDLE::EFFECT_TYPE_FILTER; *flags=EDIT_HANDLE::EFFECT_FLAG_VIDEO;return true;
                };
                fpv256.edit=&edit;
                fpv256.get_output_image_param=nullptr;
                fpv256.get_group_matrix=nullptr;
                ComPtr<ID3D11Texture2D> media;
                D3D11_TEXTURE2D_DESC td{};
                tex_256->GetDesc(&td);
                raw_dev->CreateTexture2D(&td,nullptr,&media);
                ComPtr<ID3D11RenderTargetView> input;
                raw_dev->CreateRenderTargetView(media.Get(),nullptr,&input);
                g_active_tex=media.Get();
                {
                    // A temporary obj.effect dispatcher is not in the edit list.
                    // Only an enabled terminal owner can emit world geometry.
                    auto typed=edit;
                    typed.get_effect_id=[](EFFECT_HANDLE h)->int64_t {
                        return h==reinterpret_cast<EFFECT_HANDLE>(1) ? 123 :
                               h==reinterpret_cast<EFFECT_HANDLE>(2) ? 124 : 179;
                    };
                    typed.get_effect_name=[](EFFECT_HANDLE){return L"Mesh3D::Dispatch";};
                    auto bridge=fpv256;
                    auto caller=ob256;
                    caller.layer=caller.effect_layer=1;
                    caller.num=1;
                    caller.effect_handle=reinterpret_cast<EFFECT_HANDLE>(179);
                    caller.effect_id=179;
                    bridge.object=&caller;
                    bridge.edit=&typed;
                    bridge.get_framebuffer_texture2d=nullptr;
                    bridge.get_group_matrix=&mock_get_group_matrix;
                    bridge.draw_poly=&record_mesh;
                    auto dispatch_owner=[&](LPCWSTR suffix) {
                        g_call=MockModCall{};
                        g_call.arg0_is_table=true;
                        g_call.tbl_num["model_type"]=1;
                        g_call.tbl_bool["host_mesh"]=true;
                        g_call.tbl_bool["sync_camera"]=true;
                        fn_prep(&mp);
                        auto* item=static_cast<FILTER_ITEM_STRING*>(f_disp->items[1]);
                        std::wstring command=std::to_wstring(g_call.res_int)+suffix;
                        item->value=command.c_str();
                        submitted_vertices=0;
                        f_disp->func_proc_video(&bridge);
                        item->value=L"";
                        return submitted_vertices>=12;
                    };
                    g_mock_camera_on=true;
                    CHECK(dispatch_owner(L"@123"),"Script Mesh3D owner submits world geometry");
                    CHECK(!dispatch_owner(L"@999") && !dispatch_owner(L"") && !dispatch_owner(L"@123x"),
                          "Foreign or missing script owner cannot bypass standard output");
                    later=true;
                    CHECK(!dispatch_owner(L"@123"),"Mesh3D preserves downstream effects");
                    later=false;
                    clipped=true;
                    CHECK(!dispatch_owner(L"@123"),"Mesh3D preserves clipping");
                    clipped=false;
                }
                const float red[4]={.5f,0,0,.5f}, green[4]={0,.5f,0,.5f};
                auto plane=[&](const float* color,float z,float rotation) {
                    ++ob256.layer;
                    ob256.id=50+ob256.layer;
                    ob256.effect_layer=ob256.layer;
                    pose.z=z; pose.ry=rotation;
                    raw_ctx->ClearRenderTargetView(input.Get(),color);
                    auto layerHost=fpv256;
                    layerHost.get_output_image_param=[](OBJECT_HANDLE obj,double,OBJECT_IMAGE_PARAM* p,int){*p=obj ? maskPose : pose;return true;};
                    return layer && !layer->func_proc_video(&layerHost);
                };
                g_mock_camera_on=false;
                clear_scene();
                const auto empty=capture();
                later=true;
                bool bypass=!plane(red,0,0);
                later=false;blend="unknown";
                bypass=bypass && !plane(red,0,0);
                blend="通常"; clipped=true;
                bypass=bypass && !plane(red,0,0);
                clipped=false; nested=true;
                bypass=bypass && !plane(red,0,0);
                nested=false; native_continues=false;
                bypass=bypass && plane(red,0,0);
                native_continues=true;
                CHECK(bypass && native_calls==5 && !diff(empty,capture()),
                    "Subsequent effects, unknown modes, clipping, nested or consumed calls leave the target intact");
                {
                    using Finish=bool (*)(FILTER_PROC_VIDEO*,int64_t) noexcept;
                    auto finish=reinterpret_cast<Finish>(GetProcAddress(hmod,"Mesh3D_FinishScriptV1"));
                    auto local=fpv256;
                    local.get_output_image_param=[](OBJECT_HANDLE,double,OBJECT_IMAGE_PARAM* p,int){*p=pose;return true;};
                    clear_scene();
                    ob256.layer=ob256.effect_layer=1;
                    CHECK(finish && finish(&local,124) && !diff(empty,capture()) &&
                          !finish(&local,123) && diff(empty,capture())==kSW*kSH,
                          "Only the active terminal script can present its image");
                }
                if (api) {
                    auto local=fpv256;
                    local.get_output_image_param=[](OBJECT_HANDLE,double,OBJECT_IMAGE_PARAM* p,int){*p=pose;return true;};
                    clear_scene();
                    ob256.layer=ob256.effect_layer=1;
                    CHECK(!api->draw_standard(&local) && !api->finish_script(&local,321) &&
                          !api->finish_native(&local,L"Wrong owner") && !diff(empty,capture()),
                          "Render API rejects foreign or premature submissions");
                    CHECK(api->finish_script(&local,123) && diff(empty,capture())==kSW*kSH,
                          "Render API commits the terminal script");
                    auto* tagged=aul2box::automatic_dispatch<mock_dispatch>(2012400);
                    local.set_image_data=&mock_set_image_data;
                    g_set_image_w=g_set_image_h=0;
                    clear_scene();
                    ob256.layer=ob256.effect_layer=1;
                    bool safe=true;
                    for (auto key : {L"93",L"93@0",L"093@123",L"93@123junk",L"93@9007199254740992",
                                     L"2147483648@123",L"93@124"}) {
                        mock_key.value=key;
                        safe=safe && tagged->func_proc_video(&local);
                    }
                    mock_key.value=L"93@123";
                    for (int mode=1;mode<=4;++mode) {
                        receipt_mode=mode;
                        safe=safe && tagged->func_proc_video(&local)==(mode!=4);
                    }
                    receipt_mode=0;
                    CHECK(safe && !diff(empty,capture()) && g_set_image_w==0,
                          "Stale, missing, malformed, failed and consumed submissions cannot present");
                    CHECK(!tagged->func_proc_video(&local) && g_set_image_w==1 && g_set_image_h==1 &&
                          diff(empty,capture())==kSW*kSH,
                          "Only a matching synchronous final command suppresses duplicate script drawing");
                    // A script on the first media layer may already have its
                    // final image. Register the actual provider dispatch in a
                    // separate host table, without a group or shader receipt.
                    {
                        static FILTER_PLUGIN_TABLE* dispatch=nullptr;
                        dispatch=nullptr;
                        HOST_APP_TABLE provider{};
                        provider.register_filter_plugin=[](FILTER_PLUGIN_TABLE* f) {
                            if (f && f->name && !wcscmp(f->name,L"GfxCore::Dispatch")) dispatch=f;
                        };
                        auto bind=reinterpret_cast<FnRegisterPlugin>(GetProcAddress(hub,"RegisterPlugin"));
                        if (bind) bind(&provider);
                        FILTER_ITEM_STRING* token=nullptr;
                        if (dispatch && dispatch->items) {
                            const auto stringType=*static_cast<LPCWSTR*>(mock_items[1]);
                            for (int i=0;dispatch->items[i];++i) {
                                const auto type=*static_cast<LPCWSTR*>(dispatch->items[i]);
                                if (!type || wcscmp(type,stringType)) continue;
                                auto* item=static_cast<FILTER_ITEM_STRING*>(dispatch->items[i]);
                                if (item->name && !wcscmp(item->name,L"token_str")) token=item;
                            }
                        }
                        CHECK(token && dispatch->func_proc_video,"GfxCore registers its string dispatch token");
                        if (token && dispatch->func_proc_video) {
                            static int resets=0;
                            static bool transparent=false;
                            auto ready=local;
                            auto first=ob256;
                            first.layer=first.effect_layer=1;
                            first.effect_id=123;
                            ready.object=&first;
                            ready.set_image_data=[](const PIXEL_RGBA* data,int w,int h) {
                                const PIXEL_RGBA zero{};
                                ++resets;
                                transparent=data && w==1 && h==1 && !std::memcmp(data,&zero,sizeof(zero));
                            };
                            const auto savedToken=token->value;
                            raw_ctx->ClearRenderTargetView(input.Get(),red);
                            const auto original=readback_fp16(raw_ctx,media.Get(),stg_256.Get(),kSW,kSH);
                            auto present=[&](LPCWSTR key,bool commit,bool declined) {
                                clear_scene();
                                resets=0;
                                transparent=false;
                                GfxCoreRenderStatsV1 before{},after{};
                                before.size=after.size=sizeof(before);
                                if (!api->read_stats(&before)) return false;
                                token->value=key;
                                const bool passThrough=dispatch->func_proc_video(&ready);
                                token->value=savedToken;
                                if (!api->read_stats(&after) || passThrough==commit ||
                                    after.script_draws!=before.script_draws+unsigned(commit) ||
                                    after.fallbacks!=before.fallbacks+unsigned(declined) ||
                                    after.standard_draws!=before.standard_draws ||
                                    after.native_draws!=before.native_draws ||
                                    after.texture_draws!=before.texture_draws ||
                                    after.shader_passes!=before.shader_passes) return false;
                                const auto output=capture();
                                if (output.size()!=kSW*kSH) return false;
                                if (commit) return resets==1 && transparent &&
                                    std::all_of(output.begin(),output.end(),[](const Pixel4f& p) {
                                        return p.r==.53125f && p.g==.0625f && p.b==.125f && p.a==.75f;
                                    });
                                const auto source=readback_fp16(raw_ctx,media.Get(),stg_256.Get(),kSW,kSH);
                                return resets==0 && empty.size()==output.size() && !diff(empty,output) &&
                                    original.size()==kSW*kSH && source.size()==original.size() && !diff(original,source);
                            };
                            CHECK(present(L"present@123",true,false),
                                  "First-layer script presents exactly once and replaces duplicate output with a transparent pixel");
                            CHECK(present(L"present@124",false,true) &&
                                  present(L"present@9223372036854775807",false,true),
                                  "Foreign script owners through INT64_MAX are checked and preserve both textures");
                            later=true;
                            CHECK(present(L"present@123",false,true),
                                  "A later video filter keeps the ready script image in the host chain");
                            later=false;
                            bool malformed=true;
                            for (auto key : {L"present@",L"present@0",L"present@0123",L"present@-123",L"present@+123",
                                             L"present@ 123",L"present@123 ",L"present@123junk",L"present@9223372036854775808"})
                                malformed=present(key,false,false) && malformed;
                            CHECK(malformed,"Malformed presentation tokens preserve the source without invoking the render API");
                            // Real obj.effect has a temporary filter ID outside
                            // the chain, rather than the script's own handle.
                            auto temporary=*ready.edit;
                            temporary.get_effect_id=[](EFFECT_HANDLE h)->int64_t {
                                return h==reinterpret_cast<EFFECT_HANDLE>(1)?123:
                                    h==reinterpret_cast<EFFECT_HANDLE>(2)?124:179;
                            };
                            temporary.get_effect_name=[](EFFECT_HANDLE){return L"GfxCore::Dispatch";};
                            first.effect_handle=reinterpret_cast<EFFECT_HANDLE>(179);
                            first.effect_id=179;
                            ready.edit=&temporary;
                            CHECK(present(L"present@123",true,false) &&
                                  present(L"present@124",false,true) &&
                                  present(L"present@999",false,true),
                                  "Temporary dispatcher resolves the active script, never the output or an absent owner");
                            later=true;
                            CHECK(present(L"present@123",false,true),
                                  "Nested script respects a later video effect");
                            later=false;
                            temporary.get_effect_name=[](EFFECT_HANDLE){return L"Other";};
                            CHECK(present(L"present@123",false,true),
                                  "Unrelated temporary filters cannot claim script presentation");
                        }
                        dispatch=nullptr;
                        ob256.layer=ob256.effect_layer=1;
                    }
                    auto owned=ob256;
                    owned.effect_handle=reinterpret_cast<EFFECT_HANDLE>(2);
                    local.object=&owned;
                    clear_scene();
                    CHECK(api->draw_standard(&local) && diff(empty,capture())==kSW*kSH,
                          "Simulated standard output slot renders with no attached output effect");
                    clear_scene();
                    bridge_test::check_events();
                    {
                        auto groupEdit=bridge_test::section;
                        groupEdit.get_object_track_value=edit.get_object_track_value;
                        groupEdit.get_object_flag=edit.get_object_flag;
                        auto child=owned;
                        child.flag=OBJECT_INFO::FLAG_GROUP_TARGET;
                        child.layer=1;
                        child.effect_layer=0;
                        child.id=99;
                        child.handle=bridge_test::group;
                        child.effect_handle=bridge_test::output;
                        auto grouped=local;
                        grouped.object=&child;
                        grouped.edit=&groupEdit;
                        grouped.get_output_image_param=[](OBJECT_HANDLE h,double,OBJECT_IMAGE_PARAM* p,int){
                            *p=pose;return h==bridge_test::media;
                        };
                        grouped.get_group_matrix=[](XMMATRIX* matrix){*matrix=XMMatrixIdentity();return true;};
                        grouped.get_group_control_object=[](int i)->OBJECT_HANDLE{
                            return i==0?bridge_test::group:nullptr;
                        };
                        grouped.get_image_object=[](int layer,double)->OBJECT_HANDLE{
                            return layer==1?bridge_test::media:nullptr;
                        };
                        bool safeGroup=legacy!=nullptr;
                        auto fallback=[&]{safeGroup=safeGroup && legacy->func_proc_video(&grouped);};
                        child.id=98;fallback();child.id=99;
                        bridge_test::extra=true;fallback();bridge_test::extra=false;
                        bridge_test::changed=true;fallback();bridge_test::changed=false;
                        bridge_test::disabled=true;fallback();bridge_test::disabled=false;
                        clipped=true;fallback();clipped=false;
                        CHECK(safeGroup && !diff(empty,capture()),
                              "Group leaves mismatched, filtered, edited, disabled and clipped objects to host");
                        CHECK(legacy && !legacy->func_proc_video(&grouped) && diff(empty,capture())==kSW*kSH,
                              "Registered group callback commits plain built-in media through draw_standard");
                        {
                            const auto old_id=child.effect_id;
                            child.effect_id=123;
                            groupEdit.get_effect_id=edit.get_effect_id;
                            bridge_test::editState=EDIT_HANDLE::EDIT_STATE_SAVE;
                            const int beforeCount=bridge_test::classifications;
                            bool passed=legacy && !legacy->func_proc_video(&grouped);
                            clear_scene();
                            passed=passed && !legacy->func_proc_video(&grouped) &&
                                bridge_test::classifications==beforeCount+1 && diff(empty,capture())==kSW*kSH;
                            bridge_test::extra=true;
                            bridge_test::events[unsigned(EVENT_TYPE::UPDATE_OBJECT)](nullptr);
                            passed=passed && legacy->func_proc_video(&grouped);
                            bridge_test::extra=false;
                            passed=passed && !legacy->func_proc_video(&grouped);
                            bridge_test::editState=EDIT_HANDLE::EDIT_STATE_EDIT;
                            bridge_test::disabled=true;
                            passed=passed && legacy->func_proc_video(&grouped);
                            bridge_test::disabled=false;
                            groupEdit.get_effect_id=bridge_test::section.get_effect_id;
                            child.effect_id=old_id;
                            CHECK(passed,"Export reuses classifications only inside an unchanged locked graph");
                            // Test name matching via the loaded plugin, including a
                            // lookalike from another bundle that must remain native.
                            const auto savedName=groupEdit.get_effect_name;
                            bridge_test::extra=true;
                            groupEdit.get_effect_name=[](EFFECT_HANDLE h) {
                                return h==bridge_test::input ? L"色変換RGB@Aul2Box_Classic" : L"光刃@Aul2Box_Light";
                            };
                            clear_scene();
                            CHECK(!legacy->func_proc_video(&grouped) && diff(empty,capture())==kSW*kSH,
                                  "Image-only suite script input and filter share group composition");
                            groupEdit.get_effect_name=[](EFFECT_HANDLE h) {
                                return h==bridge_test::input ? L"色変換RGB@Aul2Box_Classic" : L"光刃@Other";
                            };
                            clear_scene();
                            CHECK(legacy->func_proc_video(&grouped) && !diff(empty,capture()),
                                  "Another script bundle cannot match by translated caption");
                            bridge_test::extra=false;
                            groupEdit.get_effect_name=savedName;
                        }
                        clear_scene();
                        g_mock_camera_on=true;
                        child.flag|=OBJECT_INFO::FLAG_CAMERA_TARGET;
                        child.layer=2;
                        groupEdit.get_object_layer_frame=[](OBJECT_HANDLE h) {
                            return OBJECT_LAYER_FRAME{h==bridge_test::group?0:h==bridge_test::media?2:1,0,150};
                        };
                        grouped.get_image_object=[](int layer,double)->OBJECT_HANDLE {
                            return layer==2?bridge_test::media:nullptr;
                        };
                        pose.ry=32;
                        CHECK(legacy && !legacy->func_proc_video(&grouped) && diff(empty,capture())>500,
                              "Group callback renders through the camera depth path");
                        pose.ry=0;
                        // The special blend consumes the previous normal
                        // layer's depth but terminates that camera run.
                        static int activeLayer=2;
                        groupEdit.get_object_layer_frame=[](OBJECT_HANDLE h) {
                            return OBJECT_LAYER_FRAME{h==bridge_test::group?0:h==bridge_test::media?activeLayer:1,0,150};
                        };
                        grouped.get_image_object=[](int layer,double)->OBJECT_HANDLE {
                            return layer==activeLayer ? bridge_test::media : nullptr;
                        };
                        // Use an axis-aligned camera for an exact half-depth
                        // equality. The orbit above exercises the tilted view.
                        groupEdit.get_object_track_value=[](OBJECT_HANDLE h,LPCWSTR effect,LPCWSTR item,
                                                            double frame,double* value) {
                            if (!mock_get_object_track_value(h,effect,item,frame,value)) return false;
                            if (!wcscmp(item,L"X") || !wcscmp(item,L"Y") || !wcscmp(item,L"傾き")) *value=0;
                            return true;
                        };
                        groupEdit.get_effect_item_value=[](EFFECT_HANDLE,LPCWSTR) {return blend;};
                        auto depthBlend=[&](const float* occluder,const char* mode) {
                            clear_scene();
                            child.layer=activeLayer=2;
                            raw_ctx->ClearRenderTargetView(input.Get(),occluder);
                            bool ok=legacy && !legacy->func_proc_video(&grouped);
                            child.layer=activeLayer=3;
                            blend=mode;
                            raw_ctx->ClearRenderTargetView(input.Get(),green);
                            ok=ok && !legacy->func_proc_video(&grouped);
                            blend="通常";
                            return ok ? capture() : decltype(capture()){};
                        };
                        const float opaque[]={1.f,0,0,1.f};
                        const auto add=depthBlend(opaque,"加算");
                        const auto multiply=depthBlend(red,"乗算");
                        const auto center=kSW*(kSH/2)+kSW/2;
                        CHECK(!add.empty() && add[center].r==1.f && add[center].g==.25f,
                              "Camera additive blend has half coverage at the opaque plane");
                        CHECK(!multiply.empty() && multiply[center].r==.515625f &&
                              multiply[center].g==.0625f && multiply[center].b==.0625f,
                              "Camera multiply uses the background behind a partial edge");
                        raw_ctx->ClearRenderTargetView(input.Get(),red);
                        g_mock_camera_on=false;
                        clear_scene();
                    }
                    GfxCoreLayerV1 flat{};
                    flat.size=sizeof(flat);
                    flat.source=media.Get();
                    flat.destination=g_scene_target;
                    flat.pose={0,0,0,0,0,0,1,1,1,0,0,0,1};
                    flat.blend=13;
                    CHECK(!api->composite(&flat) && !diff(empty,capture()),"Unknown raw blend leaves target intact");
                    flat.blend=0;
                    CHECK(api->composite(&flat) && diff(empty,capture())==kSW*kSH,
                          "Raw texture composite works without host objects");
                }
                for(int mode=1; mode<=12; ++mode) {
                    std::string number=std::to_string(mode);
                    blend=number.c_str();
                    clear_scene();
                    const bool accepted=plane(red,0,0);
                    const auto pixels=capture();
                    CHECK(accepted && !std::any_of(pixels.begin(),pixels.end(),[](Pixel4f p){
                        return p.a!=.75f || !std::isfinite(p.r+p.g+p.b);
                    }), "Native output applies nonlinear blend exactly once");
                    if (mode==11) CHECK(pixels[0].r==.53125f && pixels[0].g==.0625f,"Host light/dark clamps the blend before opacity");
                    if (mode==1) CHECK(pixels[0].r==.5625f && pixels[0].g==.125f,"Add uses prior framebuffer");
                    if (mode==3) CHECK(pixels[0].r==.0625f && pixels[0].g==.0625f,"Host multiply uses framebuffer RGB even at half alpha");
                }
                blend="通常";
                clear_scene();
                bool submitted=plane(red,0,0);
                auto flat=capture();
                auto mismatch=std::count_if(flat.begin(),flat.end(),[](const Pixel4f& pixel){
                    return pixel.r!=.53125f || pixel.g!=.0625f || pixel.b!=.125f || pixel.a!=.75f;
                });
                CHECK(submitted && !mismatch,"2D media layer blends all 65536 FP16 pixels exactly once");
                {
                    ComPtr<ID3D11Texture2D> alpha;
                    ComPtr<ID3D11RenderTargetView> view;
                    raw_dev->CreateTexture2D(&td,nullptr,&alpha);
                    raw_dev->CreateRenderTargetView(alpha.Get(),nullptr,&view);
                    raw_ctx->ClearRenderTargetView(view.Get(),green);
                    maskActive=true;
                    maskPose=pose;
                    maskPose.sx=.5f;
                    maskPose.x=64;
                    maskPose.alpha=.5f;
                    clear_scene();
                    CHECK(!plane(red,0,0) && !diff(empty,capture()),"Missing upstream texture preserves framebuffer");
                    alphaSource=alpha.Get();
                    for (int k=0;k<2;++k) {
                        upperClip=k!=0;
                        clear_scene();
                        submitted=plane(red,0,0);
                        auto masked=capture();
                        CHECK(submitted && diff(empty,masked)==128*256 &&
                            masked[128*kSW+192].a==.5625f && masked[128*kSW+64].a==.5f,
                            "Upstream clipping respects independent source transform and opacity");
                    }
                    if (api) {
                        const auto reference=capture();
                        clear_scene();
                        GfxCoreLayerV1 maskedLayer{};
                        maskedLayer.size=sizeof(maskedLayer);
                        maskedLayer.source=media.Get();
                        maskedLayer.destination=g_scene_target;
                        maskedLayer.mask=alpha.Get();
                        maskedLayer.pose={0,0,0,0,0,0,1,1,1,0,0,0,1};
                        maskedLayer.mask_pose={64,0,0,0,0,0,.5f,1,1,0,0,0,.5f};
                        CHECK(api->composite(&maskedLayer) && !diff(reference,capture()),
                              "Texture API clipping matches native coverage at all pixels");
                    }
                    maskActive=false;
                    alphaSource=nullptr;
                }
                if (argc>=4 && !wcscmp(argv[2],L"--textvec")) {
                    HMODULE provider=LoadLibraryW(argv[3]);
                    CHECK(provider,"Load TextVec for cross-plugin automatic output");
                    if (provider) {
                        auto start=reinterpret_cast<FnInitPlugin>(GetProcAddress(provider,"InitializePlugin"));
                        auto stop=reinterpret_cast<FnUninitPlugin>(GetProcAddress(provider,"UninitializePlugin"));
                        auto bind=reinterpret_cast<FnRegisterPlugin>(GetProcAddress(provider,"RegisterPlugin"));
                        const bool ready=start && stop && bind && start(2012300);
                        CHECK(ready,"Initialize real media plugin");
                        if (ready) {
                            static FILTER_PLUGIN_TABLE* shape=nullptr;
                            HOST_APP_TABLE other{};
                            other.register_filter_plugin=[](FILTER_PLUGIN_TABLE* f) {
                                if (!wcscmp(f->name,L"TextVec Shape Layer")) shape=f;
                            };
                            bind(&other);
                            CHECK(shape && shape->func_proc_video,"TextVec registers its media input");
                            if (shape && shape->func_proc_video) {
                                find_track_item(shape,L"Width")->value=256;
                                find_track_item(shape,L"Height")->value=256;
                                find_track_item(shape,L"Shape Width")->value=160;
                                find_track_item(shape,L"Shape Height")->value=160;
                                auto local=fpv256;
                                auto owner=edit;
                                owner.get_effect_name=[](EFFECT_HANDLE){return L"TextVec Shape Layer";};
                                local.edit=&owner;
                                local.userdata=nullptr;
                                local.get_output_image_param=[](OBJECT_HANDLE,double,OBJECT_IMAGE_PARAM* p,int){*p=pose;return true;};
                                clear_scene();
                                ob256.layer=ob256.effect_layer=1;
                                const bool direct=!shape->func_proc_video(&local);
                                const int changed=diff(empty,capture());
                                std::printf("  [LAYER] TextVec -> Mesh3D changed %d pixels\n",changed);
                                CHECK(direct && changed>100 && changed<kSW*kSH,
                                      "Real TextVec media reaches Mesh3D without any extra effect");
                                later=true;
                                clear_scene();
                                ob256.layer=ob256.effect_layer=1;
                                CHECK(shape->func_proc_video(&local) && !diff(empty,capture()),
                                      "TextVec preserves the image chain when another effect follows");
                                later=false;
                                shape=nullptr;
                            }
                            stop();
                        }
                        FreeLibrary(provider);
                    }
                }
                pose.sx=pose.sy=.5f;
                pose.x=64;
                clear_scene();submitted=plane(red,0,0);
                auto moved=capture();
                CHECK(submitted && diff(empty,moved)==128*128 && moved[128*kSW+192].r==.53125f &&
                      moved[128*kSW+64].r==.0625f,"Native 2D scaling and translation preserve the uncovered screen");
                pose.sx=pose.sy=1;pose.x=0;
                g_mock_camera_on=true;
                clear_scene(); submitted=plane(red,0,38) && plane(green,0,-38);
                const auto ab=capture();
                clear_scene(); submitted=submitted && plane(green,0,-38) && plane(red,0,38);
                const auto ba=capture();
                std::printf("  [LAYER] projected=%d order=%d submitted=%d\n",diff(ab,empty),diff(ab,ba),int(submitted));
                CHECK(submitted && diff(ab,empty)>500 && !diff(ab,ba),"Intersecting camera layers share per-sample depth in either order");
                clear_scene();
                ob256.layer=2;
                submitted=plane(red,0,38);
                ob256.layer=1;
                submitted=submitted && plane(green,0,-38);
                CHECK(submitted && !diff(ab,capture()),"Descending camera callback order keeps both depth lists");
                // Exercise a sorted run, a split silhouette, transparent
                // holes, then more fully covered fragments. A fresh frame
                // must not observe a previous frame's cached prefix.
                {
                    const float transparent[4]={};
                    auto stack=[&](int step) {
                        clear_scene();
                        bool ok=true;
                        for (int i=0;i<19;++i) {
                            const int j=step<0 ? 18-i : (step*i)%19;
                            float alpha=(j%5+1)*.03125f;
                            const float c[]={alpha*(j%3==0),alpha*(j%3==1),alpha*(j%3==2),alpha};
                            pose.sx=pose.sy=(j==8 ? .11f : .26f);
                            pose.x=j==8 ? 8.125f : 0.f;
                            ok=plane(j==11 ? transparent : c,float(j-9)*7,j==8 ? 47.f : 0.f) && ok;
                        }
                        pose.sx=pose.sy=1;pose.x=0;
                        return ok;
                    };
                    submitted=stack(1);
                    const auto forward=capture();
                    submitted=stack(-1) && submitted;
                    const auto backward=capture();
                    submitted=stack(7) && submitted;
                    CHECK(submitted && diff(forward,empty)>100 && !diff(forward,backward) &&
                          !diff(forward,capture()),"Transparent plane prefix, split edges and silent layers match in three orders");
                }
                // The normal mock uses an orbiting camera. Aim it straight
                // down Z here to exercise the fused rectangle path itself,
                // including a partial edge and an intervening raster plane.
                {
                    // Populate every slot so the clipping and depth checks
                    // see the same dense stack as the drawing callbacks.
                    const auto restoreImages=fpv256.get_image_object;
                    const auto restoreCount=bounds.layer_max;
                    bounds.layer_max=120;
                    fpv256.get_image_object=[](int layer,double)->OBJECT_HANDLE {
                        return layer>=1 && layer<=120 ? reinterpret_cast<OBJECT_HANDLE>(uintptr_t(layer+10)) : nullptr;
                    };
                    const auto restoreTracks=edit.get_object_track_value;
                    edit.get_object_track_value=[](OBJECT_HANDLE,LPCWSTR,LPCWSTR item,double,double* v) {
                        *v=!std::wcscmp(item,L"Z") ? -1024. : !std::wcscmp(item,L"視野角") ? 45. : 0.;
                        return true;
                    };
                    auto cards=[&](int step) {
                        clear_scene();
                        bool ok=true;
                        for (int i=0;i<120;++i) {
                            const int j=step<0 ? 119-i : (i*step)%120;
                            const float a=1.f/64;
                            const float c[]={j<40 ? a : 0.f,j>=40 && j<80 ? a : 0.f,j>=80 ? a : 0.f,a};
                            pose.sx=pose.sy=j==48 ? .14f : .26f;
                            pose.x=j==48 ? 1.375f : 0.f;
                            if (!plane(c,float(j*2-119),j==67 ? 6.f : 0.f)) {
                                if (ok) std::printf("  [CARDS] first rejection step=%d i=%d j=%d layer=%d\n",step,i,j,ob256.layer);
                                ok=false;
                            }
                        }
                        pose.sx=pose.sy=1; pose.x=0;
                        return ok;
                    };
                    submitted=cards(1);
                    auto a=capture();
                    submitted=cards(-1) && submitted;
                    auto b=capture();
                    submitted=cards(47) && submitted;
                    auto c=capture();
                    // The isolated host's 1..60 layer ramp matches an FP16
                    // write toward zero per card, not one final conversion.
                    // Use a scalar reference independent of the HLSL bit mask.
                    auto store16=[](double x) {
                        int e=0;
                        std::frexp(x,&e);
                        int shift=(std::min)(24,11-e);
                        return std::ldexp(std::trunc(std::ldexp(x,shift)),-shift);
                    };
                    double target[4]{};
                    for(int j=119;j>=0;--j)
                        for(int ch=0;ch<4;++ch)
                            target[ch]=store16((ch==3 || ch==j/40 ? 1./64 : 0.)+target[ch]*(63./64));
                    for(int ch=0;ch<3;++ch)
                        target[ch]=store16(target[ch]+(1.-target[3])*std::ldexp(.0625,ch));
                    bool exact=!a.empty();
                    if (exact) {
                        const auto& pixel=a[(kSH/2)*kSW+kSW/2];
                        std::printf("  [CARDS] center rgb=%f,%f,%f target=%f,%f,%f n=%d ab=%d ac=%d submitted=%d\n",
                            pixel.r,pixel.g,pixel.b,target[0],target[1],target[2],diff(a,empty),diff(a,b),diff(a,c),int(submitted));
                        exact=pixel.r==target[0] && pixel.g==target[1] && pixel.b==target[2];
                    }
                    CHECK(submitted && exact && diff(a,empty)>100 && !diff(a,b) && !diff(a,c),
                          "120 media planes match per-layer FP16 reference and all pixels in three orders");
                    // Force the general resolver after a 33+ sample list
                    // has already been drawn. For 120 layers this exact
                    // FP16 opacity puts a tree sum on a rounding midpoint
                    // and a front-to-back sum just above it.
                    bounds.layer_max=124;
                    fpv256.get_image_object=[](int layer,double)->OBJECT_HANDLE {
                        return layer>=1 && layer<=124 ? reinterpret_cast<OBJECT_HANDLE>(uintptr_t(layer+10)) : nullptr;
                    };
                    // Two translucent samples are depth-sorted without
                    // fading. An opaque one attenuates nearby transparent
                    // samples, even when another layer lies in front.
                    // Recompose after leaving the incremental list budget.
                    {
                        const float solid[]={1,0,0,1},blue[]={0,0,.25f,.25f},hole[]={0,0,0,0};
                        const auto center=(kSH/2)*kSW+kSW/2;
                        pose.sx=pose.sy=.25f;
                        clear_scene();
                        submitted=plane(red,0,0) && plane(green,.05f,0);
                        const auto translucent=capture();
                        CHECK(submitted && !translucent.empty() &&
                              translucent[center].r==.515625f && translucent[center].g==.28125f,
                              "Two nearby translucent cards retain strict depth order");
                        clear_scene();
                        submitted=plane(solid,0,0) && plane(green,.05f,0);
                        const auto cutout=capture();
                        CHECK(submitted && !cutout.empty() && cutout[center].r==1 &&
                              cutout[center].g==0,
                              "Filtered cutout coverage behind opaque camera media remains occluded");
                        for (bool reverse : {false,true}) {
                            const float fullGreen[]={0,1,0,1};
                            clear_scene();
                            submitted=reverse || plane(solid,0,0);
                            pose.alpha=.5f;
                            submitted=plane(fullGreen,0,0) && submitted;
                            pose.alpha=1.f;
                            if (reverse) submitted=plane(solid,0,0) && submitted;
                            const auto equal=capture();
                            submitted=plane(hole,1,0) && submitted;
                            const auto expanded=capture();
                            CHECK(submitted && !equal.empty() && equal[center].r==.75f &&
                                  equal[center].g==.25f && !diff(equal,expanded),
                                  "A coplanar layer fade has half coverage over an opaque surface");
                        }
                        for (float opacity : {.99f,.9899f}) {
                            const float fullGreen[]={0,1,0,1};
                            clear_scene();
                            pose.alpha=opacity;
                            submitted=plane(solid,0,0);
                            pose.alpha=.5f;
                            submitted=plane(fullGreen,0,0) && submitted;
                            pose.alpha=1.f;
                            const auto pair=capture();
                            submitted=plane(hole,1,0) && submitted;
                            const auto expanded=capture();
                            CHECK(submitted && !pair.empty() &&
                                  std::abs(pair[center].g-(opacity>=.99f ? .25f : .5f))<.002f &&
                                  !diff(pair,expanded),
                                  "Camera depth writes at one percent transparency, not above it");
                        }
                        for (int layers : {3,35}) {
                            clear_scene();
                            pose.sx=pose.sy=.25f;
                            submitted=plane(solid,0,0);
                            const float fullGreen[]={0,1,0,1};
                            pose.alpha=.5f;
                            submitted=plane(fullGreen,.05f,0) && submitted;
                            pose.alpha=1.f;
                            submitted=plane(blue,-10,0) && submitted;
                            for (int i=3;i<layers;++i) submitted=plane(red,float(i),0) && submitted;
                            const auto direct=capture();
                            pose.sx=pose.sy=4;
                            for (int i=0;i<4;++i) submitted=plane(hole,0,0) && submitted;
                            const auto general=capture();
                            const float focal=.5f*kSH/std::tan(XM_PI/8.f);
                            const float weight=.5f-.05f*1024.f/focal;
                            CHECK(submitted && !direct.empty() && !diff(direct,general) &&
                                  std::abs(direct[center].g-.375f*weight)<.002f &&
                                  std::abs(direct[center].r-.75f*(1.f-.5f*weight))<.002f &&
                                  direct[center].b==.25f,
                                  "Opaque depth fade matches across incremental, overflow and deep media");
                        }
                        pose.sx=pose.sy=1;
                    }
                    for (int count : {33,120}) {
                        clear_scene();
                        constexpr float alpha=189.f/131072;
                        const float tint[]={alpha,0,0,alpha},hole[4]={};
                        pose.sx=pose.sy=.25f;
                        submitted=true;
                        for (int i=0;i<count;++i) submitted=plane(tint,0,0) && submitted;
                        const auto direct=capture();
                        pose.sx=pose.sy=4;
                        for (int i=0;i<4;++i) submitted=plane(hole,0,0) && submitted;
                        pose.sx=pose.sy=1;
                        const auto general=capture();
                        const int delta=diff(direct,general);
                        const auto center=(kSH/2)*kSW+kSW/2;
                        std::printf("  [DEEP MEDIA] count=%d direct=%.9f general=%.9f delta=%d\n",
                            count,direct.empty()?0.f:direct[center].r,general.empty()?0.f:general[center].r,delta);
                        CHECK(submitted && !direct.empty() && diff(direct,empty)>100 && !delta,
                              "Deep media remain FP16-identical after the camera budget is exceeded");
                    }
                    edit.get_object_track_value=restoreTracks;
                    fpv256.get_image_object=restoreImages;
                    bounds.layer_max=restoreCount;
                }
                // Enter the bounded path, then exceed its conservative
                // fragment capacity with large projected rectangles. Empty
                // draws must not erase color or links during the transition.
                {
                    const float invisible[4]={};
                    ComPtr<ID3D11ShaderResourceView> original,after;
                    raw_dev->CreateShaderResourceView(g_scene_target,nullptr,&original);
                    raw_ctx->PSSetShaderResources(127,1,original.GetAddressOf());
                    raw_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINESTRIP);
                    clear_scene();
                    submitted=plane(red,0,38);
                    D3D11_PRIMITIVE_TOPOLOGY topology{};
                    raw_ctx->IAGetPrimitiveTopology(&topology);
                    raw_ctx->PSGetShaderResources(127,1,&after);
                    CHECK(submitted && original && after==original && topology==D3D11_PRIMITIVE_TOPOLOGY_LINESTRIP,
                          "Camera plane restores host topology and aliased framebuffer SRV");
                    ID3D11ShaderResourceView* none=nullptr;
                    raw_ctx->PSSetShaderResources(127,1,&none);
                    pose.sx=pose.sy=4;
                    for (int i=0;i<4;++i) submitted=plane(invisible,0,0) && submitted;
                    pose.sx=pose.sy=1;
                    submitted=plane(green,0,-38) && submitted;
                    CHECK(submitted && !diff(ab,capture()),"Camera plane budget transition retains preceding color and depth");
                    // At equal depth the newer draw wins, in either color
                    // order. Transparent oversized quads force the general
                    // gather without changing any visible contribution.
                    for (float angle : {0.f,38.f}) for (bool swap : {false,true}) {
                        const float* back=swap ? red : green;
                        const float* front=swap ? green : red;
                        clear_scene();
                        submitted=plane(back,0,angle) && plane(front,0,angle);
                        const auto coplanar=capture();
                        clear_scene();
                        submitted=plane(back,0,angle) && submitted;
                        pose.sx=pose.sy=4;
                        for (int i=0;i<4;++i) submitted=plane(invisible,0,0) && submitted;
                        pose.sx=pose.sy=1;
                        submitted=plane(front,0,angle) && submitted;
                        const auto center=(kSH/2)*kSW+kSW/2;
                        const auto expanded=capture();
                        const int delta=diff(coplanar,expanded);
                        if (!coplanar.empty() && !expanded.empty()) {
                            const auto& p=coplanar[center];
                            const auto& q=expanded[center];
                            std::printf("  [COPLANAR] angle=%g swap=%d submitted=%d center=%f,%f,%f expanded=%f,%f,%f delta=%d\n",
                                        angle,int(swap),int(submitted),p.r,p.g,p.a,q.r,q.g,q.a,delta);
                            if (delta) for (size_t i=0,n=0;i<coplanar.size() && n<5;++i) {
                                const auto& a=coplanar[i]; const auto& b=expanded[i];
                                if (a.r==b.r && a.g==b.g && a.b==b.b && a.a==b.a) continue;
                                ++n;
                                std::printf("  [COPLANAR] xy=%d,%d direct=%.8f,%.8f,%.8f,%.8f expanded=%.8f,%.8f,%.8f,%.8f\n",
                                    int(i%kSW),int(i/kSW),a.r,a.g,a.b,a.a,b.r,b.g,b.b,b.a);
                            }
                        }
                        CHECK(submitted && !coplanar.empty() &&
                              coplanar[center].r==(swap ? .265625f : .515625f) &&
                              coplanar[center].g==(swap ? .53125f : .28125f) &&
                              coplanar[center].a==.875f && !delta,
                              "Coplanar media keep draw order at every pixel across the camera budget");
                    }
                    auto separate=[&](bool reverse) {
                        clear_scene();
                        pose.sx=pose.sy=.25f;
                        pose.x=reverse ? 150.f : -150.f;
                        bool ok=plane(reverse ? green : red,0,0);
                        pose.x=-pose.x;
                        ok=plane(reverse ? red : green,0,0) && ok;
                        pose.sx=pose.sy=1;
                        pose.x=0;
                        return ok;
                    };
                    submitted=separate(false);
                    auto disjoint=capture();
                    submitted=separate(true) && submitted;
                    CHECK(submitted && diff(disjoint,empty)>100 && !diff(disjoint,capture()),
                          "Disjoint camera updates preserve both projected regions");
                    // Consecutive disjoint fused frames: frame A leaves live heads at x=-150.
                    // Frame B starts at x=+150 (reset_heads discards in old\clip after zeroing
                    // heads without full-buffer ClearUAV), then draws a second plane at x=-150.
                    // No red ghost from frame A may survive in frame B.
                    {
                        pose.sx=pose.sy=.25f;
                        clear_scene();
                        pose.x=-150.f;
                        bool ok=plane(red,0,0);
                        clear_scene();
                        pose.x=150.f;
                        ok=plane(green,0,0) && ok;
                        pose.x=-150.f;
                        ok=plane(green,0,0) && ok;
                        const auto reused=capture();
                        // Reference with a fresh non-disjoint full-canvas reset in between.
                        clear_scene();
                        pose.sx=pose.sy=4.f; pose.x=0;
                        ok=plane(invisible,0,0) && ok;
                        clear_scene();
                        pose.sx=pose.sy=.25f;
                        pose.x=150.f;
                        ok=plane(green,0,0) && ok;
                        pose.x=-150.f;
                        ok=plane(green,0,0) && ok;
                        pose.sx=pose.sy=1; pose.x=0;
                        CHECK(ok && diff(reused,empty)>100 && !diff(reused,capture()),
                              "Disjoint consecutive fused frames clear prior heads without ghosting");
                    }
                }
                const XMFLOAT4 hostCamera={.5f,180.f/256.f,4.f,128.f/std::tan(21.f*3.14159265f/180.f)};
                camera_override=&hostCamera;camera_roll=5.f;
                clear_scene(); draw(0,0,.2); submitted=plane(green,-320,0);
                auto front=capture();
                clear_scene(); draw(0,0,.2); submitted=submitted && plane(green,320,0);
                CHECK(submitted && diff(front,capture())>500,"Moving a media layer through the mesh changes its visibility");
                clear_scene();draw(0,0,.2);submitted=plane(green,0,31);
                const auto modelFirst=capture();
                clear_scene();submitted=submitted && plane(green,0,31);draw(0,0,.2);
                const int changedInSwap=diff(modelFirst,capture());
                std::printf("  [LAYER] mixed mesh order difference %d pixels\n",changedInSwap);
                CHECK(submitted && !changedInSwap,"Shared mesh and image intersections preserve all FP16 pixels on swap");
                // A resize starts a camera run with no previously allocated
                // color/normal MRTs. A later mesh must keep the old plane
                // and all backdrop pixels outside its small saved region.
                {
                    pose.sx=pose.sy=.14f;
                    pose.x=24;
                    clear_scene();draw(0,0,.2);submitted=plane(green,0,31);
                    auto reference=capture();
                    auto mini=td;
                    mini.Width=mini.Height=64;
                    ComPtr<ID3D11Texture2D> scratch;
                    ComPtr<ID3D11RenderTargetView> view;
                    if (SUCCEEDED(raw_dev->CreateTexture2D(&mini,nullptr,&scratch)) &&
                        SUCCEEDED(raw_dev->CreateRenderTargetView(scratch.Get(),nullptr,&view))) {
                        clear_scene();
                        raw_ctx->ClearRenderTargetView(view.Get(),red);
                        g_scene_target=scratch.Get();
                        submitted=plane(green,0,31) && submitted;
                        g_scene_target=tex_256.Get();
                    } else submitted=false;
                    clear_scene();
                    submitted=plane(green,0,31) && submitted;
                    g_call=MockModCall{};
                    fn_caps(&mp);
                    const int planeKB=g_call.res_table_int["vram_used_kb"];
                    const int samples=g_call.res_table_int["msaa_samples"];
                    draw(0,0,.2);
                    g_call=MockModCall{};
                    fn_caps(&mp);
                    const int delta=g_call.res_table_int["vram_used_kb"]-planeKB;
                    const int expected=int(kSW*kSH)*samples*24/1024;
                    std::printf("  [LAYER] deferred MSAA allocation %d KB, expected >=%d KB\n",delta,expected);
                    CHECK(submitted && !diff(reference,capture()) && samples>0 && delta>=expected,
                          "Cold camera plane defers three MSAA surfaces, then matches mesh-first order on every FP16 pixel");
                    pose.sx=pose.sy=1;
                    pose.x=0;
                }
                camera_override=nullptr;camera_roll=0;
                fpv256.get_camera_mode=[] {return CAMERA_MODE::EDIT_VIEW;};
                fpv256.draw_poly=&project_editor;
                auto orbitMedia=[&](float x,float z) {
                    const auto v=XMMatrixLookAtRH(XMVectorSet(x,0,z,1),XMVectorZero(),XMVectorSet(0,1,0,0));
                    const auto proj=XMMatrixPerspectiveFovRH(2.f*atanf(.5f),1.f,250.f,.08f);
                    XMStoreFloat4x4(&orbit_clip,XMMatrixScaling(1.f/256,-1.f/256,-1.f/256)*v*proj);
                    clear_scene();
                    return plane(red,0,0.f);
                };
                submitted=orbitMedia(0,4);
                const auto headOn=capture();
                submitted=submitted && orbitMedia(3.5f,1.9375f);
                const auto angled=capture();
                CHECK(submitted && diff(headOn,empty)>3500 && diff(angled,empty)>700 &&
                      diff(angled,empty)<diff(headOn,empty)*.7,
                      "Editor orbit foreshortens a media plane without changing timeline tracks");
                CHECK(probes==2,"Media layer requests one projection per new editor frame");
                probes=0;
                if (api) {
                    GfxCoreRenderStatsV1 totals{};
                    totals.size=sizeof(totals);
                    // Seven previous group draws plus two camera pairs.
                    CHECK(api->read_stats(&totals) && totals.native_draws>=16 && totals.script_draws==4 &&
                          totals.standard_draws==11 && totals.fallbacks>=6 && totals.texture_draws==2,
                          "Render API counts native, script, standard, texture and fallback paths separately");
                    GfxCoreLayerV1 pass{};
                    pass.size=sizeof(pass);
                    pass.source=media.Get();
                    pass.destination=g_scene_target;
                    pass.pose={0,0,0,0,0,0,1,1,1,0,0,0,1};
                    // The last PS slot aliases the destination. It must survive
                    // a draw as must the original, non-default IA topology.
                    {
                        ComPtr<ID3D11ShaderResourceView> original,after;
                        raw_dev->CreateShaderResourceView(g_scene_target,nullptr,&original);
                        raw_ctx->PSSetShaderResources(127,1,original.GetAddressOf());
                        auto prior=D3D11_PRIMITIVE_TOPOLOGY_LINESTRIP;
                        raw_ctx->IASetPrimitiveTopology(prior);
                        auto ok=api->composite(&pass);
                        raw_ctx->PSGetShaderResources(127,1,&after);
                        D3D11_PRIMITIVE_TOPOLOGY topology{};
                        raw_ctx->IAGetPrimitiveTopology(&topology);
                        CHECK(ok && original && original==after && prior==topology,
                              "Layer composite restores high-slot alias and IA topology");
                        ID3D11ShaderResourceView* none=nullptr;
                        raw_ctx->PSSetShaderResources(127,1,&none);
                    }
                    if (layer_bench) {
                        LARGE_INTEGER hz{};
                        QueryPerformanceFrequency(&hz);
                        for (unsigned kind:{0u,3u}) {
                            pass.blend=kind;
                            constexpr int count=512;
                            double samples[9]{};
                            bool completed=true;
                            for (int k=-1;k<9;++k) {
                                clear_scene();
                                LARGE_INTEGER a{},b{};
                                QueryPerformanceCounter(&a);
                                for (int j=0;j<count;++j) {
                                    pass.pose.rz=float(j%180);
                                    if (!api->composite(&pass)) completed=false;
                                }
                                auto pixels=capture(); // blocking GPU readback once per batch
                                QueryPerformanceCounter(&b);
                                completed=completed && pixels.size()==kSW*kSH && diff(empty,pixels)>0;
                                if (k>=0) samples[k]=(b.QuadPart-a.QuadPart)*1e6/(hz.QuadPart*double(count));
                            }
                            std::sort(samples,samples+9);
                            std::printf("  [LAYER BENCH] 256x256 mode=%u us/draw median=%.3f min=%.3f max=%.3f\n",
                                kind,samples[4],samples[0],samples[8]);
                            CHECK(completed,"Benchmark completed with rendered pixels");
                        }
                    }
                    stopHub();
                }
                if (hub) FreeLibrary(hub);
                fpv256=saved; ob256=savedObj;
                g_active_tex=tex_rgba8.Get();
            }
            int max_diff=0, min_changed=65536;
            for (int v=0;v<12;++v) {
                double az=v*3.141592653589793/6;
                clear_scene(); draw(0,az,.24); draw(1,az,.43);
                if(!v) {
                    using AcquireCamera=ID3D11ShaderResourceView* (*)(ID3D11Device*,const Aul2RenderStamp*,Aul2DepthInfo*,uintptr_t);
                    auto acquire=reinterpret_cast<AcquireCamera>(GetProcAddress(hmod,"Mesh3D_AcquireCameraDepthV1"));
                    aul2box_bus::RenderScope scope(&fpv256,2012300);
                    auto stamp=aul2box_bus::current_render;
                    stamp.effect_id=stamp.object_id=0;
                    auto read=[&](uintptr_t camera) {
                        Aul2DepthInfo meta{};
                        meta.struct_size=sizeof(meta);
                        ComPtr<ID3D11ShaderResourceView> srv;
                        if(acquire) srv.Attach(acquire(raw_dev,&stamp,&meta,camera));
                        return srv && meta.encoding==1;
                    };
                    CHECK(read(0x1234) && !read(0x1235) && !read(0),"Flare depth requires the same camera");
                    ++stamp.rendering_id;
                    CHECK(!read(0x1234),"Flare rejects previous render depth");
                    stamp.valid=0;
                    CHECK(!read(0x1234),"Flare rejects an unstamped render");
                }
                auto ab=capture();
                clear_scene(); draw(1,az,.43); draw(0,az,.24);
                auto ba=capture();
                max_diff=(std::max)(max_diff,diff(ab,ba));
                clear_scene(); draw(0,az,.24);
                const int changed=diff(ab,capture());
                std::printf("  [ANGLE] %d order=%d changed=%d\n",v,diff(ab,ba),changed);
                min_changed=(std::min)(min_changed,changed);
            }
            std::printf("  [SCENE] 12 angles, max order difference %d, minimum second-model area %d\n",max_diff,min_changed);
            CHECK(dispatched && min_changed>32, "PBR framebuffer contains both objects without a second draw");
            CHECK(max_diff==0,"Shared 4x MSAA scene depth gives identical FP16 pixels in both layer orders");
            clear_scene(); draw(0,0,.14);
            auto smooth=capture();
            auto* light=find_filter(L"Mesh3D Scene Light");
            auto* composition=find_filter(L"Mesh3D Scene");
            auto submit=[&](FILTER_PLUGIN_TABLE* f) {
                ++ob256.layer;
                ob256.id=100+ob256.layer;
                if (!f || f->func_proc_video(&fpv256)) dispatched=false;
            };
            auto lit_scene=[&](int type,float intensity) {
                clear_scene(); draw(0,0,.14); draw(1,0,.45);
                find_select_item(light,L"Light Type")->value=type;
                find_track_item(light,L"Light Power")->value=intensity;
                submit(light); submit(composition);
                return capture();
            };
            auto* surface=find_filter(L"Mesh3D Scene Material");
            auto material_scene=[&](int layer) {
                clear_scene(); draw(0,0,.14); draw(1,0,.45);
                find_track_item(surface,L"Target Layer")->value=layer;
                find_track_item(surface,L"Emission Power")->value=2;
                submit(surface); submit(composition);
                return capture();
            };
            auto transport=[&](bool swap,float spec,float gi,float glass,bool shadows) {
                clear_scene(); draw(swap?1:0,0,.18); draw(swap?0:1,0,.18);
                find_track_item(surface,L"Target Layer")->value=swap?2:3;
                find_track_item(surface,L"Emission Power")->value=2;
                find_track_item(surface,L"Transmission")->value=glass;
                find_track_item(composition,L"Dynamic Reflections")->value=spec;
                find_track_item(composition,L"Diffuse GI")->value=gi;
                static_cast<FILTER_ITEM_CHECK*>(composition->items[1])->value=shadows;
                submit(surface); submit(light); submit(composition);
                return capture();
            };
            separation=1.02;
            auto plain=transport(false,0,0,0,false);
            auto shaded=transport(false,0,0,0,true);
            auto specular=transport(false,1,0,0,true);
            auto bounce=transport(false,0,1,0,true);
            auto glass=transport(false,0,0,.9f,true);
            auto all=transport(false,1,1,0,true);
            auto reversed=transport(true,1,1,0,true);
            std::printf("  [TRANSPORT] shadow %d spec %d gi %d glass %d swap %d\n",
                        diff(plain,shaded),diff(shaded,specular),diff(shaded,bounce),diff(shaded,glass),diff(all,reversed));
            CHECK(diff(plain,shaded)>20 && diff(shaded,specular)>20 && diff(shaded,bounce)>20 &&
                  diff(shaded,glass)>20 && diff(all,reversed)==0,"Scene transport components respond independently and preserve model order");
            separation=.36;
            auto first_mat=material_scene(2),second_mat=material_scene(3),both_mat=material_scene(0);
            CHECK(diff(first_mat,second_mat)>1000 && diff(first_mat,both_mat)>100 &&
                  diff(second_mat,both_mat)>100,"Material targeting isolates each model layer");
            auto off=lit_scene(1,0);
            auto sun=lit_scene(1,4);
            auto point=lit_scene(2,16);
            find_track_item(light,L"Half Cone")->value=12;
            auto spot=lit_scene(3,16);
            auto area=lit_scene(4,16);
            std::printf("  [LIGHTS] sun %d point %d spot %d area %d backdrop %g\n",diff(sun,off),diff(point,sun),diff(spot,point),diff(area,point),sun[0].a);
            CHECK(dispatched && diff(sun,off)>1000 && diff(point,sun)>1000 && diff(spot,point)>100 &&
                diff(area,point)>100 && sun[0].a==.5f,"Scene lights drive the PBR batch without touching its background");
            // Unified Mesh3D Scene coupling: legacy nodes hidden from menu, single Mesh3D Scene couples light+material+resolve,
            // and stacked Mesh3D Scene nodes combine multiple lights cleanly before the final resolve pass.
            CHECK((light->flag & FILTER_PLUGIN_TABLE::FLAG_HIDEMENU)!=0 &&
                  (surface->flag & FILTER_PLUGIN_TABLE::FLAG_HIDEMENU)!=0 &&
                  (composition->flag & FILTER_PLUGIN_TABLE::FLAG_HIDEMENU)==0,
                  "Legacy scene light/material nodes are hidden while unified Mesh3D Scene stays visible");
            auto find_check_item=[](FILTER_PLUGIN_TABLE* f, LPCWSTR name) -> FILTER_ITEM_CHECK* {
                if (!f || !f->items) return nullptr;
                for (void** p=f->items; *p; ++p) {
                    auto* b=static_cast<FILTER_ITEM_CHECK*>(*p);
                    if (b->type && std::wcscmp(b->type,L"check")==0 && b->name && std::wcscmp(b->name,name)==0) return b;
                }
                return nullptr;
            };
            auto* sc_res=find_check_item(composition,L"Resolve Scene Pass");
            auto* sc_lgt=find_check_item(composition,L"Enable Scene Light");
            auto* sc_mat=find_check_item(composition,L"Enable Material Override");
            CHECK(sc_res && sc_lgt && sc_mat, "Unified Mesh3D Scene exposes resolve, light, and material toggles");
            if (sc_res && sc_lgt && sc_mat) {
                clear_scene(); draw(0,0,.14); draw(1,0,.45);
                sc_res->value=true; sc_lgt->value=true; sc_mat->value=true;
                find_select_item(composition,L"Light Type")->value=2;
                find_track_item(composition,L"Light Power")->value=16;
                find_track_item(composition,L"Target Layer")->value=2;
                find_track_item(composition,L"Emission Power")->value=2;
                submit(composition);
                auto coupled=capture();
                // Stacked multi-light Mesh3D Scene: layer A adds light only (resolve=false), layer B adds 2nd light + resolve
                clear_scene(); draw(0,0,.14); draw(1,0,.45);
                sc_res->value=false; sc_lgt->value=true; sc_mat->value=false;
                find_select_item(composition,L"Light Type")->value=1;
                find_track_item(composition,L"Light Power")->value=4;
                submit(composition);
                sc_res->value=true; sc_lgt->value=true; sc_mat->value=true;
                find_select_item(composition,L"Light Type")->value=2;
                find_track_item(composition,L"Light Power")->value=16;
                submit(composition);
                auto stacked=capture();
                sc_res->value=true; sc_lgt->value=false; sc_mat->value=false;
                CHECK(diff(coupled,off)>1000 && diff(stacked,coupled)>100,
                      "Unified Mesh3D Scene couples light+material+resolve in one layer and supports stacked multi-light nodes");
            }
            clear_scene(); draw(0,0,.14);
            CHECK(diff(smooth,capture())==0,"Scene settings never leak into a later legacy render");
            clear_scene(); draw(0,0,.95);
            CHECK(diff(smooth,capture())>1000,"Framebuffer PBR responds to roughness");
            CHECK(smooth[0].a==0.5f && smooth[0].b==0.25f,"Uncovered scene retains original premultiplied background");
            clear_scene(); draw(0,0,.14,.5);
            CHECK(diff(smooth,capture())>1000,"Semitransparent material is composited over the scene");
            for (double alpha:{1.,.6}) {
                int worst=0;
                for (int v=0;v<12;++v) {
                    const double az=v*3.141592653589793/6;
                    clear_scene(); draw(0,az,.2,.4); draw(1,az,.48,alpha);
                    const auto ab=capture();
                    clear_scene(); draw(1,az,.48,alpha); draw(0,az,.2,.4);
                    worst=(std::max)(worst,diff(ab,capture()));
                }
                std::printf("  [SCENE] mixed alpha %g, max order difference %d\n",alpha,worst);
                CHECK(dispatched && worst==0,"Transparent layers are resolved per sample across objects in either order");
            }
            auto original_draw=fpv256.draw_poly;
            int max_order=0, min_motion=65536, max_disagreements=0;
            int expected_probes=0, replay_frames=0;
            auto last_view=smooth;
            std::vector<XMFLOAT4> poses;
            for (int v=0;v<12;++v) {
                const double az=v*3.141592653589793/6;
                poses.emplace_back(float(4*sin(az)),.3f,float(4*cos(az)),256.f);
            }
            if (argc>=4 && std::wcscmp(argv[2],L"--orbit")==0) {
                FILE* input=nullptr;
                if (!_wfopen_s(&input,argv[3],L"rt")) {
                    char header[128]{};
                    if (std::fgets(header,sizeof(header),input) &&
                        !std::strcmp(header,"eye_x,eye_y,eye_z,focal_px\n")) {
                        XMFLOAT4 p{};
                        while (replay_frames<10000 &&
                               fscanf_s(input,"%f,%f,%f,%f",&p.x,&p.y,&p.z,&p.w)==4) {
                            if (!std::isfinite(p.x+p.y+p.z+p.w) || p.w<=0) break;
                            // Reference recording is 360 px high, the FP16 fixture is 256.
                            p.w*=float(kSH)/360;
                            poses.push_back(p);
                            ++replay_frames;
                        }
                    }
                    CHECK(replay_frames>0 && std::feof(input),"Loaded complete right-drag recording");
                    std::fclose(input);
                } else CHECK(false,"Open camera recording");
            }
            int64_t total_order_differences=0,total_disagreements=0;
            for (size_t v=0;v<poses.size();++v) {
                // Use the same camera track precision as the generated .aup2.
                auto p=poses[v];
                const auto track=[](float a){ return float(std::round(double(a)*25600.)/25600.); };
                p.x=track(p.x); p.y=track(p.y); p.z=track(p.z);
                p.w=std::round(p.w*256.f)/256.f;
                const auto eye=XMVectorSet(p.x,p.y,p.z,1);
                XMMATRIX group;
                mock_get_group_matrix(&group);
                const auto view=XMMatrixLookAtRH(eye,XMVectorZero(),XMVectorSet(0,1,0,0));
                const auto projection=XMMatrixPerspectiveFovRH(2*atanf(kSH*.5f/p.w),1,250,.08f);
                XMStoreFloat4x4(&orbit_clip,group*XMMatrixScaling(1.f/256,-1.f/256,-1.f/256)*view*projection);
                for (double alpha:{1.,.6,.0}) {
                    const double a=alpha==1. ? 1. : .4, b=alpha==0. ? 1. : alpha;
                    fpv256.get_camera_mode=&mock_get_camera_mode;
                    fpv256.draw_poly=original_draw;
                    camera_override=&p;
                    clear_scene(); draw(0,0,.24,a); draw(1,0,.43,b);
                    const auto timeline=capture();

                    // Keep the timeline frozen while the editor orbits.
                    camera_override=nullptr;
                    fpv256.get_camera_mode=[] { return CAMERA_MODE::EDIT_VIEW; };
                    fpv256.draw_poly=&project_editor;
                    clear_scene(); draw(0,0,.24,a); draw(1,0,.43,b);
                    const auto ab=capture();
                    clear_scene(); draw(1,0,.43,b); draw(0,0,.24,a);
                    const auto ba=capture();
                    const int order_diff=diff(ab,ba);
                    if(order_diff) for(size_t pixel=0;pixel<ab.size();++pixel) {
                        if (std::memcmp(&ab[pixel],&ba[pixel],sizeof(Pixel4f))) {
                            const auto& u=ab[pixel];const auto& w=ba[pixel];
                            std::printf("  Pixel differ at %zu,%zu: %.7g %.7g %.7g %.7g vs %.7g %.7g %.7g %.7g\n",
                            pixel%kSW,pixel/kSW,u.r,u.g,u.b,u.a,w.r,w.g,w.b,w.a);
                            break;
                        }
                    }
                    max_order=(std::max)(max_order,order_diff);
                    if (order_diff) std::printf("  Layers differ at pose %zu, alpha %g/%g: %d\n",v,a,b,order_diff);
                    total_order_differences+=order_diff;
                    expected_probes+=2;
                    const int disagreements=diff(timeline,ab);
                    max_disagreements=(std::max)(max_disagreements,disagreements);
                    if (disagreements)
                        std::printf("  Cameras differ at pose %zu, alpha %g/%g: %d\n",v,a,b,disagreements);
                    total_disagreements+=disagreements;
                    if (alpha==1. && v<12) {
                        min_motion=(std::min)(min_motion,diff(ab,last_view));
                        last_view=ab;
                    }
                }
            }
            std::printf("  [ORBIT] %d/%d captures, order %d, min motion %d, max timeline disagreements %d\n",
                         probes,expected_probes,max_order,min_motion,max_disagreements);
            CHECK(dispatched && probes==expected_probes && min_motion>1000,
                  "Free orbit acquires one new projection per render, independent of timeline tracks");
            std::printf("  [ORBIT] replay %d, order pixels %lld, exact FP16 camera pixel differences %lld\n",
                        replay_frames,(long long)total_order_differences,(long long)total_disagreements);
            CHECK(max_order==0,"Editor angles and opacity combinations are invariant under layer swaps");
            CHECK(total_disagreements==0,"Equivalent orbit and timeline tracks match bit-for-bit in FP16");

            const XMFLOAT3 offsets[]={{0,0,4},{2,-1,3},{.2828125f,3.98046875f,.2828125f},
                {.281640625f,3.98046875f,.281640625f},{1.f/25600,4,0},{0,-4,1.f/25600},
                {-.03f/256,-4,-.04f/256},{0,4,0},{0,-4,0}};
            int extreme_diff=0, extreme_orders=0, extreme_cases=0;
            bool varied=true;
            for (const auto& ray:offsets) {
                aim={.125f,-.0625f,0};
                const bool vertical=ray.x==0 && ray.z==0;
                XMFLOAT4 pos={aim.x+ray.x,aim.y+ray.y,aim.z+ray.z,vertical ? 1024.f : 256.f};
                const auto eye=XMVectorSet(pos.x,pos.y,pos.z,1);
                const auto at=XMVectorSet(aim.x,aim.y,aim.z,1);
                XMMATRIX group;
                mock_get_group_matrix(&group);
                const auto world=group*XMMatrixScaling(1.f/256,-1.f/256,-1.f/256);
                const auto view=XMMatrixLookAtRH(eye,at,vertical ? XMVectorSet(0,0,ray.y>0 ? -1.f : 1.f,0)
                                                               : XMVectorSet(0,1,0,0));
                auto proj=XMMatrixPerspectiveFovRH(2*atanf(kSH*.5f/pos.w),1,250,.08f);
                if (vertical) proj.r[0]=proj.r[1]=XMVectorZero(); // collapsed host screen axes
                XMStoreFloat4x4(&orbit_clip,world*view*proj);
                camera_override=&pos;
                std::vector<Pixel4f> base;
                for (const float roll:{0.f,37.25f,180.f,-90.f}) {
                    camera_roll=roll;
                    free_roll=0;
                    fpv256.draw_poly=original_draw;
                    fpv256.get_camera_mode=&mock_get_camera_mode;
                    clear_scene(); draw(0,0,.24); draw(1,0,.43);
                    const auto reference=capture();
                    if (roll==0) base=reference;
                    else varied=varied && diff(base,reference)>100;
                    fpv256.draw_poly=&project_editor;
                    fpv256.get_camera_mode=[] { return CAMERA_MODE::EDIT_VIEW; };
                    camera_roll=-123.f; // the editor must ignore the timeline roll
                    free_roll=roll;
                    clear_scene(); draw(0,0,.24); draw(1,0,.43);
                    const auto edited=capture();
                    clear_scene(); draw(1,0,.43); draw(0,0,.24);
                    extreme_diff+=diff(edited,reference);
                    extreme_orders+=diff(edited,capture());
                    ++extreme_cases;
                }
            }
            std::printf("  [EXTREME] cases %d, FP16 differences %d, swapped %d\n",extreme_cases,extreme_diff,extreme_orders);
            CHECK(dispatched && varied && extreme_diff==0 && extreme_orders==0,
                  "Pans, tilt, inversion, near-pole and vertical cameras match in FP16 in either layer order");
            // The camera control and free view have identical height and
            // direction here but unrelated X/Z. A timeline fallback is wrong.
            scene_file=test_dir+L"\\free_view.aup2";
            PROJECT_FILE project{};
            project.get_project_file_path=[]() -> LPCWSTR { return scene_file.c_str(); };
            const std::string ini="[scene.0]\r\nscene=41\r\ndisplay.camera=40,-1024,-22,40,0,-22\r\n"
                "[0.1]\r\ndisplay.camera=90,-1024,92,90,0,92\r\ntext="+std::string(4096,'x')+
                "\r\n[scene.1]\nscene=42\ndisplay.camera=-31.25,1024,17.5,-31.25,0,17.5\n";
            CHECK(project_loaded && write_binary_w(scene_file,ini.data(),ini.size()),
                  "Project load callback and independent scene cameras");
            if (project_loaded) project_loaded(&project);
            const auto scene_id=sc256.id;
            auto detached=[&](int id,XMFLOAT3 centre,XMFLOAT3 ray) {
                sc256.id=id;
                aim=centre;
                const XMFLOAT4 pos{aim.x+ray.x,aim.y+ray.y,aim.z+ray.z,1024};
                camera_override=&pos;
                camera_roll=free_roll=37.25f;
                fpv256.draw_poly=original_draw;
                fpv256.get_camera_mode=&mock_get_camera_mode;
                clear_scene(); draw(0,0,.24); draw(1,0,.43);
                const auto reference=capture();
                const auto up=ray.x!=0 || ray.z!=0 ? XMVectorSet(0,1,0,0) :
                    XMVectorSet(0,0,ray.y>0 ? -1.f : 1.f,0);
                const auto view=XMMatrixLookAtRH(XMVectorSet(pos.x,pos.y,pos.z,1),
                    XMVectorSet(aim.x,aim.y,aim.z,1),up);
                XMMATRIX group;
                mock_get_group_matrix(&group);
                auto proj=XMMatrixPerspectiveFovRH(2*atanf(kSH*.5f/pos.w),1,250,.08f);
                if (ray.x==0 && ray.z==0) proj.r[0]=proj.r[1]=XMVectorZero();
                XMStoreFloat4x4(&orbit_clip,group*XMMatrixScaling(1.f/256,-1.f/256,-1.f/256)*view*proj);
                const XMFLOAT4 other{-.5f,pos.y,.75f,1024};
                camera_override=&other;
                aim={other.x,0,other.z};
                fpv256.get_camera_mode=[] {return CAMERA_MODE::EDIT_VIEW;};
                fpv256.draw_poly=&project_editor;
                clear_scene(); draw(0,0,.24); draw(1,0,.43);
                const auto edited=capture();
                clear_scene(); draw(1,0,.43); draw(0,0,.24);
                camera_override=nullptr;
                return diff(edited,reference)+diff(edited,capture());
            };
            const XMFLOAT3 north{40.f/256,0,22.f/256}, south{-31.25f/256,0,-17.5f/256};
            CHECK(detached(41,north,{0,4,0})==0 && detached(42,south,{0,-4,0})==0,
                  "Cold vertical free views ignore a same-height camera at different horizontal coordinates");
            const XMFLOAT3 pan{-.1875f,0,.09375f};
            detached(41,pan,{0,0,4});
            CHECK(detached(41,pan,{0,4,0})==0 && detached(42,south,{0,-4,0})==0,
                  "A pan followed by a pole crossing retains its centre without affecting another scene");
            // Same scene and camera throughout. Pan, orbit through both
            // singularities, then change the orbit radius and pass again.
            int crossing_diff=0;
            for (const float sign:{1.f,-1.f}) {
                for (const float r:{4.f,3.f}) {
                    const XMFLOAT3 target{.125f*sign,.03125f,-.0625f*sign};
                    detached(41,target,{0,0,4});
                    detached(41,target,{0,0,r});
                    for (float angle:{.8f,.4f,.1f,.01f,.00001f,0.f,-.00001f,-.01f,-.1f}) {
                        const int delta=detached(41,target,{r*std::sin(angle),sign*r*std::cos(angle),0});
                        if (angle==0) crossing_diff+=delta;
                    }
                }
            }
            std::printf("  [POLES] panned vertical crossings, FP16 differences %d\n",crossing_diff);
            CHECK(crossing_diff==0 && dispatched,"Free orbit follows a pan and dolly through both poles");
            if (project_loaded) project_loaded(&project);
            CHECK(detached(41,north,{0,4,0})==0 && dispatched,
                  "Reloading the same scene ID restores its saved horizontal position");
            DeleteFileW(scene_file.c_str());
            sc256.id=scene_id;
            camera_override=nullptr;
            camera_roll=free_roll=0.f;
            aim={};
            fpv256.draw_poly=original_draw;
            fpv256.get_camera_mode=&mock_get_camera_mode;
            clear_scene(); draw(0,0,.14);
            CHECK(diff(smooth,capture())==0,"A new render clears all prior scene coverage");
            auto geometry=find_mod_fn(L"prepare_geometry");
            auto arrays=mp;
            arrays.get_param_num=[](){return 3;};
            arrays.get_param_array_num=[](int i){return i==1?9:3;};
            arrays.get_param_array_int=[](int,int j){return j;};
            arrays.get_param_array_double=[](int,int j){
                const double triangle[]={-1,-1,0,1,-1,0,0,1,0};
                return triangle[j];
            };
            clear_scene();
            auto empty=capture();
            if (geometry) geometry(&arrays);
            disp_tok_track->value=double(g_call.res_int);
            CHECK(geometry && !f_disp->func_proc_video(&fpv256) && diff(empty,capture())>100,
                  "Indexed Lua geometry is shaded in the shared scene");
            const auto original_mesh=capture();
            auto geometry_pass=[&] {
                clear_scene();
                ++ob256.layer;
                geometry(&arrays);
                disp_tok_track->value=double(g_call.res_int);
                CHECK(g_call.res_int>0 && !f_disp->func_proc_video(&fpv256),"Mesh3D geometry pass submitted");
                return capture();
            };
            g_call.tbl_num["pose"]=1;
            g_call.tbl_num["qw"]=1;
            g_call.tbl_num["sx"]=g_call.tbl_num["sy"]=g_call.tbl_num["sz"]=1;
            CHECK(diff(original_mesh,geometry_pass())==0,"Identity pose preserves every pixel");
            g_call.tbl_num["bump"]=.8;
            CHECK(diff(original_mesh,geometry_pass())>100,"Procedural bumps alter the shader on indexed geometry");
            g_call.tbl_num["bump"]=0;
            g_call.tbl_num["sheen"]=1;
            CHECK(diff(original_mesh,geometry_pass())>0,"Cloth sheen changes GPU lighting");
            g_call.tbl_num["sheen"]=0;
            g_call.tbl_num["qw"]=std::cos(.37);
            g_call.tbl_num["qz"]=std::sin(.37);
            g_call.tbl_num["sx"]=.8;
            CHECK(diff(original_mesh,geometry_pass())>100,"Vertex shader applies quaternion and axis scale");
            g_call.tbl_num["qw"]=0;
            geometry(&arrays);
            CHECK(g_call.res_int==0,"Non-unit pose rejected");
            g_call.tbl_num["pose"]=0;
            arrays.get_param_array_int=[](int,int){return 3;};
            if (geometry) geometry(&arrays);
            CHECK(g_call.res_int==0,"Out-of-range script indices rejected before GPU upload");
            fpv256.exec_effect=[](LPCWSTR name,EFFECT_ITEM_PARAM*,int,LPCWSTR) {
                auto capture_view=find_mod_fn(L"capture_view");
                if (!capture_view || !name || std::wcscmp(name,L"Mesh3DView@Aul2Box_Shader")!=0) return false;
                auto parameters=make_mock_mod_param();
                g_call=MockModCall{};
                g_call.arg0_is_table=true;
                g_call.tbl_num={{"x",1024},{"y",100},{"d",256}};
                capture_view(&parameters);
                return true;
            };
            clear_scene();
            submitted_vertices=0;
            CHECK(!f_pbr->func_proc_video(&fpv256) && !submitted_vertices && diff(empty,capture())>100,
                  "Native timeline camera uses the SDK effect view and PBR framebuffer");
            fpv256.get_camera_mode=[] { return CAMERA_MODE::EDIT_VIEW; };
            clear_scene();
            submitted_vertices=0;
            CHECK(!f_pbr->func_proc_video(&fpv256) && submitted_vertices>=12 && diff(empty,capture())==0,
                  "Free orbit projects native XYZ through the host even with a camera effect and framebuffer");
            g_call=MockModCall{};
            g_call.arg0_is_table=true;
            g_call.tbl_bool={{"host_mesh",true},{"sync_camera",true},{"script_camera",true},
                             {"use_explicit_cam",true},{"camera_in_pixels",true},{"ground_plane",false}};
            g_call.tbl_num={{"cam_x",128},{"cam_y",-180},{"cam_z",-1024},{"focal_px",256},{"model_type",1}};
            fn_prep(&mp);
            disp_tok_track->value=double(g_call.res_int);
            submitted_vertices=0;
            CHECK(!f_disp->func_proc_video(&fpv256) && submitted_vertices>=12 && diff(empty,capture())==0,
                  "Script camera parameters cannot override the free orbit transform");
            // Emulate unfiltered draw_poly coverage on a non-black, translucent
            // framebuffer. The shader must preserve the isolated stripe as well
            // as fully covered interiors, including premultiplied alpha.
            static std::vector<uint16_t> raster;
            auto saved_draw=fpv256.draw_poly;
            fpv256.draw_poly=[](VERTEX_TYPE,const void* data,int count,LPCWSTR) {
                // This fallback fixture has no view transform. Invisible geometry
                // cannot change the backdrop on a real host either.
                if (count==6 && static_cast<const VERTEX_COLOR_NORM*>(data)[0].a==0) return false;
                ComPtr<ID3D11Device> device;
                ComPtr<ID3D11DeviceContext> context;
                g_scene_target->GetDevice(&device);
                device->GetImmediateContext(&context);
                context->UpdateSubresource(g_scene_target,0,nullptr,raster.data(),256*8,0);
                return true;
            };
            auto saved_output=fpv256.get_output_image_param;
            for (int pattern=0;pattern<5;++pattern) {
                const bool opaque_backdrop=pattern==4;
                if (opaque_backdrop) fpv256.get_output_image_param=[](OBJECT_HANDLE,double,OBJECT_IMAGE_PARAM* p,int) {
                    p->alpha=.5f;
                    return true;
                };
                auto inside=[&](float x,float y){
                    const float dx=x-127.7f,dy=y-128.2f;
                    if (pattern==0 || opaque_backdrop) return dx*dx+dy*dy<80.25f*80.25f;
                    if (pattern==1) return y<81.35f+.357f*x;
                    if (pattern==2) return x>150.25f-.13f*y;
                    return y<128;
                };
                clear_scene();
                raster.resize(kSW*kSH*4);
                auto base=[&](uint32_t x,uint32_t y) {
                    const uint16_t rgba[]={0x2c00,0x3000,0x3400,0x3800};
                    auto* pixel=raster.data()+4*(y*kSW+x);
                    std::copy_n(rgba,4,pixel);
                    if (x==9) pixel[0]=0x3800;
                    if ((x+y)%2) pixel[2]=0x3800;
                    if (opaque_backdrop) pixel[3]=0x3c00;
                };
                for (uint32_t y=0;y<kSH;++y) for (uint32_t x=0;x<kSW;++x) base(x,y);
                raw_ctx->UpdateSubresource(g_scene_target,0,nullptr,raster.data(),kSW*8,0);
                const auto background=capture();
                for (uint32_t y=0;y<kSH;++y) for (uint32_t x=0;x<kSW;++x) {
                    if (!inside(x+.5f,y+.5f)) continue;
                    auto* pixel=raster.data()+4*(y*kSW+x);
                    pixel[0]=0x3800;
                    pixel[2]-=0x0400; // halve the original blue checkerboard
                    pixel[1]=0x3800;
                    if (!opaque_backdrop) pixel[3]=0x3a00;
                }
                const bool submitted=!f_pbr->func_proc_video(&fpv256);
                const auto result=capture();
                double raw_error=0,filtered_error=0;
                int changed_flat=0, shifted_background=0;
                for (uint32_t y=1;y+1<kSH;++y) for (uint32_t x=1;x+1<kSW;++x) {
                    const size_t i=x+kSW*y;
                    const auto& pixel=result[i];
                    const bool hit=inside(x+.5f,y+.5f);
                    const bool flat=hit==inside(x-.5f,y+.5f) && hit==inside(x+1.5f,y+.5f)
                        && hit==inside(x+.5f,y-.5f) && hit==inside(x+.5f,y+1.5f);
                    if (flat) {
                        const Pixel4f expected=hit ? Pixel4f{.5f,.5f,.5f*background[i].b,opaque_backdrop ? 1.f : .75f} : background[i];
                        if (std::memcmp(&pixel,&expected,sizeof(pixel))) ++changed_flat;
                        continue;
                    }
                    int samples=0;
                    for (int j=0;j<32;++j) for (int k=0;k<32;++k)
                        samples+=inside(x+(j+.5f)/32,y+(k+.5f)/32);
                    const double observed=(pixel.g-.125)/.375;
                    const double expected_alpha=opaque_backdrop ? 1. : .5+observed*.25;
                    if (std::abs(pixel.b-background[i].b*(1-.5*observed))>.001 ||
                        std::abs(pixel.a-expected_alpha)>.001) ++shifted_background;
                    const double coverage=samples/1024.;
                    raw_error+=std::abs(double(hit)-coverage);
                    filtered_error+=std::abs(observed-coverage);
                }
                std::printf("  [EDITOR] pattern %d coverage error %.3f -> %.3f, flat changes %d\n",
                            pattern,raw_error,filtered_error,changed_flat);
                CHECK(submitted && !changed_flat && !shifted_background && (pattern==3 ? filtered_error==0 : filtered_error<raw_error*.75),
                      "Editor AA reduces coverage error without blurring background or interior");
            }
            raster.clear();
            fpv256.draw_poly=saved_draw;
            fpv256.get_output_image_param=saved_output;
            fpv256.exec_effect=nullptr;
            g_active_tex=tex_256.Get();
            g_scene_target=nullptr;
            fpv256.get_framebuffer_texture2d=nullptr;
            ob256.layer=0;
        }
        fpv256.get_camera_mode = [] { return CAMERA_MODE::EDIT_VIEW; };
        CHECK(!f_pbr->func_proc_video(&fpv256), "Editor camera uses native triangles");
        accept_geometry = false;
        CHECK(f_pbr->func_proc_video(&fpv256), "Declined draw_poly preserves PBR image output");
        accept_geometry = true;
        fpv256.get_camera_mode = &mock_get_camera_mode;
        g_mock_camera_on = false;
        submitted_vertices = 0;
        CHECK(f_pbr->func_proc_video(&fpv256) && submitted_vertices==0, "Camera off keeps PBR image output");
        fpv256.draw_poly = nullptr;
        fpv256.edit = nullptr; fpv256.anchor = nullptr; fpv256.userdata = nullptr;
        f_pbr->func_destroy(777, ud);
    }

    DeleteFileW(glb_path.c_str());
    DeleteFileW(obj_path.c_str());
    DeleteFileW((test_dir + L"\\测试材质.mtl").c_str());
    DeleteFileW((test_dir + L"\\贴图_材质.png").c_str());
    DeleteFileW(pmx_path.c_str());
    DeleteFileW(vmd_path.c_str());
    RemoveDirectoryW(test_dir.c_str());

    // 9. Canonical PublicSDK D3D11StateGuard Sentinel Restoration Proof
    {
        ComPtr<ID3D11InputLayout>       s_il;
        ComPtr<ID3D11VertexShader>      s_vs;
        ComPtr<ID3D11PixelShader>       s_ps;
        ComPtr<ID3D11Buffer>            s_vb, s_ib, s_cb;
        ComPtr<ID3D11SamplerState>      s_smp;
        ComPtr<ID3D11DepthStencilState> s_dss;
        ComPtr<ID3D11BlendState>        s_bs;
        ComPtr<ID3D11RasterizerState>   s_rs;
        ComPtr<ID3D11Texture2D>         s_rt_tex, s_ds_tex;
        ComPtr<ID3D11RenderTargetView>  s_rtv;
        ComPtr<ID3D11DepthStencilView>  s_dsv;

        const D3D11_INPUT_ELEMENT_DESC desc_il[] = {
            { "POSITION",     0, DXGI_FORMAT_R32G32B32_FLOAT,    0,  0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "NORMAL",       0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "TANGENT",      0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "TEXCOORD",     0, DXGI_FORMAT_R32G32_FLOAT,       0, 40, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "COLOR",        0, DXGI_FORMAT_R8G8B8A8_UNORM,     0, 48, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "BLENDINDICES", 0, DXGI_FORMAT_R16G16B16A16_UINT,  0, 52, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "BLENDWEIGHT",  0, DXGI_FORMAT_R8G8B8A8_UNORM,     0, 60, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        };
        raw_dev->CreateInputLayout(desc_il, 7, g_pbr_main_vs_dxbc, sizeof(g_pbr_main_vs_dxbc), s_il.GetAddressOf());
        raw_dev->CreateVertexShader(g_pbr_main_vs_dxbc, sizeof(g_pbr_main_vs_dxbc), nullptr, s_vs.GetAddressOf());
        raw_dev->CreatePixelShader(g_pbr_main_ps_dxbc, sizeof(g_pbr_main_ps_dxbc), nullptr, s_ps.GetAddressOf());

        D3D11_BUFFER_DESC bd{ 64, D3D11_USAGE_DEFAULT, D3D11_BIND_VERTEX_BUFFER, 0, 0, 0 };
        raw_dev->CreateBuffer(&bd, nullptr, s_vb.GetAddressOf());
        bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
        raw_dev->CreateBuffer(&bd, nullptr, s_ib.GetAddressOf());
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        raw_dev->CreateBuffer(&bd, nullptr, s_cb.GetAddressOf());

        D3D11_SAMPLER_DESC sd{};
        sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.MaxLOD = D3D11_FLOAT32_MAX;
        raw_dev->CreateSamplerState(&sd, s_smp.GetAddressOf());

        D3D11_DEPTH_STENCIL_DESC dsd{}; dsd.DepthEnable = TRUE; dsd.DepthFunc = D3D11_COMPARISON_GREATER;
        raw_dev->CreateDepthStencilState(&dsd, s_dss.GetAddressOf());
        D3D11_BLEND_DESC bsd{}; bsd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        raw_dev->CreateBlendState(&bsd, s_bs.GetAddressOf());
        D3D11_RASTERIZER_DESC rsd{}; rsd.FillMode = D3D11_FILL_SOLID; rsd.CullMode = D3D11_CULL_FRONT;
        raw_dev->CreateRasterizerState(&rsd, s_rs.GetAddressOf());

        D3D11_TEXTURE2D_DESC td{ 64, 64, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1,0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0 };
        raw_dev->CreateTexture2D(&td, nullptr, s_rt_tex.GetAddressOf());
        raw_dev->CreateRenderTargetView(s_rt_tex.Get(), nullptr, s_rtv.GetAddressOf());
        td.Format = DXGI_FORMAT_D32_FLOAT; td.BindFlags = D3D11_BIND_DEPTH_STENCIL;
        raw_dev->CreateTexture2D(&td, nullptr, s_ds_tex.GetAddressOf());
        raw_dev->CreateDepthStencilView(s_ds_tex.Get(), nullptr, s_dsv.GetAddressOf());

        UINT s_stride = 12, s_off = 4;
        ID3D11Buffer* vb_p = s_vb.Get();
        ID3D11Buffer* cb_p = s_cb.Get();
        ID3D11SamplerState* smp_p = s_smp.Get();
        ID3D11RenderTargetView* rtv_p = s_rtv.Get();
        const float s_bf[4] = { 0.1f, 0.2f, 0.3f, 0.4f };
        const D3D11_VIEWPORT s_vp{ 3.0f, 5.0f, 123.0f, 77.0f, 0.1f, 0.9f };

        raw_ctx->IASetInputLayout(s_il.Get());
        raw_ctx->IASetVertexBuffers(0, 1, &vb_p, &s_stride, &s_off);
        raw_ctx->IASetIndexBuffer(s_ib.Get(), DXGI_FORMAT_R16_UINT, 8);
        raw_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINELIST);
        raw_ctx->VSSetShader(s_vs.Get(), nullptr, 0);
        raw_ctx->VSSetConstantBuffers(0, 1, &cb_p);
        raw_ctx->PSSetShader(s_ps.Get(), nullptr, 0);
        raw_ctx->PSSetConstantBuffers(0, 1, &cb_p);
        raw_ctx->PSSetSamplers(0, 1, &smp_p);
        raw_ctx->OMSetDepthStencilState(s_dss.Get(), 0x5Au);
        raw_ctx->OMSetBlendState(s_bs.Get(), s_bf, 0x00000007u);
        raw_ctx->RSSetState(s_rs.Get());
        raw_ctx->OMSetRenderTargets(1, &rtv_p, s_dsv.Get());
        raw_ctx->RSSetViewports(1, &s_vp);

        g_call = MockModCall{};
        g_call.arg0_is_table = true;
        g_call.tbl_num["model_type"] = 1.0;
        g_call.tbl_bool["cast_shadows"] = true;
        g_call.tbl_num["ao_strength"] = 0.8;
        fn_prep(&mp);
        disp_tok_track->value = static_cast<double>(g_call.res_int);
        f_disp->func_proc_video(&fpv256);

        ComPtr<ID3D11InputLayout>       a_il;
        ComPtr<ID3D11Buffer>            a_vb, a_ib, a_vcb, a_pcb;
        UINT a_stride = 0, a_off = 0, a_iboff = 0, a_sref = 0, a_smask = 0, a_nvp = 1;
        DXGI_FORMAT a_ibfmt = DXGI_FORMAT_UNKNOWN;
        D3D11_PRIMITIVE_TOPOLOGY a_topo = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
        ComPtr<ID3D11VertexShader>      a_vs;
        ComPtr<ID3D11PixelShader>       a_ps;
        ComPtr<ID3D11SamplerState>      a_smp;
        ComPtr<ID3D11DepthStencilState> a_dss;
        ComPtr<ID3D11BlendState>        a_bs;
        ComPtr<ID3D11RasterizerState>   a_rs;
        ComPtr<ID3D11RenderTargetView>  a_rtv;
        ComPtr<ID3D11DepthStencilView>  a_dsv;
        float a_bf[4] = {};
        D3D11_VIEWPORT a_vp{};

        raw_ctx->IAGetInputLayout(a_il.GetAddressOf());
        raw_ctx->IAGetVertexBuffers(0, 1, a_vb.GetAddressOf(), &a_stride, &a_off);
        raw_ctx->IAGetIndexBuffer(a_ib.GetAddressOf(), &a_ibfmt, &a_iboff);
        raw_ctx->IAGetPrimitiveTopology(&a_topo);
        raw_ctx->VSGetShader(a_vs.GetAddressOf(), nullptr, nullptr);
        raw_ctx->VSGetConstantBuffers(0, 1, a_vcb.GetAddressOf());
        raw_ctx->PSGetShader(a_ps.GetAddressOf(), nullptr, nullptr);
        raw_ctx->PSGetConstantBuffers(0, 1, a_pcb.GetAddressOf());
        raw_ctx->PSGetSamplers(0, 1, a_smp.GetAddressOf());
        raw_ctx->OMGetDepthStencilState(a_dss.GetAddressOf(), &a_sref);
        raw_ctx->OMGetBlendState(a_bs.GetAddressOf(), a_bf, &a_smask);
        raw_ctx->RSGetState(a_rs.GetAddressOf());
        raw_ctx->OMGetRenderTargets(1, a_rtv.GetAddressOf(), a_dsv.GetAddressOf());
        raw_ctx->RSGetViewports(&a_nvp, &a_vp);

        bool all_restored =
            a_il.Get() == s_il.Get() &&
            a_vb.Get() == s_vb.Get() && a_stride == 12 && a_off == 4 &&
            a_ib.Get() == s_ib.Get() && a_ibfmt == DXGI_FORMAT_R16_UINT && a_iboff == 8 &&
            a_topo == D3D11_PRIMITIVE_TOPOLOGY_LINELIST &&
            a_vs.Get() == s_vs.Get() && a_vcb.Get() == s_cb.Get() &&
            a_ps.Get() == s_ps.Get() && a_pcb.Get() == s_cb.Get() && a_smp.Get() == s_smp.Get() &&
            a_dss.Get() == s_dss.Get() && a_sref == 0x5Au &&
            a_bs.Get() == s_bs.Get() && a_smask == 0x00000007u && std::abs(a_bf[2] - 0.3f) < 1e-5f &&
            a_rs.Get() == s_rs.Get() &&
            a_rtv.Get() == s_rtv.Get() && a_dsv.Get() == s_dsv.Get() &&
            a_nvp == 1 && a_vp.TopLeftX == 3.0f && a_vp.TopLeftY == 5.0f && a_vp.Width == 123.0f && a_vp.Height == 77.0f;

        CHECK(all_restored, "PublicSDK D3D11StateGuard restored ALL sentinel IA/VS/PS/CS/RS/OM/RTV/DSV/Viewport states cleanly");
        raw_ctx->ClearState();
    }

    // 9b. Hardware 3D Volumetric Light Rendering (Point / Directional / Spot + 3D Camera Orbit)
    {
        auto fn_light3d = find_mod_fn(L"render_light_3d");
        auto fn_pub_light = find_mod_fn(L"publish_scene_light");
        int export_count = 0;
        if (g_host_state.mod_table && g_host_state.mod_table->functions) {
            for (auto* f = g_host_state.mod_table->functions; f->name != nullptr; ++f) ++export_count;
        }
        CHECK(fn_light3d != nullptr && fn_pub_light != nullptr && export_count == 12,
              "Resolved Mesh3D.render_light_3d & publish_scene_light and verified 12 SCRIPT_MODULE_FUNCTION exports");

        if (fn_light3d) {
            const int kLW = 256, kLH = 256;
            std::vector<PIXEL_RGBA> buf_point(static_cast<size_t>(kLW) * kLH);
            std::vector<PIXEL_RGBA> buf_dir(static_cast<size_t>(kLW) * kLH);
            std::vector<PIXEL_RGBA> buf_spot_a(static_cast<size_t>(kLW) * kLH);
            std::vector<PIXEL_RGBA> buf_spot_b(static_cast<size_t>(kLW) * kLH);
            std::vector<PIXEL_RGBA> buf_spot_c(static_cast<size_t>(kLW) * kLH);
            std::vector<PIXEL_RGBA> buf_vol_only(static_cast<size_t>(kLW) * kLH);
            std::vector<PIXEL_RGBA> buf_gizmo_only(static_cast<size_t>(kLW) * kLH);

            auto call_light = [&](std::vector<PIXEL_RGBA>& dst, int kind,
                                  double lx, double ly, double lz,
                                  double tx, double ty, double tz,
                                  double r, double g, double b,
                                  double intensity, double range, double cone_deg,
                                  double cx, double cy, double cz,
                                  double ctx, double cty, double ctz,
                                  double cux, double cuy, double cuz, double fov,
                                  double show_gizmo, double show_vol) -> bool {
                g_call = MockModCall{};
                g_call.has_data_arg0 = true;
                g_call.data_arg0 = dst.data();
                g_call.pos_nums = {
                    static_cast<double>(kLW), static_cast<double>(kLH),
                    static_cast<double>(kind),
                    lx, ly, lz, tx, ty, tz,
                    r, g, b, intensity, range, cone_deg,
                    cx, cy, cz, ctx, cty, ctz, cux, cuy, cuz, fov,
                    show_gizmo, show_vol
                };
                fn_light3d(&mp);
                return g_call.res_bool;
            };

            struct RgbaStats {
                int lit_px = 0;
                int soft_alpha_px = 0;
                double cx = 0.0;
                double cy = 0.0;
                double sum_a = 0.0;
            };
            auto measure = [&](const std::vector<PIXEL_RGBA>& img) {
                RgbaStats s{};
                double wx = 0.0, wy = 0.0;
                for (int y = 0; y < kLH; ++y) {
                    for (int x = 0; x < kLW; ++x) {
                        const auto& p = img[static_cast<size_t>(y) * kLW + x];
                        if (p.a > 8) {
                            ++s.lit_px;
                            if (p.a < 245) ++s.soft_alpha_px;
                            const double w_a = static_cast<double>(p.a) / 255.0;
                            s.sum_a += w_a;
                            wx += w_a * static_cast<double>(x);
                            wy += w_a * static_cast<double>(y);
                        }
                    }
                }
                if (s.sum_a > 1e-6) {
                    s.cx = wx / s.sum_a;
                    s.cy = wy / s.sum_a;
                }
                return s;
            };
            auto img_diff = [](const std::vector<PIXEL_RGBA>& a, const std::vector<PIXEL_RGBA>& b) {
                double acc = 0.0;
                for (size_t i = 0; i < a.size(); ++i) {
                    acc += std::abs(int(a[i].r) - int(b[i].r))
                         + std::abs(int(a[i].g) - int(b[i].g))
                         + std::abs(int(a[i].b) - int(b[i].b))
                         + std::abs(int(a[i].a) - int(b[i].a));
                }
                return acc / static_cast<double>(a.size() * 4u);
            };

            // 1. Point Light at origin
            bool ok_pt = call_light(buf_point, 0,
                0, 0, 0,  0, 0, 200,
                1.0, 0.85, 0.55, 1.8, 1200.0, 45.0,
                0, 0, -1024,  0, 0, 0,  0, -1, 0, 45.0,
                1, 1);
            // 2. Directional Light aiming diagonally (+X, +Y, +Z)
            bool ok_dr = call_light(buf_dir, 1,
                -180, -120, -80,  220, 140, 240,
                1.0, 0.94, 0.72, 1.8, 1200.0, 45.0,
                0, 0, -1024,  0, 0, 0,  0, -1, 0, 45.0,
                1, 1);
            // 3. Spot Light from left-top aiming down-right (front camera)
            bool ok_sp_a = call_light(buf_spot_a, 2,
                -220, -180, 0,  180, 220, 120,
                0.55, 0.85, 1.0, 2.0, 1100.0, 48.0,
                0, 0, -1024,  0, 0, 0,  0, -1, 0, 45.0,
                1, 1);
            // 4. Same Spot Light viewed from orbited right-side 3D camera (+90 deg yaw)
            bool ok_sp_b = call_light(buf_spot_b, 2,
                -220, -180, 0,  180, 220, 120,
                0.55, 0.85, 1.0, 2.0, 1100.0, 48.0,
                920, -140, -450,  0, 0, 0,  0, -1, 0, 45.0,
                1, 1);
            // 5. Same Spot Light viewed from opposite left-side 3D camera (-90 deg yaw)
            bool ok_sp_c = call_light(buf_spot_c, 2,
                -220, -180, 0,  180, 220, 120,
                0.55, 0.85, 1.0, 2.0, 1100.0, 48.0,
                -920, -140, -450,  0, 0, 0,  0, -1, 0, 45.0,
                1, 1);
            // 6. Volumetric-only vs Gizmo-only toggle check
            bool ok_vo = call_light(buf_vol_only, 2,
                -220, -180, 0,  180, 220, 120,
                0.55, 0.85, 1.0, 2.0, 1100.0, 48.0,
                0, 0, -1024,  0, 0, 0,  0, -1, 0, 45.0,
                0, 1);
            bool ok_go = call_light(buf_gizmo_only, 2,
                -220, -180, 0,  180, 220, 120,
                0.55, 0.85, 1.0, 2.0, 1100.0, 48.0,
                0, 0, -1024,  0, 0, 0,  0, -1, 0, 45.0,
                1, 0);

            auto st_pt = measure(buf_point);
            auto st_dr = measure(buf_dir);
            auto st_sa = measure(buf_spot_a);
            auto st_sb = measure(buf_spot_b);
            auto st_sc = measure(buf_spot_c);
            auto st_vo = measure(buf_vol_only);
            auto st_go = measure(buf_gizmo_only);

            double diff_pt_dr = img_diff(buf_point, buf_dir);
            double diff_pt_sp = img_diff(buf_point, buf_spot_a);
            double diff_dr_sp = img_diff(buf_dir,   buf_spot_a);
            double diff_orb_ab = img_diff(buf_spot_a, buf_spot_b);
            double diff_orb_bc = img_diff(buf_spot_b, buf_spot_c);
            double diff_vo_go  = img_diff(buf_vol_only, buf_gizmo_only);

            std::printf("  [INFO] Light3D GPU: pt_px=%d (soft=%d), dir_px=%d, spot_px=%d, orbit_cx=(%.1f -> %.1f / %.1f), diffs=(%.2f,%.2f,%.2f, orb=%.2f/%.2f)\n",
                        st_pt.lit_px, st_pt.soft_alpha_px, st_dr.lit_px, st_sa.lit_px,
                        st_sa.cx, st_sb.cx, st_sc.cx,
                        diff_pt_dr, diff_pt_sp, diff_dr_sp, diff_orb_ab, diff_orb_bc);

            CHECK(ok_pt && ok_dr && ok_sp_a && ok_sp_b && ok_sp_c && ok_vo && ok_go,
                  "Mesh3D.render_light_3d succeeded for Point, Directional, Spot, orbit views, and mode flags");
            CHECK(st_pt.lit_px > 1500 && st_pt.soft_alpha_px > 1000 && buf_point[0].a == 0 &&
                  st_dr.lit_px > 800  && st_sa.lit_px > 1500 &&
                  st_vo.lit_px > 1200 && st_go.lit_px > 200,
                  "Point, Directional, and Spot lights render rich non-zero 3D volumetric & gizmo RGBA output with clean transparent borders");
            CHECK(diff_pt_dr > 3.0 && diff_pt_sp > 3.0 && diff_dr_sp > 2.0 && diff_vo_go > 2.0,
                  "Point, Directional, Spot, and Volumetric-vs-Gizmo modes produce clearly distinct 3D imagery");
            CHECK(diff_orb_ab > 3.0 && diff_orb_bc > 3.0 && std::abs(st_sb.cx - st_sc.cx) > 15.0,
                  "Orbiting 3D camera accurately re-projects volumetric Spot cone in true 3D perspective");

            // Invalid argument safety (null pointer -> false, no crash)
            g_call = MockModCall{};
            g_call.has_data_arg0 = true;
            g_call.data_arg0 = nullptr;
            g_call.pos_nums = { 64, 64, 0, 0, 0, 0, 0, 0, 100, 1, 1, 1, 1, 800, 45, 0, 0, -1024, 0, 0, 0, 0, -1, 0, 45, 1, 1 };
            fn_light3d(&mp);
            CHECK(!g_call.res_bool, "Mesh3D.render_light_3d safely rejects null destination pointer");
        }
    }

    // 9c. End-to-End 3D Spatial Light Integration (publish_scene_light -> Standalone PBR + Mesh3D Scene + Stale-Frame/Scene Isolation)
    {
        auto fn_pub_light = find_mod_fn(L"publish_scene_light");
        auto fn_get_light = find_mod_fn(L"get_scene_light");
        CHECK(fn_pub_light != nullptr && fn_get_light != nullptr,
              "Resolved Mesh3D.publish_scene_light and Mesh3D.get_scene_light");

        if (fn_pub_light && fn_get_light) {
            struct PubLightCall {
                int slot = 0;
                bool has_table = true;
                std::unordered_map<std::string, double> num;
                std::unordered_map<std::string, bool>   boo;
                bool res_bool = false;
            };
            static PubLightCall s_pub;
            SCRIPT_MODULE_PARAM pmp{};
            pmp.get_param_num = []() -> int { return s_pub.has_table ? 2 : 1; };
            pmp.get_param_int = [](int idx) -> int { return (idx == 0) ? s_pub.slot : 0; };
            pmp.get_param_double = [](int idx) -> double { return (idx == 0) ? static_cast<double>(s_pub.slot) : 0.0; };
            pmp.get_param_type = [](int idx) -> PARAM_TYPE {
                if (idx == 0) return PARAM_TYPE::NUMBER;
                if (idx == 1 && s_pub.has_table) return PARAM_TYPE::TABLE;
                return PARAM_TYPE::NONE;
            };
            pmp.get_param_table_int = [](int idx, LPCSTR key) -> int {
                if (idx != 1 || !key) return 0;
                auto it = s_pub.num.find(key);
                return (it != s_pub.num.end()) ? static_cast<int>(std::llround(it->second)) : 0;
            };
            pmp.get_param_table_double = [](int idx, LPCSTR key) -> double {
                if (idx != 1 || !key) return 0.0;
                auto it = s_pub.num.find(key);
                return (it != s_pub.num.end()) ? it->second : 0.0;
            };
            pmp.get_param_table_boolean = [](int idx, LPCSTR key) -> bool {
                if (idx != 1 || !key) return false;
                auto it = s_pub.boo.find(key);
                if (it != s_pub.boo.end()) return it->second;
                auto itn = s_pub.num.find(key);
                return (itn != s_pub.num.end()) ? (itn->second != 0.0) : false;
            };
            pmp.push_result_boolean = [](bool v) { s_pub.res_bool = v; };

            auto publish_slot = [&](int slot, int kind,
                                    double lx, double ly, double lz,
                                    double tx, double ty, double tz,
                                    double r, double g, double b,
                                    double intensity, double range, double cone_deg,
                                    int scene_id, int timeline, int layer) -> bool {
                s_pub = PubLightCall{};
                s_pub.slot = slot;
                s_pub.has_table = true;
                s_pub.num["kind"]          = static_cast<double>(kind);
                s_pub.num["lx"]            = lx;
                s_pub.num["ly"]            = ly;
                s_pub.num["lz"]            = lz;
                s_pub.num["tx"]            = tx;
                s_pub.num["ty"]            = ty;
                s_pub.num["tz"]            = tz;
                s_pub.num["r"]             = r;
                s_pub.num["g"]             = g;
                s_pub.num["b"]             = b;
                s_pub.boo["has_color"]     = true;
                s_pub.num["intensity"]     = intensity;
                s_pub.num["has_intensity"] = 1.0;
                s_pub.num["range"]         = range;
                s_pub.num["cone_deg"]      = cone_deg;
                s_pub.num["softness"]      = 0.35;
                s_pub.num["has_softness"]  = 1.0;
                s_pub.num["scene_id"]      = static_cast<double>(scene_id);
                s_pub.num["timeline"]      = static_cast<double>(timeline);
                s_pub.num["layer"]         = static_cast<double>(layer);
                fn_pub_light(&pmp);
                return s_pub.res_bool;
            };
            auto clear_slot = [&](int slot) -> bool {
                s_pub = PubLightCall{};
                s_pub.slot = slot;
                s_pub.has_table = true;
                s_pub.boo["clear"] = true;
                fn_pub_light(&pmp);
                return s_pub.res_bool;
            };

            const int saved_sc_id = sc256.id;
            const int saved_ofr   = ob256.origin_frame;
            const int saved_lay   = ob256.layer;
            g_active_tex = tex_256.Get();

            auto render_standalone_sphere = [&](int scene_id, int timeline) -> std::vector<Pixel4f> {
                sc256.id = scene_id;
                ob256.origin_frame = timeline;
                g_call = MockModCall{};
                g_call.arg0_is_table = true;
                g_call.tbl_num["model_type"]        = 0.0; // Sphere
                g_call.tbl_bool["ground_plane"]     = false;
                g_call.tbl_bool["cast_shadows"]     = true;
                g_call.tbl_num["cam_yaw"]           = 0.0;
                g_call.tbl_num["cam_pitch"]         = 0.0;
                g_call.tbl_num["cam_dist"]          = 3.4;
                g_call.tbl_num["albedo_hex"]        = static_cast<double>(0xE0E0E0);
                g_call.tbl_num["metallic"]          = 0.1;
                g_call.tbl_num["roughness"]         = 0.45;
                g_call.tbl_num["ibl_intensity"]     = 0.05;
                g_call.tbl_num["has_ibl_intensity"] = 1.0;
                g_call.tbl_num["key_intensity"]     = 3.8;
                g_call.tbl_num["has_key_intensity"] = 1.0;
                g_call.tbl_num["key_hex"]           = static_cast<double>(0xFFFFFF);
                g_call.tbl_num["ao_strength"]       = 0.0;
                fn_prep(&mp);
                disp_tok_track->value = static_cast<double>(g_call.res_int);
                f_disp->func_proc_video(&fpv256);
                return readback_fp16(raw_ctx, tex_256.Get(), stg_256.Get(), kSW, kSH);
            };

            struct ColorSideStats {
                int non_finite = 0;
                double sum_r = 0.0, sum_g = 0.0, sum_b = 0.0;
                double left_r = 0.0, right_r = 0.0;
                double left_b = 0.0, right_b = 0.0;
            };
            auto measure_sides = [&](const std::vector<Pixel4f>& img) {
                ColorSideStats s{};
                for (uint32_t y = 0; y < kSH; ++y) {
                    for (uint32_t x = 0; x < kSW; ++x) {
                        const auto& px = img[static_cast<size_t>(y) * kSW + x];
                        if (!std::isfinite(px.r) || !std::isfinite(px.g) || !std::isfinite(px.b) || !std::isfinite(px.a)) {
                            ++s.non_finite;
                            continue;
                        }
                        if (px.a > 0.5f) {
                            s.sum_r += px.r;
                            s.sum_g += px.g;
                            s.sum_b += px.b;
                            if (x < kSW / 2) { s.left_r += px.r; s.left_b += px.b; }
                            else             { s.right_r += px.r; s.right_b += px.b; }
                        }
                    }
                }
                return s;
            };
            auto frame_l1 = [](const std::vector<Pixel4f>& a, const std::vector<Pixel4f>& b) {
                double d = 0.0;
                for (size_t i = 0; i < a.size(); ++i) {
                    d += std::abs(a[i].r - b[i].r) + std::abs(a[i].g - b[i].g) + std::abs(a[i].b - b[i].b);
                }
                return d / static_cast<double>(a.size() * 3u);
            };

            // 1. Standalone PBR Model with RED light on LEFT vs BLUE light on RIGHT
            CHECK(publish_slot(1, 0, -512, -160, -512, 0, 0, 0, 1.0, 0.0, 0.0, 2.2, 3200.0, 45.0, 88, 200, 3),
                  "publish_scene_light accepted RED left Point light on slot 1");
            auto img_red_left = render_standalone_sphere(88, 200);
            auto st_rl = measure_sides(img_red_left);

            CHECK(publish_slot(1, 0, +512, -160, -512, 0, 0, 0, 0.0, 0.0, 1.0, 2.2, 3200.0, 45.0, 88, 200, 3),
                  "publish_scene_light accepted BLUE right Point light on slot 1");
            auto img_blue_right = render_standalone_sphere(88, 200);
            auto st_br = measure_sides(img_blue_right);

            const double diff_rb = frame_l1(img_red_left, img_blue_right);
            std::printf("  [INFO] SpatialLight PBR: red_left=(R=%.1f,B=%.1f, L=%.1f/R=%.1f), blue_right=(R=%.1f,B=%.1f, L=%.1f/R=%.1f), l1=%.4f\n",
                        st_rl.sum_r, st_rl.sum_b, st_rl.left_r, st_rl.right_r,
                        st_br.sum_r, st_br.sum_b, st_br.left_b, st_br.right_b, diff_rb);
            CHECK(st_rl.non_finite == 0 && st_br.non_finite == 0 &&
                  st_rl.sum_r > st_rl.sum_b * 2.0 && st_rl.left_r > st_rl.right_r * 1.4 &&
                  st_br.sum_b > st_br.sum_r * 2.0 && st_br.right_b > st_br.left_b * 1.4 &&
                  diff_rb > 0.03,
                  "Standalone Mesh3D PBR Model responds accurately to 3D spatial light position & RGB color");

            // 2. Stale-frame & cross-scene isolation (slot 1 is still BLUE on scene=88, frame=200)
            auto img_next_frame  = render_standalone_sphere(88, 201);
            auto img_other_scene = render_standalone_sphere(89, 200);
            CHECK(clear_slot(1), "publish_scene_light clear=true cleared slot 1");
            auto img_cleared     = render_standalone_sphere(88, 200);

            const double leak_frame = frame_l1(img_next_frame, img_cleared);
            const double leak_scene = frame_l1(img_other_scene, img_cleared);
            CHECK(leak_frame < 0.005 && leak_scene < 0.005 && frame_l1(img_blue_right, img_cleared) > 0.02,
                  "Stale-frame and cross-scene lights NEVER leak into another frame or scene");

            // 3. query_scene_light fallback to external script light bank
            CHECK(publish_slot(2, 2, -200, -300, -400, 0, 0, 0, 0.2, 0.9, 0.4, 1.5, 2400.0, 60.0, 88, 205, 5),
                  "publish_scene_light accepted Spot light on slot 2");
            {
                static double s_q_args[5]{};
                static std::unordered_map<std::string, double> s_q_out;
                SCRIPT_MODULE_PARAM qmp{};
                qmp.get_param_num = []() -> int { return 5; };
                qmp.get_param_double = [](int idx) -> double { return (idx >= 0 && idx < 5) ? s_q_args[idx] : 0.0; };
                qmp.push_result_table_double = [](LPCSTR* keys, double* vals, int num) {
                    s_q_out.clear();
                    for (int i = 0; i < num; ++i) s_q_out[keys[i]] = vals[i];
                };
                s_q_args[0] = 5.0; s_q_args[1] = 88.0; s_q_args[2] = 205.0; s_q_args[3] = 7001.0; s_q_args[4] = 0.0;
                s_q_out.clear();
                fn_get_light(&qmp);
                const bool hit_ok = !s_q_out.empty() && std::abs(s_q_out["kind"] - 3.0) < 1e-4 &&
                                    std::abs(s_q_out["layer"] - 5.0) < 1e-4 && s_q_out["g"] > 0.85 &&
                                    std::abs(s_q_out["outer"] - 30.0) < 1e-4;
                s_q_args[2] = 206.0;
                s_q_out.clear();
                fn_get_light(&qmp);
                const bool stale_rejected = s_q_out.empty();
                CHECK(hit_ok && stale_rejected,
                      "Mesh3D.get_scene_light falls back to active script light and rejects stale frames");
            }

            // 4. Mesh3D Scene raytraced resolve merges active script lights
            auto* f_scene = find_filter(L"Mesh3D Scene");
            if (f_scene) {
                ComPtr<ID3D11Texture2D> sc_fb, sc_stg;
                D3D11_TEXTURE2D_DESC td{};
                td.Width = kSW; td.Height = kSH; td.MipLevels = 1; td.ArraySize = 1;
                td.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; td.SampleDesc.Count = 1;
                td.Usage = D3D11_USAGE_DEFAULT;
                td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
                raw_dev->CreateTexture2D(&td, nullptr, sc_fb.GetAddressOf());
                td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                raw_dev->CreateTexture2D(&td, nullptr, sc_stg.GetAddressOf());
                ComPtr<ID3D11RenderTargetView> sc_rtv;
                raw_dev->CreateRenderTargetView(sc_fb.Get(), nullptr, sc_rtv.GetAddressOf());

                g_scene_target = sc_fb.Get();
                g_mock_camera_on = true;
                FILTER_PROC_VIDEO sc_fpv = fpv256;
                sc_fpv.get_camera_mode           = &mock_get_camera_mode;
                sc_fpv.get_camera_control_object = &mock_get_camera_control_object;
                sc_fpv.get_framebuffer_texture2d = []() -> ID3D11Texture2D* { return g_scene_target; };
                sc_fpv.draw_poly                 = &record_mesh;
                static EDIT_SECTION sc_edit{};
                sc_edit.get_object_track_value = &mock_get_object_track_value;
                sc_fpv.edit = &sc_edit;

                auto* sc_env = find_track_item(f_scene, L"Scene Environment");
                auto* sc_res = static_cast<FILTER_ITEM_CHECK*>(f_scene->items[6]);
                auto* sc_lgt = static_cast<FILTER_ITEM_CHECK*>(f_scene->items[7]);
                auto* sc_mat = static_cast<FILTER_ITEM_CHECK*>(f_scene->items[8]);
                const double old_env = sc_env ? sc_env->value : 0.5;
                if (sc_env) sc_env->value = 0.05;
                if (sc_res) sc_res->value = true;
                if (sc_lgt) sc_lgt->value = false;
                if (sc_mat) sc_mat->value = false;

                auto run_mesh3d_scene = [&](int timeline, double r, double g, double b) -> std::vector<Pixel4f> {
                    const float bg[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
                    raw_ctx->ClearRenderTargetView(sc_rtv.Get(), bg);
                    sc256.id = 88;
                    ++sc256.rendering_id;
                    ob256.origin_frame = timeline;
                    ob256.layer = 1;
                    ob256.id = 501;
                    clear_slot(0);
                    publish_slot(1, 1, 0, -400, -400, 0, 0, 0, r, g, b, 2.0, 3200.0, 45.0, 88, timeline, 0);

                    g_call = MockModCall{};
                    g_call.arg0_is_table = true;
                    g_call.tbl_num["model_type"]    = 0.0;
                    g_call.tbl_bool["host_mesh"]    = true;
                    g_call.tbl_bool["sync_camera"]  = true;
                    g_call.tbl_bool["ground_plane"] = false;
                    g_call.tbl_num["albedo_hex"]    = static_cast<double>(0xE0E0E0);
                    g_call.tbl_num["metallic"]      = 0.1;
                    g_call.tbl_num["roughness"]     = 0.4;
                    g_call.tbl_num["ibl_intensity"] = 0.05;
                    g_call.tbl_num["has_ibl_intensity"] = 1.0;
                    fn_prep(&mp);
                    disp_tok_track->value = static_cast<double>(g_call.res_int);
                    f_disp->func_proc_video(&sc_fpv);

                    ob256.layer = 2;
                    ob256.id = 502;
                    f_scene->func_proc_video(&sc_fpv);
                    return readback_fp16(raw_ctx, sc_fb.Get(), sc_stg.Get(), kSW, kSH);
                };

                auto sc_red   = run_mesh3d_scene(210, 1.0, 0.0, 0.0);
                auto sc_green = run_mesh3d_scene(211, 0.0, 1.0, 0.0);
                auto sr = measure_sides(sc_red);
                auto sg = measure_sides(sc_green);
                const double sc_diff = frame_l1(sc_red, sc_green);
                std::printf("  [INFO] SpatialLight Mesh3D Scene: red=(R=%.1f,G=%.1f), green=(R=%.1f,G=%.1f), l1=%.4f\n",
                            sr.sum_r, sr.sum_g, sg.sum_r, sg.sum_g, sc_diff);
                CHECK(sr.non_finite == 0 && sg.non_finite == 0 &&
                      sr.sum_r > sr.sum_g * 2.0 && sg.sum_g > sg.sum_r * 2.0 && sc_diff > 0.03,
                      "Mesh3D Scene raytraced resolve illuminates models directly from published 3D spatial lights");

                if (sc_env) sc_env->value = old_env;
                g_mock_camera_on = false;
                g_scene_target = nullptr;
            }

            clear_slot(0);
            sc256.id = saved_sc_id;
            ob256.origin_frame = saved_ofr;
            ob256.layer = saved_lay;
        }
    }

    // 9B. Hermetic Control Center Live Settings Verification (enabled, shadow_res, msaa_mode, enable_oit, max_vram_mb)
    {
        wchar_t ctrl_tmp_root[MAX_PATH] = {};
        GetTempPathW(MAX_PATH, ctrl_tmp_root);
        std::wstring cfg_dir = std::wstring(ctrl_tmp_root) + L"aul2box_test_mesh3d_" + std::to_wstring(GetCurrentProcessId());
        CreateDirectoryW(cfg_dir.c_str(), nullptr);

        CONFIG_HANDLE iso_cfg{};
        iso_cfg.app_data_path = cfg_dir.c_str();
        aul2box_ctrl::set_app_data_path(cfg_dir.c_str());
        fn_cfg(&iso_cfg);

        auto ctrl = reinterpret_cast<aul2box_ctrl::PluginControlFn>(GetProcAddress(hmod, "Aul2Box_PluginControl"));
        auto fn_status = find_mod_fn(L"dispatch_status");
        auto query_status = [&](int tok) -> int {
            if (!fn_status) return 0;
            static int s_q_tok = 0;
            static int s_q_res = 0;
            s_q_tok = tok;
            s_q_res = 0;
            SCRIPT_MODULE_PARAM qp{};
            qp.get_param_num = []() -> int { return 1; };
            qp.get_param_int = [](int idx) -> int { return idx == 0 ? s_q_tok : 0; };
            qp.push_result_int = [](int v) { s_q_res = v; };
            fn_status(&qp);
            return s_q_res;
        };
        wchar_t status_buf[160] = {};
        g_active_tex = tex_256.Get();

        auto render_cfg_probe = [&](bool exact_oit, bool weighted_oit, float opacity = 1.0f) -> int {
            g_call = MockModCall{};
            g_call.arg0_is_table = true;
            g_call.tbl_bool["cast_shadows"] = true;
            g_call.tbl_bool["ground_plane"] = true;
            g_call.tbl_bool["exact_oit"] = exact_oit;
            g_call.tbl_bool["weighted_oit"] = weighted_oit;
            g_call.tbl_num["opacity"] = opacity;
            g_call.tbl_num["cam_dist"] = 4.0;
            fn_prep(&mp);
            const int tok = g_call.res_int;
            disp_tok_track->value = static_cast<double>(tok);
            f_disp->func_proc_video(&fpv256);
            return tok;
        };

        // Dynamic shadow_res reallocation: 512 -> 2048 -> 1024
        for (int s_mode : { 0, 2, 1 }) {
            aul2box_ctrl::write_setting(aul2box_ctrl::kPluginMesh3D, 2, s_mode);
            CHECK(ctrl && ctrl(aul2box_ctrl::kCtrlReloadSettings, 0, nullptr, 0), "Mesh3D shadow_res reload");
            const int tok = render_cfg_probe(false, false);
            const int st_code = query_status(tok);
            const auto st = analyze_frame(readback_fp16(raw_ctx, tex_256.Get(), stg_256.Get(), kSW, kSH));
            ctrl(aul2box_ctrl::kCtrlGetStatus, 0, status_buf, 160);
            const wchar_t* expect_sh = (s_mode == 0) ? L"Shadow 512" : (s_mode == 2 ? L"Shadow 2048" : L"Shadow 1024");
            CHECK(st_code == aul2_dispatch::submitted && st.non_finite == 0 && st.lit_pixels > 500 &&
                  std::wcsstr(status_buf, expect_sh) != nullptr,
                  "Mesh3D dynamic shadow map reallocated & rendered cleanly");
        }

        // Dynamic MSAA reallocation with CheckMultisampleQualityLevels step-down: 1x -> 2x -> 8x -> 4x
        for (int m_mode : { 0, 1, 3, 2 }) {
            aul2box_ctrl::write_setting(aul2box_ctrl::kPluginMesh3D, 1, m_mode);
            ctrl(aul2box_ctrl::kCtrlReloadSettings, 0, nullptr, 0);
            render_cfg_probe(false, false);
            const auto st = analyze_frame(readback_fp16(raw_ctx, tex_256.Get(), stg_256.Get(), kSW, kSH));
            ctrl(aul2box_ctrl::kCtrlGetStatus, 0, status_buf, 160);
            g_call = MockModCall{};
            fn_caps(&mp);
            const int eff_msaa = g_call.res_table_int["msaa_samples"];
            const int req_msaa = (m_mode == 0) ? 1 : (m_mode == 1 ? 2 : (m_mode == 2 ? 4 : 8));
            CHECK(st.non_finite == 0 && st.lit_pixels > 500 && eff_msaa >= 1 && eff_msaa <= req_msaa,
                  "Mesh3D dynamic MSAA reallocation (1x/2x/4x/8x step-down) rendered cleanly");
        }

        // OIT gating (enable_oit=0) & VRAM budget (max_vram_mb=128)
        aul2box_ctrl::write_setting(aul2box_ctrl::kPluginMesh3D, 3, 0);
        aul2box_ctrl::write_setting(aul2box_ctrl::kPluginMesh3D, 4, 128);
        ctrl(aul2box_ctrl::kCtrlReloadSettings, 0, nullptr, 0);
        ctrl(aul2box_ctrl::kCtrlGetStatus, 0, status_buf, 160);
        CHECK(std::wcsstr(status_buf, L"OIT Off") != nullptr && std::wcsstr(status_buf, L"VRAM 128 MB") != nullptr,
              "Mesh3D kCtrlGetStatus reports OIT Off & VRAM 128 MB");
        render_cfg_probe(true, false, 0.5f);
        auto st_no_oit_exact = analyze_frame(readback_fp16(raw_ctx, tex_256.Get(), stg_256.Get(), kSW, kSH));
        render_cfg_probe(false, true, 0.5f);
        auto st_no_oit_w = analyze_frame(readback_fp16(raw_ctx, tex_256.Get(), stg_256.Get(), kSW, kSH));
        CHECK(st_no_oit_exact.non_finite == 0 && st_no_oit_w.non_finite == 0,
              "Mesh3D enable_oit=0 falls back to standard alpha blending cleanly");

        // Master enable=0 bypass & unavailable receipt
        ctrl(aul2box_ctrl::kCtrlSetEnabled, 0, nullptr, 0);
        ctrl(aul2box_ctrl::kCtrlGetStatus, 0, status_buf, 160);
        CHECK(std::wcsstr(status_buf, L"Disabled") != nullptr, "Mesh3D kCtrlGetStatus reports Disabled");
        const int tok_dis = render_cfg_probe(false, false);
        CHECK(query_status(tok_dis) == aul2_dispatch::unavailable,
              "Mesh3D disabled bypass marks dispatch receipt unavailable");

        // Restore defaults and clean temp config
        aul2box_ctrl::reset_plugin_defaults(aul2box_ctrl::kPluginMesh3D);
        ctrl(aul2box_ctrl::kCtrlReloadSettings, 0, nullptr, 0);
        DeleteFileW((cfg_dir + L"\\Aul2Box\\settings.ini").c_str());
        RemoveDirectoryW((cfg_dir + L"\\Aul2Box").c_str());
        RemoveDirectoryW(cfg_dir.c_str());
    }

    // X01: Unified TTL queue liveness unit test (Mesh3D RenderCommandQueue TTL=128)
    {
        mesh3d::RenderCommandQueue q;
        mesh3d::RenderRequest req_a{};
        req_a.width = 321;
        req_a.height = 123;
        mesh3d::RenderRequest req_dummy{};
        req_dummy.width = 64;
        req_dummy.height = 64;

        // TTL = 128 subsequent enqueues -> still alive, double consume rejected
        const int32_t tok_128 = q.enqueue(std::move(req_a));
        for (uint64_t i = 0; i < mesh3d::RenderCommandQueue::kSlotTtlEnqueues; ++i) {
            mesh3d::RenderRequest d = req_dummy;
            q.enqueue(std::move(d));
        }
        CHECK(q.pending_count() == static_cast<int>(mesh3d::RenderCommandQueue::kSlotTtlEnqueues + 1u),
              "X01 Mesh3D: pending_count includes token at exact TTL=128");
        mesh3d::RenderRequest out{};
        CHECK(q.consume(tok_128, out) && out.width == 321 && out.height == 123,
              "X01 Mesh3D: consume succeeds at exact TTL=128");
        CHECK(!q.consume(tok_128, out),
              "X01 Mesh3D: double consume is rejected");

        // TTL + 1 = 129 subsequent enqueues -> expired even before slot overwrite
        q.clear();
        mesh3d::RenderRequest req_b{};
        req_b.width = 777;
        const int32_t tok_129 = q.enqueue(std::move(req_b));
        for (uint64_t i = 0; i < mesh3d::RenderCommandQueue::kSlotTtlEnqueues + 1u; ++i) {
            mesh3d::RenderRequest d = req_dummy;
            q.enqueue(std::move(d));
        }
        CHECK(q.pending_count() == static_cast<int>(mesh3d::RenderCommandQueue::kSlotTtlEnqueues + 1u),
              "X01 Mesh3D: pending_count excludes expired token at TTL+1=129");
        CHECK(!q.consume(tok_129, out),
              "X01 Mesh3D: consume rejects expired token at TTL+1=129");

        // Capacity = 256 subsequent enqueues -> rejected; clear resets pending_count
        q.clear();
        mesh3d::RenderRequest req_c{};
        req_c.width = 888;
        const int32_t tok_cap = q.enqueue(std::move(req_c));
        for (uint32_t i = 0; i < mesh3d::RenderCommandQueue::kCapacity; ++i) {
            mesh3d::RenderRequest d = req_dummy;
            q.enqueue(std::move(d));
        }
        CHECK(!q.consume(tok_cap, out),
              "X01 Mesh3D: consume rejects overwritten token at capacity=256");
        q.clear();
        CHECK(q.pending_count() == 0,
              "X01 Mesh3D: clear resets pending_count to 0");
    }

    // X02: Audit Regression Suite (AOV meta bounds, pure-primary/black RGB, NaN guards, reference isolation, malformed loaders)
    {
        // 1) Aul2Box_GetAovMeta rejects invalid channels and tiny struct_size without OOB write
        {
            Aul2AovMeta bad_ch{};
            bad_ch.struct_size = sizeof(bad_ch);
            CHECK(!fn_meta(99u, &bad_ch), "X02 AOV meta rejects invalid channel ID");

            uint8_t tiny_buf[8] = { 2, 0, 0, 0, 0xA5, 0x5A, 0xC3, 0x3C };
            auto* tiny_meta = reinterpret_cast<Aul2AovMeta*>(tiny_buf);
            CHECK(!fn_meta(aul2box_bus::kAovChannelDepth, tiny_meta) &&
                  tiny_buf[4] == 0xA5 && tiny_buf[5] == 0x5A && tiny_buf[6] == 0xC3 && tiny_buf[7] == 0x3C,
                  "X02 AOV meta rejects struct_size < sizeof(uint32_t) without OOB write");
        }

        // 2) render_light_3d table mode preserves pure-primary {r=1,g=0,b=0} and survives camera-at-origin ro==L
        auto fn_light3d_reg = find_mod_fn(L"render_light_3d");
        if (fn_light3d_reg) {
            constexpr int kRW = 64, kRH = 64;
            std::vector<PIXEL_RGBA> buf_red(static_cast<size_t>(kRW) * kRH);
            g_call = MockModCall{};
            g_call.has_data_arg0 = true;
            g_call.data_arg0     = buf_red.data();
            g_call.arg0_is_table = true;
            g_call.table_arg_idx = 3;
            g_call.pos_nums      = { static_cast<double>(kRW), static_cast<double>(kRH) };
            g_call.tbl_num["kind"]            = 0.0;
            g_call.tbl_num["lx"]              = 0.0; g_call.tbl_num["ly"] = 0.0; g_call.tbl_num["lz"] = 0.0;
            g_call.tbl_num["cam_x"]           = 0.0; g_call.tbl_num["cam_y"] = 0.0; g_call.tbl_num["cam_z"] = -1024.0;
            g_call.tbl_num["r"]               = 1.0; g_call.tbl_num["g"]  = 0.0; g_call.tbl_num["b"]  = 0.0;
            g_call.tbl_num["intensity"]       = 2.0;
            g_call.tbl_num["range"]           = 1200.0;
            g_call.tbl_bool["show_gizmo"]     = false;
            g_call.tbl_bool["show_volumetric"] = true;
            fn_light3d_reg(&mp);
            const bool ok_red = g_call.res_bool;
            double sum_r = 0.0, sum_g = 0.0, sum_b = 0.0;
            for (const auto& px : buf_red) {
                if (px.a > 8) {
                    const double a = static_cast<double>(px.a) / 255.0;
                    sum_r += static_cast<double>(px.r) * a;
                    sum_g += static_cast<double>(px.g) * a;
                    sum_b += static_cast<double>(px.b) * a;
                }
            }
            CHECK(ok_red && sum_r > 100.0 && sum_r > sum_g * 1.4 && sum_r > sum_b * 1.4,
                  "X02 render_light_3d table mode preserves pure red {r=1,g=0,b=0} without overwriting zero channels");

            // Camera directly at Point Light origin (ro == L -> p0 - L == 0 edge case)
            std::vector<PIXEL_RGBA> buf_coinc(static_cast<size_t>(kRW) * kRH);
            g_call = MockModCall{};
            g_call.has_data_arg0 = true;
            g_call.data_arg0     = buf_coinc.data();
            g_call.arg0_is_table = true;
            g_call.table_arg_idx = 3;
            g_call.pos_nums      = { static_cast<double>(kRW), static_cast<double>(kRH) };
            g_call.tbl_num["kind"]            = 0.0;
            g_call.tbl_num["lx"]              = 0.0; g_call.tbl_num["ly"] = 0.0; g_call.tbl_num["lz"] = 0.0;
            g_call.tbl_num["cam_x"]           = 0.0; g_call.tbl_num["cam_y"] = 0.0; g_call.tbl_num["cam_z"] = 0.0;
            g_call.tbl_num["has_cam_z"]       = 1.0;
            g_call.tbl_num["cam_tx"]          = 0.0; g_call.tbl_num["cam_ty"] = 0.0; g_call.tbl_num["cam_tz"] = 100.0;
            g_call.tbl_num["intensity"]       = 1.5;
            g_call.tbl_bool["show_gizmo"]     = true;
            g_call.tbl_bool["show_volumetric"] = true;
            fn_light3d_reg(&mp);
            CHECK(g_call.res_bool, "X02 render_light_3d survives camera coincident with Point Light origin (ro == L)");
        }

        // 3) prepare_render preserves explicit pure-black albedo {0,0,0} with has_albedo=1
        {
            g_active_tex = tex_256.Get();
            g_call = MockModCall{};
            g_call.arg0_is_table = true;
            g_call.tbl_num["model_type"]    = 0.0;
            g_call.tbl_bool["ground_plane"] = false;
            g_call.tbl_num["cam_dist"]      = 3.4;
            g_call.tbl_num["albedo_r"]      = 0.0;
            g_call.tbl_num["albedo_g"]      = 0.0;
            g_call.tbl_num["albedo_b"]      = 0.0;
            g_call.tbl_num["has_albedo"]    = 1.0;
            g_call.tbl_num["metallic"]      = 0.0;
            g_call.tbl_num["roughness"]     = 1.0;
            g_call.tbl_num["ibl_intensity"] = 0.0;
            g_call.tbl_num["key_intensity"] = 3.5;
            g_call.tbl_num["rim_intensity"] = 0.0;
            fn_prep(&mp);
            disp_tok_track->value = static_cast<double>(g_call.res_int);
            const bool ok_blk = f_disp->func_proc_video(&fpv256);
            auto img_blk = readback_fp16(raw_ctx, tex_256.Get(), stg_256.Get(), kSW, kSH);
            auto st_blk  = analyze_frame(img_blk);
            const Pixel4f ctr = img_blk[(kSH / 2) * kSW + (kSW / 2)];
            CHECK(ok_blk && st_blk.non_finite == 0 && st_blk.opaque_px > 500 &&
                  ctr.a > 0.99f && (ctr.r + ctr.g + ctr.b) < 0.08f,
                  "X02 prepare_render preserves explicit pure-black albedo {0,0,0} when has_albedo=1");
        }

        // 4) publish_scene_light / get_scene_light reference-frame isolation & huge-double safety
        auto fn_pub_reg  = find_mod_fn(L"publish_scene_light");
        auto fn_get_reg  = find_mod_fn(L"get_scene_light");
        auto fn_dcam_reg = find_mod_fn(L"get_depth_camera");
        if (fn_pub_reg && fn_get_reg && fn_dcam_reg) {
            struct RefPub {
                int slot = 0;
                std::unordered_map<std::string, double> num;
                std::unordered_map<std::string, bool>   boo;
                bool ok = false;
            };
            static RefPub s_rp;
            SCRIPT_MODULE_PARAM rmp{};
            rmp.get_param_num = []() -> int { return 2; };
            rmp.get_param_int = [](int idx) -> int { return idx == 0 ? s_rp.slot : 0; };
            rmp.get_param_double = [](int idx) -> double { return idx == 0 ? static_cast<double>(s_rp.slot) : 0.0; };
            rmp.get_param_type = [](int idx) -> PARAM_TYPE {
                return idx == 0 ? PARAM_TYPE::NUMBER : (idx == 1 ? PARAM_TYPE::TABLE : PARAM_TYPE::NONE);
            };
            rmp.get_param_table_int = [](int idx, LPCSTR key) -> int {
                if (idx != 1 || !key) return 0;
                auto it = s_rp.num.find(key);
                return (it != s_rp.num.end()) ? static_cast<int>(std::llround(it->second)) : 0;
            };
            rmp.get_param_table_double = [](int idx, LPCSTR key) -> double {
                if (idx != 1 || !key) return 0.0;
                auto it = s_rp.num.find(key);
                return (it != s_rp.num.end()) ? it->second : 0.0;
            };
            rmp.get_param_table_boolean = [](int idx, LPCSTR key) -> bool {
                if (idx != 1 || !key) return false;
                auto it = s_rp.boo.find(key);
                return (it != s_rp.boo.end()) ? it->second : false;
            };
            rmp.push_result_boolean = [](bool v) { s_rp.ok = v; };

            auto pub_ref = [&](int slot, double r, double b, int ref_flag) {
                s_rp = RefPub{};
                s_rp.slot = slot;
                s_rp.num["kind"] = 0.0;
                s_rp.num["r"] = r; s_rp.num["g"] = 0.0; s_rp.num["b"] = b;
                s_rp.num["has_color"] = 1.0;
                s_rp.num["intensity"] = 2.0; s_rp.num["has_intensity"] = 1.0;
                s_rp.num["scene_id"]  = 77.0;
                s_rp.num["timeline"]  = 12.0;
                s_rp.num["layer"]     = static_cast<double>(slot + 1);
                s_rp.num["reference"] = static_cast<double>(ref_flag);
                fn_pub_reg(&rmp);
                return s_rp.ok;
            };
            auto clr_ref = [&](int slot) {
                s_rp = RefPub{};
                s_rp.slot = slot;
                s_rp.boo["clear"] = true;
                fn_pub_reg(&rmp);
            };

            struct RefQuery {
                double args[5] = { 0.0, 0.0, 0.0, 0.0, 0.0 };
                int argc = 5;
                bool has_tbl = false;
                std::unordered_map<std::string, double> out;
            };
            static RefQuery s_rq;
            SCRIPT_MODULE_PARAM qmp{};
            qmp.get_param_num = []() -> int { return s_rq.argc; };
            qmp.get_param_type = [](int idx) -> PARAM_TYPE {
                return (idx >= 0 && idx < s_rq.argc) ? PARAM_TYPE::NUMBER : PARAM_TYPE::NONE;
            };
            qmp.get_param_double = [](int idx) -> double {
                return (idx >= 0 && idx < s_rq.argc) ? s_rq.args[idx] : 0.0;
            };
            qmp.get_param_int = [](int idx) -> int {
                if (idx < 0 || idx >= s_rq.argc) return 0;
                double v = s_rq.args[idx];
                return (std::isfinite(v) && v >= -2147483648.0 && v <= 2147483647.0) ? static_cast<int>(std::llround(v)) : 0;
            };
            qmp.push_result_boolean = [](bool) { s_rq.has_tbl = false; };
            qmp.push_result_table_double = [](LPCSTR* keys, double* vals, int num) {
                s_rq.has_tbl = true;
                s_rq.out.clear();
                for (int i = 0; i < num; ++i) s_rq.out[keys[i]] = vals[i];
            };

            CHECK(pub_ref(1, 0.0, 1.0, 0) && pub_ref(2, 1.0, 0.0, 1),
                  "X02 publish_scene_light accepts separate main (reference=0) and reference (reference=1) slots");

            // get_scene_light(layer, scene_id, origin_frame, rendering_id, reference)
            s_rq = RefQuery{}; s_rq.argc = 5;
            s_rq.args[0] = 0.0; s_rq.args[1] = 77.0; s_rq.args[2] = 12.0; s_rq.args[3] = 0.0; s_rq.args[4] = 0.0;
            fn_get_reg(&qmp);
            const bool main_ok = s_rq.has_tbl && s_rq.out["b"] > 0.9 && s_rq.out["r"] < 0.1;

            s_rq = RefQuery{}; s_rq.argc = 5;
            s_rq.args[0] = 0.0; s_rq.args[1] = 77.0; s_rq.args[2] = 12.0; s_rq.args[3] = 0.0; s_rq.args[4] = 1.0;
            fn_get_reg(&qmp);
            const bool ref_ok = s_rq.has_tbl && s_rq.out["r"] > 0.9 && s_rq.out["b"] < 0.1;
            CHECK(main_ok && ref_ok,
                  "X02 get_scene_light isolates reference=0 and reference=1 script lights on identical (scene_id, timeline)");

            // Huge out-of-range finite doubles rejected without UB
            s_rq = RefQuery{}; s_rq.argc = 5;
            s_rq.args[0] = 0.0; s_rq.args[1] = 1e25; s_rq.args[2] = 1e25; s_rq.args[3] = 0.0; s_rq.args[4] = 0.0;
            fn_get_reg(&qmp);
            const bool light_oob_ok = !s_rq.has_tbl;
            s_rq = RefQuery{}; s_rq.argc = 4;
            s_rq.args[0] = 1e25; s_rq.args[1] = 1e25; s_rq.args[2] = 0.0; s_rq.args[3] = 0.0;
            fn_dcam_reg(&qmp);
            const bool dcam_oob_ok = !s_rq.has_tbl;
            CHECK(light_oob_ok && dcam_oob_ok,
                  "X02 get_scene_light & get_depth_camera reject out-of-range huge doubles safely");

            clr_ref(1);
            clr_ref(2);
        }

        // 5) Malformed OBJ / GLB / PMX / EXR loader hardening (zero crashes, zero OOM, zero NaNs)
        {
            wchar_t t_root[MAX_PATH] = {};
            GetTempPathW(MAX_PATH, t_root);
            std::wstring mdir = std::wstring(t_root) + L"aul2box_malformed_" + std::to_wstring(GetCurrentProcessId());
            CreateDirectoryW(mdir.c_str(), nullptr);
            auto to_utf8 = [](const std::wstring& ws) -> std::string {
                int n = WideCharToMultiByte(CP_UTF8, 0, ws.c_str(), -1, nullptr, 0, nullptr, nullptr);
                if (n <= 1) return {};
                std::string s(static_cast<size_t>(n - 1), '\0');
                WideCharToMultiByte(CP_UTF8, 0, ws.c_str(), -1, s.data(), n, nullptr, nullptr);
                return s;
            };

            // 5a. OBJ with zero-length vn, mixed face without vn, and OOB negative index
            std::wstring bad_obj = mdir + L"\\degenerate.obj";
            const char* obj_src =
                "v 0 0 0\nv 1 0 0\nv 0 1 0\nv 1 1 0\n"
                "vn 0 0 0\n"
                "f 1//1 2//1 3//1\n"
                "f 2 4 3\n"
                "f -999 -998 -997\n";
            write_binary_w(bad_obj, obj_src, std::strlen(obj_src));
            g_call = MockModCall{};
            g_call.str_arg0 = to_utf8(bad_obj);
            fn_preload(&mp);
            const bool obj_loaded = g_call.res_bool;
            g_active_tex = tex_256.Get();
            g_call = MockModCall{};
            g_call.arg0_is_table = true;
            g_call.tbl_num["model_type"] = 4.0;
            g_call.tbl_str["model_path"] = to_utf8(bad_obj);
            g_call.tbl_num["cam_dist"]   = 3.5;
            fn_prep(&mp);
            disp_tok_track->value = static_cast<double>(g_call.res_int);
            const bool obj_drawn = f_disp->func_proc_video(&fpv256);
            auto st_obj = analyze_frame(readback_fp16(raw_ctx, tex_256.Get(), stg_256.Get(), kSW, kSH));
            CHECK(obj_loaded && obj_drawn && st_obj.non_finite == 0,
                  "X02 OBJ with zero-length vn, mixed normals, and OOB negative face loads & renders with 0 NaNs");

            // 5b. GLB with overflowing accessor byteOffset
            std::wstring bad_glb = mdir + L"\\overflow.glb";
            std::string bad_json =
                "{\"asset\":{\"version\":\"2.0\"},\"buffers\":[{\"byteLength\":16}],"
                "\"bufferViews\":[{\"buffer\":0,\"byteOffset\":2147483640,\"byteLength\":16}],"
                "\"accessors\":[{\"bufferView\":0,\"byteOffset\":2147483640,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"}],"
                "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0}}]}],\"nodes\":[{\"mesh\":0}]}";
            while ((bad_json.size() & 3u) != 0u) bad_json.push_back(' ');
            std::vector<uint8_t> glb_bytes;
            auto put32 = [&](uint32_t v) {
                const auto* b = reinterpret_cast<const uint8_t*>(&v);
                glb_bytes.insert(glb_bytes.end(), b, b + 4);
            };
            put32(0x46546C67u); put32(2u); put32(static_cast<uint32_t>(12u + 8u + bad_json.size() + 8u + 16u));
            put32(static_cast<uint32_t>(bad_json.size())); put32(0x4E4F534Au);
            glb_bytes.insert(glb_bytes.end(), bad_json.begin(), bad_json.end());
            put32(16u); put32(0x004E4942u);
            glb_bytes.resize(glb_bytes.size() + 16u, 0);
            write_binary_w(bad_glb, glb_bytes.data(), glb_bytes.size());
            g_call = MockModCall{};
            g_call.str_arg0 = to_utf8(bad_glb);
            fn_preload(&mp);
            CHECK(!g_call.res_bool, "X02 GLB with overflowing accessor byteOffset is safely rejected");

            // 5c. PMX v2.0 with 3 valid vertices + 1 morph declaring 3M deltas on a tiny file (must skip morph without OOM)
            std::wstring bad_pmx = mdir + L"\\oom_morph.pmx";
            std::vector<uint8_t> pmx;
            auto pmx_put = [&](const void* src, size_t n) {
                const auto* p = static_cast<const uint8_t*>(src);
                pmx.insert(pmx.end(), p, p + n);
            };
            auto pmx_i32 = [&](int32_t v) { pmx_put(&v, 4); };
            auto pmx_f32 = [&](float v) { pmx_put(&v, 4); };
            pmx_put("PMX ", 4); pmx_f32(2.0f);
            const uint8_t hdr[9] = { 8, 1, 0, 1, 1, 1, 1, 1, 1 }; // UTF-8, 0 addUV, 1-byte indices
            pmx_put(hdr, 9);
            for (int i = 0; i < 4; ++i) pmx_i32(0); // model name/comment strings
            pmx_i32(3); // 3 vertices
            const float vpos[3][3] = { {0,0,0}, {1,0,0}, {0,1,0} };
            for (int vi = 0; vi < 3; ++vi) {
                pmx_f32(vpos[vi][0]); pmx_f32(vpos[vi][1]); pmx_f32(vpos[vi][2]);
                pmx_f32(0.0f); pmx_f32(0.0f); pmx_f32(1.0f); // normal
                pmx_f32(0.0f); pmx_f32(0.0f); // uv
                pmx.push_back(0); // BDEF1
                pmx.push_back(0); // bone 0 (1-byte)
                pmx_f32(1.0f); // edge scale
            }
            pmx_i32(3); // 3 indices
            pmx.push_back(0); pmx.push_back(1); pmx.push_back(2);
            pmx_i32(0); // 0 textures
            pmx_i32(0); // 0 materials
            pmx_i32(0); // 0 bones
            pmx_i32(1); // 1 morph
            pmx_i32(0); pmx_i32(0); // morph jp/en names
            pmx.push_back(0); // panel
            pmx.push_back(1); // vertex morph type
            pmx_i32(3000000); // malicious elem_cnt = 3M (> remaining bytes)
            write_binary_w(bad_pmx, pmx.data(), pmx.size());
            g_call = MockModCall{};
            g_call.str_arg0 = to_utf8(bad_pmx);
            fn_preload(&mp);
            const bool pmx_ok = g_call.res_bool;
            g_call = MockModCall{};
            g_call.str_arg0 = to_utf8(bad_pmx);
            fn_info(&mp);
            CHECK(pmx_ok && g_call.res_table_int["morph_count"] == 0,
                  "X02 PMX with truncated 3M-delta morph skips malformed morph cleanly without OOM");

            // 5d. Malformed OpenEXR with truncated chlist / extreme y0 (must fallback without crash/NaN)
            std::wstring bad_exr = mdir + L"\\corrupt.exr";
            const uint8_t exr_hdr[] = {
                0x76, 0x2F, 0x31, 0x01, 0x02, 0x00, 0x00, 0x00, // magic + v2 scanline
                'c','h','a','n','n','e','l','s', 0, 'c','h','l','i','s','t', 0,
                0x40, 0x00, 0x00, 0x00, // attr size 64 (truncated!)
                'R', 0, 1, 0, 0, 0, 0, 0, 0, 0
            };
            write_binary_w(bad_exr, exr_hdr, sizeof(exr_hdr));
            g_active_tex = tex_256.Get();
            g_call = MockModCall{};
            g_call.arg0_is_table = true;
            g_call.tbl_num["model_type"] = 0.0;
            g_call.tbl_str["hdri_path"]  = to_utf8(bad_exr);
            g_call.tbl_num["cam_dist"]   = 3.4;
            fn_prep(&mp);
            disp_tok_track->value = static_cast<double>(g_call.res_int);
            const bool exr_ok = f_disp->func_proc_video(&fpv256);
            auto st_exr = analyze_frame(readback_fp16(raw_ctx, tex_256.Get(), stg_256.Get(), kSW, kSH));
            CHECK(exr_ok && st_exr.non_finite == 0,
                  "X02 Malformed truncated OpenEXR HDRI safely falls back without crash or NaN");

            DeleteFileW(bad_obj.c_str());
            DeleteFileW(bad_glb.c_str());
            DeleteFileW(bad_pmx.c_str());
            DeleteFileW(bad_exr.c_str());
            RemoveDirectoryW(mdir.c_str());
        }
    }

    // 10. ClearCache + Teardown + D3D11 Debug Layer & Zero COM Leak Verification
    {
        g_call = MockModCall{};
        fn_caps(&mp);
        int vram_before   = g_call.res_table_int["vram_used_kb"];
        int models_before = g_call.res_table_int["cached_models"];
        std::printf("  [INFO] Before ClearCache: vram_used_kb=%d KB, cached_models=%d\n", vram_before, models_before);
        CHECK(vram_before > 0 && models_before >= 4, "VRAM & GPU model cache populated prior to clear_cache");

        g_host_state.clear_cache_fn(nullptr);

        g_call = MockModCall{};
        fn_caps(&mp);
        int vram_after   = g_call.res_table_int["vram_used_kb"];
        int models_after = g_call.res_table_int["cached_models"];
        std::printf("  [INFO] After ClearCache : vram_used_kb=%d KB, cached_models=%d\n", vram_after, models_after);
        CHECK(vram_after == 0 && models_after == 0 && fn_depth() == nullptr && fn_normal() == nullptr,
              "clear_cache deterministically freed 100% of VRAM, models, IBL, depth & normal SRVs");

        Aul2AovMeta cleared_d{}, cleared_n{};
        cleared_d.struct_size = sizeof(cleared_d);
        cleared_n.struct_size = sizeof(cleared_n);
        CHECK(!fn_meta(aul2box_bus::kAovChannelDepth, &cleared_d) &&
              !fn_meta(aul2box_bus::kAovChannelNormal, &cleared_n),
              "X02 Aul2Box_GetAovMeta returns false after clear_cache eviction");

        fn_uninit();
        FreeLibrary(hmod);
        hmod = nullptr;

        g_active_tex = nullptr;
        tex_256.Reset();
        stg_256.Reset();
        raw_ctx->ClearState();
        raw_ctx->Flush();

        if (test_device.debug_layer) {
            ComPtr<ID3D11InfoQueue> iq;
            if (SUCCEEDED(raw_dev->QueryInterface(IID_PPV_ARGS(iq.GetAddressOf())))) {
                UINT64 msg_cnt = iq->GetNumStoredMessages();
                UINT64 err_warn = 0;
                for (UINT64 m = 0; m < msg_cnt; ++m) {
                    SIZE_T sz = 0;
                    iq->GetMessage(m, nullptr, &sz);
                    if (sz > 0) {
                        std::vector<uint8_t> buf(sz);
                        auto* msg = reinterpret_cast<D3D11_MESSAGE*>(buf.data());
                        if (SUCCEEDED(iq->GetMessage(m, msg, &sz))) {
                            if (msg->Severity <= D3D11_MESSAGE_SEVERITY_WARNING) {
                                std::printf("  [D3D11_DEBUG] sev=%d id=%d: %s\n",
                                            static_cast<int>(msg->Severity),
                                            static_cast<int>(msg->ID),
                                            msg->pDescription);
                                ++err_warn;
                            }
                        }
                    }
                }
                CHECK(err_warn == 0, "D3D11 Debug Layer reported 0 errors and 0 warnings");
            }
        }

        ULONG ctx_rc = test_device.context.Reset();
        raw_ctx = nullptr;
        ULONG dev_rc = test_device.device.Reset();
        raw_dev = nullptr;
        std::printf("  [INFO] Final Release refcounts: ctx_rc=%lu, dev_rc=%lu\n",
                    static_cast<unsigned long>(ctx_rc), static_cast<unsigned long>(dev_rc));
        CHECK(ctx_rc == 0 && dev_rc == 0, "ZERO COM LEAKS verified (ctx_rc == 0 && dev_rc == 0)");
    }

    std::printf("\n=== Mesh3D v1.0.0 Verification Complete: %d failure(s) ===\n", g_failures);
    return (g_failures == 0) ? 0 : 1;
}
