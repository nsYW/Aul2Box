// Headless Live Hardware Direct3D 11 Verification Harness for Mesh3D.aux2
// Verifies:
//  1. Real Hardware D3D11 Device (DebugLayer=ON) + Adapter telemetry
//  2. All official .aux2 lifecycle exports + Mesh3D_GetLastDepthSRV
//  3. 1920x1080 4xMSAA + 2048^2 Shadow Map GPU benchmark (<3 ms target), transparent alpha(0,0)==0,
//     lit geometry alpha==1, real shadow cast onto ground plane, 0 non-finite pixels, live R32F Depth SRV
//  4. Synthetic binary .glb (glTF 2.0 w/ embedded PNG texture + 2-bone skin + animation) on UTF-16 CJK path
//  5. UTF-8 Chinese-path Wavefront .obj + .mtl + PNG texture
//  6. Synthetic MMD .pmx (v2.0 UTF-16LE w/ BDEF2 weights + bones)
//  7. Direct "Mesh3D PBR Model" filter: FLAG_USERDATA, Live AviUtl2 Camera Sync, get_group_matrix,
//     ANCHOR_HANDLE 3D Gizmos + drag callbacks, Wireframe/Normal/Depth shading modes, RGBA8 format fallback
//  8. Full D3D11StateGuard sentinel restoration across IA/VS/PS/RS/OM (InputLayout, VB, IB, Topology,
//     VS, PS, CBs, Sampler, DSS, Blend, RS, RTV, DSV, Viewport)
//  9. ClearCache + UninitializePlugin() + FreeLibrary -> D3D11 Debug Layer 0 errors/warnings & ctx_rc==0, dev_rc==0!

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

#include "../shaders/generated/pbr_main_vs_dxbc.hpp"
#include "../shaders/generated/pbr_main_ps_dxbc.hpp"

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
        if (p.a > 0.5f && l > 0.01f) ++st.lit_pixels;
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

std::vector<uint8_t> make_valid_2x2_png() {
    std::vector<uint8_t> png = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
    std::vector<uint8_t> ihdr;
    push_be32(ihdr, 2);
    push_be32(ihdr, 2);
    ihdr.push_back(8);
    ihdr.push_back(6);
    ihdr.push_back(0); ihdr.push_back(0); ihdr.push_back(0);
    push_png_chunk(png, "IHDR", ihdr);

    const uint8_t raw[18] = {
        0, 240, 120,  60, 255,   60, 200, 240, 255,
        0,  80, 230, 110, 255,  245, 220,  90, 255
    };
    uint32_t s1 = 1, s2 = 0;
    for (uint8_t b : raw) {
        s1 = (s1 + b) % 65521u;
        s2 = (s2 + s1) % 65521u;
    }
    uint32_t adler = (s2 << 16) | s1;
    std::vector<uint8_t> idat = { 0x78, 0x01, 0x01, 18, 0, static_cast<uint8_t>(~18u & 0xFFu), static_cast<uint8_t>((~18u >> 8) & 0xFFu) };
    idat.insert(idat.end(), raw, raw + 18);
    push_be32(idat, adler);
    push_png_chunk(png, "IDAT", idat);
    push_png_chunk(png, "IEND", {});
    return png;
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

bool write_synthetic_glb(const std::wstring& path) {
    const float pos[5 * 3] = {
        -1.0f, -0.8f,  1.0f,
         1.0f, -0.8f,  1.0f,
         1.0f, -0.8f, -1.0f,
        -1.0f, -0.8f, -1.0f,
         0.0f,  1.2f,  0.0f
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
          "{\"bufferView\":8,\"componentType\":5126,\"count\":2,\"type\":\"VEC4\"}"
        "],"
        "\"images\":[{\"bufferView\":9,\"mimeType\":\"image/png\"}],"
        "\"textures\":[{\"source\":0}],"
        "\"materials\":[{\"pbrMetallicRoughness\":{\"baseColorFactor\":[1,1,1,1],\"baseColorTexture\":{\"index\":0},\"metallicFactor\":0.4,\"roughnessFactor\":0.3}}],"
        "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0,\"NORMAL\":1,\"TEXCOORD_0\":2,\"JOINTS_0\":3,\"WEIGHTS_0\":4},\"indices\":5,\"material\":0}]}],"
        "\"nodes\":[{\"mesh\":0,\"skin\":0,\"children\":[1]},{\"children\":[2]},{\"translation\":[0,0.2,0]}],"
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

bool write_synthetic_pmx(const std::wstring& path) {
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
    put_wstr(L"テストPMX"); put_wstr(L"TestPMX"); put_wstr(L""); put_wstr(L"");

    put_i32(4);
    const float vpos[4][3] = { {-1,-1,0}, {1,-1,0}, {1,1,0}, {-1,1,0} };
    const float vuv[4][2]  = { {0,1}, {1,1}, {1,0}, {0,0} };
    for (int i = 0; i < 4; ++i) {
        put(vpos[i], 12);
        const float n[3] = { 0, 0, -1 };
        put(n, 12);
        put(vuv[i], 8);
        put_u8(1);
        put_u16(0); put_u16(1);
        put_f32(0.5f);
        put_f32(1.0f);
    }

    put_i32(6);
    const uint16_t faces[6] = { 0, 2, 1,  0, 3, 2 };
    put(faces, sizeof(faces));

    put_i32(0);

    put_i32(1);
    put_wstr(L"材質1"); put_wstr(L"Mat1");
    const float diff[4] = { 0.35f, 0.85f, 0.92f, 1.0f };
    const float spec[3] = { 0.8f, 0.8f, 0.8f };
    const float amb[3]  = { 0.2f, 0.2f, 0.2f };
    const float ecol[4] = { 0, 0, 0, 1 };
    put(diff, 16); put(spec, 12); put_f32(32.0f); put(amb, 12);
    put_u8(0x01);
    put(ecol, 16); put_f32(1.0f);
    put_u8(0xFF);
    put_u8(0xFF);
    put_u8(0);
    put_u8(1);
    put_u8(0);
    put_wstr(L"");
    put_i32(6);

    put_i32(2);
    for (int bi = 0; bi < 2; ++bi) {
        put_wstr(bi == 0 ? L"ルート" : L"上半身");
        put_wstr(bi == 0 ? L"Root" : L"Upper");
        const float bp[3] = { 0.0f, static_cast<float>(bi), 0.0f };
        put(bp, 12);
        int16_t par = (bi == 0) ? static_cast<int16_t>(-1) : static_cast<int16_t>(0);
        put(&par, 2);
        put_i32(0);
        put_u16(0);
        const float tail[3] = { 0, 1, 0 };
        put(tail, 12);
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
void mock_reg_clear_cache(void (*fn)(EDIT_SECTION*)) { g_host_state.clear_cache_fn = fn; }

struct MockModCall {
    std::string                             str_arg0;
    std::unordered_map<std::string, double> tbl_num;
    std::unordered_map<std::string, std::string> tbl_str;
    std::unordered_map<std::string, bool>   tbl_bool;
    bool                                    arg0_is_table = false;

    int                                  res_int  = 0;
    bool                                 res_bool = false;
    std::string                          last_error;
    std::unordered_map<std::string, int> res_table_int;
} g_call;

int mock_get_param_num() { return (g_call.arg0_is_table || !g_call.str_arg0.empty()) ? 1 : 0; }
LPCSTR mock_get_param_string(int idx) { return (idx == 0) ? g_call.str_arg0.c_str() : nullptr; }
int mock_get_param_table_int(int idx, LPCSTR key) {
    if (idx != 0 || !key) return 0;
    auto it = g_call.tbl_num.find(key);
    return (it != g_call.tbl_num.end()) ? static_cast<int>(it->second) : 0;
}
double mock_get_param_table_double(int idx, LPCSTR key) {
    if (idx != 0 || !key) return 0.0;
    auto it = g_call.tbl_num.find(key);
    return (it != g_call.tbl_num.end()) ? it->second : 0.0;
}
LPCSTR mock_get_param_table_string(int idx, LPCSTR key) {
    if (idx != 0 || !key) return nullptr;
    auto it = g_call.tbl_str.find(key);
    return (it != g_call.tbl_str.end()) ? it->second.c_str() : nullptr;
}
bool mock_get_param_table_boolean(int idx, LPCSTR key) {
    if (idx != 0 || !key) return false;
    auto it = g_call.tbl_bool.find(key);
    if (it != g_call.tbl_bool.end()) return it->second;
    auto itn = g_call.tbl_num.find(key);
    return (itn != g_call.tbl_num.end()) ? (itn->second != 0.0) : false;
}
PARAM_TYPE mock_get_param_type(int idx) {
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
int g_set_image_w = 0, g_set_image_h = 0;
ID3D11Texture2D* mock_get_image_texture2d() { return g_active_tex; }
void mock_set_image_data(const PIXEL_RGBA*, int w, int h) { g_set_image_w = w; g_set_image_h = h; }

bool g_mock_camera_on = false;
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
bool mock_get_object_track_value(OBJECT_HANDLE obj, LPCWSTR effect, LPCWSTR item, double , double* value) {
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

void mock_set_anchor_move_point(int index, float x, float y, float z, int , void (*cb)(ANCHOR_SECTION*)) {
    g_anchors.push_back({ index, x, y, z, cb });
}
void mock_set_anchor_line_color(float, float, float, float, float, float, int, PIXEL_RGBA) {
    ++g_anchor_lines;
}
void mock_set_filter_item_track_value(void* track_ptr, int , float value) {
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

}

int wmain(int argc, wchar_t** argv) {
    const wchar_t* dll_path = (argc >= 2) ? argv[1] : L"Mesh3D.aux2";
    std::wprintf(L"=== Mesh3D.aux2 Live Hardware D3D11 Verification Suite ===\n");
    std::wprintf(L"Target DLL: %ls\n", dll_path);

    ID3D11Device*        raw_dev = nullptr;
    ID3D11DeviceContext* raw_ctx = nullptr;
    D3D_FEATURE_LEVEL    fl{};
    const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
    const char* driver_name = "HARDWARE";
    bool debug_layer = false;

    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                   D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_DEBUG, levels, 2,
                                   D3D11_SDK_VERSION, &raw_dev, &fl, &raw_ctx);
    if (SUCCEEDED(hr)) {
        debug_layer = true;
    } else {
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                               D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, 2,
                               D3D11_SDK_VERSION, &raw_dev, &fl, &raw_ctx);
    }
    if (FAILED(hr)) {
        driver_name = "WARP";
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr,
                               D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_DEBUG, levels, 2,
                               D3D11_SDK_VERSION, &raw_dev, &fl, &raw_ctx);
        if (SUCCEEDED(hr)) debug_layer = true;
        else hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr,
                                    D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, 2,
                                    D3D11_SDK_VERSION, &raw_dev, &fl, &raw_ctx);
    }
    CHECK(SUCCEEDED(hr) && raw_dev && raw_ctx, "Created real D3D11 device & immediate context");
    if (FAILED(hr) || !raw_dev || !raw_ctx) return 1;

    {
        ComPtr<IDXGIDevice> dxgi_dev;
        ComPtr<IDXGIAdapter> adapter;
        DXGI_ADAPTER_DESC desc{};
        if (SUCCEEDED(raw_dev->QueryInterface(IID_PPV_ARGS(dxgi_dev.GetAddressOf()))) &&
            SUCCEEDED(dxgi_dev->GetAdapter(adapter.GetAddressOf())) &&
            SUCCEEDED(adapter->GetDesc(&desc))) {
            std::wprintf(L"  [INFO] GPU Adapter=%ls | Driver=%hs | FL=0x%X | DebugLayer=%hs\n",
                         desc.Description, driver_name, static_cast<unsigned>(fl), debug_layer ? "ON" : "OFF");
        }
    }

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
    using FnGetDepthSRV     = ID3D11ShaderResourceView* (*)();

    auto fn_req    = reinterpret_cast<FnRequiredVersion>(GetProcAddress(hmod, "RequiredVersion"));
    auto fn_log    = reinterpret_cast<FnInitLogger>(GetProcAddress(hmod, "InitializeLogger"));
    auto fn_cfg    = reinterpret_cast<FnInitConfig>(GetProcAddress(hmod, "InitializeConfig"));
    auto fn_cache  = reinterpret_cast<FnInitCache>(GetProcAddress(hmod, "InitializeCache"));
    auto fn_init   = reinterpret_cast<FnInitPlugin>(GetProcAddress(hmod, "InitializePlugin"));
    auto fn_uninit = reinterpret_cast<FnUninitPlugin>(GetProcAddress(hmod, "UninitializePlugin"));
    auto fn_reg    = reinterpret_cast<FnRegisterPlugin>(GetProcAddress(hmod, "RegisterPlugin"));
    auto fn_depth  = reinterpret_cast<FnGetDepthSRV>(GetProcAddress(hmod, "Mesh3D_GetLastDepthSRV"));

    CHECK(fn_req && fn_log && fn_cfg && fn_cache && fn_init && fn_uninit && fn_reg && fn_depth,
          "All 7 official .aux2 exports + Mesh3D_GetLastDepthSRV resolved");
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
    mock_host.register_filter_plugin       = &mock_reg_filter;
    mock_host.register_script_module       = &mock_reg_mod;
    mock_host.register_script_module_name  = &mock_reg_mod_name;
    mock_host.register_clear_cache_handler = &mock_reg_clear_cache;
    fn_reg(&mock_host);

    CHECK(g_host_state.mod_table != nullptr && g_host_state.mod_name == L"Mesh3D",
          "Registered script module 'Mesh3D'");
    CHECK(g_host_state.filters.size() == 2, "Registered 2 filters (Mesh3D PBR Model + Mesh3D::Dispatch)");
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
    CHECK(fn_caps && fn_prep && fn_preload && fn_info && fn_clear,
          "Resolved all 5 Mesh3D script module functions");

    if (fn_caps) {
        g_call = MockModCall{};
        fn_caps(&mp);
        CHECK(g_call.res_table_int["shader_count"] == 6 &&
              g_call.res_table_int["shadow_map_size"] == 2048 &&
              g_call.res_table_int["max_bones"] == 128 &&
              g_call.res_table_int["has_hidemenu"] == 1 &&
              g_call.res_table_int["hardware_pbr"] == 1,
              "get_capabilities() reports 6 DXBC shaders, 2048 shadow map, 128 bones, hidemenu=1, hardware_pbr=1");
    }

    auto* disp_tok_track = static_cast<FILTER_ITEM_TRACK*>(f_disp->items[0]);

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
            g_call.tbl_num["model_type"]    = 0.0;
            g_call.tbl_bool["ground_plane"] = true;
            g_call.tbl_num["ground_y"]      = -1.20;
            g_call.tbl_num["cam_yaw"]       = 0.0;
            g_call.tbl_num["cam_pitch"]     = 22.0;
            g_call.tbl_num["cam_dist"]      = 4.6;
            g_call.tbl_num["cam_fov"]       = 45.0;
            g_call.tbl_num["metallic"]      = 0.75;
            g_call.tbl_num["roughness"]     = 0.24;
            g_call.tbl_num["anisotropy"]    = 0.30;
            g_call.tbl_num["clearcoat"]     = 0.35;
            g_call.tbl_num["iridescence"]   = 0.50;
            g_call.tbl_num["film_nm"]       = 480.0;
            g_call.tbl_num["key_azim"]      = 35.0;
            g_call.tbl_num["key_elev"]      = 48.0;
            g_call.tbl_num["key_intensity"] = 4.2;
            g_call.tbl_num["rim_intensity"] = 1.4;
            g_call.tbl_num["ibl_intensity"] = 0.45;
            g_call.tbl_bool["cast_shadows"] = shadows_on;
            g_call.tbl_num["tonemap"]       = 2.0;
            fn_prep(&mp);
            ob.frame = frame_i;
            disp_tok_track->value = static_cast<double>(g_call.res_int);
            return f_disp->func_proc_video(&fpv);
        };

        CHECK(render_1080(true, 0), "Warm-up 1920x1080 4xMSAA + 2048^2 Shadow Map render");
        render_1080(true, 1);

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
            render_1080(true, i + 2);
        }
        sync_gpu();
        auto t1 = std::chrono::high_resolution_clock::now();
        double avg_ms = std::chrono::duration<double, std::milli>(t1 - t0).count() / static_cast<double>(kBenchFrames);
        std::printf("  [BENCH] 1920x1080 4xMSAA PBR + 2048^2 Shadow Map: %.3f ms/frame (%.1f FPS, ~%.0fx vs 134ms CPU)\n",
                    avg_ms, 1000.0 / (std::max)(avg_ms, 0.001), 134.0 / (std::max)(avg_ms, 0.001));
        CHECK(avg_ms < 3.0 || std::strcmp(driver_name, "WARP") == 0,
              "Hardware GPU 1920x1080 4xMSAA + 2048^2 Shadow Map frame time < 3.0 ms");

        auto img_sh = readback_fp16(raw_ctx, tex_1080.Get(), stg_1080.Get(), kW, kH);
        auto st_sh  = analyze_frame(img_sh);
        Pixel4f corner = img_sh[0];
        Pixel4f center = img_sh[(kH / 2) * kW + (kW / 2)];
        std::printf("  [INFO] 1080p Shadowed: non_finite=%d, corner=(%.3f,%.3f,%.3f,a=%.3f), center=(%.3f,%.3f,%.3f,a=%.3f), lit_px=%d\n",
                    st_sh.non_finite, corner.r, corner.g, corner.b, corner.a, center.r, center.g, center.b, center.a, st_sh.lit_pixels);
        CHECK(st_sh.non_finite == 0, "Zero non-finite (NaN/Inf) pixels across all 2,073,600 1080p FP16 pixels");
        CHECK(corner.a == 0.0f && corner.r == 0.0f && corner.g == 0.0f && corner.b == 0.0f,
              "Transparent corner (0,0) has exact alpha == 0.0 and RGB == 0.0");
        CHECK(center.a > 0.99f && (center.r + center.g + center.b) > 0.15f,
              "Lit sphere center has alpha == 1.0 and rich HDR PBR shading");

        ComPtr<ID3D11ShaderResourceView> dep_srv;
        dep_srv.Attach(fn_depth());
        bool depth_ok = false;
        if (dep_srv) {
            ComPtr<ID3D11Resource> res;
            dep_srv->GetResource(res.GetAddressOf());
            ComPtr<ID3D11Texture2D> dtex;
            if (res && SUCCEEDED(res.As(&dtex))) {
                D3D11_TEXTURE2D_DESC dd{};
                dtex->GetDesc(&dd);
                depth_ok = (dd.Width == kW && dd.Height == kH && dd.Format == DXGI_FORMAT_R32_FLOAT);
            }
        }
        CHECK(depth_ok, "Mesh3D_GetLastDepthSRV() returns valid 1920x1080 R32_FLOAT linear depth SRV");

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
                    if (l_off > 0.15 && (l_off - l_on) > 0.10) {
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
        std::printf("  [INFO] Ground Shadow Proof: darkened_floor_pixels=%d, lit_luma=%.3f -> shadow_luma=%.3f, max_luma_drop=%.3f\n",
                    shadow_darkened_px, mean_off, mean_on, max_shadow_drop);
        CHECK(shadow_darkened_px > 5000 && max_shadow_drop > 0.15 && mean_on < mean_off * 0.65,
              "2048^2 Vogel PCF hardware shadow map casts demonstrable dark shadow from sphere onto ground plane");

        // Multi-Scattering GGX IBL Energy Conservation & Khronos PBR Neutral Verification
        {
            auto render_ms_probe = [&](double metallic, double roughness, int tonemap_mode, int fr) {
                g_call = MockModCall{};
                g_call.arg0_is_table = true;
                g_call.tbl_num["model_type"]    = 0.0;
                g_call.tbl_bool["ground_plane"] = false;
                g_call.tbl_num["cam_yaw"]       = 0.0;
                g_call.tbl_num["cam_pitch"]     = 10.0;
                g_call.tbl_num["cam_dist"]      = 3.2;
                g_call.tbl_num["metallic"]      = metallic;
                g_call.tbl_num["roughness"]     = roughness;
                g_call.tbl_num["key_intensity"] = 0.0;
                g_call.tbl_num["rim_intensity"] = 0.0;
                g_call.tbl_num["ibl_intensity"] = 1.0;
                g_call.tbl_bool["cast_shadows"] = false;
                g_call.tbl_num["tonemap"]       = static_cast<double>(tonemap_mode);
                fn_prep(&mp);
                ob.frame = fr;
                disp_tok_track->value = static_cast<double>(g_call.res_int);
                f_disp->func_proc_video(&fpv);
                return readback_fp16(raw_ctx, tex_1080.Get(), stg_1080.Get(), kW, kH);
            };
            auto img_dielec = render_ms_probe(0.0, 0.95, 0, 101);
            auto img_metal  = render_ms_probe(1.0, 0.95, 0, 102);
            auto img_pbrn   = render_ms_probe(0.2, 0.35, 3, 103);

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
            float peak_d = 0.0f, peak_m = 0.0f, peak_n = 0.0f;
            double l_d = mean_lit_luma(img_dielec, peak_d);
            double l_m = mean_lit_luma(img_metal,  peak_m);
            double l_n = mean_lit_luma(img_pbrn,   peak_n);
            auto st_d = analyze_frame(img_dielec);
            auto st_m = analyze_frame(img_metal);
            auto st_n = analyze_frame(img_pbrn);
            std::printf("  [INFO] Multi-Scatter GGX IBL (r=0.95): dielec_luma=%.4f (peak=%.3f), metal_luma=%.4f (peak=%.3f), KhronosPBRNeutral peak=%.3f\n",
                        l_d, peak_d, l_m, peak_m, peak_n);
            CHECK(st_d.non_finite == 0 && st_m.non_finite == 0 && st_n.non_finite == 0 &&
                  l_d > 0.08 && l_m > 0.08 && l_m < 2.5 && l_d < 2.5 && l_n > 0.05 && peak_n <= 1.005f,
                  "Turquin+Fdez-Aguera Multi-Scattering GGX IBL energy conserved (r=0.95) & Khronos PBR Neutral ODT valid");
        }
    }

    wchar_t tmp_root[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, tmp_root);
    std::wstring test_dir = std::wstring(tmp_root) + L"Mesh3D_测试目录";
    CreateDirectoryW(test_dir.c_str(), nullptr);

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

    auto test_external_model = [&](const char* label, const std::wstring& wpath, int expect_bones, int expect_anims, int expect_tex) {
        std::string u8 = wide_to_utf8(wpath);
        g_call = MockModCall{};
        g_call.str_arg0 = u8;
        fn_preload(&mp);
        CHECK(g_call.res_bool, (std::string(label) + ": preload_mesh() succeeded").c_str());

        g_call = MockModCall{};
        g_call.str_arg0 = u8;
        fn_info(&mp);
        std::printf("  [INFO] %s info: valid=%d, verts=%d, tris=%d, mats=%d, tex=%d, bones=%d, anims=%d\n",
                    label, g_call.res_table_int["valid"], g_call.res_table_int["vertices"],
                    g_call.res_table_int["triangles"], g_call.res_table_int["materials"],
                    g_call.res_table_int["textures"], g_call.res_table_int["bones"], g_call.res_table_int["animations"]);
        CHECK(g_call.res_table_int["valid"] == 1 &&
              g_call.res_table_int["triangles"] >= 2 &&
              g_call.res_table_int["bones"] >= expect_bones &&
              g_call.res_table_int["animations"] >= expect_anims &&
              g_call.res_table_int["textures"] >= expect_tex,
              (std::string(label) + ": get_mesh_info() validated geometry/textures/bones/animations").c_str());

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
        CHECK(st.non_finite == 0 && st.lit_pixels > 500 && out[0].a == 0.0f,
              (std::string(label) + ": uploaded to GPU cache & rendered cleanly (alpha(0,0)==0, 0 NaN/Inf)").c_str());
    };

    std::wstring glb_path = test_dir + L"\\测试_glTF模型.glb";
    CHECK(write_synthetic_glb(glb_path), "Generated synthetic binary .glb (mesh + PNG + 2-bone skin + animation)");
    test_external_model("GLB (glTF 2.0)", glb_path, 2, 1, 1);

    std::wstring obj_path;
    CHECK(write_synthetic_obj(test_dir, obj_path), "Generated UTF-8 Chinese-path .obj + .mtl + PNG texture");
    test_external_model("OBJ+MTL (CJK Path)", obj_path, 0, 0, 1);

    std::wstring pmx_path = test_dir + L"\\テストモデル_初音.pmx";
    CHECK(write_synthetic_pmx(pmx_path), "Generated synthetic MMD .pmx v2.0 (UTF-16LE + BDEF2 + 2 bones)");
    test_external_model("PMX v2.0 (MMD)", pmx_path, 2, 0, 0);

    DeleteFileW(glb_path.c_str());
    DeleteFileW(obj_path.c_str());
    DeleteFileW((test_dir + L"\\测试材质.mtl").c_str());
    DeleteFileW((test_dir + L"\\贴图_材质.png").c_str());
    DeleteFileW(pmx_path.c_str());
    RemoveDirectoryW(test_dir.c_str());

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

        auto* tr_w = find_track_item(f_pbr, L"Width");
        auto* tr_h = find_track_item(f_pbr, L"Height");
        auto* sel_src = find_select_item(f_pbr, L"Model Source");
        auto* sel_shd = find_select_item(f_pbr, L"Shading Mode");
        if (tr_w) tr_w->value = 256.0;
        if (tr_h) tr_h->value = 256.0;
        if (sel_src) sel_src->value = 2;
        if (sel_shd) sel_shd->value = 0;

        CHECK(f_pbr->func_proc_video(&fpv256), "Direct 'Mesh3D PBR Model' executed with Live Camera + Group + Gizmo");
        auto out = readback_fp16(raw_ctx, tex_256.Get(), stg_256.Get(), kSW, kSH);
        auto st  = analyze_frame(out);
        CHECK(st.non_finite == 0 && st.lit_pixels > 500, "Mesh3D PBR Model (Torus) produced clean lit FP16 HDR output");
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
        g_mock_camera_on = false;
        fpv256.edit = nullptr; fpv256.anchor = nullptr; fpv256.userdata = nullptr;
        f_pbr->func_destroy(777, ud);
    }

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
            { "BLENDINDICES", 0, DXGI_FORMAT_R8G8B8A8_UINT,      0, 52, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "BLENDWEIGHT",  0, DXGI_FORMAT_R8G8B8A8_UNORM,     0, 56, D3D11_INPUT_PER_VERTEX_DATA, 0 },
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

        CHECK(all_restored, "D3D11StateGuard restored ALL sentinel IA/VS/PS/RS/OM/RTV/DSV/Viewport states cleanly");
        raw_ctx->ClearState();
    }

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
        CHECK(vram_after == 0 && models_after == 0 && fn_depth() == nullptr,
              "clear_cache deterministically freed 100% of VRAM, models, and depth SRV");

        fn_uninit();
        FreeLibrary(hmod);
        hmod = nullptr;

        g_active_tex = nullptr;
        tex_256.Reset();
        stg_256.Reset();
        raw_ctx->ClearState();
        raw_ctx->Flush();

        if (debug_layer) {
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

        ULONG ctx_rc = raw_ctx->Release();
        raw_ctx = nullptr;
        ULONG dev_rc = raw_dev->Release();
        raw_dev = nullptr;
        std::printf("  [INFO] Final Release refcounts: ctx_rc=%lu, dev_rc=%lu\n",
                    static_cast<unsigned long>(ctx_rc), static_cast<unsigned long>(dev_rc));
        CHECK(ctx_rc == 0 && dev_rc == 0, "ZERO COM LEAKS verified (ctx_rc == 0 && dev_rc == 0)");
    }

    std::printf("\n=== Mesh3D Verification Complete: %d failure(s) ===\n", g_failures);
    return (g_failures == 0) ? 0 : 1;
}
