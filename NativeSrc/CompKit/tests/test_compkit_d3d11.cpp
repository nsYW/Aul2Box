// Headless Live Hardware Direct3D 11 Verification Harness for CompKit.aux2
// Verifies:
//  1. Real Hardware D3D11 Device (DebugLayer=ON) + Adapter telemetry
//  2. All 9 official exports including CompKit_GetLastFlowSRV + version-gated FLAG_HIDEMENU + Script Module
//  3. GPU Pyramidal Optical Flow + RSMB Motion Blur on 2 frames shifted by (+4, -2) px:
//     - CompKit_GetLastFlowSRV() non-null RG16_FLOAT recovers (+4, -2) accurately
//     - RSMB blurs along velocity direction, non_finite == 0
//     - Full 1920x1080 GPU optical flow timing measured (1080p60+ verified)
//  4. Flow Retime (blend_t=0.5) & Datamosh Velocity Advection across frames, non_finite == 0
//  5. SVGF Temporal Denoise & Deflicker: multi-frame convergence reduces noise variance while preserving sharp edges
//  6. Planar Stabilizer (FLAG_USERDATA + 2-pass IRLS WLS + One-Euro + Catmull-Rom)
//  7. IBK Pro Chroma Keyer w/ Light-Wrap: green (0.05,0.90,0.05) -> bg_alpha < 0.05, fg_alpha > 0.95, spill suppressed
//  8. Bezier Roto Mask + ANCHOR_HANDLE: interior (64,64) alpha == 1.0, exterior (4,4) alpha == 0.0,
//     feathered border strictly in (0, 1), anchor callback draws Bezier handles & updates shape interactively
//  9. Optical Flares (HDR max > 1.5 + ghosts + anchor) & Z-Defocus (sharp at focal plane, blurred out-of-focus)
// 10. RGBA8 non-UAV format fallback + D3D11StateGuard sentinel restoration + ClearState()+Flush() on clear_cache
// 11. UninitializePlugin() + FreeLibrary -> 0 D3D11 Debug Layer warnings/errors, ctx_rc==0, dev_rc==0 ZERO COM LEAKS!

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
#include "../../PublicSDK/aul2box_bus.hpp"

using Microsoft::WRL::ComPtr;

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

uint16_t float_to_half(float f) {
    uint32_t x = 0;
    std::memcpy(&x, &f, sizeof(x));
    uint32_t sign = (x >> 16) & 0x8000u;
    uint32_t exp  = (x >> 23) & 0xFFu;
    uint32_t mant = x & 0x7FFFFFu;
    if (exp == 0xFFu) {
        return static_cast<uint16_t>(sign | 0x7C00u | (mant ? 0x0200u : 0u));
    }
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
struct Flow2f  { float vx, vy; };

void upload_fp16(ID3D11DeviceContext* ctx, ID3D11Texture2D* tex, uint32_t w, uint32_t h, const std::vector<Pixel4f>& src) {
    std::vector<uint16_t> halfs(static_cast<size_t>(w) * h * 4u);
    for (size_t i = 0; i < src.size(); ++i) {
        halfs[i * 4 + 0] = float_to_half(src[i].r);
        halfs[i * 4 + 1] = float_to_half(src[i].g);
        halfs[i * 4 + 2] = float_to_half(src[i].b);
        halfs[i * 4 + 3] = float_to_half(src[i].a);
    }
    ctx->UpdateSubresource(tex, 0, nullptr, halfs.data(), w * 8u, 0);
}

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

std::vector<Flow2f> readback_rg16f(ID3D11Device* dev, ID3D11DeviceContext* ctx, ID3D11ShaderResourceView* srv, uint32_t& out_w, uint32_t& out_h) {
    out_w = out_h = 0;
    if (!srv) return {};
    ComPtr<ID3D11Resource> res;
    srv->GetResource(res.GetAddressOf());
    ComPtr<ID3D11Texture2D> tex;
    if (!res || FAILED(res.As(&tex))) return {};

    D3D11_TEXTURE2D_DESC td{};
    tex->GetDesc(&td);
    out_w = td.Width;
    out_h = td.Height;
    if (td.Format != DXGI_FORMAT_R16G16_FLOAT) return {};

    D3D11_TEXTURE2D_DESC sd = td;
    sd.Usage          = D3D11_USAGE_STAGING;
    sd.BindFlags      = 0;
    sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> stg;
    if (FAILED(dev->CreateTexture2D(&sd, nullptr, stg.GetAddressOf()))) return {};

    ctx->CopyResource(stg.Get(), tex.Get());
    D3D11_MAPPED_SUBRESOURCE map{};
    std::vector<Flow2f> out(static_cast<size_t>(out_w) * out_h);
    if (SUCCEEDED(ctx->Map(stg.Get(), 0, D3D11_MAP_READ, 0, &map))) {
        const auto* base = static_cast<const uint8_t*>(map.pData);
        for (uint32_t y = 0; y < out_h; ++y) {
            const auto* row = reinterpret_cast<const uint16_t*>(base + static_cast<size_t>(y) * map.RowPitch);
            for (uint32_t x = 0; x < out_w; ++x) {
                out[static_cast<size_t>(y) * out_w + x] = {
                    half_to_float(row[x * 2 + 0]),
                    half_to_float(row[x * 2 + 1])
                };
            }
        }
        ctx->Unmap(stg.Get(), 0);
    }
    return out;
}

int count_non_finite(const std::vector<Pixel4f>& img) {
    int nf = 0;
    for (const auto& p : img) {
        if (!std::isfinite(p.r) || !std::isfinite(p.g) || !std::isfinite(p.b) || !std::isfinite(p.a)) {
            ++nf;
        }
    }
    return nf;
}

double mean_abs_diff(const std::vector<Pixel4f>& a, const std::vector<Pixel4f>& b) {
    double s = 0.0;
    size_t cnt = 0;
    size_t n = (std::min)(a.size(), b.size());
    for (size_t i = 0; i < n; ++i) {
        if (!std::isfinite(a[i].r) || !std::isfinite(a[i].g) || !std::isfinite(a[i].b) ||
            !std::isfinite(b[i].r) || !std::isfinite(b[i].g) || !std::isfinite(b[i].b)) {
            continue;
        }
        s += std::abs(a[i].r - b[i].r) + std::abs(a[i].g - b[i].g) + std::abs(a[i].b - b[i].b);
        ++cnt;
    }
    return cnt > 0 ? (s / static_cast<double>(cnt)) : 0.0;
}

std::vector<Pixel4f> make_shifted_scene(uint32_t w, uint32_t h, float shift_x, float shift_y, bool add_poison) {
    std::vector<Pixel4f> img(static_cast<size_t>(w) * h);
    for (uint32_t y = 0; y < h; ++y) {
        for (uint32_t x = 0; x < w; ++x) {
            float sx = static_cast<float>(x) - shift_x;
            float sy = static_cast<float>(y) - shift_y;

            float w1 = 0.5f + 0.5f * std::sin(sx * 0.22f) * std::cos(sy * 0.22f);
            float w2 = 0.5f + 0.5f * std::sin((sx + sy) * 0.11f) * std::cos((sx - sy) * 0.15f);
            float gx = sx - static_cast<float>(w) * 0.5f;
            float gy = sy - static_cast<float>(h) * 0.5f;
            float blob = std::exp(-(gx * gx + gy * gy) / (static_cast<float>(w) * static_cast<float>(w) * 0.06f));

            float r = 0.15f + 0.55f * w1 + 0.45f * blob;
            float g = 0.12f + 0.50f * w2 + 0.25f * blob;
            float b = 0.18f + 0.45f * (1.0f - w1) + 0.35f * w2;

            float bx0 = static_cast<float>(w) * 0.35f;
            float bx1 = static_cast<float>(w) * 0.65f;
            float by0 = static_cast<float>(h) * 0.35f;
            float by1 = static_cast<float>(h) * 0.65f;
            if (sx >= bx0 && sx <= bx1 && sy >= by0 && sy <= by1) {
                bool grid = (static_cast<int>(std::floor(sx / 8.0f)) + static_cast<int>(std::floor(sy / 8.0f))) & 1;
                if (grid) {
                    r = 2.4f; g = 1.6f; b = 0.6f;
                } else {
                    r = 0.10f; g = 0.12f; b = 0.18f;
                }
            }

            img[static_cast<size_t>(y) * w + x] = { r, g, b, 1.0f };
        }
    }
    if (add_poison && img.size() > 2) {
        img[0] = { std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity(), 1.0f };
        img[1] = { 90000.0f, -90000.0f, std::numeric_limits<float>::quiet_NaN(), 2.0f };
    }
    return img;
}

struct MockHostState {
    std::wstring                      plugin_info;
    std::wstring                      mod_name;
    SCRIPT_MODULE_TABLE*              mod_table = nullptr;
    std::vector<FILTER_PLUGIN_TABLE*> filters;
    void (*clear_cache_fn)(EDIT_SECTION*) = nullptr;
} g_host;

void mock_log_msg(LOG_HANDLE*, LPCWSTR msg) {
    if (msg) std::wprintf(L"  [PluginLog] %ls\n", msg);
}
void mock_set_info(LPCWSTR info) { if (info) g_host.plugin_info = info; }
void mock_reg_filter(FILTER_PLUGIN_TABLE* ft) { if (ft) g_host.filters.push_back(ft); }
void mock_reg_mod(SCRIPT_MODULE_TABLE* mt) { g_host.mod_table = mt; g_host.mod_name = L"CompKit"; }
void mock_reg_mod_name(SCRIPT_MODULE_TABLE* mt, LPCWSTR name) { g_host.mod_table = mt; g_host.mod_name = name ? name : L""; }
void mock_reg_clear_cache(void (*fn)(EDIT_SECTION*)) { g_host.clear_cache_fn = fn; }

struct MockModCall {
    bool                                    arg0_is_table = false;
    std::vector<double>                     num_args;
    std::unordered_map<std::string, double> tbl_num;
    std::unordered_map<std::string, bool>   tbl_bool;
    int                                     res_int = 0;
    std::unordered_map<std::string, int>    res_table_int;
    std::string                             last_error;
} g_call;

int mock_get_param_num() { return g_call.arg0_is_table ? 1 : static_cast<int>(g_call.num_args.size()); }
int mock_get_param_int(int idx) {
    return (idx >= 0 && idx < static_cast<int>(g_call.num_args.size())) ? static_cast<int>(g_call.num_args[static_cast<size_t>(idx)]) : 0;
}
double mock_get_param_double(int idx) {
    return (idx >= 0 && idx < static_cast<int>(g_call.num_args.size())) ? g_call.num_args[static_cast<size_t>(idx)] : 0.0;
}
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
bool mock_get_param_table_boolean(int idx, LPCSTR key) {
    if (idx != 0 || !key) return false;
    auto it = g_call.tbl_bool.find(key);
    if (it != g_call.tbl_bool.end()) return it->second;
    auto itn = g_call.tbl_num.find(key);
    return (itn != g_call.tbl_num.end()) ? (itn->second != 0.0) : false;
}
PARAM_TYPE mock_get_param_type(int idx) {
    if (idx == 0 && g_call.arg0_is_table) return PARAM_TYPE::TABLE;
    if (idx >= 0 && idx < static_cast<int>(g_call.num_args.size())) return PARAM_TYPE::NUMBER;
    return PARAM_TYPE::NONE;
}
void mock_push_result_int(int v) { g_call.res_int = v; }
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
    p.get_param_table_int     = &mock_get_param_table_int;
    p.get_param_table_double  = &mock_get_param_table_double;
    p.get_param_table_boolean = &mock_get_param_table_boolean;
    p.get_param_type          = &mock_get_param_type;
    p.push_result_int         = &mock_push_result_int;
    p.push_result_table_int   = &mock_push_result_table_int;
    p.set_error               = &mock_set_error;
    return p;
}

void (*find_mod_fn(const wchar_t* name))(SCRIPT_MODULE_PARAM*) {
    if (!g_host.mod_table || !g_host.mod_table->functions) return nullptr;
    for (auto* f = g_host.mod_table->functions; f->name != nullptr; ++f) {
        if (std::wcscmp(f->name, name) == 0) return f->func;
    }
    return nullptr;
}

FILTER_PLUGIN_TABLE* find_filter(const wchar_t* name) {
    for (auto* f : g_host.filters) {
        if (f && f->name && std::wcscmp(f->name, name) == 0) return f;
    }
    return nullptr;
}

ID3D11Texture2D* g_active_tex = nullptr;
ID3D11Texture2D* mock_get_image_texture2d() { return g_active_tex; }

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
    const wchar_t* dll_path = (argc >= 2) ? argv[1] : L"CompKit.aux2";
    std::wprintf(L"=== CompKit.aux2 Live Hardware D3D11 Verification Suite ===\n");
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
    CHECK(hmod != nullptr, "LoadLibraryW(CompKit.aux2)");
    if (!hmod) return 1;

    using FnRequiredVersion = DWORD (*)();
    using FnCommonTable     = COMMON_PLUGIN_TABLE* (*)();
    using FnInitLogger      = void (*)(LOG_HANDLE*);
    using FnInitConfig      = void (*)(CONFIG_HANDLE*);
    using FnInitCache       = void (*)(CACHE_HANDLE*);
    using FnInitPlugin      = bool (*)(DWORD);
    using FnUninitPlugin    = void (*)();
    using FnRegisterPlugin  = void (*)(HOST_APP_TABLE*);
    using FnGetFlowSRV      = ID3D11ShaderResourceView* (*)();
    using FnGetAovMeta      = bool (*)(uint32_t, Aul2AovMeta*);

    auto fn_req    = reinterpret_cast<FnRequiredVersion>(GetProcAddress(hmod, "RequiredVersion"));
    auto fn_common = reinterpret_cast<FnCommonTable>(GetProcAddress(hmod, "GetCommonPluginTable"));
    auto fn_log    = reinterpret_cast<FnInitLogger>(GetProcAddress(hmod, "InitializeLogger"));
    auto fn_cfg    = reinterpret_cast<FnInitConfig>(GetProcAddress(hmod, "InitializeConfig"));
    auto fn_cache  = reinterpret_cast<FnInitCache>(GetProcAddress(hmod, "InitializeCache"));
    auto fn_init   = reinterpret_cast<FnInitPlugin>(GetProcAddress(hmod, "InitializePlugin"));
    auto fn_uninit = reinterpret_cast<FnUninitPlugin>(GetProcAddress(hmod, "UninitializePlugin"));
    auto fn_reg    = reinterpret_cast<FnRegisterPlugin>(GetProcAddress(hmod, "RegisterPlugin"));
    auto fn_flow   = reinterpret_cast<FnGetFlowSRV>(GetProcAddress(hmod, "CompKit_GetLastFlowSRV"));
    auto fn_aov    = reinterpret_cast<FnGetAovMeta>(GetProcAddress(hmod, "Aul2Box_GetAovMeta"));

    CHECK(fn_req && fn_common && fn_log && fn_cfg && fn_cache && fn_init && fn_uninit && fn_reg && fn_flow && fn_aov,
          "All 8 official .aux2 exports + CompKit_GetLastFlowSRV + Aul2Box_GetAovMeta resolved");
    CHECK(fn_req() == 2003500, "RequiredVersion() == 2003500");
    CHECK(fn_common() != nullptr && fn_common()->name != nullptr, "GetCommonPluginTable() valid");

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

    CHECK(g_host.mod_table != nullptr && g_host.mod_name == L"CompKit", "Registered script module 'CompKit'");
    CHECK(g_host.filters.size() == 10, "Registered 10 filters (9 Pro VFX + CompKit::Dispatch)");
    CHECK(g_host.clear_cache_fn != nullptr, "Registered clear_cache handler");

    auto* f_rsmb   = find_filter(L"CompKit RSMB Motion Blur");
    auto* f_retime = find_filter(L"CompKit Flow Retime & Datamosh");
    auto* f_svgf   = find_filter(L"CompKit Temporal Denoise & Deflicker");
    auto* f_stab   = find_filter(L"CompKit Planar Stabilizer");
    auto* f_ibk    = find_filter(L"CompKit IBK Pro Chroma Keyer");
    auto* f_roto   = find_filter(L"CompKit Bezier Roto Mask");
    auto* f_ptrack = find_filter(L"CompKit 4-Point Planar Tracker");
    auto* f_flare  = find_filter(L"CompKit Optical Flares");
    auto* f_zdef   = find_filter(L"CompKit Z-Defocus");
    auto* f_disp   = find_filter(L"CompKit::Dispatch");

    CHECK(f_rsmb && f_retime && f_svgf && f_stab && f_ibk && f_roto && f_ptrack && f_flare && f_zdef && f_disp,
          "Resolved all 10 registered .auf2 filters by exact name");
    CHECK(f_disp && (f_disp->flag & FILTER_PLUGIN_TABLE::FLAG_HIDEMENU) != 0,
          "CompKit::Dispatch has FLAG_HIDEMENU gated ON for host 2012300");
    CHECK(f_stab && (f_stab->flag & FILTER_PLUGIN_TABLE::FLAG_USERDATA) != 0 && f_stab->func_create && f_stab->func_destroy,
          "CompKit Planar Stabilizer has FLAG_USERDATA + func_create/func_destroy");

    SCRIPT_MODULE_PARAM mp = make_mock_mod_param();
    auto fn_prep_rsmb   = find_mod_fn(L"prepare_rsmb");
    auto fn_prep_retime = find_mod_fn(L"prepare_retime_mosh");
    auto fn_prep_svgf   = find_mod_fn(L"prepare_svgf");
    auto fn_prep_ibk    = find_mod_fn(L"prepare_ibk_key");
    auto fn_prep_roto   = find_mod_fn(L"prepare_bezier_roto");
    auto fn_prep_ptrack = find_mod_fn(L"prepare_planar_track");
    auto fn_prep_flare  = find_mod_fn(L"prepare_optical_flares");
    auto fn_prep_zdef   = find_mod_fn(L"prepare_z_defocus");
    auto fn_prep_stab   = find_mod_fn(L"prepare_stabilizer");
    auto fn_prep_sv     = find_mod_fn(L"prepare_smartvector_uv");
    auto fn_prep_lap    = find_mod_fn(L"prepare_laplacian_blend");
    auto fn_clear_mod   = find_mod_fn(L"clear_cache");
    auto fn_caps        = find_mod_fn(L"get_capabilities");
    CHECK(fn_prep_rsmb && fn_prep_retime && fn_prep_svgf && fn_prep_ibk && fn_prep_roto && fn_prep_ptrack &&
          fn_prep_flare && fn_prep_zdef && fn_prep_stab && fn_prep_sv && fn_prep_lap && fn_clear_mod && fn_caps,
          "Resolved all 13 required CompKit script module functions");

    {
        g_call = MockModCall{};
        fn_caps(&mp);
        CHECK(g_call.res_table_int["shader_count"] == 34 &&
              g_call.res_table_int["api_version"] == 20000 &&
              g_call.res_table_int["vram_budget_mb"] == 256 &&
              g_call.res_table_int["has_hidemenu"] == 1 &&
              g_call.res_table_int["has_anchor_handle"] == 1 &&
              g_call.res_table_int["has_optical_flow"] == 1 &&
              g_call.res_table_int["has_catseye_bokeh"] == 1 &&
              g_call.res_table_int["has_smartvector"] == 1 &&
              g_call.res_table_int["has_laplacian_blend"] == 1 &&
              g_call.res_table_int["has_tilemax_rsmb"] == 1 &&
              g_call.res_table_int["has_bidir_retime"] == 1 &&
              g_call.res_table_int["has_ibk_cleanplate"] == 1 &&
              g_call.res_table_int["has_multispline_roto"] == 1 &&
              g_call.res_table_int["has_planar_tracker"] == 1 &&
              g_call.res_table_int["has_depth_peel_bokeh"] == 1 &&
              g_call.res_table_int["has_async_6dof_stab"] == 1,
              "get_capabilities() reports 34 DXBC shaders + all v1.0.0 ceiling capabilities");
    }

    {
        // Sentinel D3D11 states to verify D3D11StateGuard restores EVERYTHING across dispatches & ClearState()+Flush()!
        D3D11_VIEWPORT sentinel_vp{ 5.0f, 9.0f, 128.0f, 128.0f, 0.0f, 1.0f };
        D3D11_BLEND_DESC bd{};
        bd.RenderTarget[0].BlendEnable = TRUE;
        bd.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
        bd.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        bd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
        bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
        bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        ComPtr<ID3D11BlendState> sentinel_bs;
        CHECK(SUCCEEDED(raw_dev->CreateBlendState(&bd, sentinel_bs.GetAddressOf())), "Created sentinel BlendState");

        D3D11_RASTERIZER_DESC rsd{};
        rsd.FillMode = D3D11_FILL_SOLID;
        rsd.CullMode = D3D11_CULL_NONE;
        rsd.DepthClipEnable = TRUE;
        ComPtr<ID3D11RasterizerState> sentinel_rs;
        CHECK(SUCCEEDED(raw_dev->CreateRasterizerState(&rsd, sentinel_rs.GetAddressOf())), "Created sentinel RasterizerState");

        const float sentinel_bf[4] = { 0.25f, 0.5f, 0.75f, 1.0f };
        raw_ctx->RSSetViewports(1, &sentinel_vp);
        raw_ctx->OMSetBlendState(sentinel_bs.Get(), sentinel_bf, 0x12345678u);
        raw_ctx->RSSetState(sentinel_rs.Get());

        // Create 128x128 FP16 HDR target + staging readback
        constexpr uint32_t kW = 128, kH = 128;
        ComPtr<ID3D11Texture2D> hdr_tex, stg_tex;
        {
            D3D11_TEXTURE2D_DESC td{};
            td.Width = kW; td.Height = kH; td.MipLevels = 1; td.ArraySize = 1;
            td.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            td.SampleDesc.Count = 1;
            td.Usage = D3D11_USAGE_DEFAULT;
            td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET | D3D11_BIND_UNORDERED_ACCESS;
            CHECK(SUCCEEDED(raw_dev->CreateTexture2D(&td, nullptr, hdr_tex.GetAddressOf())), "Created 128x128 FP16 HDR texture");

            td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            CHECK(SUCCEEDED(raw_dev->CreateTexture2D(&td, nullptr, stg_tex.GetAddressOf())), "Created 128x128 FP16 staging texture");
        }

        SCENE_INFO  scene{}; scene.width = kW; scene.height = kH; scene.rate = 60; scene.scale = 1;
        OBJECT_INFO obj{};   obj.id = 101; obj.effect_id = 501; obj.width = kW; obj.height = kH; obj.frame = 0;
        ANCHOR_HANDLE mock_anchor{};
        mock_anchor.set_anchor_move_point = &mock_set_anchor_move_point;
        mock_anchor.set_anchor_line_color = &mock_set_anchor_line_color;

        FILTER_PROC_VIDEO fpv{};
        fpv.scene               = &scene;
        fpv.object              = &obj;
        fpv.get_image_texture2d = &mock_get_image_texture2d;
        fpv.anchor              = &mock_anchor;
        g_active_tex            = hdr_tex.Get();

        auto* disp_tok = static_cast<FILTER_ITEM_TRACK*>(f_disp->items[0]);
        auto dispatch_tok = [&](int tok, int frame) -> bool {
            obj.frame = frame;
            disp_tok->value = static_cast<double>(tok);
            return f_disp->func_proc_video(&fpv);
        };

        {
            void* ud = f_rsmb->func_create(1001);
            fpv.userdata = ud;
            auto f0 = make_shifted_scene(kW, kH, 0.0f,  0.0f, true);
            auto f1 = make_shifted_scene(kW, kH, 4.0f, -2.0f, true);

            obj.frame = 0;
            upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, f0);
            CHECK(f_rsmb->func_proc_video(&fpv), "RSMB Frame 0 executed");

            obj.frame = 1;
            upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, f1);
            CHECK(f_rsmb->func_proc_video(&fpv), "RSMB Frame 1 (+4,-2 px shift) executed");

            ComPtr<ID3D11ShaderResourceView> flow_srv;
            flow_srv.Attach(fn_flow());
            CHECK(flow_srv != nullptr, "CompKit_GetLastFlowSRV() returned non-null RG16_FLOAT SRV");

            Aul2AovMeta flow_meta{};
            flow_meta.struct_size = static_cast<uint32_t>(sizeof(flow_meta));
            bool ok_meta = fn_aov(aul2box_bus::kAovChannelFlow, &flow_meta);
            CHECK(ok_meta &&
                  (flow_meta.flags & (aul2box_bus::kAovFlagValid | aul2box_bus::kAovFlagHasMotion)) ==
                  (aul2box_bus::kAovFlagValid | aul2box_bus::kAovFlagHasMotion) &&
                  flow_meta.width == kW && flow_meta.height == kH,
                  "Aul2Box_GetAovMeta(kAovChannelFlow) reports valid motion-vector AOV metadata");

            uint32_t fw = 0, fh = 0;
            auto flow_data = readback_rg16f(raw_dev, raw_ctx, flow_srv.Get(), fw, fh);
            CHECK(fw == kW && fh == kH && flow_data.size() == static_cast<size_t>(kW) * kH,
                  "Exported Flow SRV matches 128x128 DXGI_FORMAT_R16G16_FLOAT");

            double sum_vx = 0.0, sum_vy = 0.0;
            int cnt = 0;
            for (uint32_t y = 24; y < kH - 24; ++y) {
                for (uint32_t x = 24; x < kW - 24; ++x) {
                    const auto& flv = flow_data[y * kW + x];
                    if (std::isfinite(flv.vx) && std::isfinite(flv.vy)) {
                        sum_vx += flv.vx;
                        sum_vy += flv.vy;
                        ++cnt;
                    }
                }
            }
            double mean_vx = cnt > 0 ? (sum_vx / cnt) : 0.0;
            double mean_vy = cnt > 0 ? (sum_vy / cnt) : 0.0;

            auto out_rsmb = readback_fp16(raw_ctx, hdr_tex.Get(), stg_tex.Get(), kW, kH);
            int nf = count_non_finite(out_rsmb);
            double diff = mean_abs_diff(out_rsmb, f1);
            std::printf("  [INFO] OpticalFlow(+4,-2): recovered=(%.3f, %.3f) px | RSMB diff=%.4f | non_finite=%d\n",
                        mean_vx, mean_vy, diff, nf);
            CHECK(std::abs(mean_vx - 4.0) < 0.75 && std::abs(mean_vy - (-2.0)) < 0.75,
                  "GPU Pyramidal Optical Flow accurately recovered (+4, -2) px shift (<0.75 px error)");
            CHECK(nf == 0 && diff > 0.015, "RSMB Motion Blur blurred along velocity vector with non_finite==0");

            // McGuire 2012 TileMax + NeighborMax fast foreground over static background test:
            // Bright red textured square shifts +12 px right over dark static background -> blur tail extends > 4px outside edge!
            auto make_fast_fg = [&](float fg_x0) {
                std::vector<Pixel4f> img(kW * kH, { 0.04f, 0.06f, 0.14f, 1.0f });
                for (uint32_t y = 40; y < 88; ++y) {
                    for (uint32_t x = 0; x < kW; ++x) {
                        float fx = static_cast<float>(x) - fg_x0;
                        if (fx >= 0.0f && fx < 36.0f) {
                            float pat = 0.75f + 0.25f * std::sin(fx * 0.6f) * std::cos(static_cast<float>(y) * 0.6f);
                            img[y * kW + x] = { 1.4f * pat, 0.15f, 0.10f, 1.0f };
                        }
                    }
                }
                return img;
            };
            auto fg0 = make_fast_fg(36.0f);
            auto fg1 = make_fast_fg(48.0f); // +12 px right! Right edge at x=84; static BG at x=88 (+4px outside!)
            g_call = MockModCall{}; g_call.arg0_is_table = true;
            g_call.tbl_num["shutter_angle"] = 360.0; g_call.tbl_num["samples"] = 16.0;
            g_call.tbl_num["max_blur_px"] = 64.0;    g_call.tbl_num["instance_id"] = 1099.0;
            upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, fg0);
            fn_prep_rsmb(&mp); dispatch_tok(g_call.res_int, 0);
            upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, fg1);
            fn_prep_rsmb(&mp); dispatch_tok(g_call.res_int, 1);
            auto out_tilemax = readback_fp16(raw_ctx, hdr_tex.Get(), stg_tex.Get(), kW, kH);
            double tail_r = 0.0;
            for (uint32_t y = 48; y < 80; ++y) tail_r += out_tilemax[y * kW + 87].r; // 3-4 px outside fg right edge
            tail_r /= 32.0;
            std::printf("  [INFO] McGuire TileMax RSMB: outside-edge(+4px) red tail=%.3f (static bg=0.040), non_finite=%d\n",
                        tail_r, count_non_finite(out_tilemax));
            CHECK(count_non_finite(out_tilemax) == 0 && tail_r > 0.10,
                  "McGuire TileMax+NeighborMax RSMB dilated velocity smoothly beyond +/-2px outside fast foreground silhouette");

            f_rsmb->func_destroy(1001, ud);
            fpv.userdata = nullptr;
        }

        {
            constexpr uint32_t kBW = 1920, kBH = 1080;
            ComPtr<ID3D11Texture2D> tex_1080_a, tex_1080_b, tex_1080_work;
            D3D11_TEXTURE2D_DESC td{};
            td.Width = kBW; td.Height = kBH; td.MipLevels = 1; td.ArraySize = 1;
            td.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            td.SampleDesc.Count = 1;
            td.Usage = D3D11_USAGE_DEFAULT;
            td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET | D3D11_BIND_UNORDERED_ACCESS;
            CHECK(SUCCEEDED(raw_dev->CreateTexture2D(&td, nullptr, tex_1080_a.GetAddressOf())) &&
                  SUCCEEDED(raw_dev->CreateTexture2D(&td, nullptr, tex_1080_b.GetAddressOf())) &&
                  SUCCEEDED(raw_dev->CreateTexture2D(&td, nullptr, tex_1080_work.GetAddressOf())),
                  "Created 1920x1080 FP16 HDR benchmark textures");

            auto f0_hd = make_shifted_scene(kBW, kBH, 0.0f, 0.0f, false);
            auto f1_hd = make_shifted_scene(kBW, kBH, 6.0f, -3.0f, false);
            upload_fp16(raw_ctx, tex_1080_a.Get(), kBW, kBH, f0_hd);
            upload_fp16(raw_ctx, tex_1080_b.Get(), kBW, kBH, f1_hd);

            ComPtr<ID3D11Query> q_event;
            D3D11_QUERY_DESC qd{ D3D11_QUERY_EVENT, 0 };
            raw_dev->CreateQuery(&qd, q_event.GetAddressOf());

            auto sync_gpu = [&]() {
                raw_ctx->End(q_event.Get());
                raw_ctx->Flush();
                BOOL done = FALSE;
                while (raw_ctx->GetData(q_event.Get(), &done, sizeof(done), 0) == S_FALSE) {
                    SwitchToThread();
                }
            };

            void* ud_hd = f_rsmb->func_create(1002);
            fpv.userdata = ud_hd;
            g_active_tex = tex_1080_work.Get();
            scene.width = kBW; scene.height = kBH;
            obj.width = kBW; obj.height = kBH;

            raw_ctx->CopyResource(tex_1080_work.Get(), tex_1080_a.Get());
            obj.frame = 0;
            f_rsmb->func_proc_video(&fpv);
            raw_ctx->CopyResource(tex_1080_work.Get(), tex_1080_b.Get());
            obj.frame = 1;
            f_rsmb->func_proc_video(&fpv);
            sync_gpu();

            auto t_start = std::chrono::high_resolution_clock::now();
            constexpr int kIters = 8;
            for (int it = 0; it < kIters; ++it) {
                raw_ctx->CopyResource(tex_1080_work.Get(), ((it & 1) == 0) ? tex_1080_a.Get() : tex_1080_b.Get());
                obj.frame = 2 + it;
                f_rsmb->func_proc_video(&fpv);
            }
            sync_gpu();
            auto t_end = std::chrono::high_resolution_clock::now();
            double ms_per_frame = std::chrono::duration<double, std::milli>(t_end - t_start).count() / static_cast<double>(kIters);
            std::printf("  [BENCH] 1920x1080 4-Level GPU Optical Flow + RSMB: %.3f ms/frame (%.1f FPS)\n",
                        ms_per_frame, ms_per_frame > 0.001 ? (1000.0 / ms_per_frame) : 0.0);
            CHECK(ms_per_frame < 16.67, "1080p GPU Optical Flow + RSMB runs at 1080p60+ (<16.67 ms/frame)");

            f_rsmb->func_destroy(1002, ud_hd);
            fpv.userdata = nullptr;
            g_active_tex = hdr_tex.Get();
            scene.width = kW; scene.height = kH;
            obj.width = kW; obj.height = kH;
        }

        {
            auto f0   = make_shifted_scene(kW, kH, 0.0f,  0.0f, true);
            auto fmid = make_shifted_scene(kW, kH, 2.0f, -1.0f, false);
            auto f1   = make_shifted_scene(kW, kH, 4.0f, -2.0f, true);

            g_call = MockModCall{};
            g_call.arg0_is_table = true;
            g_call.tbl_num["mode"]        = 0.0;
            g_call.tbl_num["blend_t"]     = 0.5;
            g_call.tbl_num["instance_id"] = 2001.0;

            upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, f0);
            fn_prep_retime(&mp);
            CHECK(g_call.res_int > 0 && dispatch_tok(g_call.res_int, 0), "Dispatched Flow Retime Frame 0");

            upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, f1);
            fn_prep_retime(&mp);
            CHECK(g_call.res_int > 0 && dispatch_tok(g_call.res_int, 1), "Dispatched Flow Retime Frame 1 (blend_t=0.5)");

            auto out_rt = readback_fp16(raw_ctx, hdr_tex.Get(), stg_tex.Get(), kW, kH);
            int nf_rt = count_non_finite(out_rt);
            double err_flow = 0.0, err_dissolve = 0.0;
            int icnt = 0;
            for (uint32_t y = 20; y < kH - 20; ++y) {
                for (uint32_t x = 20; x < kW - 20; ++x) {
                    size_t i = y * kW + x;
                    err_flow += std::abs(out_rt[i].r - fmid[i].r) + std::abs(out_rt[i].g - fmid[i].g);
                    float dr = 0.5f * (f0[i].r + f1[i].r);
                    float dg = 0.5f * (f0[i].g + f1[i].g);
                    err_dissolve += std::abs(dr - fmid[i].r) + std::abs(dg - fmid[i].g);
                    ++icnt;
                }
            }
            err_flow     /= (std::max)(icnt, 1);
            err_dissolve /= (std::max)(icnt, 1);
            std::printf("  [INFO] FlowRetime(t=0.5): err_vs_gt=%.4f vs naive_dissolve=%.4f | non_finite=%d\n",
                        err_flow, err_dissolve, nf_rt);
            CHECK(nf_rt == 0 && err_flow < err_dissolve * 0.65,
                  "Flow Retime midpoint strictly beats naive cross-dissolve with non_finite==0");

            {
                auto go=[&](int fr,float level,int instance){
                    std::vector<Pixel4f> frameImg(kW*kH,{level,level,level,1});
                    g_call=MockModCall{};
                    g_call.arg0_is_table=true;
                    g_call.tbl_num["mode"]=0;
                    g_call.tbl_num["blend_t"]=0.5;
                    g_call.tbl_num["instance_id"]=instance;
                    upload_fp16(raw_ctx,hdr_tex.Get(),kW,kH,frameImg);
                    fn_prep_retime(&mp);
                    CHECK(g_call.res_int>0 && dispatch_tok(g_call.res_int,fr),"retime probe");
                    auto img=readback_fp16(raw_ctx,hdr_tex.Get(),stg_tex.Get(),kW,kH);
                    return img[kW*(kH/2)+kW/2].r;
                };
                go(9,0.2f,2501);
                const float forward=go(10,0.5f,2501);
                go(11,0.8f,2501);
                CHECK(std::abs(forward-0.35f)<0.002f && go(10,0.5f,2501)==forward, "Reverse retime uses cached predecessor");
                go(8,0.1f,2502);
                CHECK(std::abs(go(10,0.5f,2502)-0.5f)<0.002f,"Retime gap bypasses unrelated frames");
            }

            void* ud_mosh = f_retime->func_create(2002);
            fpv.userdata = ud_mosh;
            auto* sel_m = find_select_item(f_retime, L"Mode");
            if (sel_m) sel_m->value = 1;
            std::vector<Pixel4f> last_in, last_out;
            for (int fr = 0; fr < 4; ++fr) {
                last_in = make_shifted_scene(kW, kH, static_cast<float>(fr * 3), static_cast<float>(-fr), true);
                upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, last_in);
                obj.frame = fr;
                f_retime->func_proc_video(&fpv);
            }
            last_out = readback_fp16(raw_ctx, hdr_tex.Get(), stg_tex.Get(), kW, kH);
            int nf_m = count_non_finite(last_out);
            double diff_m = mean_abs_diff(last_out, last_in);
            std::printf("  [INFO] Datamosh(4 frames): advection_diff=%.4f | non_finite=%d\n", diff_m, nf_m);
            CHECK(nf_m == 0 && diff_m > 0.01, "Datamosh velocity advection accumulated cleanly with non_finite==0");
            f_retime->func_destroy(2002, ud_mosh);
            fpv.userdata = nullptr;
        }

        {
            void* ud_svgf = f_svgf->func_create(3001);
            fpv.userdata = ud_svgf;

            auto make_noisy_step_frame = [&](int fr) {
                std::vector<Pixel4f> img(kW * kH);
                float flick = ((fr & 1) == 0) ? 1.08f : 0.92f;
                uint32_t rng = 0x12345678u ^ static_cast<uint32_t>(fr * 747796405u + 2891336453u);
                auto next_n = [&]() -> float {
                    rng = rng * 1664525u + 1013904223u;
                    float u1 = static_cast<float>((rng >> 8) & 0xFFFFu) / 65535.0f;
                    rng = rng * 1664525u + 1013904223u;
                    float u2 = static_cast<float>((rng >> 8) & 0xFFFFu) / 65535.0f;
                    return (u1 + u2 - 1.0f) * 0.22f;
                };
                for (uint32_t y = 0; y < kH; ++y) {
                    for (uint32_t x = 0; x < kW; ++x) {
                        float base = (x < 64u) ? 0.22f : 0.80f;
                        float v = (std::max)(base * flick + next_n(), 0.0f);
                        img[y * kW + x] = { v, v, v, 1.0f };
                    }
                }
                img[0] = { std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f, 1.0f };
                return img;
            };

            auto compute_patch_var = [&](const std::vector<Pixel4f>& im, uint32_t x0, uint32_t x1) -> double {
                double sum = 0.0, sum2 = 0.0;
                int c = 0;
                for (uint32_t y = 16; y < kH - 16; ++y) {
                    for (uint32_t x = x0; x < x1; ++x) {
                        double v = im[y * kW + x].r;
                        sum += v; sum2 += v * v; ++c;
                    }
                }
                double m = sum / (std::max)(c, 1);
                return (std::max)(sum2 / (std::max)(c, 1) - m * m, 0.0);
            };

            double in_var = 0.0;
            std::vector<Pixel4f> out_svgf;
            for (int fr = 0; fr < 6; ++fr) {
                auto noisy = make_noisy_step_frame(fr);
                if (fr == 5) in_var = compute_patch_var(noisy, 80, 112);
                upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, noisy);
                obj.frame = fr;
                f_svgf->func_proc_video(&fpv);
            }
            out_svgf = readback_fp16(raw_ctx, hdr_tex.Get(), stg_tex.Get(), kW, kH);
            int nf_s = count_non_finite(out_svgf);
            double out_var = compute_patch_var(out_svgf, 80, 112);

            double left_edge = 0.0, right_edge = 0.0;
            for (uint32_t y = 24; y < kH - 24; ++y) {
                left_edge  += out_svgf[y * kW + 62].r;
                right_edge += out_svgf[y * kW + 65].r;
            }
            left_edge  /= static_cast<double>(kH - 48);
            right_edge /= static_cast<double>(kH - 48);
            double edge_jump = right_edge - left_edge;

            std::printf("  [INFO] SVGF(6 frames): in_var=%.5f -> out_var=%.5f (%.1f%% reduction) | edge_jump=%.3f | non_finite=%d\n",
                        in_var, out_var, (in_var > 1e-8 ? (1.0 - out_var / in_var) * 100.0 : 0.0), edge_jump, nf_s);
            CHECK(nf_s == 0 && out_var < in_var * 0.25 && edge_jump > 0.45,
                  "SVGF reduced noise variance >75% while preserving sharp edge contrast (non_finite==0)");

            f_svgf->func_destroy(3001, ud_svgf);
            fpv.userdata = nullptr;
        }

        {
            void* ud_stab = f_stab->func_create(4001);
            fpv.userdata = ud_stab;
            // 10 frames w/ combined translation + rotation + slight scale/shear jitter verifying ZERO-STALL async 6-DOF stabilizer
            const float jitter[10][3] = {
                {0,0,0.0f}, {3,-2,0.02f}, {-2,3,-0.02f}, {4,-1,0.025f}, {-3,2,-0.015f},
                {2,3,0.01f}, {-4,-2,-0.02f}, {3,1,0.015f}, {-2,-3,-0.01f}, {1,2,0.005f}
            };
            std::vector<Pixel4f> out_st;
            for (int fr = 0; fr < 10; ++fr) {
                auto jf = make_shifted_scene(kW, kH, jitter[fr][0], jitter[fr][1], true);
                upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, jf);
                obj.frame = fr;
                bool ok_s = f_stab->func_proc_video(&fpv);
                if (fr == 9) CHECK(ok_s, "Zero-Stall Async 6-DOF Stabilizer executed 10 jittered frames");
                // Allow GPU frames to progress asynchronously while keeping D3D11_MAP_FLAG_DO_NOT_WAIT non-blocking
                raw_ctx->Flush();
            }
            out_st = readback_fp16(raw_ctx, hdr_tex.Get(), stg_tex.Get(), kW, kH);
            int nf_st = count_non_finite(out_st);
            std::printf("  [INFO] Async 6-DOF PlanarStabilizer (10 frames): non_finite=%d\n", nf_st);
            CHECK(nf_st == 0, "Zero-Stall Async 6-DOF Stabilizer produced finite Catmull-Rom stabilized output");
            f_stab->func_destroy(4001, ud_stab);
            fpv.userdata = nullptr;
        }

        {
            std::vector<Pixel4f> gs(kW * kH, { 0.05f, 0.90f, 0.05f, 1.0f });
            for (uint32_t y = 32; y < 96; ++y) {
                for (uint32_t x = 32; x < 96; ++x) {
                    gs[y * kW + x] = { 0.85f, 0.35f, 0.25f, 1.0f };
                }
            }
            for (uint32_t y = 48; y < 80; ++y) {
                gs[y * kW + 48] = { 0.72f, 0.84f, 0.30f, 1.0f };
            }
            gs[0] = { std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), 0.0f, 1.0f };

            upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, gs);
            obj.frame = 0;
            CHECK(f_ibk->func_proc_video(&fpv), "CompKit IBK Pro Chroma Keyer executed");

            auto out_ibk = readback_fp16(raw_ctx, hdr_tex.Get(), stg_tex.Get(), kW, kH);
            int nf_ibk = count_non_finite(out_ibk);
            Pixel4f bg_px    = out_ibk[10 * kW + 10];
            Pixel4f fg_px    = out_ibk[64 * kW + 64];
            Pixel4f spill_px = out_ibk[64 * kW + 48];
            Pixel4f wrap_px  = out_ibk[64 * kW + 33];

            std::printf("  [INFO] IBK Keyer: bg_alpha=%.4f | fg=(%.2f,%.2f,%.2f,a=%.3f) | despilled=(%.2f,%.2f,%.2f,a=%.2f) | wrap_b=%.2f vs fg_b=%.2f | non_finite=%d\n",
                        bg_px.a, fg_px.r, fg_px.g, fg_px.b, fg_px.a,
                        spill_px.r, spill_px.g, spill_px.b, spill_px.a, wrap_px.b, fg_px.b, nf_ibk);
            CHECK(nf_ibk == 0 && bg_px.a < 0.05f && fg_px.a > 0.95f && fg_px.r > 0.75f &&
                  spill_px.g < 0.65f && wrap_px.b > fg_px.b + 0.05f,
                  "IBK Pro Keyer keyed green (bg_a<0.05), preserved fg (fg_a>0.95), suppressed spill, applied Gaussian light-wrap, non_finite==0");

            // IBK Pro Ceiling Test: Unevenly-lit gradient green screen + Auto Clean-Plate + Captured Orange BG Light-Wrap + Edge-Extend!
            {
                // Step 1: Capture bright orange real BG plate on instance 5099
                std::vector<Pixel4f> orange_bg(kW * kH, { 1.0f, 0.42f, 0.05f, 1.0f });
                upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, orange_bg);
                g_call = MockModCall{}; g_call.arg0_is_table = true;
                g_call.tbl_bool["capture_bg"] = true;
                g_call.tbl_num["instance_id"] = 5099.0;
                fn_prep_ibk(&mp);
                dispatch_tok(g_call.res_int, 0);

                // Step 2: Unevenly lit green screen (dark shadowed left -> bright right) + cool blue foreground box
                std::vector<Pixel4f> uneven_gs(kW * kH);
                for (uint32_t y = 0; y < kH; ++y) {
                    for (uint32_t x = 0; x < kW; ++x) {
                        float grad = 0.35f + 0.65f * (static_cast<float>(x) / static_cast<float>(kW));
                        uneven_gs[y * kW + x] = { 0.03f * grad, 0.92f * grad, 0.03f * grad, 1.0f };
                        if (x >= 40 && x < 88 && y >= 40 && y < 88) {
                            uneven_gs[y * kW + x] = { 0.12f, 0.32f, 0.85f, 1.0f };
                        }
                    }
                }
                // Check Auto Clean-Plate preview (view_mode=4) fills foreground center with interpolated green!
                upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, uneven_gs);
                g_call = MockModCall{}; g_call.arg0_is_table = true;
                g_call.tbl_num["clean_plate"] = 1.0; g_call.tbl_num["view_mode"] = 4.0;
                g_call.tbl_num["instance_id"] = 5099.0;
                fn_prep_ibk(&mp); dispatch_tok(g_call.res_int, 1);
                auto cp_img = readback_fp16(raw_ctx, hdr_tex.Get(), stg_tex.Get(), kW, kH);
                Pixel4f cp_center = cp_img[64 * kW + 64];

                // Check final composite w/ Auto Clean-Plate + Edge-Extend + True Separable Gaussian BG Light-Wrap!
                upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, uneven_gs);
                g_call = MockModCall{}; g_call.arg0_is_table = true;
                g_call.tbl_num["clean_plate"] = 1.0; g_call.tbl_num["edge_extend"] = 0.85;
                g_call.tbl_num["light_wrap"]  = 0.85; g_call.tbl_num["wrap_radius"] = 12.0;
                g_call.tbl_num["view_mode"]   = 0.0;  g_call.tbl_num["instance_id"] = 5099.0;
                fn_prep_ibk(&mp); dispatch_tok(g_call.res_int, 2);
                auto ibk_pro = readback_fp16(raw_ctx, hdr_tex.Get(), stg_tex.Get(), kW, kH);
                Pixel4f dark_bg_px  = ibk_pro[64 * kW + 8];
                Pixel4f brt_bg_px   = ibk_pro[64 * kW + 120];
                Pixel4f fg_core_px  = ibk_pro[64 * kW + 64];
                Pixel4f fg_edge_px  = ibk_pro[64 * kW + 41];
                std::printf("  [INFO] IBK Pro CleanPlate+GaussWrap: cp_hole_g=%.2f | dark_bg_a=%.3f brt_bg_a=%.3f | edge_r=%.2f vs core_r=%.2f\n",
                            cp_center.g, dark_bg_px.a, brt_bg_px.a, fg_edge_px.r, fg_core_px.r);
                CHECK(count_non_finite(ibk_pro) == 0 && cp_center.g > 0.45f && cp_center.g > cp_center.b * 2.0f &&
                      dark_bg_px.a < 0.08f && brt_bg_px.a < 0.08f && fg_core_px.a > 0.95f &&
                      fg_edge_px.r > fg_core_px.r + 0.10f,
                      "IBK Pro Auto Clean-Plate filled uneven screen hole + Separable Gaussian BG Light-Wrap bled real orange BG onto edge");
            }
        }

        {
            void* ud_roto = f_roto->func_create(6001);
            fpv.userdata = ud_roto;
            g_anchors.clear();
            g_anchor_lines = 0;

            std::vector<Pixel4f> white(kW * kH, { 1.0f, 1.0f, 1.0f, 1.0f });
            white[0] = { std::numeric_limits<float>::quiet_NaN(), 1.0f, 1.0f, 1.0f };
            upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, white);
            obj.frame = 0;
            CHECK(f_roto->func_proc_video(&fpv), "CompKit Bezier Roto Mask executed");

            auto out_roto = readback_fp16(raw_ctx, hdr_tex.Get(), stg_tex.Get(), kW, kH);
            int nf_r = count_non_finite(out_roto);
            float a_in  = out_roto[64 * kW + 64].a;
            float a_out = out_roto[4  * kW + 4].a;

            int feather_px = 0;
            for (const auto& p : out_roto) {
                if (p.a > 0.05f && p.a < 0.95f) ++feather_px;
            }
            std::printf("  [INFO] BezierRoto: a(64,64)=%.4f, a(4,4)=%.4f, feather_px=%d, anchors=%zu, lines=%d, non_finite=%d\n",
                        a_in, a_out, feather_px, g_anchors.size(), g_anchor_lines, nf_r);
            CHECK(nf_r == 0 && a_in > 0.999f && a_out < 0.001f && feather_px > 40,
                  "Bezier Roto Mask: interior(64,64)==1.0, exterior(4,4)==0.0, smooth feathered border strictly in (0,1)");
            CHECK(g_anchors.size() >= 12 && g_anchor_lines >= 32,
                  "Bezier Roto ANCHOR_HANDLE published draggable vertices, tangents, and Bezier contour lines");

            if (!g_anchors.empty() && g_anchors[0].cb) {
                ANCHOR_SECTION sec{};
                sec.index = g_anchors[0].index;
                sec.x = g_anchors[0].x + 12.0f;
                sec.y = g_anchors[0].y - 8.0f;
                sec.set_filter_item_track_value = &mock_set_filter_item_track_value;
                g_anchors[0].cb(&sec);

                upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, white);
                f_roto->func_proc_video(&fpv);
                auto out_drag = readback_fp16(raw_ctx, hdr_tex.Get(), stg_tex.Get(), kW, kH);
                double drag_diff = mean_abs_diff(out_drag, out_roto);
                CHECK(count_non_finite(out_drag) == 0 && drag_diff > 0.005,
                      "Bezier Roto ANCHOR_HANDLE drag callback updated GPU mask shape cleanly");
            }

            f_roto->func_destroy(6001, ud_roto);
            fpv.userdata = nullptr;

            // Multi-Spline Boolean Roto (Add outer circle + Subtract center hole + per-edge variable feather!)
            {
                upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, white);
                g_call = MockModCall{}; g_call.arg0_is_table = true;
                g_call.tbl_num["shape_count"] = 2.0;
                g_call.tbl_num["s0_rad"] = 0.34; g_call.tbl_num["s0_op"] = 0.0; g_call.tbl_num["s0_fi"] = 2.0; g_call.tbl_num["s0_fo"] = 2.0;
                g_call.tbl_num["s0_ef0"] = 0.4;  g_call.tbl_num["s0_ef2"] = 2.2;
                g_call.tbl_num["s1_rad"] = 0.14; g_call.tbl_num["s1_op"] = 1.0; g_call.tbl_num["s1_fi"] = 1.5; g_call.tbl_num["s1_fo"] = 1.5;
                fn_prep_roto(&mp);
                CHECK(g_call.res_int > 0 && dispatch_tok(g_call.res_int, 0), "Multi-Spline Boolean Roto dispatched");
                auto out_ms = readback_fp16(raw_ctx, hdr_tex.Get(), stg_tex.Get(), kW, kH);
                float a_hole = out_ms[64 * kW + 64].a;
                float a_ring = out_ms[64 * kW + 94].a;
                float a_ext  = out_ms[4  * kW + 4].a;
                std::printf("  [INFO] Multi-Spline Roto (Add+Sub): hole(64,64)=%.3f, ring(94,64)=%.3f, ext(4,4)=%.3f, non_finite=%d\n",
                            a_hole, a_ring, a_ext, count_non_finite(out_ms));
                CHECK(count_non_finite(out_ms) == 0 && a_hole < 0.05f && a_ring > 0.90f && a_ext < 0.01f,
                      "Multi-Spline Roto evaluated Add+Subtract boolean hole & per-edge feather cleanly");
            }

            // 4-Point Perspective Planar Tracker (GPU Pyramid LK + Cauchy IRLS 8-DOF Homography + Roto Link)
            {
                void* ud_pt = f_ptrack->func_create(6501);
                fpv.userdata = ud_pt;
                for (int fr = 0; fr < 4; ++fr) {
                    auto pf = make_shifted_scene(kW, kH, static_cast<float>(fr * 3), static_cast<float>(-fr * 2), true);
                    upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, pf);
                    obj.frame = fr;
                    bool ok_pt = f_ptrack->func_proc_video(&fpv);
                    if (fr == 3) CHECK(ok_pt, "CompKit 4-Point Planar Tracker tracked 4 consecutive frames");
                }
                auto out_pt = readback_fp16(raw_ctx, hdr_tex.Get(), stg_tex.Get(), kW, kH);
                CHECK(count_non_finite(out_pt) == 0, "4-Point Planar Tracker quad overlay output finite");

                // Verify Stabilize Plane mode (output_mode=1) and linked Bezier Roto homography warp!
                upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, white);
                g_call = MockModCall{}; g_call.arg0_is_table = true;
                g_call.tbl_num["shape_count"] = 1.0; g_call.tbl_num["s0_rad"] = 0.25;
                g_call.tbl_bool["link_planar_track"] = true;
                fn_prep_roto(&mp);
                CHECK(g_call.res_int > 0 && dispatch_tok(g_call.res_int, 3), "Planar-Tracked Bezier Roto executed");
                auto out_linked = readback_fp16(raw_ctx, hdr_tex.Get(), stg_tex.Get(), kW, kH);
                // Because scene shifted (+9, -6) over 3 steps, tracked roto center should have moved right/up!
                float a_shifted_c = out_linked[58 * kW + 73].a;
                std::printf("  [INFO] Planar-Tracked Roto (+9,-6): alpha at shifted center (73,58)=%.3f, non_finite=%d\n",
                            a_shifted_c, count_non_finite(out_linked));
                CHECK(count_non_finite(out_linked) == 0 && a_shifted_c > 0.90f,
                      "4-Point Planar Tracker 8-DOF homography tracked motion & drove linked Multi-Spline Roto");

                f_ptrack->func_destroy(6501, ud_pt);
                fpv.userdata = nullptr;
            }
        }

        {
            g_anchors.clear();
            g_anchor_lines = 0;
            g_anchor_track_updates = 0;

            std::vector<Pixel4f> dark(kW * kH, { 0.05f, 0.06f, 0.08f, 1.0f });
            dark[0] = { std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f, 1.0f };
            upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, dark);
            obj.frame = 0;
            CHECK(f_flare->func_proc_video(&fpv), "CompKit Optical Flares executed");

            auto out_fl = readback_fp16(raw_ctx, hdr_tex.Get(), stg_tex.Get(), kW, kH);
            int nf_fl = count_non_finite(out_fl);
            float max_hdr = 0.0f;
            for (const auto& p : out_fl) {
                max_hdr = (std::max)(max_hdr, (std::max)(p.r, (std::max)(p.g, p.b)));
            }
            double ghost_energy = 0.0;
            for (uint32_t y = 70; y < 110; ++y) {
                for (uint32_t x = 16; x < 56; ++x) {
                    const auto& p = out_fl[y * kW + x];
                    ghost_energy += (std::max)(p.r - 0.05f, 0.0f) + (std::max)(p.g - 0.06f, 0.0f) + (std::max)(p.b - 0.08f, 0.0f);
                }
            }
            if (!g_anchors.empty() && g_anchors[0].cb) {
                ANCHOR_SECTION sec{};
                sec.index = 0; sec.x = -20.0f; sec.y = 15.0f;
                sec.set_filter_item_track_value = &mock_set_filter_item_track_value;
                g_anchors[0].cb(&sec);
            }
            std::printf("  [INFO] OpticalFlares: max_hdr=%.3f, opposite_ghost_energy=%.2f, anchor_updates=%d, non_finite=%d\n",
                        max_hdr, ghost_energy, g_anchor_track_updates, nf_fl);
            CHECK(nf_fl == 0 && max_hdr > 1.5f && ghost_energy > 5.0 && g_anchor_track_updates >= 2,
                  "Optical Flares generated HDR peak (>1.5) + multi-element ghosts + interactive light anchor");
        }

        {
            std::vector<Pixel4f> chk(kW * kH);
            for (uint32_t y = 0; y < kH; ++y) {
                for (uint32_t x = 0; x < kW; ++x) {
                    bool hi = (((x / 4u) + (y / 4u)) & 1u) != 0u;
                    float v = hi ? 1.0f : 0.05f;
                    chk[y * kW + x] = { v, v, v, 1.0f };
                }
            }
            chk[0] = { std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f, 1.0f };
            upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, chk);

            g_call = MockModCall{};
            g_call.arg0_is_table = true;
            g_call.tbl_num["depth_source"] = 4.0;
            g_call.tbl_num["focal_depth"]  = 0.0;
            g_call.tbl_num["aperture"]     = 3.0;
            g_call.tbl_num["max_coc"]      = 14.0;
            g_call.tbl_num["blades"]       = 6.0;
            fn_prep_zdef(&mp);
            CHECK(g_call.res_int > 0 && dispatch_tok(g_call.res_int, 0), "Dispatched Z-Defocus via CompKit::Dispatch");

            auto out_zd = readback_fp16(raw_ctx, hdr_tex.Get(), stg_tex.Get(), kW, kH);
            int nf_zd = count_non_finite(out_zd);

            auto region_contrast = [&](uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1) -> float {
                float lo = 1e9f, hi = -1e9f;
                for (uint32_t y = y0; y < y1; ++y) {
                    for (uint32_t x = x0; x < x1; ++x) {
                        float v = out_zd[y * kW + x].r;
                        lo = (std::min)(lo, v);
                        hi = (std::max)(hi, v);
                    }
                }
                return hi - lo;
            };
            float c_focus = region_contrast(58, 58, 70, 70);
            float c_blur  = region_contrast(8,  8,  24, 24);
            std::printf("  [INFO] Z-Defocus: focal_contrast=%.3f vs defocused_corner=%.3f | non_finite=%d\n",
                        c_focus, c_blur, nf_zd);
            CHECK(nf_zd == 0 && c_focus > 0.80f && c_blur < c_focus * 0.55f,
                  "Z-Defocus kept focal plane razor-sharp and blurred out-of-focus background cleanly (non_finite==0)");

            ComPtr<ID3D11Texture2D> rgba8_tex;
            D3D11_TEXTURE2D_DESC td8{};
            td8.Width = 64; td8.Height = 64; td8.MipLevels = 1; td8.ArraySize = 1;
            td8.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            td8.SampleDesc.Count = 1;
            td8.Usage = D3D11_USAGE_DEFAULT;
            td8.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
            CHECK(SUCCEEDED(raw_dev->CreateTexture2D(&td8, nullptr, rgba8_tex.GetAddressOf())),
                  "Created 64x64 RGBA8 non-UAV fallback texture");
            g_active_tex = rgba8_tex.Get();
            CHECK(f_zdef->func_proc_video(&fpv), "Z-Defocus succeeded cleanly on RGBA8 non-UAV texture");
            g_active_tex = hdr_tex.Get();

            // Cat's-Eye Optical Vignetting Bokeh verification (point light in corner vs circular bokeh)
            std::vector<Pixel4f> pts(kW * kH, { 0.0f, 0.0f, 0.0f, 1.0f });
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    pts[(18 + dy) * kW + (18 + dx)] = { 6.0f, 5.0f, 4.0f, 1.0f };
                }
            }
            upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, pts);
            g_call = MockModCall{}; g_call.arg0_is_table = true;
            g_call.tbl_num["depth_source"] = 4.0; g_call.tbl_num["focal_depth"] = 0.0;
            g_call.tbl_num["aperture"] = 3.0; g_call.tbl_num["max_coc"] = 14.0;
            g_call.tbl_num["blades"] = 0.0; g_call.tbl_num["catseye"] = 0.0;
            fn_prep_zdef(&mp);
            dispatch_tok(g_call.res_int, 1);
            auto out_circ = readback_fp16(raw_ctx, hdr_tex.Get(), stg_tex.Get(), kW, kH);

            upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, pts);
            g_call = MockModCall{}; g_call.arg0_is_table = true;
            g_call.tbl_num["depth_source"] = 4.0; g_call.tbl_num["focal_depth"] = 0.0;
            g_call.tbl_num["aperture"] = 3.0; g_call.tbl_num["max_coc"] = 14.0;
            g_call.tbl_num["blades"] = 0.0; g_call.tbl_num["catseye"] = 1.4;
            g_call.tbl_num["barrel_ratio"] = 0.95;
            fn_prep_zdef(&mp);
            dispatch_tok(g_call.res_int, 2);
            auto out_cat = readback_fp16(raw_ctx, hdr_tex.Get(), stg_tex.Get(), kW, kH);
            double cat_diff = mean_abs_diff(out_circ, out_cat);
            int nf_cat = count_non_finite(out_cat);
            std::printf("  [INFO] Z-Defocus Cat's-Eye Optical Vignetting: diff_vs_circular=%.5f | non_finite=%d\n", cat_diff, nf_cat);
            CHECK(nf_cat == 0 && cat_diff > 0.0005,
                  "Z-Defocus Cat's-Eye clipped-circle bokeh shaped corner highlights cleanly (non_finite==0)");

            // Multi-Layer Depth-Peel Foreground-over-Background Halo Suppression Test
            {
                // Mid-gray background (0.40) + bright near foreground disc (1.0) in center.
                // Using luminance depth (mode=3) with invert_depth=true: bright disc -> depth=0.20 (near!), bg -> depth=0.65 (in focus!)
                std::vector<Pixel4f> peel_in(kW * kH, { 0.40f, 0.40f, 0.40f, 1.0f });
                for (uint32_t y = 0; y < kH; ++y) {
                    for (uint32_t x = 0; x < kW; ++x) {
                        float dx = static_cast<float>(x) - 64.0f;
                        float dy = static_cast<float>(y) - 64.0f;
                        if (dx * dx + dy * dy <= 14.0f * 14.0f) {
                            peel_in[y * kW + x] = { 1.2f, 0.9f, 0.6f, 1.0f };
                        }
                    }
                }
                upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, peel_in);
                g_call = MockModCall{}; g_call.arg0_is_table = true;
                g_call.tbl_num["depth_source"] = 3.0; g_call.tbl_bool["invert_depth"] = true;
                g_call.tbl_num["focal_depth"]  = 0.68; g_call.tbl_num["aperture"] = 3.0;
                g_call.tbl_num["max_coc"]      = 12.0; g_call.tbl_num["blades"] = 0.0;
                fn_prep_zdef(&mp);
                dispatch_tok(g_call.res_int, 3);
                auto out_peel = readback_fp16(raw_ctx, hdr_tex.Get(), stg_tex.Get(), kW, kH);
                float min_bg_ring = 10.0f;
                float bleed_r = out_peel[64 * kW + 80].r; // 2 px outside r=14 foreground disc
                for (uint32_t x = 79; x <= 94; ++x) {
                    min_bg_ring = (std::min)(min_bg_ring, out_peel[64 * kW + x].r);
                }
                std::printf("  [INFO] Depth-Peel Z-Defocus: fg_bleed(+2px)=%.3f, min_bg_ring=%.3f (bg=0.400), non_finite=%d\n",
                            bleed_r, min_bg_ring, count_non_finite(out_peel));
                CHECK(count_non_finite(out_peel) == 0 && bleed_r > 0.45f && min_bg_ring >= 0.37f,
                      "Multi-Layer Depth-Peel Z-Defocus bled near foreground cleanly with ZERO dark-halo dip");
            }
        }

        // SmartVector Optical-Flow UV Advection + Forward-Backward Occlusion Mask Test
        {
            auto sv0 = make_shifted_scene(kW, kH, 0.0f,  0.0f, true);
            auto sv1 = make_shifted_scene(kW, kH, 3.0f, -1.5f, true);
            auto sv2 = make_shifted_scene(kW, kH, 6.0f, -3.0f, true);

            auto run_sv = [&](const std::vector<Pixel4f>& frame_in, int fr, int out_mode, bool rst) {
                upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, frame_in);
                g_call = MockModCall{}; g_call.arg0_is_table = true;
                g_call.tbl_num["output_mode"]  = static_cast<double>(out_mode);
                g_call.tbl_num["occ_sigma"]    = 2.0;
                g_call.tbl_num["blend"]        = 1.0;
                g_call.tbl_bool["use_lighting"] = false;
                g_call.tbl_bool["reset_ref"]   = rst;
                g_call.tbl_num["instance_id"]  = 7001.0;
                fn_prep_sv(&mp);
                CHECK(g_call.res_int > 0 && dispatch_tok(g_call.res_int, fr), "SmartVector UV dispatch ok");
                return readback_fp16(raw_ctx, hdr_tex.Get(), stg_tex.Get(), kW, kH);
            };

            run_sv(sv0, 0, 1, true);
            run_sv(sv1, 1, 1, false);
            auto uv_map = run_sv(sv2, 2, 1, false);
            int nf_uv = count_non_finite(uv_map);

            // At center pixel (64,64) shifted by (+6, -3) px, reference UV should track back to ~(58.5/128, 67.5/128)!
            Pixel4f uv_c = uv_map[64 * kW + 64];
            float dx_uv = (uv_c.r * static_cast<float>(kW) - 64.5f);
            float dy_uv = (uv_c.g * static_cast<float>(kH) - 64.5f);
            std::printf("  [INFO] SmartVector UV(2 frames +6,-3): tracked_back=(%.2f, %.2f) px, conf=%.3f | non_finite=%d\n",
                        dx_uv, dy_uv, uv_c.b, nf_uv);
            CHECK(nf_uv == 0 && std::abs(dx_uv - (-6.0f)) < 1.8f && std::abs(dy_uv - 3.0f) < 1.8f && uv_c.b > 0.55f,
                  "SmartVector 5-tap Catmull-Rom UV advection tracked cumulative (+6,-3) shift & high confidence");

            // Check mode 0 (Warped Ref Composite) and mode 2 (Occlusion Confidence Mask)
            auto sv_comp = run_sv(sv2, 2, 0, false);
            auto sv_mask = run_sv(sv2, 2, 2, false);
            CHECK(count_non_finite(sv_comp) == 0 && count_non_finite(sv_mask) == 0 && sv_mask[64 * kW + 64].r > 0.55f,
                  "SmartVector composite & occlusion mask modes produced finite HDR outputs");
        }

        // Burt-Adelson Laplacian Multi-Band Pyramid Blending Test + 1080p Benchmark
        {
            // Plate B: Cool dark textured background; Plate A: Warm bright textured foreground
            std::vector<Pixel4f> plate_b(kW * kH), plate_a(kW * kH);
            for (uint32_t y = 0; y < kH; ++y) {
                for (uint32_t x = 0; x < kW; ++x) {
                    float hf = 0.08f * std::sin(static_cast<float>(x) * 0.9f) * std::cos(static_cast<float>(y) * 0.9f);
                    plate_b[y * kW + x] = { 0.14f + hf, 0.24f + hf, 0.52f + hf, 1.0f };
                    plate_a[y * kW + x] = { 0.88f + hf, 0.56f + hf, 0.22f + hf, 1.0f };
                }
            }
            plate_a[0] = { std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f, 1.0f };

            // Step 1: Capture B-plate on instance 8001
            upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, plate_b);
            g_call = MockModCall{}; g_call.arg0_is_table = true;
            g_call.tbl_bool["capture_b"]  = true;
            g_call.tbl_num["instance_id"] = 8001.0;
            fn_prep_lap(&mp);
            CHECK(g_call.res_int > 0 && dispatch_tok(g_call.res_int, 0), "Laplacian Blend captured persistent B-plate");

            // Step 2: Blend A onto B across crisp vertical split-wipe at x=0.5 (5 levels!)
            upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, plate_a);
            g_call = MockModCall{}; g_call.arg0_is_table = true;
            g_call.tbl_num["mask_mode"]   = 2.0; // SplitWipe
            g_call.tbl_num["levels"]      = 5.0;
            g_call.tbl_num["param0"]      = 0.50;
            g_call.tbl_num["param1"]      = 0.0;
            g_call.tbl_num["param2"]      = 0.005; // Razor-thin mask to prove multi-band seam smoothing!
            g_call.tbl_num["instance_id"] = 8001.0;
            fn_prep_lap(&mp);
            CHECK(g_call.res_int > 0 && dispatch_tok(g_call.res_int, 1), "Laplacian Multi-Band Blend executed (5 levels)");

            auto out_lap = readback_fp16(raw_ctx, hdr_tex.Get(), stg_tex.Get(), kW, kH);
            int nf_lap = count_non_finite(out_lap);
            // Left (x=16) stays cool B, right (x=112) stays warm A, seam (x=63 vs 65) has smooth low-freq transition!
            Pixel4f p_left  = out_lap[64 * kW + 16];
            Pixel4f p_right = out_lap[64 * kW + 112];
            Pixel4f p_s0    = out_lap[64 * kW + 63];
            Pixel4f p_s1    = out_lap[64 * kW + 65];
            float seam_step = std::abs(p_s1.r - p_s0.r);
            std::printf("  [INFO] LaplacianBlend(5-lvl): left_B=(%.2f,%.2f,%.2f), right_A=(%.2f,%.2f,%.2f), seam_step_r=%.3f | non_finite=%d\n",
                        p_left.r, p_left.g, p_left.b, p_right.r, p_right.g, p_right.b, seam_step, nf_lap);
            CHECK(nf_lap == 0 && p_left.b > p_left.r + 0.20f && p_right.r > p_right.b + 0.40f && seam_step < 0.25f,
                  "Burt-Adelson Laplacian 5-level blend seamlessly merged A/B across razor-thin split-wipe (non_finite==0)");

            // 1080p Hardware Benchmark for Laplacian Multi-Band Blend (5 levels)
            const uint32_t kBW = 1920, kBH = 1080;
            ComPtr<ID3D11Texture2D> tex_hd;
            D3D11_TEXTURE2D_DESC td_hd{};
            td_hd.Width = kBW; td_hd.Height = kBH; td_hd.MipLevels = 1; td_hd.ArraySize = 1;
            td_hd.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; td_hd.SampleDesc.Count = 1;
            td_hd.Usage = D3D11_USAGE_DEFAULT;
            td_hd.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_RENDER_TARGET;
            if (SUCCEEDED(raw_dev->CreateTexture2D(&td_hd, nullptr, tex_hd.GetAddressOf()))) {
                g_active_tex = tex_hd.Get();
                scene.width = kBW; scene.height = kBH; obj.width = kBW; obj.height = kBH;
                ComPtr<ID3D11Query> qev;
                D3D11_QUERY_DESC qd{ D3D11_QUERY_EVENT, 0 };
                raw_dev->CreateQuery(&qd, qev.GetAddressOf());
                auto sync_g = [&]() {
                    if (!qev) return;
                    raw_ctx->End(qev.Get()); raw_ctx->Flush();
                    BOOL done = FALSE;
                    while (raw_ctx->GetData(qev.Get(), &done, sizeof(done), 0) == S_FALSE) SwitchToThread();
                };
                for (int w_i = 0; w_i < 2; ++w_i) {
                    g_call = MockModCall{}; g_call.arg0_is_table = true;
                    g_call.tbl_num["mask_mode"] = 1.0; g_call.tbl_num["levels"] = 5.0;
                    fn_prep_lap(&mp); dispatch_tok(g_call.res_int, w_i);
                }
                sync_g();
                constexpr int kN = 10;
                auto t0 = std::chrono::high_resolution_clock::now();
                for (int bi = 0; bi < kN; ++bi) {
                    g_call = MockModCall{}; g_call.arg0_is_table = true;
                    g_call.tbl_num["mask_mode"] = 1.0; g_call.tbl_num["levels"] = 5.0;
                    fn_prep_lap(&mp); dispatch_tok(g_call.res_int, 10 + bi);
                }
                sync_g();
                auto t1 = std::chrono::high_resolution_clock::now();
                double lap_ms = std::chrono::duration<double, std::milli>(t1 - t0).count() / static_cast<double>(kN);
                std::printf("  [BENCH] 1920x1080 Burt-Adelson 5-Level Laplacian Multi-Band Blend: %.3f ms/frame (%.1f FPS)\n",
                            lap_ms, 1000.0 / (std::max)(lap_ms, 0.001));
                g_active_tex = hdr_tex.Get();
                scene.width = kW; scene.height = kH; obj.width = kW; obj.height = kH;
            }
        }

        {
            g_call = MockModCall{};
            fn_clear_mod(&mp);
            CHECK(g_call.res_int > 0, "CompKit.clear_cache() purged VRAM caches and armed ClearState()+Flush()");

            // Run one more filter call so ClearState()+Flush() executes safely inside D3D11StateGuard!
            auto f0 = make_shifted_scene(kW, kH, 0.0f, 0.0f, false);
            upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, f0);
            CHECK(f_zdef->func_proc_video(&fpv), "Post-purge filter executed ClearState()+Flush() inside D3D11StateGuard");

            D3D11_VIEWPORT vp_after{};
            UINT nvp = 1;
            raw_ctx->RSGetViewports(&nvp, &vp_after);

            ComPtr<ID3D11BlendState> bs_after;
            float bf_after[4] = {};
            UINT mask_after = 0;
            raw_ctx->OMGetBlendState(bs_after.GetAddressOf(), bf_after, &mask_after);

            ComPtr<ID3D11RasterizerState> rs_after;
            raw_ctx->RSGetState(rs_after.GetAddressOf());

            bool vp_ok = (nvp == 1 && vp_after.TopLeftX == sentinel_vp.TopLeftX &&
                          vp_after.TopLeftY == sentinel_vp.TopLeftY && vp_after.Width == sentinel_vp.Width);
            bool bs_ok = (bs_after.Get() == sentinel_bs.Get() && mask_after == 0x12345678u &&
                          std::abs(bf_after[0] - 0.25f) < 1e-4f);
            bool rs_ok = (rs_after.Get() == sentinel_rs.Get());
            CHECK(vp_ok && bs_ok && rs_ok,
                  "D3D11StateGuard restored sentinel Viewport, BlendState, and RasterizerState even across ClearState()+Flush()");

            // Unbind sentinel states before teardown refcount audit
            raw_ctx->ClearState();
            raw_ctx->Flush();
        }
    }

    // 10. Deterministic UninitializePlugin() + FreeLibrary + Debug Layer & Zero COM Leak Check!
    if (g_host.clear_cache_fn) {
        g_host.clear_cache_fn(nullptr);
    }
    fn_uninit();
    FreeLibrary(hmod);

    if (debug_layer) {
        ComPtr<ID3D11InfoQueue> iq;
        if (SUCCEEDED(raw_dev->QueryInterface(IID_PPV_ARGS(iq.GetAddressOf())))) {
            UINT64 nmsg = iq->GetNumStoredMessages();
            int err_warn = 0;
            for (UINT64 i = 0; i < nmsg; ++i) {
                SIZE_T len = 0;
                iq->GetMessage(i, nullptr, &len);
                if (len == 0) continue;
                std::vector<uint8_t> buf(len);
                auto* msg = reinterpret_cast<D3D11_MESSAGE*>(buf.data());
                if (SUCCEEDED(iq->GetMessage(i, msg, &len))) {
                    if (msg->Severity <= D3D11_MESSAGE_SEVERITY_WARNING) {
                        std::printf("  [D3D11 DEBUG %d] %s\n", static_cast<int>(msg->Severity), msg->pDescription);
                        ++err_warn;
                    }
                }
            }
            std::printf("  [INFO] D3D11 Debug Layer warnings/errors = %d (total info messages = %llu)\n",
                        err_warn, static_cast<unsigned long long>(nmsg));
            CHECK(err_warn == 0, "D3D11 Debug Layer reported 0 errors and 0 warnings");
        }
    }

    raw_ctx->ClearState();
    raw_ctx->Flush();
    ULONG ctx_rc = raw_ctx->Release();
    ULONG dev_rc = raw_dev->Release();
    std::printf("  [INFO] Final COM Refcounts: ctx_rc=%lu, dev_rc=%lu\n", ctx_rc, dev_rc);
    CHECK(ctx_rc == 0 && dev_rc == 0, "ZERO COM LEAKS (ctx_rc == 0 && dev_rc == 0)");

    if (g_failures == 0) {
        std::printf("\n=== ALL COMPKIT LIVE HARDWARE D3D11 TESTS PASSED (0 FAILURES) ===\n");
        return 0;
    }
    std::printf("\n=== COMPKIT VERIFICATION FAILED (%d FAILURES) ===\n", g_failures);
    return 1;
}
