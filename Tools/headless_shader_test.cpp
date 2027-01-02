// headless_shader_test.cpp — Self-Contained Headless D3D11 (HW / WARP) Visual Regression Runner
// Extracts and compiles 25+ flagship HLSL 5.0 pixel & compute shaders directly from Aul2Box's
// Script2 suite (@Aul2Box_Shader.anm2 and [Aul2Box_Pack]/*.{anm2,obj2}), executes them on a
// real Direct3D 11 device (Hardware or WARP, Debug Layer enabled when available) over a rich
// deterministic 128x128 RGBA16F synthetic test card (checkerboard + gradient + HDR hotspot +
// smooth premultiplied alpha disc), and asserts for every shader:
//   - Strict SM5.0 compile (D3DCOMPILE_ENABLE_STRICTNESS | WARNINGS_ARE_ERRORS | O3)
//   - 0 NaN / 0 Inf pixels across all R, G, B, A channels
//   - Valid non-blank dynamic range (non-zero lit pixels & non-constant signal)
//   - Alpha bounds & preservation (where applicable)
//   - 0 D3D11 Debug Layer warnings/errors (via ID3D11InfoQueue)
//   - 0 COM refcount leaks at teardown (ctx_rc == 0 && dev_rc == 0)
// Build (MSVC x64):
//   cl /nologo /std:c++20 /O2 /MT /EHsc /utf-8 /W4 /WX Tools\headless_shader_test.cpp ^
//      /Fe:headless_shader_test.exe /link d3d11.lib dxgi.lib d3dcompiler.lib
// Usage:
//   headless_shader_test.exe [--repo <path>] [--warp]

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

using Microsoft::WRL::ComPtr;
namespace fs = std::filesystem;

namespace {

constexpr uint32_t kTestW = 128u;
constexpr uint32_t kTestH = 128u;

// IEEE-754 binary32 -> binary16 conversion (handles normals, subnormals, clamps overflow cleanly)
uint16_t f32_to_f16(float f) noexcept {
    uint32_t x = 0;
    std::memcpy(&x, &f, sizeof(x));
    const uint32_t sign = (x >> 16) & 0x8000u;
    const uint32_t mant = x & 0x007FFFFFu;
    int exp = static_cast<int>((x >> 23) & 0xFFu) - 127 + 15;
    if (exp <= 0) {
        if (exp < -10) return static_cast<uint16_t>(sign);
        const uint32_t m = (mant | 0x00800000u) >> static_cast<uint32_t>(1 - exp);
        return static_cast<uint16_t>(sign | ((m + 0x00001000u) >> 13));
    }
    if (exp >= 31) {
        return static_cast<uint16_t>(sign | 0x7BFFu);
    }
    return static_cast<uint16_t>(sign | (static_cast<uint32_t>(exp) << 10) | ((mant + 0x00001000u) >> 13));
}

// Exact IEEE-754 binary16 -> binary32 conversion (preserves NaN and Inf for strict checking!)
float f16_to_f32(uint16_t h) noexcept {
    const uint32_t sign = static_cast<uint32_t>(h & 0x8000u) << 16;
    const uint32_t exp  = (h >> 10) & 0x1Fu;
    const uint32_t mant = h & 0x03FFu;
    uint32_t bits = 0;
    if (exp == 0u) {
        if (mant == 0u) {
            bits = sign;
        } else {
            uint32_t m = mant;
            int e = -14;
            while ((m & 0x0400u) == 0u) {
                m <<= 1;
                --e;
            }
            m &= 0x03FFu;
            bits = sign | (static_cast<uint32_t>(e + 127) << 23) | (m << 13);
        }
    } else if (exp == 31u) {
        bits = sign | 0x7F800000u | (mant << 13);
    } else {
        bits = sign | ((exp + 112u) << 23) | (mant << 13);
    }
    float out = 0.0f;
    std::memcpy(&out, &bits, sizeof(out));
    return out;
}

struct ShaderSource {
    std::string kind;   // "pixelshader" or "computeshader"
    std::string entry;
    std::string code;
};

bool read_file_utf8(const fs::path& p, std::string& out) {
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs.is_open()) return false;
    std::ostringstream oss;
    oss << ifs.rdbuf();
    out = oss.str();
    return true;
}

// Extract all --[=[pixelshader@name: ... ]=] and --[=[computeshader@name: ... ]=] blocks from a Script2 file.
void extract_script2_shaders(
    const std::string& text,
    std::unordered_map<std::string, ShaderSource>& out_map) {
    size_t pos = 0;
    const size_t n = text.size();
    while (pos < n) {
        const size_t start = text.find("--[", pos);
        if (start == std::string::npos) break;
        size_t eq_start = start + 3;
        size_t eq_end = eq_start;
        while (eq_end < n && text[eq_end] == '=') ++eq_end;
        if (eq_end >= n || text[eq_end] != '[') {
            pos = start + 3;
            continue;
        }
        const std::string eqs(eq_end - eq_start, '=');
        const size_t hdr_start = eq_end + 1;
        std::string kind;
        if (text.compare(hdr_start, 12, "pixelshader@") == 0) {
            kind = "pixelshader";
        } else if (text.compare(hdr_start, 14, "computeshader@") == 0) {
            kind = "computeshader";
        } else {
            pos = eq_end + 1;
            continue;
        }
        const size_t name_start = hdr_start + kind.size() + 1;
        size_t name_end = name_start;
        while (name_end < n &&
               ((text[name_end] >= 'a' && text[name_end] <= 'z') ||
                (text[name_end] >= 'A' && text[name_end] <= 'Z') ||
                (text[name_end] >= '0' && text[name_end] <= '9') ||
                text[name_end] == '_')) {
            ++name_end;
        }
        const std::string entry = text.substr(name_start, name_end - name_start);
        const size_t nl = text.find('\n', name_end);
        if (nl == std::string::npos) break;
        const std::string close_tok = "]" + eqs + "]";
        const size_t close_pos = text.find(close_tok, nl + 1);
        if (close_pos == std::string::npos) break;
        ShaderSource ss;
        ss.kind  = kind;
        ss.entry = entry;
        ss.code  = text.substr(nl + 1, close_pos - (nl + 1));
        out_map[entry] = std::move(ss);
        pos = close_pos + close_tok.size();
    }
}

struct ImageStats {
    uint64_t total_px     = 0;
    uint64_t nan_count    = 0;
    uint64_t inf_count    = 0;
    uint64_t lit_px       = 0;
    uint64_t alpha_pos_px = 0;
    double   min_rgb      = std::numeric_limits<double>::infinity();
    double   max_rgb      = -std::numeric_limits<double>::infinity();
    double   min_a        = std::numeric_limits<double>::infinity();
    double   max_a        = -std::numeric_limits<double>::infinity();
    double   sum_abs      = 0.0;
};

ImageStats analyze_fp16_buffer(const uint16_t* data, uint32_t w, uint32_t h, uint32_t row_pitch_bytes) {
    ImageStats st{};
    st.total_px = static_cast<uint64_t>(w) * static_cast<uint64_t>(h);
    const auto* base = reinterpret_cast<const uint8_t*>(data);
    for (uint32_t y = 0; y < h; ++y) {
        const auto* row = reinterpret_cast<const uint16_t*>(base + static_cast<size_t>(y) * row_pitch_bytes);
        for (uint32_t x = 0; x < w; ++x) {
            const float r = f16_to_f32(row[x * 4u + 0u]);
            const float g = f16_to_f32(row[x * 4u + 1u]);
            const float b = f16_to_f32(row[x * 4u + 2u]);
            const float a = f16_to_f32(row[x * 4u + 3u]);
            const float vals[4] = { r, g, b, a };
            bool bad = false;
            for (float v : vals) {
                if (std::isnan(v)) { ++st.nan_count; bad = true; }
                else if (std::isinf(v)) { ++st.inf_count; bad = true; }
            }
            if (bad) continue;

            const double mag = std::fabs(r) + std::fabs(g) + std::fabs(b);
            st.sum_abs += mag + std::fabs(a);
            if (mag > 1e-4 || std::fabs(a) > 1e-4) ++st.lit_px;
            if (a > 0.05f) ++st.alpha_pos_px;
            for (int c = 0; c < 3; ++c) {
                st.min_rgb = std::min(st.min_rgb, static_cast<double>(vals[c]));
                st.max_rgb = std::max(st.max_rgb, static_cast<double>(vals[c]));
            }
            st.min_a = std::min(st.min_a, static_cast<double>(a));
            st.max_a = std::max(st.max_a, static_cast<double>(a));
        }
    }
    return st;
}

struct ShaderCase {
    const char* file_rel;
    const char* entry;
    bool        is_compute;
    bool        check_alpha_bounds; // Expects standard [0..1] alpha output
    bool        check_non_constant; // Expects max_rgb - min_rgb > 1e-4 (or non-zero compute output)
    uint32_t    uav_w;
    uint32_t    uav_h;
    uint32_t    disp_x;
    uint32_t    disp_y;
    uint32_t    disp_z;
    std::vector<float> cbuf;
    const char* case_name = nullptr;
};

// Fullscreen triangle vertex shader matching AviUtl2 pixelshader signature (SV_Position + TEXCOORD)
constexpr const char* kFullscreenVS = R"(
struct VSOut {
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};
VSOut vsmain(uint vid : SV_VertexID) {
    VSOut o;
    float2 p = float2((vid == 1u) ? 3.0f : -1.0f, (vid == 2u) ? -3.0f : 1.0f);
    o.pos = float4(p, 0.0f, 1.0f);
    o.uv  = float2((p.x + 1.0f) * 0.5f, (1.0f - p.y) * 0.5f);
    return o;
}
)";

void drain_info_queue(ID3D11InfoQueue* iq, uint64_t& err_cnt, uint64_t& warn_cnt, const char* tag) {
    if (!iq) return;
    const UINT64 num = iq->GetNumStoredMessages();
    for (UINT64 i = 0; i < num; ++i) {
        SIZE_T len = 0;
        iq->GetMessage(i, nullptr, &len);
        if (len == 0) continue;
        std::vector<uint8_t> buf(len);
        auto* msg = reinterpret_cast<D3D11_MESSAGE*>(buf.data());
        if (SUCCEEDED(iq->GetMessage(i, msg, &len))) {
            if (msg->Severity == D3D11_MESSAGE_SEVERITY_CORRUPTION ||
                msg->Severity == D3D11_MESSAGE_SEVERITY_ERROR) {
                ++err_cnt;
                std::fprintf(stderr, "  [D3D11 ERR][%s] %s\n", tag, msg->pDescription ? msg->pDescription : "");
            } else if (msg->Severity == D3D11_MESSAGE_SEVERITY_WARNING) {
                ++warn_cnt;
                std::fprintf(stderr, "  [D3D11 WARN][%s] %s\n", tag, msg->pDescription ? msg->pDescription : "");
            }
        }
    }
    iq->ClearStoredMessages();
}

std::vector<uint16_t> make_primary_test_card(uint32_t w, uint32_t h) {
    // Rich RGBA16F synthetic test card:
    //  - Checkerboard + smooth RGB diagonal gradient + HDR bright hotspot (>2.5)
    //  - Smooth premultiplied circular alpha disc so opaque, semi-transparent, and alpha=0 regions all exist
    std::vector<uint16_t> px(static_cast<size_t>(w) * h * 4u);
    for (uint32_t y = 0; y < h; ++y) {
        const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(h);
        for (uint32_t x = 0; x < w; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(w);
            const float dx = u - 0.5f;
            const float dy = v - 0.5f;
            const float dist = std::sqrt(dx * dx + dy * dy);
            // Smooth alpha disc radius 0.44 with antialiased rim
            const float t = std::clamp((0.46f - dist) / 0.06f, 0.0f, 1.0f);
            const float alpha = t * t * (3.0f - 2.0f * t);

            const bool chk = (((x / 8u) + (y / 8u)) & 1u) != 0u;
            float r = 0.18f + 0.72f * u + (chk ? 0.16f : 0.0f);
            float g = 0.15f + 0.70f * v + (chk ? 0.05f : 0.14f);
            float b = 0.22f + 0.65f * (1.0f - u * 0.5f - v * 0.5f);

            // HDR highlight spot near upper-left inside disc (exercises HDR tone-mappers & glints)
            const float hx = u - 0.36f;
            const float hy = v - 0.36f;
            const float hspot = std::exp(-(hx * hx + hy * hy) * 140.0f);
            r += 2.6f * hspot;
            g += 2.1f * hspot;
            b += 1.4f * hspot;

            // Premultiplied RGBA16F (AviUtl2 canonical internal format)
            const size_t idx = (static_cast<size_t>(y) * w + x) * 4u;
            px[idx + 0u] = f32_to_f16(r * alpha);
            px[idx + 1u] = f32_to_f16(g * alpha);
            px[idx + 2u] = f32_to_f16(b * alpha);
            px[idx + 3u] = f32_to_f16(alpha);
        }
    }
    return px;
}

std::vector<uint16_t> make_secondary_aux_card(uint32_t w, uint32_t h) {
    // Valid tangent-space normal / height / SDF / tensor auxiliary RGBA16F texture
    std::vector<uint16_t> px(static_cast<size_t>(w) * h * 4u);
    for (uint32_t y = 0; y < h; ++y) {
        const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(h);
        for (uint32_t x = 0; x < w; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(w);
            const float nx = (u - 0.5f) * 0.6f;
            const float ny = (v - 0.5f) * 0.6f;
            const float nz = std::sqrt(std::max(0.05f, 1.0f - nx * nx - ny * ny));
            const size_t idx = (static_cast<size_t>(y) * w + x) * 4u;
            px[idx + 0u] = f32_to_f16(nx * 0.5f + 0.5f);
            px[idx + 1u] = f32_to_f16(ny * 0.5f + 0.5f);
            px[idx + 2u] = f32_to_f16(nz * 0.5f + 0.5f);
            px[idx + 3u] = f32_to_f16(1.0f);
        }
    }
    return px;
}

bool create_rgba16f_srv_tex(
    ID3D11Device* dev,
    uint32_t w,
    uint32_t h,
    const std::vector<uint16_t>& init_data,
    ComPtr<ID3D11Texture2D>& out_tex,
    ComPtr<ID3D11ShaderResourceView>& out_srv) {
    D3D11_TEXTURE2D_DESC td{};
    td.Width              = w;
    td.Height             = h;
    td.MipLevels          = 1;
    td.ArraySize          = 1;
    td.Format             = DXGI_FORMAT_R16G16B16A16_FLOAT;
    td.SampleDesc.Count   = 1;
    td.Usage              = D3D11_USAGE_IMMUTABLE;
    td.BindFlags          = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA sd{};
    sd.pSysMem     = init_data.data();
    sd.SysMemPitch = w * 8u;
    if (FAILED(dev->CreateTexture2D(&td, &sd, out_tex.GetAddressOf()))) return false;
    if (FAILED(dev->CreateShaderResourceView(out_tex.Get(), nullptr, out_srv.GetAddressOf()))) return false;
    return true;
}

std::vector<ShaderCase> build_flagship_cases() {
    const float W = static_cast<float>(kTestW);
    const float H = static_cast<float>(kTestH);
    std::vector<ShaderCase> cases;

    // --- 22 Flagship Pixel Shaders (@Aul2Box_Shader.anm2 + [Aul2Box_Pack]) ---
    cases.push_back({ "@Aul2Box_Shader.anm2", "jfa_seed", false, false, true, 0, 0, 0, 0, 0,
        { W, H, 0.5f, 0.0f } });

    cases.push_back({ "@Aul2Box_Shader.anm2", "rc_prepare", false, true, true, 0, 0, 0, 0, 0,
        { 0.35f, 1.8f, 0.25f, 1.15f, 1.0f, 0.95f, 0.85f, 0.0f } });

    cases.push_back({ "@Aul2Box_Shader.anm2", "god_rays", false, true, true, 0, 0, 0, 0, 0,
        { W, H, 0.38f, 0.38f, 0.85f, 0.35f, 0.94f, 0.75f, 24.0f, 0.55f, 1.0f, 0.92f, 0.78f, 0.0f, 0.0f, 0.0f } });

    cases.push_back({ "@Aul2Box_Shader.anm2", "caustics", false, true, true, 0, 0, 0, 0, 0,
        { W, H, 1.25f, 6.0f, 0.6f, 0.85f, 0.25f, 1.0f, 3.0f, 1.0f, 0.7f, 0.9f, 1.0f, 0.0f } });

    cases.push_back({ "@Aul2Box_Shader.anm2", "perlin_worley", false, true, true, 0, 0, 0, 0, 0,
        { W, H, 6.0f, 0.5f, 42.0f, 0.0f, 4.0f, 0.8f, 0.1f, 0.05f, 0.75f, 0.0f,
          0.1f, 0.2f, 0.35f, 0.9f, 0.95f, 1.0f, 0.0f, 0.0f } });

    cases.push_back({ "@Aul2Box_Shader.anm2", "simplex2s_fbm", false, true, true, 0, 0, 0, 0, 0,
        { W, H, 5.0f, 0.75f, 17.0f, 4.0f, 2.0f, 0.5f, 0.35f, 0.0f, 0.75f, 1.2f,
          0.0f, 0.0f, 0.1f, 0.2f, 0.3f, 0.9f, 0.85f, 0.75f } });

    cases.push_back({ "@Aul2Box_Shader.anm2", "dither_bluenoise", false, true, true, 0, 0, 0, 0, 0,
        { W, H, 5.0f, 0.0f, 1.0f, 3.0f, 0.0f, 0.0f } });

    cases.push_back({ "@Aul2Box_Shader.anm2", "conformal_lens", false, true, true, 0, 0, 0, 0, 0,
        { W, H, 0.0f, 0.25f, 0.08f, 0.0f, 0.0f, 0.0f, 0.0f, 0.5f, 0.5f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f } });

    constexpr auto light = "[Aul2Box_Pack]/@Aul2Box_Light.anm2";
    cases.push_back({light,"energy_edges",false,true,true,0,0,0,0,0,{W,H,W,H,1,.5f,0,1,0}});
    for (int jump=32; jump>=1; jump/=2)
        cases.push_back({light,"energy_spread",false,true,true,0,0,0,0,0,{W,H,float(jump),0}});
    auto stroke = [&](const char* label, float mode, float style, float end, float blend) {
        cases.push_back({light,"energy_shade",false,true,true,0,0,0,0,0,{
            W,H,W,H, mode,style,blend,.35f, 4,1,14,1, 8,18,0,13,
            0,end,1,1, 1,1,1,1, .06f,.39f,1,0, 2,34,1,0,
            -42,0,0,.85f, 42,0,1,0},label});
        cases.back().cbuf.resize(108);
        cases.back().cbuf[39] = std::max(1.f,style);
        cases.back().cbuf[43] = .55f;
    };
    stroke("energy_alpha",1,0,1,0);
    stroke("energy_cut",0,0,.5f,0);
    stroke("energy_empty_over",0,0,0,1);
    stroke("energy_flame",3,3,1,2);
    cases.back().cbuf[32] = 0;
    stroke("energy_path",4,2,1,0);
    for (int count : {1,3,6}) {
        stroke(count==1?"noise_arc1":count==3?"noise_arc3":"noise_arc6",3,7,1,0);
        auto& cb=cases.back().cbuf;
        cb[32]=0; cb[39]=2; cb[51]=float(count); cb[55]=16;
    }
    cases.back().cbuf[28] = 3;
    cases.back().cbuf[38] = .6f;
    cases.back().cbuf[40] = 8;
    cases.back().cbuf[41] = -35;
    cases.back().cbuf[42] = 1;
    constexpr const char* noise_names[] = {
        "noise_static","noise_discharge","noise_fire","noise_smoke","noise_fissures",
        "noise_curtains","noise_filaments","noise_cells","noise_turbulence"
    };
    int pattern_id = 0;
    for (const char* label : noise_names) {
        stroke(label,0,0,1,0);
        cases.back().cbuf[39] = static_cast<float>(++pattern_id);
    }
    auto dual = [&](const char* label, float style, float core_amount, float glow_amount, float overlay) {
        stroke(label,0,style,1,0);
        auto& params=cases.back().cbuf;
        params[39]=10;
        const float layers[]={
            core_amount,2,2,0,1,36,3,7,1.29f,5000,0,1,overlay,0,0,0,
            glow_amount,3,.96f,0,.79f,30,1,7,1,5000,0,1,1,0,0,0
        };
        std::copy(std::begin(layers),std::end(layers),params.begin()+64);
    };
    dual("noise_core_only",0,9,0,0);
    dual("noise_glow_only",0,0,19,1);
    dual("noise_overlay",0,9,19,1);
    dual("noise_layered_fire",3,6,23,0);
    dual("noise_layered_fire_t1",3,6,23,0);
    cases.back().cbuf[7]+=1.f/30;
    constexpr const char* burn_names[] = {
        "flame_sweep", "flame_radius", "flame_multi", "flame_mask",
        "film_sweep", "film_radius", "film_multi", "film_mask",
        "flame_alpha", "film_mask_reverse"
    };
    for (int i=0; i<10; ++i) {
        const float path = i>=8 ? 3.f : static_cast<float>(i%4);
        const float film = (i>=4 && i<=7) || i==9 ? 1.f : 0.f;
        cases.push_back({"[Aul2Box_Pack]/@Aul2Box_Fracture.anm2", "fbm_burn_blackbody", false, true, true, 0,0,0,0,0,
            {.43f,49,.55f,14,3400,2.4f,0,-1,101,path,film,5,W,H,.37f,.45f,
             .98f,.45f,.09f,1,i==8 ? 1.f : 0.f,i==9 ? 1.f : 0.f,0,0}, burn_names[i]});
    }
    constexpr auto motion = "[Aul2Box_Pack]/@Aul2Box_Motion.anm2";
    for (float angle : {0.55f, -0.55f}) {
        cases.push_back({motion, "ps_mot_split_tear", false, true, true, 0,0,0,0,0,
            {W,H,.45f,angle,52,.24f,12,0,0,101,.2f,.7f,1,1.6f,0,0},
            angle > 0 ? "split_tear" : "split_tear_reverse"});
    }
    cases.push_back({motion, "ps_mot_sv_shade", false, true, true, 0,0,0,0,0,
        {W,H,0,.55f,120,.35f,0,0,0,40,0,0}, "scroll_front"});
    cases.push_back({motion, "ps_mot_sv_shade", false, true, true, 0,0,0,0,0,
        {W,H,2,.55f,120,.35f,0,0,0,40,.0833f,0}, "vortex_55"});
    cases.push_back({motion, "ps_mot_sv_shade", false, true, true, 0,0,0,0,0,
        {W,H,2,1,120,0,0,1,0,40,-.4f,0}, "vortex_reverse_unlit"});
    constexpr auto lens = "[Aul2Box_Pack]/@Aul2Box_Lens.anm2";
    for (float aa : {0.0f, 1.0f}) {
        cases.push_back({lens, "conformal_local_ps", false, true, true, 0,0,0,0,0,
            {W,H,0,.5f,.5f,1,0,0,0,.35f,.15f,1,aa,0,0,0}, aa > 0 ? "mobius_aa" : "mobius"});
        cases.push_back({lens, "conformal_local_ps", false, true, true, 0,0,0,0,0,
            {W,H,1,.5f,.5f,0,1,.25f,1,0,0,0,aa,0,0,0}, aa > 0 ? "droste_aa" : "droste"});
    }
    cases.push_back({lens, "conformal_local_ps", false, true, true, 0,0,0,0,0,
        {W,H,0,.5f,.5f,1,0,0,0,.35f,.15f,0,1,0,0,0}, "mobius_identity"});

    cases.push_back({ "@Aul2Box_Shader.anm2", "kawase_down", false, true, true, 0, 0, 0, 0, 0,
        { 1.0f / W, 1.0f / H, 1.5f, 0.0f, 0.5f, 0.2f, 32.0f, 0.0f } });

    cases.push_back({ "@Aul2Box_Shader.anm2", "tonemap_color", false, true, true, 0, 0, 0, 0, 0,
        { 0.0f, 0.25f, 1.1f, 0.0f, 0.0f, 0.0f, 1.05f, 0.0f, 0.05f, 0.0f, 1.08f, 0.15f } });

    cases.push_back({ "@Aul2Box_Shader.anm2", "spectral_ca", false, true, true, 0, 0, 0, 0, 0,
        { W, H, 0.025f, 0.5f, 0.5f, 1.5f, 0.0f, 1.0f } });

    cases.push_back({ "@Aul2Box_Shader.anm2", "kuwahara_tensor", false, false, true, 0, 0, 0, 0, 0,
        { W, H, 2.0f, 0.0f } });

    cases.push_back({ "@Aul2Box_Shader.anm2", "auto_normal", false, true, true, 0, 0, 0, 0, 0,
        { W, H, 2.5f, 8.0f, 1.0f, 0.0f, 0.0f, 2.0f } });

    cases.push_back({ "@Aul2Box_Shader.anm2", "relight_pbr", false, true, true, 0, 0, 0, 0, 0,
        { W, H, 0.35f, 0.35f, 0.85f, 1.0f, 0.95f, 0.85f, 2.2f, 0.0f, 0.2f, 0.35f,
          0.18f, 0.20f, 0.26f, 0.45f, 0.8f, 0.9f, 1.0f, 0.25f,
          0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
          1.0f, 1.0f, 0.0f, 0.0f } });

    cases.push_back({ "@Aul2Box_Shader.anm2", "ssr_2d", false, true, true, 0, 0, 0, 0, 0,
        { W, H, 32.0f, 16.0f, 0.15f, 0.12f, 0.04f, 0.75f, 0.5f, 0.0f, 0.65f, 0.0f } });

    cases.push_back({ "@Aul2Box_Shader.anm2", "gtao_25d", false, true, true, 0, 0, 0, 0, 0,
        { W, H, 14.0f, 4.0f, 4.0f, 1.5f, 1.25f, 0.5f, 0.0f, 1.0f, 0.0f, 0.0f } });

    cases.push_back({ "@Aul2Box_Shader.anm2", "curl_warp", false, true, true, 0, 0, 0, 0, 0,
        { W, H, 4.0f, 0.6f, 11.0f, 10.0f, 3.0f, 1.0f, 0.0f, 8.0f, 2.0f, 0.0f } });

    cases.push_back({ "@Aul2Box_Shader.anm2", "page_curl", false, true, true, 0, 0, 0, 0, 0,
        { W, H, 0.35f, 0.45f, 22.0f, 0.85f, 0.5f, 0.35f, 1.0f, 0.0f, 0.0f, 0.0f } });

    cases.push_back({ "[Aul2Box_Pack]/@Aul2Box_Blur.anm2", "cas_sharpen_local", false, true, true, 0, 0, 0, 0, 0,
        { W, H, 0.65f, 1.0f } });

    cases.push_back({ "[Aul2Box_Pack]/@Aul2Box_Blur.anm2", "glint_local_ps", false, true, true, 0, 0, 0, 0, 0,
        { W, H, 0.6f, 1.2f, 20.0f, 4.0f, 0.35f, 0.35f, 1.0f, 0.92f, 0.80f, 0.0f } });

    for (float tail : {0.f, 1.f, 2.f, 3.f}) {
        // One 8x8 workgroup per DCT block. Match the default damage and repeat sliders.
        cases.push_back({ "[Aul2Box_Pack]/@Aul2Box_Stylize.anm2", "crush_scan", true, true, true,
            kTestW, kTestH, (kTestW+7u)/8u, (kTestH+7u)/8u, 1u,
            { W, H, 190.f, .75f, 0.f, .65f, 1.f, tail, .03f, .44f, .82f, .24f } });
    }
    cases.push_back({ "[Aul2Box_Pack]/@Aul2Box_Transition.scn2", "scn_lens_slide", false, true, true, 0, 0, 0, 0, 0,
        { W, H, .48f, .05f, .5f, .5f, -.7f, .1f, -1.f, 0.f, .7f, 0.f, .35f, .55f, .3f, 2.f,
          1.f, .3f, .6f, .684137f, .25f, 8.f, 5.f, 1.f, 0.f, 0.f, 0.f, 0.f } });
    // Isolate the 16-pixel incoming-card translation using optical compensation
    // with zero distortion. Plain pan now adds an automatic nonlinear edge stretch.
    constexpr float half_fov = 1.28f;
    for (float shift : {-.125f, .125f}) {
        cases.push_back({ "[Aul2Box_Pack]/@Aul2Box_Transition.scn2", "scn_lens_slide", false, true, true, 0, 0, 0, 0, 0,
            { W,H,1.f,0.f, .5f,.5f,-1.f,0.f, -1.f,0.f,1.f,0.f, 0.f,0.f,0.f,1.f,
              3.f,0.f,half_fov,std::tan(half_fov), 0.f,1.f,0.f,1.f, shift,0.f,0.f,1.f }, shift < 0 ? "lens_bounce" : "lens_elastic" });
        cases.push_back({ "[Aul2Box_Pack]/@Aul2Box_Transition.scn2", "scn_whip_warp", false, true, true, 0, 0, 0, 0, 0,
            { W,H,1.f,0.f, 1.f,0.f,0.f,0.f, 1.f/.65f,0.f,shift,0.f }, shift < 0 ? "whip_bounce" : "whip_elastic" });
    }

    cases.push_back({ "[Aul2Box_Pack]/@Aul2Box_Blur.anm2", "polygon_bokeh_hdr", false, true, true, 0, 0, 0, 0, 0,
        { W, H, 6.0f, 6.0f, 0.2f, 1.25f, 1.0f, 0.0f } });

    cases.push_back({ "[Aul2Box_Pack]/@Aul2Box_Blur.anm2", "gauss_sep_1d", false, true, true, 0, 0, 0, 0, 0,
        { 1.f/W, 0.f, 20.f/std::sqrt(2.f), 1.f }, "api_gaussian" });
    cases.push_back({ "[Aul2Box_Pack]/@Aul2Box_Blur.anm2", "motion_blur_hdr", false, true, true, 0, 0, 0, 0, 0,
        { W, H, 2.f, 50.f, .70710678f, .70710678f, .2f, 24.f, 0.f, 8.f, 0.f, 0.f }, "api_motion" });
    cases.push_back({ "[Aul2Box_Pack]/@Aul2Box_Lens.anm2", "organic_warps_hdr", false, true, true, 0, 0, 0, 0, 0,
        { W,H,7,0,.55f,4,0,0,.5f,.5f,1,0,0,0,0,0,0,0,1,1,1.3962634f,2,0,0, 0,0,0,0 }, "api_vortex" });
    cases.push_back({ "[Aul2Box_Pack]/@Aul2Box_Blur.anm2", "motion_blur_hdr", false, true, true, 0, 0, 0, 0, 0,
        { W, H, 0.0f, 8.0f, 0.5f, 0.5f, 0.0f, 12.0f, 1.0f, 1.0f, 0.0f, 0.0f } });

    cases.push_back({ "[Aul2Box_Pack]/@Aul2Box_Blur.anm2", "ep_bilateral_gpu", false, true, true, 0, 0, 0, 0, 0,
        { W, H, 3.0f, 0.25f, 0.0f, 0.0f, 1.0f, 0.0f } });

    for (float color : {0.f, 1.f}) {
        cases.push_back({ "[Aul2Box_Pack]/@Aul2Box_Stylize.anm2", "ps_screentone_toon", false, true, true, 0, 0, 0, 0, 0,
            { W, H, 4.f, 6.f, 8.f, 0.f, .65f, 2.f, 0.f, 1.6f, .26f, 1.f, 1.f, 1.f, 0.f, 0.f, 0.f, 1.f, 1.f, 1.f, 4.f, 1.f, color, 0.f },
            color == 0.f ? "toon_manga_ink" : "toon_manga_color" });
    }
    cases.push_back({ "[Aul2Box_Pack]/@Aul2Box_Stylize.anm2", "npr_vhs_local", false, true, true, 0, 0, 0, 0, 0,
        { W, H, 1.2f, 2.5f, 0.35f, 0.2f, 0.15f, 0.25f } });

    cases.push_back({ "[Aul2Box_Pack]/@Aul2Box_Stylize.anm2", "npr_led_crt", false, true, true, 0, 0, 0, 0, 0,
        { W, H, 4.0f, 0.35f, 0.25f, 1.0f, 0.95f, 0.90f } });

    // Uniform alpha in the central 64x64 area drives d=0.25 (feather=0).
    cases.push_back({ "[Aul2Box_Pack]/@Aul2Box_Mask.anm2", "alpha_halftone_mask", false, true, true, 0, 0, 0, 0, 0,
        { W,H,0,5, 16,0,0,0.25f/1.15f, 0,0,0,0, 0,0,0,0, 1,0,0,1 } });
    cases.back().cbuf.resize(36);

    for (float count : {4.f, -4.f}) {
        cases.push_back({ "[ExEdit_Plus]/@ExEdit_Plus.obj2", "ps_polygon_coverage", false, true, true, 0, 0, 0, 0, 0,
            { W/2+0.25f, H/2-0.375f, 2.5f, count, -20,-15, 20,-15, 20,15, -20,15 } });
        cases.back().cbuf.resize(40);
    }
    // Two half-transparent concave contours over a translucent background.
    // Include a repeated vertex (zero-length segment) and a subpixel origin.
    for (float count : {7.f,-7.f}) {
        cases.push_back({ "[ExEdit_Plus]/@ExEdit_Plus.obj2", "ps_polygon_coverage", false, true, true, 0, 0, 0, 0, 0,
            { W/2-0.1875f,H/2+0.3125f,1.4375f,count,
              -32,-24, 28,-10, 28,-10, 8,-3, 21,22, -13,10, -32,19 } });
        cases.back().cbuf.resize(40);
        cases.back().cbuf[36] = 1;
    }

    // --- All 5 Flagship Compute Shaders ([Aul2Box_Pack]) ---
    cases.push_back({ "[Aul2Box_Pack]/@Aul2Box_Color.anm2", "cs_dither_hist", true, false, false, 16u, 1u, 1u, 1u, 1u,
        { W, H, 1.0f, 0.0f, 0.5f, 0.0f, 0.0f, 0.0f } });

    cases.push_back({ "[Aul2Box_Pack]/@Aul2Box_Color.anm2", "cs_auto_hist", true, false, true, 256u, 1u, 1u, 1u, 1u,
        { W, H, 0.0f, 0.01f } });

    cases.push_back({ "[Aul2Box_Pack]/@Aul2Box_GFX.obj2", "cs_gfx_scope_hist", true, false, true, 128u, 64u, 64u, 1u, 1u,
        { 1.0f, 0.0f, 0.0f, 0.0f } });

    cases.push_back({ "[Aul2Box_Pack]/@Aul2Box_GFX.obj2", "cs_gfx_scope_wf", true, false, true, 128u, 64u, 128u, 1u, 1u,
        { 1.0f, 0.0f, 0.0f, 0.0f } });

    cases.push_back({ "[Aul2Box_Pack]/@Aul2Box_GFX.obj2", "cs_gfx_scope_vs", true, false, true, 256u, 256u, 16u, 1u, 1u,
        { 1.0f, 0.0f, 0.0f, 0.0f } });

    return cases;
}

} // namespace

int main(int argc, char** argv) {
    fs::path repo_root = fs::current_path();
    bool force_warp = false;
    fs::path capture;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--repo") == 0 && i + 1 < argc) {
            repo_root = fs::path(argv[++i]);
        } else if (std::strcmp(argv[i], "--capture") == 0 && i + 1 < argc) {
            capture = fs::path(argv[++i]);
        } else if (std::strcmp(argv[i], "--warp") == 0) {
            force_warp = true;
        }
    }

    auto save_frame = [&](const char* name, const D3D11_MAPPED_SUBRESOURCE& map, uint32_t w, uint32_t h) {
        if (capture.empty()) return true;
        std::ofstream file(capture / (std::string(name)+".rgba16f"),std::ios::binary);
        file.write(reinterpret_cast<const char*>(&w),sizeof(w));
        file.write(reinterpret_cast<const char*>(&h),sizeof(h));
        for (uint32_t y=0; y<h; ++y)
            file.write(static_cast<const char*>(map.pData) + y*map.RowPitch, w*8);
        file.close();
        return file.good();
    };
    const fs::path script_root = repo_root / "Script";
    if (!fs::exists(script_root / "@Aul2Box_Shader.anm2")) {
        std::fprintf(stderr, "[FAIL] Script/@Aul2Box_Shader.anm2 not found under repo: %s\n",
                     repo_root.string().c_str());
        return 1;
    }

    // Create D3D11 device (HW -> WARP fallback; Debug Layer ON when SDK layer installed)
    ID3D11Device* raw_dev = nullptr;
    ID3D11DeviceContext* raw_ctx = nullptr;
    D3D_FEATURE_LEVEL fl_out = D3D_FEATURE_LEVEL_11_0;
    const D3D_FEATURE_LEVEL fl_req[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
    bool debug_layer_on = false;
    const char* driver_label = "HARDWARE";

    auto try_create = [&](D3D_DRIVER_TYPE drv, UINT flags) -> HRESULT {
        return D3D11CreateDevice(
            nullptr, drv, nullptr, flags,
            fl_req, static_cast<UINT>(std::size(fl_req)),
            D3D11_SDK_VERSION, &raw_dev, &fl_out, &raw_ctx);
    };

    HRESULT hr = E_FAIL;
    if (!force_warp) {
        hr = try_create(D3D_DRIVER_TYPE_HARDWARE, D3D11_CREATE_DEVICE_DEBUG);
        if (SUCCEEDED(hr)) {
            debug_layer_on = true;
            driver_label = "HARDWARE";
        } else {
            hr = try_create(D3D_DRIVER_TYPE_HARDWARE, 0);
            if (SUCCEEDED(hr)) {
                driver_label = "HARDWARE";
            }
        }
    }
    if (FAILED(hr)) {
        hr = try_create(D3D_DRIVER_TYPE_WARP, D3D11_CREATE_DEVICE_DEBUG);
        if (SUCCEEDED(hr)) {
            debug_layer_on = true;
            driver_label = "WARP";
        } else {
            hr = try_create(D3D_DRIVER_TYPE_WARP, 0);
            if (SUCCEEDED(hr)) {
                driver_label = "WARP";
            }
        }
    }

    if (FAILED(hr) || !raw_dev || !raw_ctx) {
        std::fprintf(stderr, "[FAIL] D3D11CreateDevice failed (hr=0x%08X)\n", static_cast<unsigned>(hr));
        return 1;
    }

    uint64_t dbg_errors = 0;
    uint64_t dbg_warnings = 0;
    int failures = 0;
    int passed = 0;

    {
        ComPtr<ID3D11InfoQueue> info_queue;
        if (debug_layer_on) {
            raw_dev->QueryInterface(IID_PPV_ARGS(info_queue.GetAddressOf()));
        }

        std::printf("=== Aul2Box Headless D3D11 Visual Shader Regression Suite ===\n");
        std::printf("  Driver=%s | FeatureLevel=0x%X | DebugLayer=%s | Canvas=%ux%u RGBA16F\n",
                    driver_label, static_cast<unsigned>(fl_out),
                    debug_layer_on ? "ON" : "OFF", kTestW, kTestH);

        // Compile fullscreen triangle VS
        ComPtr<ID3DBlob> vs_blob, err_blob;
        hr = D3DCompile(
            kFullscreenVS, std::strlen(kFullscreenVS), "fullscreen_vs.hlsl",
            nullptr, nullptr, "vsmain", "vs_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_WARNINGS_ARE_ERRORS | D3DCOMPILE_OPTIMIZATION_LEVEL3,
            0, vs_blob.GetAddressOf(), err_blob.GetAddressOf());
        if (FAILED(hr)) {
            std::fprintf(stderr, "[FAIL] Fullscreen VS compile failed: %s\n",
                         err_blob ? static_cast<const char*>(err_blob->GetBufferPointer()) : "");
            ++failures;
        }

        ComPtr<ID3D11VertexShader> fs_vs;
        if (vs_blob && FAILED(raw_dev->CreateVertexShader(
                vs_blob->GetBufferPointer(), vs_blob->GetBufferSize(), nullptr, fs_vs.GetAddressOf()))) {
            std::fprintf(stderr, "[FAIL] CreateVertexShader failed\n");
            ++failures;
        }

        // Create input SRV textures (t0 = primary card, t1 = aux normal/height, t2 = primary card copy)
        ComPtr<ID3D11Texture2D> tex0, tex1, tex2;
        ComPtr<ID3D11ShaderResourceView> srv0, srv1, srv2;
        const auto card0 = make_primary_test_card(kTestW, kTestH);
        const auto card1 = make_secondary_aux_card(kTestW, kTestH);
        if (!create_rgba16f_srv_tex(raw_dev, kTestW, kTestH, card0, tex0, srv0) ||
            !create_rgba16f_srv_tex(raw_dev, kTestW, kTestH, card1, tex1, srv1) ||
            !create_rgba16f_srv_tex(raw_dev, kTestW, kTestH, card0, tex2, srv2)) {
            std::fprintf(stderr, "[FAIL] Failed to create RGBA16F input test textures\n");
            ++failures;
        }

        constexpr float foreground[] = {0.375f,0.0625f,0.125f,0.5f};
        constexpr float background[] = {0.0625f,0.125f,0.1875f,0.25f};
        std::vector<uint16_t> ink(4);
        for (int i=0;i<4;++i) ink[i]=f32_to_f16(foreground[i]);
        ComPtr<ID3D11Texture2D> ink_tex;
        ComPtr<ID3D11ShaderResourceView> ink_srv;
        ComPtr<ID3D11BlendState> over;
        D3D11_BLEND_DESC blend{};
        auto& rt=blend.RenderTarget[0];
        rt.BlendEnable=TRUE;
        rt.SrcBlend=rt.SrcBlendAlpha=D3D11_BLEND_ONE;
        rt.DestBlend=rt.DestBlendAlpha=D3D11_BLEND_INV_SRC_ALPHA;
        rt.BlendOp=rt.BlendOpAlpha=D3D11_BLEND_OP_ADD;
        rt.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
        if (!create_rgba16f_srv_tex(raw_dev,1,1,ink,ink_tex,ink_srv) ||
            FAILED(raw_dev->CreateBlendState(&blend,over.GetAddressOf()))) {
            std::fprintf(stderr, "[FAIL] Cannot set up source-over reference\n");
            ++failures;
        }

        // Linear clamp sampler (s0)
        ComPtr<ID3D11SamplerState> sampler0, clip_sampler;
        ComPtr<ID3D11Texture2D> solid_tex;
        ComPtr<ID3D11ShaderResourceView> solid_srv;
        {
            auto solid = card0;
            for (size_t i = 0; i < solid.size(); ++i) solid[i] = ink[i % 4];
            if (!create_rgba16f_srv_tex(raw_dev, kTestW, kTestH, solid, solid_tex, solid_srv)) return 1;
            D3D11_SAMPLER_DESC sd{};
            sd.Filter         = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
            sd.AddressU       = D3D11_TEXTURE_ADDRESS_CLAMP;
            sd.AddressV       = D3D11_TEXTURE_ADDRESS_CLAMP;
            sd.AddressW       = D3D11_TEXTURE_ADDRESS_CLAMP;
            sd.MaxLOD         = D3D11_FLOAT32_MAX;
            sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
            if (FAILED(raw_dev->CreateSamplerState(&sd, sampler0.GetAddressOf()))) {
                std::fprintf(stderr, "[FAIL] CreateSamplerState failed\n");
                ++failures;
            }
            sd.AddressU = sd.AddressV = D3D11_TEXTURE_ADDRESS_BORDER;
            if (FAILED(raw_dev->CreateSamplerState(&sd, clip_sampler.GetAddressOf()))) return 1;
        }

        // Output RTV + staging texture for Pixel Shaders (128x128 RGBA16F)
        ComPtr<ID3D11Texture2D> rtv_tex, ps_stage;
        ComPtr<ID3D11RenderTargetView> rtv;
        {
            D3D11_TEXTURE2D_DESC td{};
            td.Width            = kTestW;
            td.Height           = kTestH;
            td.MipLevels        = 1;
            td.ArraySize        = 1;
            td.Format           = DXGI_FORMAT_R16G16B16A16_FLOAT;
            td.SampleDesc.Count = 1;
            td.Usage            = D3D11_USAGE_DEFAULT;
            td.BindFlags        = D3D11_BIND_RENDER_TARGET;
            if (FAILED(raw_dev->CreateTexture2D(&td, nullptr, rtv_tex.GetAddressOf())) ||
                FAILED(raw_dev->CreateRenderTargetView(rtv_tex.Get(), nullptr, rtv.GetAddressOf()))) {
                std::fprintf(stderr, "[FAIL] Failed to create PS RTV\n");
                ++failures;
            }
            td.Usage          = D3D11_USAGE_STAGING;
            td.BindFlags      = 0;
            td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            if (FAILED(raw_dev->CreateTexture2D(&td, nullptr, ps_stage.GetAddressOf()))) {
                std::fprintf(stderr, "[FAIL] Failed to create PS staging texture\n");
                ++failures;
            }
        }

        // Load and cache Script2 shader tables
        const auto cases = build_flagship_cases();
        std::unordered_map<std::string, std::unordered_map<std::string, ShaderSource>> file_cache;
        for (const auto& sc : cases) {
            if (file_cache.find(sc.file_rel) == file_cache.end()) {
                std::string text;
                const fs::path full = script_root / sc.file_rel;
                if (!read_file_utf8(full, text)) {
                    std::fprintf(stderr, "[FAIL] Could not read %s\n", full.string().c_str());
                    ++failures;
                    continue;
                }
                extract_script2_shaders(text, file_cache[sc.file_rel]);
            }
        }

        // Carry the actual FP16 distance field between the seed, propagation and shading passes.
        ComPtr<ID3D11Texture2D> distance_tex;
        ComPtr<ID3D11ShaderResourceView> distance_srv;
        D3D11_TEXTURE2D_DESC distance_desc{};
        rtv_tex->GetDesc(&distance_desc);
        distance_desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(raw_dev->CreateTexture2D(&distance_desc,nullptr,distance_tex.GetAddressOf())) ||
            FAILED(raw_dev->CreateShaderResourceView(distance_tex.Get(),nullptr,distance_srv.GetAddressOf()))) return 1;

        std::unordered_map<const ShaderSource*, ComPtr<ID3DBlob>> bytecode;
        std::vector<double> noise_energy;
        double tone_ink_energy = -1.0;
        std::vector<double> burn_energies;
        // Execute every shader case
        for (const auto& sc : cases) {
            auto fit = file_cache.find(sc.file_rel);
            if (fit == file_cache.end() || fit->second.find(sc.entry) == fit->second.end()) {
                std::fprintf(stderr, "  [FAIL] Shader '%s' not found in %s\n", sc.entry, sc.file_rel);
                ++failures;
                continue;
            }
            const ShaderSource& ss = fit->second[sc.entry];
            if ((ss.kind == "computeshader") != sc.is_compute) {
                std::fprintf(stderr, "  [FAIL] Stage mismatch for %s, script declares %s\n",
                             sc.entry, ss.kind.c_str());
                ++failures;
                continue;
            }
            const char* profile = sc.is_compute ? "cs_5_0" : "ps_5_0";

            auto& sh_blob=bytecode[&ss];
            if (!sh_blob) {
                ComPtr<ID3DBlob> sh_err;
                hr = D3DCompile(
                    ss.code.data(), ss.code.size(), sc.entry,
                    nullptr, nullptr, sc.entry, profile,
                    D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_WARNINGS_ARE_ERRORS | D3DCOMPILE_OPTIMIZATION_LEVEL3,
                    0, sh_blob.GetAddressOf(), sh_err.GetAddressOf());
                if (FAILED(hr) || !sh_blob) {
                    std::fprintf(stderr, "  [FAIL] Compile %s (%s): %s\n",
                                 sc.entry, profile,
                                 sh_err ? static_cast<const char*>(sh_err->GetBufferPointer()) : "unknown");
                    ++failures;
                    continue;
                }
            }

            // Build 16-byte aligned cbuffer (at least 64 bytes)
            const size_t cb_floats = std::max<size_t>(16u, ((sc.cbuf.size() + 3u) / 4u) * 4u);
            std::vector<float> cb_data(cb_floats, 0.0f);
            std::copy(sc.cbuf.begin(), sc.cbuf.end(), cb_data.begin());

            ComPtr<ID3D11Buffer> cbuf;
            {
                D3D11_BUFFER_DESC bd{};
                bd.ByteWidth = static_cast<UINT>(cb_data.size() * sizeof(float));
                bd.Usage     = D3D11_USAGE_IMMUTABLE;
                bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
                D3D11_SUBRESOURCE_DATA init{ cb_data.data(), 0, 0 };
                if (FAILED(raw_dev->CreateBuffer(&bd, &init, cbuf.GetAddressOf()))) {
                    std::fprintf(stderr, "  [FAIL] CreateBuffer failed for %s\n", sc.entry);
                    ++failures;
                    continue;
                }
            }

            ImageStats st{};
            bool exec_ok = true;
            const char* case_name = sc.case_name ? sc.case_name : sc.entry;

            if (!sc.is_compute) {
                ComPtr<ID3D11PixelShader> ps;
                if (FAILED(raw_dev->CreatePixelShader(
                        sh_blob->GetBufferPointer(), sh_blob->GetBufferSize(), nullptr, ps.GetAddressOf()))) {
                    std::fprintf(stderr, "  [FAIL] CreatePixelShader failed for %s\n", sc.entry);
                    ++failures;
                    continue;
                }

                const float clear_col[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
                const bool composite = std::strcmp(sc.entry, "ps_polygon_coverage")==0 && sc.cbuf[36]>0;
                raw_ctx->ClearRenderTargetView(rtv.Get(), composite ? background : clear_col);

                D3D11_VIEWPORT vp{ 0.0f, 0.0f, static_cast<float>(kTestW), static_cast<float>(kTestH), 0.0f, 1.0f };
                ID3D11RenderTargetView* rtvs[1] = { rtv.Get() };
                ID3D11ShaderResourceView* srvs[5] = { composite ? ink_srv.Get() : srv0.Get(), srv1.Get(), srv2.Get(), nullptr, nullptr };
                if (std::strcmp(sc.entry,"ps_screentone_toon")==0) {
                    srvs[3] = ink_srv.Get();
                    srvs[4] = solid_srv.Get();
                }
                ID3D11SamplerState* samps[1] = { sampler0.Get() };
                const bool tear = std::strcmp(sc.entry, "ps_mot_split_tear") == 0;
                if (tear) srvs[0] = solid_srv.Get();
                const bool burn = std::strcmp(sc.entry, "fbm_burn_blackbody")==0;
                if (burn) srvs[1] = srv0.Get();
                const bool spread = std::strcmp(sc.entry,"energy_spread")==0;
                if (spread) srvs[0] = distance_srv.Get();
                if (std::strcmp(sc.entry,"energy_shade")==0) srvs[1] = distance_srv.Get();
                const bool conformal = std::strcmp(sc.entry, "conformal_local_ps") == 0;
                const bool identity = conformal && sc.cbuf[2] == 0 && sc.cbuf[11] == 0;
                if (conformal) {
                    if (!identity) srvs[0] = solid_srv.Get();
                    samps[0] = clip_sampler.Get();
                }
                ID3D11Buffer* cbs[1] = { cbuf.Get() };

                raw_ctx->IASetInputLayout(nullptr);
                raw_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                raw_ctx->RSSetViewports(1, &vp);
                raw_ctx->OMSetRenderTargets(1, rtvs, nullptr);
                raw_ctx->OMSetBlendState(composite ? over.Get() : nullptr, nullptr, 0xFFFFFFFFu);
                raw_ctx->VSSetShader(fs_vs.Get(), nullptr, 0);
                raw_ctx->PSSetShader(ps.Get(), nullptr, 0);
                raw_ctx->PSSetShaderResources(0, 5, srvs);
                raw_ctx->PSSetSamplers(0, 1, samps);
                raw_ctx->PSSetConstantBuffers(0, 1, cbs);

                raw_ctx->Draw(3, 0);

                // Unbind immediately to keep D3D11 Debug Layer spotless
                ID3D11ShaderResourceView* null_srvs[5] = {};
                ID3D11RenderTargetView* null_rtvs[1] = {};
                ID3D11Buffer* null_cbs[1] = {};
                raw_ctx->PSSetShaderResources(0, 5, null_srvs);
                raw_ctx->PSSetConstantBuffers(0, 1, null_cbs);
                raw_ctx->OMSetRenderTargets(1, null_rtvs, nullptr);

                if (spread || std::strcmp(sc.entry,"energy_edges")==0)
                    raw_ctx->CopyResource(distance_tex.Get(),rtv_tex.Get());
                raw_ctx->CopyResource(ps_stage.Get(), rtv_tex.Get());
                D3D11_MAPPED_SUBRESOURCE mapped{};
                if (SUCCEEDED(raw_ctx->Map(ps_stage.Get(), 0, D3D11_MAP_READ, 0, &mapped))) {
                    st = analyze_fp16_buffer(
                        static_cast<const uint16_t*>(mapped.pData), kTestW, kTestH, mapped.RowPitch);
                    exec_ok = exec_ok && save_frame(case_name, mapped, kTestW, kTestH);
                    if ((std::strcmp(sc.entry,"scn_lens_slide")==0 || std::strcmp(sc.entry,"scn_whip_warp")==0)
                            && sc.cbuf[2] == 1.f) {
                        const float shift = sc.cbuf.size()==12 ? sc.cbuf[10] : sc.cbuf[24];
                        const int dx = shift > 0 ? 16 : -16;
                        for (int y=0; y<int(kTestH); ++y) {
                            const auto* row = reinterpret_cast<const uint16_t*>(
                                static_cast<const uint8_t*>(mapped.pData) + y*mapped.RowPitch);
                            for (int x=0; x<int(kTestW); ++x) {
                                int sx=x+dx;
                                if (sx < 0) sx=-sx-1;
                                if (sx >= int(kTestW)) sx=2*int(kTestW)-1-sx;
                                for (int k=0; k<4; ++k) {
                                    const float expected=f16_to_f32(card1[(y*kTestW+sx)*4+k]);
                                    if (std::abs(f16_to_f32(row[x*4+k])-expected)>0.0005f) exec_ok=false;
                                }
                            }
                        }
                    }
                    if (burn) {
                        for (double prior : burn_energies)
                            exec_ok = exec_ok && std::abs(st.sum_abs-prior)>1e-3;
                        burn_energies.push_back(st.sum_abs);
                    }
                    if (std::strcmp(case_name, "toon_manga_ink") == 0)
                        tone_ink_energy = st.sum_abs;
                    if (std::strcmp(case_name, "toon_manga_color") == 0) {
                        const double delta = std::abs(st.sum_abs - tone_ink_energy);
                        exec_ok = exec_ok && tone_ink_energy > 0.0 && delta > 1e-3;
                        std::printf("  [INFO] manga ink vs color energy delta=%.6f\n", delta);
                    }
                    if (std::strcmp(sc.entry,"energy_shade")==0) {
                        auto alpha = [&](unsigned x, unsigned y) {
                            auto p = static_cast<const uint8_t*>(mapped.pData) + y*mapped.RowPitch;
                            return f16_to_f32(reinterpret_cast<const uint16_t*>(p)[4*x+3]);
                        };
                        if (std::strncmp(case_name,"noise_",6)==0) {
                            for (double prior : noise_energy)
                                exec_ok = exec_ok && std::abs(st.sum_abs-prior)>1e-3;
                            noise_energy.push_back(st.sum_abs);
                        }
                        if (std::strcmp(case_name,"energy_cut")==0)
                            exec_ok = exec_ok && alpha(40,64)>.9f && alpha(40,70)>alpha(40,76) && alpha(109,64)==0;
                        if (std::strcmp(case_name,"energy_alpha")==0)
                            exec_ok = exec_ok && alpha(64,64)==0 && alpha(119,64)>.9f && alpha(1,1)==0;
                        if (std::strcmp(case_name,"energy_flame")==0)
                            exec_ok = exec_ok && st.min_a==1 && st.max_a==1;
                    }
                    if (identity || std::strcmp(case_name,"energy_empty_over")==0) {
                        for (unsigned y=0; y<kTestH; ++y) {
                            const auto* row=static_cast<const uint8_t*>(mapped.pData)+y*mapped.RowPitch;
                            if (std::memcmp(row, &card0[y*kTestW*4], kTestW*8) != 0) exec_ok=false;
                        }
                    } else if (conformal) {
                        // A nonempty solid must keep its center and expose a transparent outline.
                        const auto* mid = reinterpret_cast<const uint16_t*>(
                            static_cast<const uint8_t*>(mapped.pData)+(kTestH/2)*mapped.RowPitch);
                        exec_ok = exec_ok && mid[(kTestW/2)*4+3] == ink[3] &&
                                  st.alpha_pos_px > kTestW*kTestH/3 && st.alpha_pos_px < kTestW*kTestH*95/100;
                    }
                    if (std::strcmp(case_name,"vortex_reverse_unlit")==0) {
                        // Compare the GPU footprint to an independent 64-sample
                        // integration of the inverse map along the radial axis.
                        const auto read = [&](int x,int y) {
                            x = std::clamp(x,0,int(kTestW)-1);
                            y = std::clamp(y,0,int(kTestH)-1);
                            return double(f16_to_f32(card0[(y*kTestW+x)*4]));
                        };
                        const auto sample = [&](double u, double v) {
                            int x = int(std::floor(u)), y = int(std::floor(v));
                            u-=x; v-=y;
                            return (read(x,y)*(1-u)+read(x+1,y)*u)*(1-v) +
                                   (read(x,y+1)*(1-u)+read(x+1,y+1)*u)*v;
                        };
                        double filtered=0, nearest=0;
                        size_t n=0;
                        const double R=kTestH*.5;
                        for (uint32_t y=0; y<kTestH; ++y) {
                            const auto* row=reinterpret_cast<const uint16_t*>(
                                static_cast<const uint8_t*>(mapped.pData)+y*mapped.RowPitch);
                            for (uint32_t x=0; x<kTestW; ++x) {
                                double dx=x+.5-kTestW*.5, dy=y+.5-R;
                                double r=std::sqrt(dx*dx+dy*dy);
                                if (r<6 || r>R*.77) continue;
                                const auto lookup = [&](double radius) {
                                    double u=1-radius/R;
                                    double a=std::atan2(dy,dx)-sc.cbuf[10]*(R-radius)*u*u*(3-2*u);
                                    return sample(kTestW*.5-.5+r*std::cos(a),R-.5+r*std::sin(a));
                                };
                                double ref=0;
                                for (int j=0;j<64;++j) ref+=lookup(r+(j+.5)/64-.5)/64;
                                nearest+=std::abs(ref-lookup(r));
                                filtered+=std::abs(ref-f16_to_f32(row[x*4]));
                                ++n;
                            }
                        }
                        std::printf("  [INFO] vortex MAE vs radial reference, single=%.6f filtered=%.6f\n",
                                    nearest/double(n),filtered/double(n));
                        exec_ok = exec_ok && n>0 && filtered < nearest*.5;
                    }
                    if (tear) {
                        // Bound the entire wavy seam, then check the untouched border on both sides.
                        const float angle = sc.cbuf[3];
                        const float limit = sc.cbuf[2]*sc.cbuf[4] + sc.cbuf[5]*kTestH*.08f*1.45f + 2.f;
                        for (uint32_t y = 0; y < kTestH; ++y) {
                            const auto* row = reinterpret_cast<const uint16_t*>(
                                static_cast<const uint8_t*>(mapped.pData) + y*mapped.RowPitch);
                            for (uint32_t x = 0; x < kTestW; ++x) {
                                const float d = (y+.5f-kTestH*.5f)*std::cos(angle) - (x+.5f-kTestW*.5f)*std::sin(angle);
                                if (std::abs(d) > limit && row[4*x+3] != ink[3]) exec_ok = false;
                                if (std::abs(d) < 3.f && row[4*x+3] != 0) exec_ok = false;
                            }
                        }
                    }
                    if (std::strcmp(sc.entry, "alpha_halftone_mask") == 0) {
                        double sum = 0;
                        for (unsigned y = 32; y < 96; ++y) {
                            const auto* row = reinterpret_cast<const uint16_t*>(
                                static_cast<const uint8_t*>(mapped.pData) + y*mapped.RowPitch);
                            for (unsigned x = 32; x < 96; ++x) sum += f16_to_f32(row[4*x+3]);
                        }
                        std::printf("  [INFO] 25%% dot coverage: %.6f\n", sum/4096);
                        exec_ok = exec_ok && std::abs(sum/4096 - 0.25) < 0.015;
                    }
                    if (std::strcmp(sc.entry, "ps_polygon_coverage") == 0) {
                        // Brute force in double precision, without shader tile rejection.
                        const auto hit = [&](double x, double y) {
                            if (!composite) {
                                const double dx=std::abs(x)-20,dy=std::abs(y)-15;
                                const double d=std::hypot(std::max(dx,0.),std::max(dy,0.))
                                    + std::min(0.,std::max(dx,dy));
                                return (sc.cbuf[3] < 0 ? d : std::abs(d)) <= sc.cbuf[2];
                            }
                            bool inside=false;
                            const int n=static_cast<int>(std::abs(sc.cbuf[3]));
                            for (int a=n-1,b=0;b<n;a=b++) {
                                const double ax=sc.cbuf[4+2*a],ay=sc.cbuf[5+2*a];
                                const double bx=sc.cbuf[4+2*b],by=sc.cbuf[5+2*b];
                                const double u=bx-ax,v=by-ay,len2=u*u+v*v;
                                if ((ay>y)!=(by>y) && x<ax+u*(y-ay)/v) inside=!inside;
                                const double t=len2 ? std::clamp(((x-ax)*u+(y-ay)*v)/len2,0.,1.) : 0;
                                const double dx=x-ax-u*t,dy=y-ay-v*t;
                                if (dx*dx+dy*dy<=sc.cbuf[2]*sc.cbuf[2]) return true;
                            }
                            return sc.cbuf[3]<0 && inside;
                        };
                        const int grid=composite ? 16 : 8;
                        const auto mid = ((kTestH/2)*kTestW + kTestW/2)*4;
                        double peak = 0.0;
                        unsigned partial = 0;
                        for (unsigned y = 0; y < kTestH; ++y) {
                            const auto* row = reinterpret_cast<const uint16_t*>(
                                static_cast<const uint8_t*>(mapped.pData) + y*mapped.RowPitch);
                            for (unsigned x = 0; x < kTestW; ++x) {
                                unsigned hits = 0;
                                for (int i=0;i<grid*grid;++i)
                                    hits += hit(x + ((i%grid)+0.5)/grid-sc.cbuf[0],
                                                y + ((i/grid)+0.5)/grid-sc.cbuf[1]);
                                const double coverage=double(hits)/(grid*grid);
                                if (coverage>0 && coverage<1) ++partial;
                                for (int c=0;c<4;++c) {
                                    const double want = composite
                                        ? foreground[c]*coverage+background[c]*(1-foreground[3]*coverage)
                                        : f16_to_f32(card0[mid+c])*coverage;
                                    peak = std::max(peak,std::abs(f16_to_f32(row[4*x+c])-want));
                                }
                            }
                        }
                        std::printf("  [INFO] polygon partial=%u max RGBA error=%.8f\n",partial,peak);
                        exec_ok = exec_ok && partial > 100 && peak <= 0.0005;
                    }
                    raw_ctx->Unmap(ps_stage.Get(), 0);
                } else {
                    exec_ok = false;
                }
            } else {
                ComPtr<ID3D11ComputeShader> cs;
                if (FAILED(raw_dev->CreateComputeShader(
                        sh_blob->GetBufferPointer(), sh_blob->GetBufferSize(), nullptr, cs.GetAddressOf()))) {
                    std::fprintf(stderr, "  [FAIL] CreateComputeShader failed for %s\n", sc.entry);
                    ++failures;
                    continue;
                }

                ComPtr<ID3D11Texture2D> uav_tex, cs_stage;
                ComPtr<ID3D11UnorderedAccessView> uav;
                D3D11_TEXTURE2D_DESC td{};
                td.Width            = sc.uav_w;
                td.Height           = sc.uav_h;
                td.MipLevels        = 1;
                td.ArraySize        = 1;
                td.Format           = DXGI_FORMAT_R16G16B16A16_FLOAT;
                td.SampleDesc.Count = 1;
                td.Usage            = D3D11_USAGE_DEFAULT;
                td.BindFlags        = D3D11_BIND_UNORDERED_ACCESS;
                if (FAILED(raw_dev->CreateTexture2D(&td, nullptr, uav_tex.GetAddressOf())) ||
                    FAILED(raw_dev->CreateUnorderedAccessView(uav_tex.Get(), nullptr, uav.GetAddressOf()))) {
                    std::fprintf(stderr, "  [FAIL] Failed to create CS UAV for %s\n", sc.entry);
                    ++failures;
                    continue;
                }
                td.Usage          = D3D11_USAGE_STAGING;
                td.BindFlags      = 0;
                td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                if (FAILED(raw_dev->CreateTexture2D(&td, nullptr, cs_stage.GetAddressOf()))) {
                    std::fprintf(stderr, "  [FAIL] Failed to create CS staging for %s\n", sc.entry);
                    ++failures;
                    continue;
                }

                const float zero_f[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
                raw_ctx->ClearUnorderedAccessViewFloat(uav.Get(), zero_f);

                ID3D11ShaderResourceView* srvs[1] = { srv0.Get() };
                ID3D11UnorderedAccessView* uavs[1] = { uav.Get() };
                ID3D11Buffer* cbs[1] = { cbuf.Get() };

                raw_ctx->CSSetShader(cs.Get(), nullptr, 0);
                raw_ctx->CSSetShaderResources(0, 1, srvs);
                raw_ctx->CSSetUnorderedAccessViews(0, 1, uavs, nullptr);
                raw_ctx->CSSetConstantBuffers(0, 1, cbs);
                raw_ctx->Dispatch(sc.disp_x, sc.disp_y, sc.disp_z);

                ID3D11ShaderResourceView* null_srvs[1] = {};
                ID3D11UnorderedAccessView* null_uavs[1] = {};
                ID3D11Buffer* null_cbs[1] = {};
                raw_ctx->CSSetShaderResources(0, 1, null_srvs);
                raw_ctx->CSSetUnorderedAccessViews(0, 1, null_uavs, nullptr);
                raw_ctx->CSSetConstantBuffers(0, 1, null_cbs);
                raw_ctx->CSSetShader(nullptr, nullptr, 0);

                raw_ctx->CopyResource(cs_stage.Get(), uav_tex.Get());
                D3D11_MAPPED_SUBRESOURCE mapped{};
                if (SUCCEEDED(raw_ctx->Map(cs_stage.Get(), 0, D3D11_MAP_READ, 0, &mapped))) {
                    st = analyze_fp16_buffer(
                        static_cast<const uint16_t*>(mapped.pData), sc.uav_w, sc.uav_h, mapped.RowPitch);
                    exec_ok = exec_ok && save_frame(sc.entry, mapped, sc.uav_w, sc.uav_h);
                    if (std::strcmp(sc.entry, "crush_scan") == 0 && (sc.cbuf[7] == 0.f || sc.cbuf[7] == 3.f)) {
                        double max_error = 0.0;
                        unsigned active = 0;
                        for (unsigned y = sc.uav_h / 2; y < sc.uav_h; ++y) {
                            const auto* row = reinterpret_cast<const uint16_t*>(
                                static_cast<const uint8_t*>(mapped.pData) + y*mapped.RowPitch);
                            for (unsigned x = 0; x < sc.uav_w; ++x) {
                                const double alpha = f16_to_f32(row[4*x+3]);
                                if (alpha > 0) ++active;
                                const double gray = alpha * (128.0 / 255.0);
                                for (unsigned c = 0; c < 3; ++c) {
                                    max_error = std::max(max_error, std::abs(f16_to_f32(row[4*x+c])-gray));
                                }
                            }
                        }
                        exec_ok = exec_ok && max_error < .001 && ((active == 0) == (sc.cbuf[7] == 3.f));
                    }
                    // This fixture uses one shared luma CDF. Check every bin,
                    // including its normalization and channel replication.
                    if (std::strcmp(sc.entry, "cs_auto_hist") == 0) {
                        const auto* row = static_cast<const uint16_t*>(mapped.pData);
                        float last = 0;
                        for (uint32_t x = 0; x < sc.uav_w; ++x) {
                            const float v = f16_to_f32(row[4*x]);
                            exec_ok = exec_ok && v >= last && v <= 1.0f &&
                                row[4*x] == row[4*x+1] && row[4*x] == row[4*x+2] &&
                                f16_to_f32(row[4*x+3]) == 1.0f;
                            last = v;
                        }
                        exec_ok = exec_ok && f16_to_f32(row[0]) == 0 && last == 1;
                    }
                    raw_ctx->Unmap(cs_stage.Get(), 0);
                } else {
                    exec_ok = false;
                }
            }

            const uint64_t prev_err = dbg_errors;
            const uint64_t prev_warn = dbg_warnings;
            drain_info_queue(info_queue.Get(), dbg_errors, dbg_warnings, sc.entry);

            const bool finite_ok = (st.nan_count == 0 && st.inf_count == 0);
            const bool energy_ok = (st.lit_px > 0 && st.sum_abs > 1e-3);
            const bool range_ok  = (!sc.check_non_constant) || ((st.max_rgb - st.min_rgb) > 1e-4);
            const bool alpha_ok  = (!sc.check_alpha_bounds) ||
                                   (st.min_a >= -1e-3 && st.max_a <= 1.05 && st.alpha_pos_px > 0);
            const bool dbg_ok    = (dbg_errors == prev_err && dbg_warnings == prev_warn);
            const bool case_ok   = exec_ok && finite_ok && energy_ok && range_ok && alpha_ok && dbg_ok;

            if (case_ok) {
                ++passed;
                std::printf(
                    "  [PASS] %-4s %-22s | lit=%6llu | rgb=[%6.3f, %6.3f] | a=[%.3f, %.3f] | nan=%llu inf=%llu\n",
                    sc.is_compute ? "CS" : "PS",
                    case_name,
                    static_cast<unsigned long long>(st.lit_px),
                    st.min_rgb, st.max_rgb, st.min_a, st.max_a,
                    static_cast<unsigned long long>(st.nan_count),
                    static_cast<unsigned long long>(st.inf_count));
            } else {
                ++failures;
                std::fprintf(
                    stderr,
                    "  [FAIL] %-4s %-22s | exec=%d finite=%d energy=%d range=%d alpha=%d dbg=%d | "
                    "lit=%llu rgb=[%.3f, %.3f] a=[%.3f, %.3f] nan=%llu inf=%llu\n",
                    sc.is_compute ? "CS" : "PS",
                    case_name,
                    exec_ok ? 1 : 0, finite_ok ? 1 : 0, energy_ok ? 1 : 0,
                    range_ok ? 1 : 0, alpha_ok ? 1 : 0, dbg_ok ? 1 : 0,
                    static_cast<unsigned long long>(st.lit_px),
                    st.min_rgb, st.max_rgb, st.min_a, st.max_a,
                    static_cast<unsigned long long>(st.nan_count),
                    static_cast<unsigned long long>(st.inf_count));
            }
        }

        raw_ctx->ClearState();
        raw_ctx->Flush();
        drain_info_queue(info_queue.Get(), dbg_errors, dbg_warnings, "teardown");
    }

    const ULONG ctx_rc = raw_ctx->Release();
    const ULONG dev_rc = raw_dev->Release();
    raw_ctx = nullptr;
    raw_dev = nullptr;

    std::printf("  D3D11 Debug Layer: errors=%llu, warnings=%llu\n",
                static_cast<unsigned long long>(dbg_errors),
                static_cast<unsigned long long>(dbg_warnings));
    std::printf("  Final COM RefCounts: ctx_rc=%lu, dev_rc=%lu\n",
                static_cast<unsigned long>(ctx_rc),
                static_cast<unsigned long>(dev_rc));

    if (dbg_errors != 0 || dbg_warnings != 0) ++failures;
    if (ctx_rc != 0 || dev_rc != 0) ++failures;

    std::printf("=== Headless Visual Shader Regression Summary: PASSED=%d FAILED=%d | %s ===\n",
                passed, failures, (failures == 0) ? "ALL PASS" : "FAILED");
    return (failures == 0) ? 0 : 1;
}
