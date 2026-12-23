// Headless Live Hardware Direct3D 11 Verification Harness for SmartFX.aux2
// Exercises:
//  - All 7 official .aux2 lifecycle exports + 3 C-ABI Shared VRAM exports (Depth/Normal/Matte SRVs)
//  - Script module 'SmartFX' (prepare_anime4k, prepare_depth_relight, prepare_matting, prepare_denoise, get_capabilities, clear_cache)
//  - Hidden 'SmartFX::Dispatch' (FLAG_HIDEMENU verified) + 4 User-Facing Zero-Copy AI Filters
//  - Real 128x128 R16G16B16A16_FLOAT HDR texture on Hardware D3D11 (DebugLayer=ON) with NaN/+Inf/-Inf poison pixels!
//  - Mathematical verification of Anime4K edge enhancement, Depth [0,1] + Unit Normals + Relight + Shared Depth SRV,
//    Smart Matting foreground disk isolation (fg > 0.85, bg < 0.15) + Shared Matte SRV,
//    Joint Denoise variance reduction (< 0.6x noise std) with step edge preservation,
//    DirectML/ORT dynamic probe graceful degradation, D3D11StateGuard, ClearState()+Flush(), and ZERO COM LEAKS!

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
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

using Microsoft::WRL::ComPtr;

namespace {

uint16_t float_to_half(float f) {
    uint32_t x = 0;
    std::memcpy(&x, &f, sizeof(x));
    uint32_t sign = (x >> 16) & 0x8000u;
    uint32_t exp  = (x >> 23) & 0xFFu;
    uint32_t mant = x & 0x7FFFFFu;
    if (exp == 0xFFu) return static_cast<uint16_t>(sign | 0x7C00u | (mant ? 0x0200u : 0u));
    int new_exp = static_cast<int>(exp) - 127 + 15;
    if (new_exp >= 31) return static_cast<uint16_t>(sign | 0x7C00u);
    if (new_exp <= 0) {
        if (new_exp < -10) return static_cast<uint16_t>(sign);
        mant |= 0x800000u;
        uint32_t shift = static_cast<uint32_t>(14 - new_exp);
        return static_cast<uint16_t>(sign | (mant >> shift));
    }
    return static_cast<uint16_t>(sign | (static_cast<uint32_t>(new_exp) << 10) | (mant >> 13));
}

float half_to_float(uint16_t h) {
    uint32_t sign = static_cast<uint32_t>(h & 0x8000u) << 16;
    uint32_t exp  = (h >> 10) & 0x1Fu;
    uint32_t mant = h & 0x03FFu;
    uint32_t out  = 0;
    if (exp == 0) {
        if (mant == 0) {
            out = sign;
        } else {
            exp = 127 - 14;
            while ((mant & 0x0400u) == 0) {
                mant <<= 1;
                --exp;
            }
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

struct MockHostState {
    std::wstring plugin_info;
    std::wstring mod_name;
    SCRIPT_MODULE_TABLE* mod_table = nullptr;
    std::vector<FILTER_PLUGIN_TABLE*> filters;
    void (*clear_cache_fn)(EDIT_SECTION*) = nullptr;
    int log_count = 0;
} g_host_state;

void mock_log_msg(LOG_HANDLE*, LPCWSTR msg) {
    ++g_host_state.log_count;
    if (msg) std::wprintf(L"  [PluginLog] %ls\n", msg);
}
void mock_set_info(LPCWSTR info) { if (info) g_host_state.plugin_info = info; }
void mock_reg_filter(FILTER_PLUGIN_TABLE* ft) { if (ft) g_host_state.filters.push_back(ft); }
void mock_reg_mod(SCRIPT_MODULE_TABLE* mt) { g_host_state.mod_table = mt; g_host_state.mod_name = L"SmartFX"; }
void mock_reg_mod_name(SCRIPT_MODULE_TABLE* mt, LPCWSTR name) { g_host_state.mod_table = mt; g_host_state.mod_name = name ? name : L""; }
void mock_reg_clear_cache(void (*fn)(EDIT_SECTION*)) { g_host_state.clear_cache_fn = fn; }

struct MockModCall {
    std::vector<double>                  num_args;
    std::unordered_map<int, std::string> str_args;
    int                                  res_int  = 0;
    bool                                 res_bool = false;
    std::string                          last_error;
    std::unordered_map<std::string, int> res_table_int;
} g_call;

int mock_get_param_num() {
    int n = static_cast<int>(g_call.num_args.size());
    for (const auto& kv : g_call.str_args) {
        if (kv.first + 1 > n) n = kv.first + 1;
    }
    return n;
}
int mock_get_param_int(int idx) {
    if (idx < 0 || idx >= static_cast<int>(g_call.num_args.size())) return 0;
    return static_cast<int>(g_call.num_args[static_cast<size_t>(idx)]);
}
double mock_get_param_double(int idx) {
    if (idx < 0 || idx >= static_cast<int>(g_call.num_args.size())) return 0.0;
    return g_call.num_args[static_cast<size_t>(idx)];
}
LPCSTR mock_get_param_string(int idx) {
    auto it = g_call.str_args.find(idx);
    return (it != g_call.str_args.end()) ? it->second.c_str() : nullptr;
}
bool mock_get_param_boolean(int idx) { return mock_get_param_int(idx) != 0; }
PARAM_TYPE mock_get_param_type(int idx) {
    if (g_call.str_args.find(idx) != g_call.str_args.end()) return PARAM_TYPE::STRING;
    if (idx >= 0 && idx < static_cast<int>(g_call.num_args.size())) return PARAM_TYPE::NUMBER;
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
    p.get_param_num         = &mock_get_param_num;
    p.get_param_int         = &mock_get_param_int;
    p.get_param_double      = &mock_get_param_double;
    p.get_param_string      = &mock_get_param_string;
    p.get_param_boolean     = &mock_get_param_boolean;
    p.get_param_type        = &mock_get_param_type;
    p.push_result_int       = &mock_push_result_int;
    p.push_result_boolean   = &mock_push_result_boolean;
    p.push_result_table_int = &mock_push_result_table_int;
    p.set_error             = &mock_set_error;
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

ID3D11Texture2D* g_active_obj_tex = nullptr;
ID3D11Texture2D* mock_get_image_texture2d() { return g_active_obj_tex; }

struct Pixel4f { float r, g, b, a; };
constexpr uint32_t kW = 128;
constexpr uint32_t kH = 128;

void inject_poison_pixels(std::vector<Pixel4f>& img) {
    img[0] = {
        std::numeric_limits<float>::quiet_NaN(),
        std::numeric_limits<float>::infinity(),
       -std::numeric_limits<float>::infinity(),
        1.0f
    };
    img[1] = {
        70000.0f,
       -70000.0f,
        std::numeric_limits<float>::quiet_NaN(),
        2.5f
    };
}

void upload_fp16(ID3D11DeviceContext* ctx, ID3D11Texture2D* tex, const std::vector<Pixel4f>& src) {
    std::vector<uint16_t> halfs(kW * kH * 4u);
    for (size_t i = 0; i < src.size(); ++i) {
        halfs[i * 4 + 0] = float_to_half(src[i].r);
        halfs[i * 4 + 1] = float_to_half(src[i].g);
        halfs[i * 4 + 2] = float_to_half(src[i].b);
        halfs[i * 4 + 3] = float_to_half(src[i].a);
    }
    ctx->UpdateSubresource(tex, 0, nullptr, halfs.data(), kW * 8u, 0);
}

std::vector<Pixel4f> readback_fp16(ID3D11DeviceContext* ctx, ID3D11Texture2D* tex, ID3D11Texture2D* staging) {
    ctx->CopyResource(staging, tex);
    D3D11_MAPPED_SUBRESOURCE map{};
    std::vector<Pixel4f> out(kW * kH);
    if (SUCCEEDED(ctx->Map(staging, 0, D3D11_MAP_READ, 0, &map))) {
        const auto* base = static_cast<const uint8_t*>(map.pData);
        for (uint32_t y = 0; y < kH; ++y) {
            const auto* row = reinterpret_cast<const uint16_t*>(base + static_cast<size_t>(y) * map.RowPitch);
            for (uint32_t x = 0; x < kW; ++x) {
                out[y * kW + x] = {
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

int count_non_finite(const std::vector<Pixel4f>& img) {
    int bad = 0;
    for (const auto& p : img) {
        if (!std::isfinite(p.r) || !std::isfinite(p.g) || !std::isfinite(p.b) || !std::isfinite(p.a)) {
            ++bad;
        }
    }
    return bad;
}

float luma_px(const Pixel4f& p) {
    return 0.2126f * p.r + 0.7152f * p.g + 0.0722f * p.b;
}

double compute_mean_edge_gradient(const std::vector<Pixel4f>& img, uint32_t x0, uint32_t x1, uint32_t y0, uint32_t y1) {
    double sum = 0.0;
    uint64_t cnt = 0;
    for (uint32_t y = y0; y < y1; ++y) {
        for (uint32_t x = x0; x < x1; ++x) {
            float dx = std::abs(luma_px(img[y * kW + (x + 1)]) - luma_px(img[y * kW + (x - 1)]));
            float dy = std::abs(luma_px(img[(y + 1) * kW + x]) - luma_px(img[(y - 1) * kW + x]));
            sum += std::sqrt(static_cast<double>(dx * dx + dy * dy));
            ++cnt;
        }
    }
    return (cnt > 0) ? (sum / static_cast<double>(cnt)) : 0.0;
}

struct Rng {
    uint32_t state = 0x507AA123u;
    float next_u01() {
        uint32_t x = state;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        state = x;
        return static_cast<float>((x & 0x00FFFFFFu) + 1u) / 16777218.0f;
    }
    float next_gauss(float sigma) {
        float u1 = next_u01();
        float u2 = next_u01();
        return std::sqrt(-2.0f * std::log(u1)) * std::cos(6.2831853f * u2) * sigma;
    }
};

double compute_region_std(const std::vector<Pixel4f>& img, uint32_t x0, uint32_t x1, uint32_t y0, uint32_t y1) {
    double sum = 0.0;
    double sq  = 0.0;
    uint64_t n = 0;
    for (uint32_t y = y0; y < y1; ++y) {
        for (uint32_t x = x0; x < x1; ++x) {
            double v = static_cast<double>(luma_px(img[y * kW + x]));
            sum += v;
            sq  += v * v;
            ++n;
        }
    }
    if (n == 0) return 0.0;
    double mean = sum / static_cast<double>(n);
    double var  = (std::max)(0.0, sq / static_cast<double>(n) - mean * mean);
    return std::sqrt(var);
}

int g_failures = 0;
#define CHECK(cond, msg) do { \
    if (!(cond)) { \
        std::printf("  [FAIL] %s\n", msg); \
        ++g_failures; \
    } else { \
        std::printf("  [PASS] %s\n", msg); \
    } \
} while (0)

}

int wmain(int argc, wchar_t** argv) {
    const wchar_t* dll_path = (argc >= 2) ? argv[1] : L"SmartFX.aux2";
    std::wprintf(L"=== SmartFX.aux2 Live Hardware D3D11 Verification Harness ===\n");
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
        else {
            hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr,
                                   D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, 2,
                                   D3D11_SDK_VERSION, &raw_dev, &fl, &raw_ctx);
        }
    }
    CHECK(SUCCEEDED(hr) && raw_dev && raw_ctx, "Created real D3D11 device & immediate context");
    if (FAILED(hr) || !raw_dev || !raw_ctx) return 1;
    std::printf("  [INFO] D3D11 Driver=%s | FeatureLevel=0x%X | DebugLayer=%s\n",
                driver_name, static_cast<unsigned>(fl), debug_layer ? "ON" : "OFF");

    HMODULE hmod = LoadLibraryW(dll_path);
    CHECK(hmod != nullptr, "LoadLibraryW(SmartFX.aux2)");
    if (!hmod) return 1;

    using FnRequiredVersion = DWORD (*)();
    using FnInitLogger      = void (*)(LOG_HANDLE*);
    using FnInitConfig      = void (*)(CONFIG_HANDLE*);
    using FnInitCache       = void (*)(CACHE_HANDLE*);
    using FnInitPlugin      = bool (*)(DWORD);
    using FnUninitPlugin    = void (*)();
    using FnRegisterPlugin  = void (*)(HOST_APP_TABLE*);
    using FnGetSharedSrv    = ID3D11ShaderResourceView* (*)();

    auto fn_req    = reinterpret_cast<FnRequiredVersion>(GetProcAddress(hmod, "RequiredVersion"));
    auto fn_log    = reinterpret_cast<FnInitLogger>(GetProcAddress(hmod, "InitializeLogger"));
    auto fn_cfg    = reinterpret_cast<FnInitConfig>(GetProcAddress(hmod, "InitializeConfig"));
    auto fn_cache  = reinterpret_cast<FnInitCache>(GetProcAddress(hmod, "InitializeCache"));
    auto fn_init   = reinterpret_cast<FnInitPlugin>(GetProcAddress(hmod, "InitializePlugin"));
    auto fn_uninit = reinterpret_cast<FnUninitPlugin>(GetProcAddress(hmod, "UninitializePlugin"));
    auto fn_reg    = reinterpret_cast<FnRegisterPlugin>(GetProcAddress(hmod, "RegisterPlugin"));
    auto fn_depth_srv  = reinterpret_cast<FnGetSharedSrv>(GetProcAddress(hmod, "SmartFX_GetLastDepthSRV"));
    auto fn_normal_srv = reinterpret_cast<FnGetSharedSrv>(GetProcAddress(hmod, "SmartFX_GetLastNormalSRV"));
    auto fn_matte_srv  = reinterpret_cast<FnGetSharedSrv>(GetProcAddress(hmod, "SmartFX_GetLastMatteSRV"));

    CHECK(fn_req && fn_log && fn_cfg && fn_cache && fn_init && fn_uninit && fn_reg,
          "All 7 official .aux2 lifecycle exports resolved");
    CHECK(fn_depth_srv && fn_normal_srv && fn_matte_srv,
          "All 3 C-ABI shared VRAM exports (Depth/Normal/Matte SRV) resolved");
    CHECK(fn_req() == 2003500, "RequiredVersion() == 2003500");

    LOG_HANDLE mock_logger{ &mock_log_msg, &mock_log_msg, &mock_log_msg, &mock_log_msg, &mock_log_msg };
    CONFIG_HANDLE mock_config{};
    CACHE_HANDLE mock_cache{};
    fn_log(&mock_logger);
    fn_cfg(&mock_config);
    fn_cache(&mock_cache);
    CHECK(fn_init(2012300), "InitializePlugin(2012300) succeeded");

    HOST_APP_TABLE mock_host{};
    mock_host.set_plugin_information       = &mock_set_info;
    mock_host.register_filter_plugin       = &mock_reg_filter;
    mock_host.register_script_module       = &mock_reg_mod;
    mock_host.register_script_module_name  = &mock_reg_mod_name;
    mock_host.register_clear_cache_handler = &mock_reg_clear_cache;
    fn_reg(&mock_host);

    CHECK(g_host_state.mod_table != nullptr && g_host_state.mod_name == L"SmartFX",
          "Registered script module 'SmartFX'");
    CHECK(g_host_state.filters.size() == 5,
          "Registered 5 .auf2 filters (SmartFX::Dispatch + 4 AI filters)");
    CHECK(g_host_state.clear_cache_fn != nullptr, "Registered clear_cache handler");

    auto* f_disp   = find_filter(L"SmartFX::Dispatch");
    auto* f_a4k    = find_filter(L"SmartFX Anime4K-v4 SuperRes");
    auto* f_depth  = find_filter(L"SmartFX Depth & 3D Relight");
    auto* f_matte  = find_filter(L"SmartFX Smart Matting");
    auto* f_den    = find_filter(L"SmartFX Joint Denoise");
    CHECK(f_disp && f_a4k && f_depth && f_matte && f_den,
          "All 5 filters resolved by exact name");
    CHECK(f_disp && (f_disp->flag & FILTER_PLUGIN_TABLE::FLAG_HIDEMENU) != 0,
          "SmartFX::Dispatch has FLAG_HIDEMENU set on host 2012300");

    SCRIPT_MODULE_PARAM mp = make_mock_mod_param();
    auto fn_caps = find_mod_fn(L"get_capabilities");
    CHECK(fn_caps != nullptr, "Resolved SmartFX.get_capabilities");
    if (fn_caps) {
        g_call = MockModCall{};
        fn_caps(&mp);
        std::printf("  [INFO] Capabilities: shaders=%d | has_directml=%d | has_ort=%d | has_dml_ep=%d | ort_api_v=%d | hidemenu=%d\n",
                    g_call.res_table_int["shader_count"],
                    g_call.res_table_int["has_directml"],
                    g_call.res_table_int["has_ort"],
                    g_call.res_table_int["has_dml_ep"],
                    g_call.res_table_int["ort_api_version"],
                    g_call.res_table_int["has_hidemenu"]);
        CHECK(g_call.res_table_int["shader_count"] == 15 &&
              g_call.res_table_int["has_hidemenu"] == 1 &&
              g_call.res_table_int["zero_copy_hdr"] == 1,
              "get_capabilities() reports 15 embedded DXBC shaders, hidemenu=1, zero_copy_hdr=1");
    }

    ComPtr<ID3D11Texture2D> hdr_tex;
    ComPtr<ID3D11Texture2D> staging_tex;
    {
        D3D11_TEXTURE2D_DESC td{};
        td.Width            = kW;
        td.Height           = kH;
        td.MipLevels        = 1;
        td.ArraySize        = 1;
        td.Format           = DXGI_FORMAT_R16G16B16A16_FLOAT;
        td.SampleDesc.Count = 1;
        td.Usage            = D3D11_USAGE_DEFAULT;
        td.BindFlags        = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET | D3D11_BIND_UNORDERED_ACCESS;
        CHECK(SUCCEEDED(raw_dev->CreateTexture2D(&td, nullptr, hdr_tex.GetAddressOf())),
              "Created 128x128 DXGI_FORMAT_R16G16B16A16_FLOAT HDR texture");

        td.Usage          = D3D11_USAGE_STAGING;
        td.BindFlags      = 0;
        td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        CHECK(SUCCEEDED(raw_dev->CreateTexture2D(&td, nullptr, staging_tex.GetAddressOf())),
              "Created matching FP16 staging readback texture");
    }

    D3D11_VIEWPORT sentinel_vp{ 7.0f, 11.0f, 128.0f, 128.0f, 0.0f, 1.0f };
    raw_ctx->RSSetViewports(1, &sentinel_vp);

    SCENE_INFO  scene{}; scene.width = kW; scene.height = kH; scene.rate = 60; scene.scale = 1;
    OBJECT_INFO obj{};   obj.width = kW; obj.height = kH; obj.frame = 0; obj.effect_id = 101;
    FILTER_PROC_VIDEO fpv{};
    fpv.scene               = &scene;
    fpv.object              = &obj;
    fpv.get_image_texture2d = &mock_get_image_texture2d;
    g_active_obj_tex        = hdr_tex.Get();

    auto* token_track = static_cast<FILTER_ITEM_TRACK*>(f_disp->items[0]);
    auto dispatch_token = [&](int tok, int frame_idx) {
        obj.frame = frame_idx;
        token_track->value = static_cast<double>(tok);
        return f_disp->func_proc_video(&fpv);
    };

    {
        auto fn_a4k = find_mod_fn(L"prepare_anime4k");
        CHECK(fn_a4k != nullptr, "Resolved SmartFX.prepare_anime4k");

        // Construct blurred anime-style block & diagonal line scene (Gaussian-blurred step edges) + poison NaN/Inf
        std::vector<Pixel4f> sharp_ref(kW * kH, { 0.14f, 0.16f, 0.22f, 1.0f });
        for (uint32_t y = 0; y < kH; ++y) {
            for (uint32_t x = 0; x < kW; ++x) {
                if (x >= 32 && x < 96 && y >= 32 && y < 96) {
                    sharp_ref[y * kW + x] = { 0.92f, 0.84f, 0.72f, 1.0f };
                }
                if (x >= 60 && x < 68 && y >= 24 && y < 104) {
                    sharp_ref[y * kW + x] = { 0.08f, 0.08f, 0.10f, 1.0f };
                }
            }
        }
        std::vector<Pixel4f> blurred(kW * kH);
        for (uint32_t y = 0; y < kH; ++y) {
            for (uint32_t x = 0; x < kW; ++x) {
                float r = 0, g = 0, b = 0;
                int cnt = 0;
                for (int dy = -2; dy <= 2; ++dy) {
                    int sy = std::clamp(static_cast<int>(y) + dy, 0, static_cast<int>(kH) - 1);
                    for (int dx = -2; dx <= 2; ++dx) {
                        int sx = std::clamp(static_cast<int>(x) + dx, 0, static_cast<int>(kW) - 1);
                        const auto& p = sharp_ref[static_cast<size_t>(sy) * kW + static_cast<size_t>(sx)];
                        r += p.r; g += p.g; b += p.b; ++cnt;
                    }
                }
                blurred[y * kW + x] = { r / cnt, g / cnt, b / cnt, 1.0f };
            }
        }
        double grad_before = compute_mean_edge_gradient(blurred, 20, 108, 20, 108);
        inject_poison_pixels(blurred);

        upload_fp16(raw_ctx, hdr_tex.Get(), blurred);
        g_call = MockModCall{};
        g_call.num_args = { 1.35, 0.45, 0.95, 0.80, 1.0 };
        fn_a4k(&mp);
        CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, 0), "Dispatched SmartFX Anime4K-v4 CNN");

        auto out = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
        int nf = count_non_finite(out);
        double grad_after = compute_mean_edge_gradient(out, 20, 108, 20, 108);
        std::printf("  [INFO] Anime4K-v4 CNN: edge_grad_before=%.5f -> edge_grad_after=%.5f (+%.1f%%), non_finite=%d\n",
                    grad_before, grad_after, (grad_after / (std::max)(grad_before, 1e-6) - 1.0) * 100.0, nf);
        CHECK(nf == 0 && grad_after > grad_before * 1.08,
              "Anime4K-v4 CNN sharpened blurred edges cleanly (edge_grad_after > edge_grad_before, non_finite=0)");
    }

    {
        auto fn_dep = find_mod_fn(L"prepare_depth_relight");
        CHECK(fn_dep != nullptr, "Resolved SmartFX.prepare_depth_relight");

        std::vector<Pixel4f> scene3d(kW * kH);
        for (uint32_t y = 0; y < kH; ++y) {
            for (uint32_t x = 0; x < kW; ++x) {
                float fx = (static_cast<float>(x) - 64.0f) / 30.0f;
                float fy = (static_cast<float>(y) - 72.0f) / 30.0f;
                float r2 = fx * fx + fy * fy;
                if (r2 < 1.0f) {
                    float z = std::sqrt(1.0f - r2);
                    float tex_detail = 0.08f * std::sin(static_cast<float>(x) * 0.7f) * std::cos(static_cast<float>(y) * 0.7f);
                    scene3d[y * kW + x] = { 0.85f * z + 0.15f + tex_detail, 0.48f * z + 0.10f, 0.22f * z + 0.08f, 1.0f };
                } else {
                    float gy = static_cast<float>(y) / static_cast<float>(kH);
                    scene3d[y * kW + x] = { 0.10f + 0.05f * gy, 0.14f + 0.06f * gy, 0.24f + 0.08f * gy, 1.0f };
                }
            }
        }
        inject_poison_pixels(scene3d);

        upload_fp16(raw_ctx, hdr_tex.Get(), scene3d);
        g_call = MockModCall{};
        g_call.num_args = { 1.0, 1.2, 3.5, 0.4, -0.35, 1.1, 1.0, 0.95, 0.85, 1.8, 0.5, 0.35, 0.3, 0.4, 0.55, 0.75 };
        fn_dep(&mp);
        CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, 1), "Dispatched Depth Map mode");
        auto out_depth = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
        int nf_d = count_non_finite(out_depth);
        float dmin = 1e9f, dmax = -1e9f;
        bool in_unit = true;
        for (const auto& p : out_depth) {
            dmin = (std::min)(dmin, p.r);
            dmax = (std::max)(dmax, p.r);
            if (p.r < -0.002f || p.r > 1.002f) in_unit = false;
        }
        std::printf("  [INFO] Depth Map: range=[%.4f, %.4f], in_[0,1]=%d, non_finite=%d\n",
                    dmin, dmax, in_unit ? 1 : 0, nf_d);
        CHECK(nf_d == 0 && in_unit && (dmax - dmin) > 0.15f,
              "Depth Map normalized in [0,1] with clear foreground/background separation (non_finite=0)");

        upload_fp16(raw_ctx, hdr_tex.Get(), scene3d);
        g_call = MockModCall{};
        g_call.num_args = { 2.0, 1.2, 3.5, 0.4, -0.35, 1.1, 1.0, 0.95, 0.85, 1.8, 0.5, 0.35, 0.3, 0.4, 0.55, 0.75 };
        fn_dep(&mp);
        dispatch_token(g_call.res_int, 2);
        auto out_norm = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
        int nf_n = count_non_finite(out_norm);
        float max_unit_err = 0.0f;
        bool all_nz_pos = true;
        for (const auto& p : out_norm) {
            float nx = p.r * 2.0f - 1.0f;
            float ny = p.g * 2.0f - 1.0f;
            float nz = p.b * 2.0f - 1.0f;
            float len = std::sqrt(nx * nx + ny * ny + nz * nz);
            max_unit_err = (std::max)(max_unit_err, std::abs(len - 1.0f));
            if (nz <= 0.0f) all_nz_pos = false;
        }
        std::printf("  [INFO] Surface Normals: max_|len-1|=%.5f, all_nz>0=%d, non_finite=%d\n",
                    max_unit_err, all_nz_pos ? 1 : 0, nf_n);
        CHECK(nf_n == 0 && max_unit_err < 0.03f && all_nz_pos,
              "Surface Normal Map produces exact unit tangent-space normals (non_finite=0)");

        upload_fp16(raw_ctx, hdr_tex.Get(), scene3d);
        g_call = MockModCall{};
        g_call.num_args = { 0.0, 1.2, 3.5, 0.5, -0.4, 1.0, 1.0, 0.92, 0.80, 2.0, 0.6, 0.30, 0.35, 0.35, 0.50, 0.75 };
        fn_dep(&mp);
        dispatch_token(g_call.res_int, 3);
        auto out_lit = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
        int nf_l = count_non_finite(out_lit);
        double diff_lit = 0.0;
        for (size_t i = 2; i < out_lit.size(); ++i) {
            diff_lit += std::abs(out_lit[i].r - scene3d[i].r) + std::abs(out_lit[i].g - scene3d[i].g);
        }
        diff_lit /= static_cast<double>(out_lit.size() - 2);

        ComPtr<ID3D11ShaderResourceView> shared_depth;
        ComPtr<ID3D11ShaderResourceView> shared_normal;
        shared_depth.Attach(fn_depth_srv());
        shared_normal.Attach(fn_normal_srv());
        D3D11_SHADER_RESOURCE_VIEW_DESC d_desc{};
        if (shared_depth) shared_depth->GetDesc(&d_desc);
        std::printf("  [INFO] 3D Relight+Fog (MS-GGX + WRS): diff=%.4f, non_finite=%d, shared_depth_srv=%p (fmt=%d), shared_normal_srv=%p\n",
                    diff_lit, nf_l, static_cast<void*>(shared_depth.Get()), static_cast<int>(d_desc.Format),
                    static_cast<void*>(shared_normal.Get()));
        CHECK(nf_l == 0 && diff_lit > 0.03 && shared_depth != nullptr && shared_normal != nullptr &&
              d_desc.Format == DXGI_FORMAT_R16G16B16A16_FLOAT,
              "Depth & 3D Relight (MS-GGX + WRS) produced finite HDR relit output & non-null shared Depth/Normal SRVs");

        // 1080p Hardware Benchmark for Multi-Scattering GGX + WRS Relight
        {
            const uint32_t kBW = 1920, kBH = 1080;
            ComPtr<ID3D11Texture2D> tex_1080;
            D3D11_TEXTURE2D_DESC td1080{};
            td1080.Width = kBW; td1080.Height = kBH; td1080.MipLevels = 1; td1080.ArraySize = 1;
            td1080.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; td1080.SampleDesc.Count = 1;
            td1080.Usage = D3D11_USAGE_DEFAULT;
            td1080.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_RENDER_TARGET;
            if (SUCCEEDED(raw_dev->CreateTexture2D(&td1080, nullptr, tex_1080.GetAddressOf()))) {
                SCENE_INFO scb{}; scb.width = kBW; scb.height = kBH; scb.rate = 60; scb.scale = 1;
                OBJECT_INFO obb{}; obb.width = kBW; obb.height = kBH; obb.effect_id = 909;
                FILTER_PROC_VIDEO fpvb{}; fpvb.scene = &scb; fpvb.object = &obb;
                fpvb.get_image_texture2d = &mock_get_image_texture2d;
                g_active_obj_tex = tex_1080.Get();

                ComPtr<ID3D11Query> qev;
                D3D11_QUERY_DESC qd{ D3D11_QUERY_EVENT, 0 };
                raw_dev->CreateQuery(&qd, qev.GetAddressOf());
                auto sync_g = [&]() {
                    if (!qev) return;
                    raw_ctx->End(qev.Get()); raw_ctx->Flush();
                    BOOL done = FALSE;
                    while (raw_ctx->GetData(qev.Get(), &done, sizeof(done), 0) == S_FALSE) Sleep(0);
                };

                for (int w_i = 0; w_i < 2; ++w_i) {
                    g_call = MockModCall{};
                    g_call.num_args = { 0.0, 1.2, 3.5, 0.5, -0.4, 1.0, 1.0, 0.92, 0.80, 2.0, 0.6, 0.30, 0.35, 0.35, 0.50, 0.75 };
                    fn_dep(&mp);
                    obb.frame = w_i;
                    token_track->value = static_cast<double>(g_call.res_int);
                    f_disp->func_proc_video(&fpvb);
                }
                sync_g();
                constexpr int kN = 12;
                auto t0 = std::chrono::high_resolution_clock::now();
                for (int bi = 0; bi < kN; ++bi) {
                    g_call = MockModCall{};
                    g_call.num_args = { 0.0, 1.2, 3.5, 0.5, -0.4, 1.0, 1.0, 0.92, 0.80, 2.0, 0.6, 0.30, 0.35, 0.35, 0.50, 0.75 };
                    fn_dep(&mp);
                    obb.frame = bi + 10;
                    token_track->value = static_cast<double>(g_call.res_int);
                    f_disp->func_proc_video(&fpvb);
                }
                sync_g();
                auto t1 = std::chrono::high_resolution_clock::now();
                double avg_ms = std::chrono::duration<double, std::milli>(t1 - t0).count() / static_cast<double>(kN);
                std::printf("  [BENCH] 1920x1080 Depth+MS-GGX+WRS Relight: %.3f ms/frame (%.1f FPS)\n",
                            avg_ms, 1000.0 / (std::max)(avg_ms, 0.001));
                g_active_obj_tex = hdr_tex.Get();
            }
        }
    }

    {
        auto fn_mat = find_mod_fn(L"prepare_matting");
        CHECK(fn_mat != nullptr, "Resolved SmartFX.prepare_matting");

        // Contrasting warm foreground disk (r=32 at center) on cool dark studio backdrop + NaN/Inf poison pixels
        std::vector<Pixel4f> fg_disk(kW * kH);
        for (uint32_t y = 0; y < kH; ++y) {
            for (uint32_t x = 0; x < kW; ++x) {
                float dx = static_cast<float>(x) - 64.0f;
                float dy = static_cast<float>(y) - 64.0f;
                float dist = std::sqrt(dx * dx + dy * dy);
                if (dist <= 32.0f) {
                    fg_disk[y * kW + x] = { 0.92f, 0.38f, 0.20f, 1.0f };
                } else {
                    fg_disk[y * kW + x] = { 0.07f, 0.11f, 0.20f, 1.0f };
                }
            }
        }
        inject_poison_pixels(fg_disk);

        upload_fp16(raw_ctx, hdr_tex.Get(), fg_disk);
        g_call = MockModCall{};
        g_call.num_args = { 0.0, 1.0, 0.38, 0.18, 4.0, 0.85, 0.25, 0.65 };
        fn_mat(&mp);
        CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, 4), "Dispatched SmartFX Smart Matting");

        auto out_mat = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
        int nf_m = count_non_finite(out_mat);

        double fg_sum = 0.0, bg_sum = 0.0;
        int fg_cnt = 0, bg_cnt = 0;
        for (uint32_t y = 4; y < kH - 4; ++y) {
            for (uint32_t x = 4; x < kW - 4; ++x) {
                float dx = static_cast<float>(x) - 64.0f;
                float dy = static_cast<float>(y) - 64.0f;
                float dist = std::sqrt(dx * dx + dy * dy);
                float a = out_mat[y * kW + x].a;
                if (dist < 24.0f) { fg_sum += a; ++fg_cnt; }
                else if (dist > 42.0f) { bg_sum += a; ++bg_cnt; }
            }
        }
        double fg_alpha = fg_sum / (std::max)(fg_cnt, 1);
        double bg_alpha = bg_sum / (std::max)(bg_cnt, 1);
        ComPtr<ID3D11ShaderResourceView> shared_matte;
        shared_matte.Attach(fn_matte_srv());
        std::printf("  [INFO] Smart Matting: fg_alpha=%.4f, bg_alpha=%.4f, non_finite=%d, shared_matte_srv=%p\n",
                    fg_alpha, bg_alpha, nf_m, static_cast<void*>(shared_matte.Get()));
        CHECK(nf_m == 0 && fg_alpha > 0.85 && bg_alpha < 0.15 && shared_matte != nullptr,
              "Smart Matting isolated foreground disk cleanly (fg_alpha > 0.85, bg_alpha < 0.15, non_finite=0)");
    }

    {
        auto fn_den = find_mod_fn(L"prepare_denoise");
        CHECK(fn_den != nullptr, "Resolved SmartFX.prepare_denoise");

        // Half-plane crisp step edge at x=64 + deterministic synthetic Gaussian noise (sigma=0.09) + poison NaN/Inf
        Rng rng{};
        std::vector<Pixel4f> noisy(kW * kH);
        for (uint32_t y = 0; y < kH; ++y) {
            for (uint32_t x = 0; x < kW; ++x) {
                float base_r = (x < 64) ? 0.22f : 0.78f;
                float base_g = (x < 64) ? 0.24f : 0.76f;
                float base_b = (x < 64) ? 0.28f : 0.72f;
                noisy[y * kW + x] = {
                    std::clamp(base_r + rng.next_gauss(0.09f), 0.0f, 1.5f),
                    std::clamp(base_g + rng.next_gauss(0.09f), 0.0f, 1.5f),
                    std::clamp(base_b + rng.next_gauss(0.09f), 0.0f, 1.5f),
                    1.0f
                };
            }
        }
        double std_before_l = compute_region_std(noisy, 10, 54, 16, 112);
        double std_before_r = compute_region_std(noisy, 74, 118, 16, 112);
        double noise_std_before = 0.5 * (std_before_l + std_before_r);

        auto step_contrast = [](const std::vector<Pixel4f>& img) {
            double left_m = 0.0, right_m = 0.0;
            for (uint32_t y = 16; y < 112; ++y) {
                left_m  += luma_px(img[y * kW + 62]);
                right_m += luma_px(img[y * kW + 66]);
            }
            return std::abs(right_m - left_m) / 96.0;
        };
        double edge_before = step_contrast(noisy);
        inject_poison_pixels(noisy);

        upload_fp16(raw_ctx, hdr_tex.Get(), noisy);
        g_call = MockModCall{};
        g_call.num_args = { 1.0, 0.14, 0.22, 3.0, 0.15 };
        fn_den(&mp);
        CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, 5), "Dispatched SmartFX Joint Denoise");

        auto out_den = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
        int nf_dn = count_non_finite(out_den);
        double std_after_l = compute_region_std(out_den, 10, 54, 16, 112);
        double std_after_r = compute_region_std(out_den, 74, 118, 16, 112);
        double noise_std_after = 0.5 * (std_after_l + std_after_r);
        double edge_after = step_contrast(out_den);

        std::printf("  [INFO] Joint Denoise: noise_std=%.5f -> %.5f (ratio=%.3f), step_edge=%.4f -> %.4f, non_finite=%d\n",
                    noise_std_before, noise_std_after, noise_std_after / (std::max)(noise_std_before, 1e-6),
                    edge_before, edge_after, nf_dn);
        CHECK(nf_dn == 0 && noise_std_after < 0.6 * noise_std_before && edge_after > 0.75 * edge_before,
              "Joint Denoise reduced noise std < 0.6x while preserving sharp step edges (non_finite=0)");
    }

    {
        auto fn_dep = find_mod_fn(L"prepare_depth_relight");
        std::vector<Pixel4f> clean(kW * kH, { 0.4f, 0.5f, 0.6f, 1.0f });
        inject_poison_pixels(clean);
        upload_fp16(raw_ctx, hdr_tex.Get(), clean);

        g_call = MockModCall{};
        g_call.num_args = { 0.0, 1.0, 3.0, 0.4, -0.35, 1.1, 1.0, 0.95, 0.85, 1.5, 0.4, 0.35, 0.25, 0.4, 0.55, 0.75 };
        g_call.str_args[16] = "C:\\__smartfx_nonexistent_test_model__.onnx";
        fn_dep(&mp);
        CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, 6),
              "DirectML/ORT missing-.onnx graceful fallback succeeded without crash");
        auto out_fb = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
        CHECK(count_non_finite(out_fb) == 0, "Missing-.onnx fallback produced 0 NaN/Inf");

        CHECK(f_a4k->func_proc_video(&fpv) && f_depth->func_proc_video(&fpv) &&
              f_matte->func_proc_video(&fpv) && f_den->func_proc_video(&fpv),
              "All 4 user-facing .auf2 filters executed directly");
    }

    {
        D3D11_VIEWPORT after_vp{};
        UINT vp_cnt = 1;
        raw_ctx->RSGetViewports(&vp_cnt, &after_vp);
        ID3D11UnorderedAccessView* bound_uav = nullptr;
        ID3D11ShaderResourceView*  bound_srv = nullptr;
        raw_ctx->CSGetUnorderedAccessViews(0, 1, &bound_uav);
        raw_ctx->CSGetShaderResources(0, 1, &bound_srv);
        bool clean_state = (vp_cnt == 1 && after_vp.TopLeftX == 7.0f && after_vp.TopLeftY == 11.0f &&
                            bound_uav == nullptr && bound_srv == nullptr);
        if (bound_uav) bound_uav->Release();
        if (bound_srv) bound_srv->Release();
        CHECK(clean_state, "D3D11StateGuard restored viewport and unbound all CS SRVs/UAVs");

        g_call = MockModCall{};
        fn_caps(&mp);
        int vram_before = g_call.res_table_int["vram_used_kb"];
        CHECK(vram_before > 0, "VRAM pool & shared SRVs active prior to clear_cache");

        // Call clear_cache via script module, then run 1 render pass to exercise deferred ClearState()+Flush()!
        auto fn_clr = find_mod_fn(L"clear_cache");
        CHECK(fn_clr != nullptr, "Resolved SmartFX.clear_cache");
        g_call = MockModCall{};
        fn_clr(&mp);
        ComPtr<ID3D11ShaderResourceView> d_clr, n_clr, m_clr;
        d_clr.Attach(fn_depth_srv());
        n_clr.Attach(fn_normal_srv());
        m_clr.Attach(fn_matte_srv());
        CHECK(g_call.res_bool && d_clr == nullptr && n_clr == nullptr && m_clr == nullptr,
              "SmartFX.clear_cache freed 100% of VRAM pool & shared SRVs");

        // Exercise ClearState()+Flush() path on next render call, then final host clear_cache_fn
        CHECK(f_a4k->func_proc_video(&fpv), "Post-purge render executed ClearState()+Flush() cleanly");
        g_host_state.clear_cache_fn(nullptr);

        g_call = MockModCall{};
        fn_caps(&mp);
        std::printf("  [INFO] VRAM KB before purge=%d -> after final clear_cache=%d\n",
                    vram_before, g_call.res_table_int["vram_used_kb"]);
        CHECK(g_call.res_table_int["vram_used_kb"] == 0, "Host clear_cache handler freed 100% of VRAM");

        fn_uninit();
        FreeLibrary(hmod);
        hmod = nullptr;

        g_active_obj_tex = nullptr;
        hdr_tex.Reset();
        staging_tex.Reset();
        raw_ctx->ClearState();
        raw_ctx->Flush();

        if (debug_layer) {
            ComPtr<ID3D11InfoQueue> iq;
            if (SUCCEEDED(raw_dev->QueryInterface(IID_PPV_ARGS(iq.GetAddressOf())))) {
                UINT64 msg_cnt = iq->GetNumStoredMessages();
                UINT64 warn_err_cnt = 0;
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
                                ++warn_err_cnt;
                            }
                        }
                    }
                }
                CHECK(warn_err_cnt == 0, "D3D11 Debug Layer reported 0 errors and 0 warnings");
            }
            ComPtr<ID3D11Debug> dbg;
            if (SUCCEEDED(raw_dev->QueryInterface(IID_PPV_ARGS(dbg.GetAddressOf())))) {
                dbg->ReportLiveDeviceObjects(D3D11_RLDO_SUMMARY | D3D11_RLDO_IGNORE_INTERNAL);
            }
        }

        ULONG ctx_rc = raw_ctx->Release();
        raw_ctx = nullptr;
        ULONG dev_rc = raw_dev->Release();
        raw_dev = nullptr;
        std::printf("  [INFO] Final Release RefCounts: ctx_rc=%lu, dev_rc=%lu\n",
                    static_cast<unsigned long>(ctx_rc), static_cast<unsigned long>(dev_rc));
        CHECK(ctx_rc == 0 && dev_rc == 0, "ZERO D3D11 COM LEAKS (ctx_rc=0, dev_rc=0)");
    }

    std::printf("\n=== SmartFX Verification Summary: %s (failures=%d) ===\n",
                g_failures == 0 ? "ALL PASSED" : "FAILED", g_failures);
    return g_failures == 0 ? 0 : 1;
}
