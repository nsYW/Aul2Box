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

#include "../src/motion_grid.hpp"
#include "../src/command_queue.hpp"
#include "cs_lap_prep_inputs_dxbc.hpp"
#include "cs_flow_reduce_dxbc.hpp"

#include "logger2.h"
#include "config2.h"
#include "cache2.h"
#include "module2.h"
#include "filter2.h"
#include "plugin2.h"
#include "../../PublicSDK/aul2box_bus.hpp"
#include "../../PublicSDK/aul2box_control.hpp"
#include "../../PublicSDK/aul2_dispatch.hpp"
#include "../../PublicSDK/tests/d3d11_test_device.hpp"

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
    std::vector<Pixel4f> out;
    if (SUCCEEDED(ctx->Map(staging, 0, D3D11_MAP_READ, 0, &map))) {
        out.resize(static_cast<size_t>(w) * h);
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
    } else {
        std::printf("  [FAIL] readback_fp16 Map() failed\n");
        ++g_failures;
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
    if (a.empty() || b.empty() || a.size() != b.size()) {
        return std::numeric_limits<double>::infinity();
    }
    double s = 0.0;
    size_t cnt = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        if (!std::isfinite(a[i].r) || !std::isfinite(a[i].g) || !std::isfinite(a[i].b) ||
            !std::isfinite(b[i].r) || !std::isfinite(b[i].g) || !std::isfinite(b[i].b)) {
            continue;
        }
        s += std::abs(a[i].r - b[i].r) + std::abs(a[i].g - b[i].g) + std::abs(a[i].b - b[i].b);
        ++cnt;
    }
    return cnt > 0 ? (s / static_cast<double>(cnt)) : std::numeric_limits<double>::infinity();
}

std::vector<Pixel4f> make_affine_scene(uint32_t w, uint32_t h, float shift_x, float shift_y,
                                       float rot_rad, float scale, bool add_poison) {
    std::vector<Pixel4f> img(static_cast<size_t>(w) * h);
    const float cx = static_cast<float>(w) * 0.5f;
    const float cy = static_cast<float>(h) * 0.5f;
    const float cr = std::cos(-rot_rad);
    const float sr = std::sin(-rot_rad);
    const float inv_s = 1.0f / (std::max)(scale, 0.25f);
    for (uint32_t y = 0; y < h; ++y) {
        for (uint32_t x = 0; x < w; ++x) {
            float dx = static_cast<float>(x) - shift_x - cx;
            float dy = static_cast<float>(y) - shift_y - cy;
            float sx = (cr * dx - sr * dy) * inv_s + cx;
            float sy = (sr * dx + cr * dy) * inv_s + cy;

            float w1 = 0.5f + 0.5f * std::sin(sx * 0.22f) * std::cos(sy * 0.22f);
            float w2 = 0.5f + 0.5f * std::sin((sx + sy) * 0.11f) * std::cos((sx - sy) * 0.15f);
            float gx = sx - cx;
            float gy = sy - cy;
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

FILTER_ITEM_CHECK* find_check_item(FILTER_PLUGIN_TABLE* ft, const wchar_t* name) {
    if (!ft || !ft->items) return nullptr;
    for (int i = 0; ft->items[i] != nullptr; ++i) {
        auto* type = *static_cast<LPCWSTR*>(ft->items[i]);
        if (type && std::wcscmp(type, L"check") == 0) {
            auto* chk = static_cast<FILTER_ITEM_CHECK*>(ft->items[i]);
            if (chk->name && std::wcscmp(chk->name, name) == 0) return chk;
        }
    }
    return nullptr;
}

FILTER_ITEM_BUTTON* find_button_item(FILTER_PLUGIN_TABLE* ft, const wchar_t* name) {
    if (!ft || !ft->items) return nullptr;
    for (int i = 0; ft->items[i] != nullptr; ++i) {
        auto* type = *static_cast<LPCWSTR*>(ft->items[i]);
        if (type && std::wcscmp(type, L"button") == 0) {
            auto* btn = static_cast<FILTER_ITEM_BUTTON*>(ft->items[i]);
            if (btn->name && std::wcscmp(btn->name, name) == 0) return btn;
        }
    }
    return nullptr;
}

}

int wmain(int argc, wchar_t** argv) {
    const wchar_t* dll_path = (argc >= 2) ? argv[1] : L"CompKit.aux2";
    std::wprintf(L"=== CompKit.aux2 D3D11 Verification Suite ===\n");
    std::wprintf(L"Target DLL: %ls\n", dll_path);

    const bool force_warp = argc >= 3 && std::wcscmp(argv[2], L"--warp") == 0;
    aul2::test::D3D11TestDevice test_device;
    const bool created = test_device.create(force_warp);
    CHECK(created, "Created D3D11 device and identified adapter");
    if (!created) return 1;
    auto* raw_dev = test_device.device.Get();
    auto* raw_ctx = test_device.context.Get();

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
              g_call.res_table_int["vram_budget_mb"] >= 32 &&
              g_call.res_table_int["vram_budget_mb"] <= 512 &&
              g_call.res_table_int["vram_budget_max_mb"] == 512 &&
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
            bool rendered = f_rsmb->func_proc_video(&fpv);
            raw_ctx->CopyResource(tex_1080_work.Get(), tex_1080_b.Get());
            obj.frame = 1;
            rendered = f_rsmb->func_proc_video(&fpv) && rendered;
            sync_gpu();

            auto t_start = std::chrono::high_resolution_clock::now();
            constexpr int kIters = 8;
            for (int it = 0; it < kIters; ++it) {
                raw_ctx->CopyResource(tex_1080_work.Get(), ((it & 1) == 0) ? tex_1080_a.Get() : tex_1080_b.Get());
                obj.frame = 2 + it;
                rendered = f_rsmb->func_proc_video(&fpv) && rendered;
            }
            sync_gpu();
            auto t_end = std::chrono::high_resolution_clock::now();
            double ms_per_frame = std::chrono::duration<double, std::milli>(t_end - t_start).count() / static_cast<double>(kIters);
            std::printf("  [BENCH] 1920x1080 4-Level GPU Optical Flow + RSMB: %.3f ms/frame (%.1f FPS)\n",
                        ms_per_frame, ms_per_frame > 0.001 ? (1000.0 / ms_per_frame) : 0.0);
            CHECK(rendered, "All 1080p Optical Flow + RSMB frames rendered");
            if (test_device.software) {
                std::puts("  [INFO] Software renderer: 1080p60 hardware target is informational only");
            } else {
                CHECK(ms_per_frame < 16.67, "1080p GPU Optical Flow + RSMB runs at 1080p60+ (<16.67 ms/frame)");
            }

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
            if (sel_m) sel_m->value = 2;
            auto block_frame = [&](int fr) {
                last_in = make_shifted_scene(kW,kH,float((fr-10)*3),float(10-fr),true);
                upload_fp16(raw_ctx,hdr_tex.Get(),kW,kH,last_in);
                obj.frame=fr;
                f_retime->func_proc_video(&fpv);
                return readback_fp16(raw_ctx,hdr_tex.Get(),stg_tex.Get(),kW,kH);
            };
            auto initial=block_frame(10);
            CHECK(mean_abs_diff(initial,last_in)<.001,"Block Datamosh initializes from source");
            block_frame(11); block_frame(12);
            auto torn=block_frame(13);
            auto delta=mean_abs_diff(torn,last_in);
            std::printf("  [INFO] Block Datamosh(4 frames) delta=%.6f\n",delta);
            CHECK(count_non_finite(torn)==0 && delta>.01 && mean_abs_diff(torn,last_out)>.01,"Block mode differs from advected output");
            CHECK(mean_abs_diff(torn,block_frame(13))==0,"Redrawing a block frame never accumulates twice");
            if (auto* refresh = find_track_item(f_retime,L"Mosh Refresh")) {
                refresh->value=1.0;
                auto clean=block_frame(14);
                CHECK(mean_abs_diff(clean,last_in)<.001,"100 percent intra refresh restores every block");
                refresh->value=.04;
            }
            auto gap=block_frame(16);
            CHECK(mean_abs_diff(gap,last_in)<.001,"Block history resets on seek");

            // Datamosh Mode 2 Upgrade Tests: >31px large-motion block search + authentic scene-cut I-frame drop melt
            {
                // 1) Large-motion (>31px) macroblock search test: +44px X, -18px Y shift (beyond old +/-31px cap!)
                auto make_landmark_scene = [&](float ox, float oy) {
                    std::vector<Pixel4f> img(kW * kH, { 0.08f, 0.10f, 0.14f, 1.0f });
                    for (uint32_t y = 0; y < kH; ++y) {
                        for (uint32_t x = 0; x < kW; ++x) {
                            float sx = static_cast<float>(x) - ox;
                            float sy = static_cast<float>(y) - oy;
                            if (sx >= 16.f && sx < 56.f && sy >= 36.f && sy < 84.f) {
                                float p = 0.55f + 0.45f * std::sin(sx * 0.45f) * std::cos(sy * 0.45f);
                                img[y * kW + x] = { 1.35f * p, 0.45f * p, 0.12f, 1.0f };
                            }
                        }
                    }
                    img[0] = { std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), -1.0f, 1.0f };
                    return img;
                };
                auto lm0 = make_landmark_scene(0.f, 0.f);
                auto lm1 = make_landmark_scene(44.f, -18.f); // >31 px jump!
                auto run_mosh_block = [&](int fr, const std::vector<Pixel4f>& src, double refresh_val = 0.0, int inst_id = 2601) {
                    upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, src);
                    g_call = MockModCall{};
                    g_call.arg0_is_table = true;
                    g_call.tbl_num["mode"]          = 2.0;
                    g_call.tbl_num["advect_scale"]  = 1.0;
                    g_call.tbl_num["refresh_rate"]  = refresh_val;
                    g_call.tbl_num["block_size"]    = 16.0;
                    g_call.tbl_num["motion_thresh"] = 0.25;
                    g_call.tbl_num["instance_id"]   = static_cast<double>(inst_id);
                    fn_prep_retime(&mp);
                    CHECK(g_call.res_int > 0 && dispatch_tok(g_call.res_int, fr), "Datamosh Mode 2 dispatch ok");
                    return readback_fp16(raw_ctx, hdr_tex.Get(), stg_tex.Get(), kW, kH);
                };
                run_mosh_block(0, lm0, 0.0, 2601);
                auto lm_out = run_mosh_block(1, lm1, 0.0, 2601);
                auto lm_redraw = run_mosh_block(1, lm1, 0.0, 2601);
                // Bright orange landmark originally at [16..56, 36..84] shifted by (+44, -18) -> now at [60..100, 18..66]!
                double moved_r = 0.0;
                int mcnt = 0;
                for (uint32_t y = 26; y < 58; ++y) {
                    for (uint32_t x = 68; x < 92; ++x) {
                        moved_r += lm_out[y * kW + x].r;
                        ++mcnt;
                    }
                }
                moved_r /= (std::max)(mcnt, 1);
                std::printf("  [INFO] Datamosh Mode 2 (+44,-18 px large search): moved_region_r=%.3f (bg=0.080), redraw_diff=%.6f, non_finite=%d\n",
                            moved_r, mean_abs_diff(lm_out, lm_redraw), count_non_finite(lm_out));
                CHECK(count_non_finite(lm_out) == 0 && moved_r > 0.35 && mean_abs_diff(lm_out, lm_redraw) == 0.0,
                      "Datamosh Mode 2 locked onto >31px (+44,-18) displacement with deterministic redraw & zero NaN/Inf");

                // 2) Authentic Scene-Cut I-frame drop (bloom/melt): Scene A (warm) -> Scene B (cool) -> Scene B moving (+16,-8)
                auto make_warm_scene_a = [&]() {
                    std::vector<Pixel4f> img(kW * kH);
                    for (uint32_t y = 0; y < kH; ++y) {
                        for (uint32_t x = 0; x < kW; ++x) {
                            float pat = 0.55f + 0.35f * std::sin(static_cast<float>(x) * 0.19f) * std::cos(static_cast<float>(y) * 0.19f);
                            img[y * kW + x] = { 1.10f * pat, 0.25f * pat, 0.08f, 1.0f };
                        }
                    }
                    return img;
                };
                auto make_cool_scene_b = [&](float sx, float sy) {
                    std::vector<Pixel4f> img(kW * kH);
                    for (uint32_t y = 0; y < kH; ++y) {
                        for (uint32_t x = 0; x < kW; ++x) {
                            float px = static_cast<float>(x) - sx;
                            float py = static_cast<float>(y) - sy;
                            float checker = (((static_cast<int>(std::floor(px / 12.f)) + static_cast<int>(std::floor(py / 12.f))) & 1) ? 0.95f : 0.15f);
                            img[y * kW + x] = { 0.05f, 0.35f * checker, 1.05f * checker, 1.0f };
                        }
                    }
                    img[0] = { std::numeric_limits<float>::quiet_NaN(), -std::numeric_limits<float>::infinity(), 90000.f, 1.0f };
                    return img;
                };
                auto sc_a  = make_warm_scene_a();
                auto sc_b0 = make_cool_scene_b(0.f, 0.f);
                auto sc_b1 = make_cool_scene_b(16.f, -8.f);

                auto cut_f0 = run_mosh_block(0, sc_a,  0.0, 2602);
                auto cut_f1 = run_mosh_block(1, sc_b0, 0.0, 2602); // Hard scene cut!
                auto cut_f2 = run_mosh_block(2, sc_b1, 0.0, 2602); // Scene B moves -> melts Scene A's canvas!
                auto cut_f2_repeat = run_mosh_block(2, sc_b1, 0.0, 2602);

                double f1_r = 0.0, f1_b = 0.0, f2_r = 0.0, f2_b = 0.0;
                for (size_t i = 0; i < cut_f1.size(); ++i) {
                    f1_r += cut_f1[i].r; f1_b += cut_f1[i].b;
                    f2_r += cut_f2[i].r; f2_b += cut_f2[i].b;
                }
                const double inv_n = 1.0 / static_cast<double>(cut_f1.size());
                f1_r *= inv_n; f1_b *= inv_n; f2_r *= inv_n; f2_b *= inv_n;
                const double hold_diff = mean_abs_diff(cut_f1, cut_f0);
                const double melt_diff = mean_abs_diff(cut_f2, cut_f1);
                std::printf("  [INFO] Datamosh Scene-Cut Melt: cut_f1(r=%.3f,b=%.3f,hold_diff=%.4f) | melt_f2(r=%.3f,b=%.3f,melt_diff=%.4f) | redraw=%.6f | nf=%d\n",
                            f1_r, f1_b, hold_diff, f2_r, f2_b, melt_diff, mean_abs_diff(cut_f2, cut_f2_repeat),
                            count_non_finite(cut_f1) + count_non_finite(cut_f2));
                CHECK(count_non_finite(cut_f1) == 0 && count_non_finite(cut_f2) == 0 &&
                      f1_r > f1_b * 2.5 && hold_diff < 0.25 &&
                      f2_r > f2_b * 2.5 && melt_diff > 0.02 &&
                      mean_abs_diff(cut_f2, cut_f2_repeat) == 0.0,
                      "Datamosh Mode 2 held prior canvas cleanly across scene cut and melted it via coherent P-frame vectors");
            }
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
            // 10 frames w/ combined translation + rotation + scale jitter verifying ZERO-STALL async 6-DOF stabilizer
            const float jitter[10][4] = {
                {0,0,0.0f,1.00f}, {3,-2,0.03f,1.02f}, {-2,3,-0.03f,0.98f}, {4,-1,0.025f,1.015f}, {-3,2,-0.02f,0.985f},
                {2,3,0.015f,1.01f}, {-4,-2,-0.025f,0.99f}, {3,1,0.02f,1.01f}, {-2,-3,-0.015f,0.99f}, {1,2,0.01f,1.005f}
            };
            std::vector<Pixel4f> out_st;
            for (int fr = 0; fr < 10; ++fr) {
                auto jf = make_affine_scene(kW, kH, jitter[fr][0], jitter[fr][1], jitter[fr][2], jitter[fr][3], true);
                upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, jf);
                obj.frame = fr;
                bool ok_s = f_stab->func_proc_video(&fpv);
                if (fr == 9) CHECK(ok_s, "Zero-Stall Async 6-DOF Stabilizer executed 10 jittered frames");
                // Allow GPU frames to progress asynchronously while keeping D3D11_MAP_FLAG_DO_NOT_WAIT non-blocking
                raw_ctx->Flush();
            }
            out_st = readback_fp16(raw_ctx, hdr_tex.Get(), stg_tex.Get(), kW, kH);
            int nf_st = count_non_finite(out_st);
            std::printf("  [INFO] Async 6-DOF PlanarStabilizer (10 frames, tx/ty/rot/scale): non_finite=%d\n", nf_st);
            CHECK(nf_st == 0, "Zero-Stall Async 6-DOF Stabilizer produced finite Catmull-Rom stabilized output");
            {
                scomp::PlanarCorrSample samples[64]{};
                scomp::MotionGrid grid;
                scomp::StabilizerTrajectory trajectory;
                scomp::Affine6DofDelta step{};
                step.tx=2;
                for(int j=0;j<120;++j) trajectory.update(step,1./30.,.45,0.,1.,100.,.25,true);
                CHECK(std::abs(trajectory.last_corr_x)<.01,"Automatic stabilization follows a steady pan");
                trajectory.reset();
                double peak=0;
                for(int j=0;j<120;++j) {
                    step.tx=(j%2 ? -4 : 4);
                    trajectory.update(step,1./30.,.45,0.,1.,100.,.25,true);
                    if(j>90) peak=(std::max)(peak,std::abs(step.tx*.5+trajectory.last_corr_x));
                }
                CHECK(peak<1.5,"Automatic stabilization suppresses alternating jitter");
                float h[9]={1,0,12,0,1,0,0,0,1}, margin[2]={3,0};
                grid.frame_crop(h,640,360,margin,1.25f,1./30.,false);
                const float zoom=grid.crop;
                CHECK(639.5f*h[0]+h[2]+3.f<639.501f && zoom>1.f,"Crop includes mesh displacement");
                float identity[9]={1,0,0,0,1,0,0,0,1};
                grid.frame_crop(identity,640,360,margin,1.25f,1./30.,false);
                CHECK(grid.crop<zoom && grid.crop>1.04f,"Smooth crop release");
                for (int i = 0; i < 64; ++i) {
                    float x = static_cast<float>((i%8)*128 + 64);
                    float y = static_cast<float>((i/8)*72 + 36);
                    samples[i] = {x, y, x - 4.f, y + 3.f, 1.f, 1.f};
                }
                samples[8].x1 += 400.f;
                samples[14].conf = std::numeric_limits<float>::quiet_NaN();
                const auto pan = grid.advance(samples, 1024, 576, 1./30., 0.45, 0., true, true, true);
                CHECK(pan.valid_pixels == 62 && std::abs(pan.tx-4.) < .01 && std::abs(pan.ty+3.) < .01 &&
                      std::abs(grid.offset[8][0]) < .02f, "Mesh fit rejects a moving outlier and a NaN confidence");
                double initial = 0., corrected = 0.;
                for (int i = 0; i < 64; ++i) {
                    auto& s = samples[i];
                    s.conf = 1.f;
                    s.x1 = s.x0 - ((i/8 < 2 || i/8 >= 6) ? 3.f : -3.f);
                    s.y1 = s.y0;
                }
                const auto warp = grid.advance(samples, 1024, 576, 1./30., 0.45, 0., true, true, true);
                for (int i = 0; i < 64; ++i) {
                    const double dx = samples[i].x0 - samples[i].x1;
                    initial += dx*dx;
                    corrected += std::pow(dx-grid.offset[i][0], 2.);
                }
                std::printf("  [INFO] Mesh RMS before=%.5f after=%.5f px\n", std::sqrt(initial/64.), std::sqrt(corrected/64.));
                CHECK(warp.valid_pixels == 64 && corrected < initial*.25, "Local compensation reduces non-affine jitter RMS by over half");
                for (auto& s : samples) s.conf = 0.f;
                CHECK(!grid.advance(samples, 1024, 576, 1./30., 0.45, 0., true, true, true).valid_pixels,
                      "Mesh rejects empty matches");

                // P0 Stabilizer Upgrade Tests:
                // 1) Large >200px whip-pan motion & safe crop saturation (no 128px cap, no border collapse)
                {
                    scomp::MotionGrid big_grid;
                    scomp::PlanarCorrSample big_s[64]{};
                    const uint32_t bw = 1920, bh = 1080;
                    for (int i = 0; i < 64; ++i) {
                        float x0 = static_cast<float>((i % 8) * (bw / 8) + (bw / 16));
                        float y0 = static_cast<float>((i / 8) * (bh / 8) + (bh / 16));
                        float x1 = x0 - 240.f;
                        float y1 = y0 + 160.f;
                        bool in_b = (x1 >= 0.f && x1 < static_cast<float>(bw) && y1 >= 0.f && y1 < static_cast<float>(bh));
                        big_s[i] = { x0, y0, x1, y1, in_b ? 0.95f : 0.f, in_b ? 1.f : 0.f };
                    }
                    const auto big_pan = big_grid.advance(big_s, bw, bh, 1./30., 0.45, 0., true, true, true);
                    std::printf("  [INFO] Large-Pan Stabilizer (240,-160 on 1080p): tx=%.2f, ty=%.2f, inliers=%d\n",
                                big_pan.tx, big_pan.ty, big_pan.valid_pixels);
                    CHECK(big_pan.valid_pixels >= 30 && std::abs(big_pan.tx - 240.0) < 0.5 && std::abs(big_pan.ty - (-160.0)) < 0.5,
                          "Stabilizer recovers >200px (240,-160) translation without 128px clamp");

                    float big_h[9] = { 1.f, 0.f, 240.f, 0.f, 1.f, -160.f, 0.f, 0.f, 1.f };
                    float big_margin[2] = { 8.f, 6.f };
                    big_grid.frame_crop(big_h, 1920.f, 1080.f, big_margin, 1.25f, 1./30., false);
                    float corner_l = 0.5f * big_h[0] + big_h[2] - big_margin[0];
                    float corner_r = 1919.5f * big_h[0] + big_h[2] + big_margin[0];
                    CHECK(std::isfinite(big_h[0]) && std::isfinite(big_h[2]) &&
                          big_grid.crop <= 1.2501f && corner_l >= -0.01f && corner_r <= 1919.51f,
                          "Stabilizer frame_crop handles extreme >200px whip-pan cleanly without border clipping or collapse");
                }

                // 2) Tracking-loss smooth decay vs abrupt scene-cut hard reset
                {
                    scomp::MotionGrid loss_grid;
                    scomp::StabilizerTrajectory loss_traj;
                    scomp::PlanarCorrSample s_rs[64]{};
                    for (int i = 0; i < 64; ++i) {
                        float x0 = static_cast<float>((i % 8) * 128 + 64);
                        float y0 = static_cast<float>((i / 8) * 72 + 36);
                        float rs_x = ((i / 8) & 1) ? 10.f : -10.f;
                        s_rs[i] = { x0, y0, x0 - (8.f + rs_x), y0, 1.f, 1.f };
                    }
                    const auto good = loss_grid.advance(s_rs, 1024, 576, 1./30., 0.45, 0., true, true, true);
                    loss_traj.update(good, 1./30., 0.45, 0., 1., 350., 0.25, true, 200.);
                    float before_off = 0.f;
                    for (int i = 0; i < 64; ++i) before_off = (std::max)(before_off, std::abs(loss_grid.offset[i][0]));
                    const float before_cov = loss_grid.coverage;
                    const double before_corr = std::abs(loss_traj.last_corr_x);

                    // Transient blur / partial occlusion: 20 valid samples with only 5 coherent inliers (< max(10, 20/2))
                    scomp::PlanarCorrSample blur_s[64]{};
                    for (int i = 0; i < 20; ++i) {
                        float x0 = static_cast<float>((i % 8) * 128 + 64);
                        float y0 = static_cast<float>((i / 8) * 72 + 36);
                        float jitter_x = (i < 5) ? 2.f : static_cast<float>(((i * 37) % 120) - 60);
                        float jitter_y = (i < 5) ? 0.f : static_cast<float>(((i * 53) % 100) - 50);
                        blur_s[i] = { x0, y0, std::clamp(x0 - jitter_x, 1.f, 1022.f), std::clamp(y0 - jitter_y, 1.f, 574.f), 0.4f, 1.f };
                    }
                    const auto lost = loss_grid.advance(blur_s, 1024, 576, 1./30., 0.45, 0., true, true, true);
                    loss_traj.decay_toward_identity(1./30.);
                    float after_off = 0.f;
                    for (int i = 0; i < 64; ++i) after_off = (std::max)(after_off, std::abs(loss_grid.offset[i][0]));
                    const float after_cov = loss_grid.coverage;
                    const double after_corr = std::abs(loss_traj.last_corr_x);
                    std::printf("  [INFO] Tracking-Loss Smooth Decay: max_off %.3f->%.3f | cov %.3f->%.3f | corr %.3f->%.3f | cut=%d\n",
                                before_off, after_off, before_cov, after_cov, before_corr, after_corr, loss_grid.scene_cut ? 1 : 0);
                    CHECK(lost.valid_pixels == 0 && !loss_grid.scene_cut &&
                          before_off > 5.0f && after_off > 1.0f && after_off < before_off * 0.95f &&
                          after_cov > 0.1f && after_cov < before_cov * 0.95f &&
                          after_corr > 0.01 && after_corr < before_corr * 0.95,
                          "Transient blur tracking loss smoothly decays local mesh & global correction toward identity (no freeze, no snap)");

                    // Abrupt scene cut (large luma_diff = 0.55) immediately resets cleanly
                    const auto cut_res = loss_grid.advance(blur_s, 1024, 576, 1./30., 0.45, 0., true, true, true, 0.55);
                    float cut_off = 0.f;
                    for (int i = 0; i < 64; ++i) cut_off = (std::max)(cut_off, std::abs(loss_grid.offset[i][0]));
                    CHECK(cut_res.valid_pixels == 0 && loss_grid.scene_cut &&
                          cut_off == 0.f && loss_grid.coverage == 0.f,
                          "Abrupt scene cut cleanly resets stale stabilizer offsets to identity");
                }

                // 3) Rolling shutter (jello) row-coherent scanline shear compensation + strict non-foldover
                {
                    scomp::MotionGrid rs_grid;
                    scomp::PlanarCorrSample rs_s[64]{};
                    constexpr uint32_t rw = 1024, rh = 576;
                    constexpr double cell_w = rw / 8.0, cell_h = rh / 8.0;
                    constexpr double rad = 512.0;
                    double rs_init = 0.0, rs_after = 0.0;
                    for (int i = 0; i < 64; ++i) {
                        int r = i / 8, c = i % 8;
                        float x0 = static_cast<float>(c * 128 + 64);
                        float y0 = static_cast<float>(r * 72 + 36);
                        // Strong +/-22 px sinusoidal horizontal rolling-shutter jello + +/-10 px vertical scanline squash
                        float jello_x = 22.f * std::sin(static_cast<float>(r) * 0.8975979f);
                        float jello_y = 10.f * std::cos(static_cast<float>(r) * 0.8975979f);
                        rs_s[i] = { x0, y0, x0 - jello_x, y0 - jello_y, 1.f, 1.f };
                    }
                    const auto rs_res = rs_grid.advance(rs_s, rw, rh, 1./30., 0.45, 0., true, true, true);
                    float max_row_x = 0.f;
                    bool foldover = false;
                    for (int r = 0; r < 8; ++r) {
                        max_row_x = (std::max)(max_row_x, std::abs(rs_grid.row_offset[r][0]));
                        for (int c = 0; c < 8; ++c) {
                            const int i = r * 8 + c;
                            const double u = (rs_s[i].x0 - rw * 0.5) / rad;
                            const double v = (rs_s[i].y0 - rh * 0.5) / rad;
                            const double dx = rs_s[i].x0 - rs_s[i].x1;
                            const double dy = rs_s[i].y0 - rs_s[i].y1;
                            const double total_pred_x = rs_res.tx + rs_res.a0 * u + rs_res.a1 * v + rs_grid.offset[i][0];
                            const double total_pred_y = rs_res.ty + rs_res.b0 * u + rs_res.b1 * v + rs_grid.offset[i][1];
                            rs_init  += dx * dx + dy * dy;
                            rs_after += std::pow(dx - total_pred_x, 2.0) + std::pow(dy - total_pred_y, 2.0);
                            if (c < 7 && (rs_grid.offset[i + 1][0] - rs_grid.offset[i][0]) <= -static_cast<float>(cell_w)) foldover = true;
                            if (r < 7 && (rs_grid.offset[i + 8][1] - rs_grid.offset[i][1]) <= -static_cast<float>(cell_h)) foldover = true;
                        }
                    }
                    std::printf("  [INFO] Rolling-Shutter Row Shear (+/-22px): inliers=%d, max_row_x=%.2f px, total_RMS %.2f->%.2f px, foldover=%d\n",
                                rs_res.valid_pixels, max_row_x, std::sqrt(rs_init / 64.0), std::sqrt(rs_after / 64.0), foldover ? 1 : 0);
                    CHECK(rs_res.valid_pixels == 64 && max_row_x > 16.f && rs_after < rs_init * 0.05 && !foldover,
                          "Rolling-shutter decomposition strongly compensates row-coherent scanline shear with zero cell foldover");
                }
            }
            auto* mesh = find_track_item(f_stab, L"Local Mesh Strength");
            CHECK(mesh && mesh->value == 0., "Local mesh defaults off");
            if (mesh) {
                mesh->value = 1.;
                auto frame = [&](int fr, const std::vector<Pixel4f>& src) {
                    upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, src);
                    obj.frame = fr;
                    CHECK(f_stab->func_proc_video(&fpv), "Local mesh D3D11 pass executed");
                    return readback_fp16(raw_ctx, hdr_tex.Get(), stg_tex.Get(), kW, kH);
                };
                auto ref = make_shifted_scene(kW, kH, 0.f, 0.f, false);
                auto left = make_shifted_scene(kW, kH, -2.f, 0.f, false);
                auto bent = make_shifted_scene(kW, kH, 2.f, 0.f, false);
                std::copy(left.begin()+kW*kH/4, left.begin()+3*kW*kH/4, bent.begin()+kW*kH/4);
                frame(30, ref);
                auto out = frame(31, bent);
                const double before = mean_abs_diff(ref, bent), after = mean_abs_diff(ref, out);
                std::printf("  [INFO] D3D11 mesh MAD before=%.6f after=%.6f\n", before, after);
                CHECK(count_non_finite(out) == 0 && after < before, "D3D11 mesh reduces spatial jitter");
                CHECK(mean_abs_diff(out, frame(31, bent)) == 0., "Mesh repeat is idempotent");
                CHECK(mean_abs_diff(bent, frame(50, bent)) < .001, "Mesh clears on seek");
                mesh->value = 0.;
                FILTER_ITEM_CHECK* automatic=nullptr;
                for(int i=0;f_stab->items[i];++i) {
                    auto* item=static_cast<FILTER_ITEM_CHECK*>(f_stab->items[i]);
                    if(item->type && !std::wcscmp(item->type,L"check") && !std::wcscmp(item->name,L"Auto Stabilize"))
                        automatic=item;
                }
                CHECK(automatic && !automatic->value,"Automatic mode is opt-in");
                if(automatic) {
                    automatic->value=true;
                    frame(60,ref);
                    auto corrected=frame(61,bent);
                    CHECK(!count_non_finite(corrected) && mean_abs_diff(corrected,frame(61,bent))==0.,
                          "Automatic D3D11 repeat is stable");

                    // 4) Timeline scrubbing / seek determinism via per-instance trajectory cache
                    auto f70_in = make_shifted_scene(kW, kH, 0.f, 0.f, false);
                    auto f71_in = make_shifted_scene(kW, kH, 3.f, -2.f, false);
                    auto f72_in = make_shifted_scene(kW, kH, -2.f, 3.f, false);
                    auto f73_in = make_shifted_scene(kW, kH, 4.f, -1.f, false);
                    auto f95_in = make_shifted_scene(kW, kH, 1.f, 1.f, false);

                    frame(70, f70_in);
                    auto out_71 = frame(71, f71_in);
                    auto out_72 = frame(72, f72_in);
                    auto out_73 = frame(73, f73_in);

                    // Scrub backward to visited 71, forward to visited 73, jump to unvisited 95, back to visited 72
                    auto revisit_71 = frame(71, f71_in);
                    auto revisit_73 = frame(73, f73_in);
                    auto unvisited_95 = frame(95, f95_in);
                    auto revisit_72 = frame(72, f72_in);

                    const double err_71 = mean_abs_diff(out_71, revisit_71);
                    const double err_73 = mean_abs_diff(out_73, revisit_73);
                    const double err_95 = mean_abs_diff(f95_in, unvisited_95);
                    const double err_72 = mean_abs_diff(out_72, revisit_72);
                    std::printf("  [INFO] Stabilizer Scrub Determinism: revisit71=%.6f, revisit73=%.6f, unvisited95_vs_src=%.6f, revisit72=%.6f\n",
                                err_71, err_73, err_95, err_72);
                    CHECK(err_71 == 0.0 && err_73 == 0.0 && err_95 < 0.001 && err_72 == 0.0,
                          "Stabilizer trajectory cache replays visited frames deterministically on scrub & cleanly re-anchors unvisited seeks");

                    automatic->value=false;
                }
            }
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
                // Because scene shifted (+9, -6) over 3 steps, tracked roto centroid MUST shift by ~(+9, -6)!
                double sum_a = 0.0, sum_x = 0.0, sum_y = 0.0;
                for (uint32_t y = 0; y < kH; ++y) {
                    for (uint32_t x = 0; x < kW; ++x) {
                        double a = out_linked[y * kW + x].a;
                        sum_a += a;
                        sum_x += a * (static_cast<double>(x) + 0.5);
                        sum_y += a * (static_cast<double>(y) + 0.5);
                    }
                }
                const double cent_x = (sum_a > 1e-3) ? (sum_x / sum_a) : 0.0;
                const double cent_y = (sum_a > 1e-3) ? (sum_y / sum_a) : 0.0;
                const float a_right_edge = out_linked[58 * kW + 100].a;
                const float a_left_edge  = out_linked[58 * kW + 34].a;
                std::printf("  [INFO] Planar-Tracked Roto (+9,-6): centroid=(%.2f, %.2f) expected~(73,58), right(100)=%.3f, left(34)=%.3f, nf=%d\n",
                            cent_x, cent_y, a_right_edge, a_left_edge, count_non_finite(out_linked));
                CHECK(count_non_finite(out_linked) == 0 &&
                      std::abs(cent_x - 73.0) < 3.0 && std::abs(cent_y - 58.0) < 3.0 &&
                      a_right_edge > 0.70f && a_left_edge < 0.25f,
                      "4-Point Planar Tracker 8-DOF homography tracked motion & shifted linked Multi-Spline Roto centroid by (+9,-6)");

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

            // R01: capture_b must preserve original input texture untouched (no uninitialized dst_uav commit)
            {
                std::vector<Pixel4f> sentinel(kW * kH, { 0.77f, 0.33f, 0.55f, 1.0f });
                upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, sentinel);
                g_call = MockModCall{}; g_call.arg0_is_table = true;
                g_call.tbl_bool["capture_b"] = true;
                g_call.tbl_num["instance_id"] = 8801.0;
                fn_prep_lap(&mp);
                CHECK(g_call.res_int > 0 && dispatch_tok(g_call.res_int, 50), "Laplacian capture_b dispatched");
                auto after_cap = readback_fp16(raw_ctx, hdr_tex.Get(), stg_tex.Get(), kW, kH);
                double cap_diff = mean_abs_diff(after_cap, sentinel);
                CHECK(count_non_finite(after_cap) == 0 && cap_diff < 1e-3,
                      "R01: Laplacian capture_b preserves input texture intact (preserve_input=true)");
            }

            // R02: Single-level narrow strip (7x64 and 64x7 where n_levels==1) must write blended premultiplied output
            for (auto dims : { std::pair<uint32_t,uint32_t>{7, 64}, std::pair<uint32_t,uint32_t>{64, 7} }) {
                const uint32_t sw = dims.first, sh = dims.second;
                ComPtr<ID3D11Texture2D> strip_tex, strip_stg;
                D3D11_TEXTURE2D_DESC sd{};
                sd.Width = sw; sd.Height = sh; sd.MipLevels = 1; sd.ArraySize = 1;
                sd.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; sd.SampleDesc.Count = 1;
                sd.Usage = D3D11_USAGE_DEFAULT;
                sd.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_RENDER_TARGET;
                CHECK(SUCCEEDED(raw_dev->CreateTexture2D(&sd, nullptr, strip_tex.GetAddressOf())), "Created narrow strip tex");
                sd.Usage = D3D11_USAGE_STAGING; sd.BindFlags = 0; sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                CHECK(SUCCEEDED(raw_dev->CreateTexture2D(&sd, nullptr, strip_stg.GetAddressOf())), "Created narrow strip stg");

                std::vector<Pixel4f> strip_in(sw * sh, { 0.80f, 0.20f, 0.10f, 1.0f });
                upload_fp16(raw_ctx, strip_tex.Get(), sw, sh, strip_in);
                g_active_tex = strip_tex.Get();
                scene.width = sw; scene.height = sh; obj.width = sw; obj.height = sh;
                g_call = MockModCall{}; g_call.arg0_is_table = true;
                g_call.tbl_num["mask_mode"] = 2.0; g_call.tbl_num["param0"] = 0.5;
                g_call.tbl_num["bg_r"] = 0.10; g_call.tbl_num["bg_g"] = 0.30; g_call.tbl_num["bg_b"] = 0.90;
                g_call.tbl_num["levels"] = 5.0;
                fn_prep_lap(&mp);
                CHECK(g_call.res_int > 0 && dispatch_tok(g_call.res_int, 51), "Laplacian single-level strip dispatched");
                auto strip_out = readback_fp16(raw_ctx, strip_tex.Get(), strip_stg.Get(), sw, sh);
                const Pixel4f cpx = strip_out[(sh / 2) * sw + (sw / 2)];
                CHECK(count_non_finite(strip_out) == 0 && cpx.a > 0.95f && (cpx.r > 0.05f || cpx.b > 0.05f),
                      "R02: Laplacian single-level narrow strip wrote valid premultiplied output");
                g_active_tex = hdr_tex.Get();
                scene.width = kW; scene.height = kH; obj.width = kW; obj.height = kH;
            }

            // 1080p Hardware Benchmark for Laplacian Multi-Band Blend (5 levels)
            const uint32_t kBW = 1920, kBH = 1080;
            ComPtr<ID3D11Texture2D> tex_hd;
            D3D11_TEXTURE2D_DESC td_hd{};
            td_hd.Width = kBW; td_hd.Height = kBH; td_hd.MipLevels = 1; td_hd.ArraySize = 1;
            td_hd.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; td_hd.SampleDesc.Count = 1;
            td_hd.Usage = D3D11_USAGE_DEFAULT;
            td_hd.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_RENDER_TARGET;
            if (SUCCEEDED(raw_dev->CreateTexture2D(&td_hd, nullptr, tex_hd.GetAddressOf()))) {
                auto hd_init = make_shifted_scene(kBW, kBH, 0.0f, 0.0f, false);
                upload_fp16(raw_ctx, tex_hd.Get(), kBW, kBH, hd_init);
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
                auto status_fn = find_mod_fn(L"dispatch_status");
                bool all_submitted = true;
                for (int w_i = 0; w_i < 2; ++w_i) {
                    g_call = MockModCall{}; g_call.arg0_is_table = true;
                    g_call.tbl_num["mask_mode"] = 1.0; g_call.tbl_num["levels"] = 5.0;
                    fn_prep_lap(&mp);
                    int t = g_call.res_int;
                    dispatch_tok(t, w_i);
                    if (status_fn) {
                        g_call = MockModCall{}; g_call.num_args = { static_cast<double>(t) };
                        status_fn(&mp);
                        if (g_call.res_int != aul2_dispatch::submitted) all_submitted = false;
                    }
                }
                sync_g();
                constexpr int kN = 10;
                auto t0 = std::chrono::high_resolution_clock::now();
                for (int bi = 0; bi < kN; ++bi) {
                    g_call = MockModCall{}; g_call.arg0_is_table = true;
                    g_call.tbl_num["mask_mode"] = 1.0; g_call.tbl_num["levels"] = 5.0;
                    fn_prep_lap(&mp);
                    int t = g_call.res_int;
                    dispatch_tok(t, 10 + bi);
                    if (status_fn) {
                        g_call = MockModCall{}; g_call.num_args = { static_cast<double>(t) };
                        status_fn(&mp);
                        if (g_call.res_int != aul2_dispatch::submitted) all_submitted = false;
                    }
                }
                sync_g();
                auto t1 = std::chrono::high_resolution_clock::now();
                double lap_ms = std::chrono::duration<double, std::milli>(t1 - t0).count() / static_cast<double>(kN);
                std::printf("  [BENCH] 1920x1080 Burt-Adelson 5-Level Laplacian Multi-Band Blend: %.3f ms/frame (%.1f FPS)\n",
                            lap_ms, 1000.0 / (std::max)(lap_ms, 0.001));
                CHECK(all_submitted, "1080p Laplacian benchmark initialized texture and confirmed every dispatch receipt");
                g_active_tex = hdr_tex.Get();
                scene.width = kW; scene.height = kH; obj.width = kW; obj.height = kH;
            }
        }

        {
            // Verify Unified Datamosh (mode=1) with Multi-Scale Random Block Scatter + Codec Tear (1) & P-Frame Overlay (2)
            // plus new Random Block profiles 76 (motion scatter), 77 (drifting), 78 (shuffle), 79 (wavefront).
            auto f0 = make_shifted_scene(kW, kH, 0.0f, 0.0f, false);
            auto f1 = make_shifted_scene(kW, kH, 12.0f, -6.0f, false);
            int total_nf = 0;
            bool scatter_moved = false;
            float scatter_redraw_diff = 1.0f;
            int profiles_to_test[] = { 12, 13, 14, 15, 76, 77, 78, 79 };
            for (int pi = 0; pi < 8; ++pi) {
                const int prof = profiles_to_test[pi];
                const int codec = (prof == 12) ? 1 : (prof == 76 ? 2 : 1);
                const double inst_id = 7700.0 + static_cast<double>(pi);
                upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, f0);
                g_call = MockModCall{};
                g_call.arg0_is_table = true;
                g_call.tbl_num["mode"] = 1.0;
                g_call.tbl_num["instance_id"] = inst_id;
                g_call.tbl_num["motion_profile"] = static_cast<double>(prof);
                g_call.tbl_num["codec_tear"] = static_cast<double>(codec);
                g_call.tbl_num["advect_scale"] = 1.25;
                g_call.tbl_num["refresh_rate"] = 0.04;
                g_call.tbl_num["mosh_tile"] = 16.0;
                g_call.tbl_num["mosh_amplitude"] = 32.0;
                g_call.tbl_num["scatter_density"] = 0.65;
                g_call.tbl_num["block_vary"] = 0.60;
                g_call.tbl_num["dir_angle"] = 35.0;
                g_call.tbl_num["dir_bias"] = (prof == 12) ? 0.50 : -0.40;
                g_call.tbl_num["motion_mix"] = (prof == 76) ? 1.0 : 0.25;
                g_call.tbl_num["mosh_hold"] = 3.0;
                g_call.tbl_num["mosh_seed"] = 7.0;
                fn_prep_retime(&mp);
                CHECK(g_call.res_int > 0 && dispatch_tok(g_call.res_int, 0), "Unified Datamosh scatter seed frame dispatched");

                upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, f1);
                g_call.res_int = 0;
                fn_prep_retime(&mp);
                CHECK(g_call.res_int > 0 && dispatch_tok(g_call.res_int, 1), "Unified Datamosh scatter frame 1 dispatched");
                auto out1 = readback_fp16(raw_ctx, hdr_tex.Get(), stg_tex.Get(), kW, kH);
                total_nf += count_non_finite(out1);

                if (prof == 12) {
                    float diff_src = 0.0f;
                    for (size_t i = 0; i < out1.size(); ++i) {
                        diff_src = (std::max)(diff_src, std::abs(out1[i].r - f1[i].r) + std::abs(out1[i].g - f1[i].g));
                    }
                    scatter_moved = (diff_src > 0.05f);
                    upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, f1);
                    g_call.res_int = 0;
                    fn_prep_retime(&mp);
                    CHECK(g_call.res_int > 0 && dispatch_tok(g_call.res_int, 1), "Unified Datamosh scatter same-frame redraw dispatched");
                    auto out1b = readback_fp16(raw_ctx, hdr_tex.Get(), stg_tex.Get(), kW, kH);
                    scatter_redraw_diff = 0.0f;
                    for (size_t i = 0; i < out1.size(); ++i) {
                        scatter_redraw_diff = (std::max)(scatter_redraw_diff, std::abs(out1[i].r - out1b[i].r));
                    }
                }
            }
            std::printf("  [INFO] Unified Datamosh 8 Random-Block profiles + Codec Tear/P-Frame Overlay: moved=%d, redraw_diff=%.6f, nf=%d\n",
                        scatter_moved ? 1 : 0, scatter_redraw_diff, total_nf);
            CHECK(total_nf == 0 && scatter_moved && scatter_redraw_diff < 1e-5f,
                  "Unified Datamosh multi-scale block scatter, P-frame overlay & deterministic redraw passed");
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

            // Cache eviction can run after prepare and before the host's Dispatch callback.
            // The filter returns true even on a token miss, so assert the actual receipt.
            auto ctrl = reinterpret_cast<aul2box_ctrl::PluginControlFn>(GetProcAddress(hmod, "Aul2Box_PluginControl"));
            auto status = find_mod_fn(L"dispatch_status");
            CHECK(ctrl && status, "CompKit exposes control and dispatch receipt APIs");
            if (ctrl && status) {
                g_call = MockModCall{};
                fn_prep_zdef(&mp);
                const int pending_token = g_call.res_int;
                g_call = MockModCall{};
                fn_clear_mod(&mp);
                g_host.clear_cache_fn(nullptr);
                CHECK(ctrl(aul2box_ctrl::kCtrlEvictCache, 0, nullptr, 0), "CompKit control cache eviction succeeded");
                CHECK(pending_token > 0 && dispatch_tok(pending_token, 0), "CompKit dispatch after three cache clears");
                g_call = MockModCall{};
                g_call.num_args = {static_cast<double>(pending_token)};
                status(&mp);
                CHECK(g_call.res_int == aul2_dispatch::submitted, "CompKit preserved a pending command across cache clears");
                dispatch_tok(pending_token, 0);
                status(&mp);
                CHECK(g_call.res_int == aul2_dispatch::unavailable, "CompKit command still consumes exactly once");

                // P0 Full-Queue Overflow Expired Token Receipt Hardening:
                // Enqueue tok_old, then enqueue 512 more commands to wrap & overwrite slot (tok_old % 512) with tok_new.
                // Dispatching tok_old MUST mark receipt unavailable and MUST NOT consume tok_new!
                g_call = MockModCall{};
                fn_prep_zdef(&mp);
                const int tok_old = g_call.res_int;
                int tok_new = 0;
                for (int q = 0; q < 512; ++q) {
                    g_call = MockModCall{};
                    fn_prep_zdef(&mp);
                    if ((g_call.res_int & 511) == (tok_old & 511)) {
                        tok_new = g_call.res_int;
                    }
                }
                CHECK(tok_old > 0 && tok_new > 0 && tok_new != tok_old, "Wrapped CompKit 512-slot command queue");
                CHECK(dispatch_tok(tok_old, 0), "Dispatch with expired overflowed token returned cleanly");
                g_call = MockModCall{};
                g_call.num_args = { static_cast<double>(tok_old) };
                status(&mp);
                CHECK(g_call.res_int == aul2_dispatch::unavailable,
                      "P0: Expired overflowed token explicitly marked receipt unavailable (no fake ok)");
                CHECK(dispatch_tok(tok_new, 0), "Dispatch with newer slot occupant succeeded");
                g_call = MockModCall{};
                g_call.num_args = { static_cast<double>(tok_new) };
                status(&mp);
                CHECK(g_call.res_int == aul2_dispatch::submitted,
                      "P0: Expired token did NOT consume the newer command in the same ring slot");

                // V01: Unified Queue TTL (256 alive, 257 / 511 / 512 expired, clear & double-consume)
                {
                    auto q_unit_ptr = std::make_unique<scomp::CompCommandQueue>();
                    auto& q_unit = *q_unit_ptr;
                    auto c_unit_ptr = std::make_unique<scomp::CompGpuCommand>();
                    auto& c_unit = *c_unit_ptr;
                    c_unit.op = scomp::CompOp::ZDefocus;
                    auto out_c_ptr = std::make_unique<scomp::CompGpuCommand>();
                    auto test_ttl_unit = [&](int extra_enqueues, bool expect_alive) -> bool {
                        q_unit.clear();
                        int32_t tok_a = q_unit.enqueue(c_unit);
                        for (int i = 0; i < extra_enqueues; ++i) (void)q_unit.enqueue(c_unit);
                        auto& out_c = *out_c_ptr;
                        out_c = {};
                        bool ok_first = q_unit.consume(tok_a, out_c);
                        bool ok_second = q_unit.consume(tok_a, out_c);
                        return (ok_first == expect_alive) && !ok_second;
                    };
                    CHECK(test_ttl_unit(256, true) && test_ttl_unit(257, false) &&
                          test_ttl_unit(511, false) && test_ttl_unit(512, false),
                          "V01(unit): CompCommandQueue TTL accepts +256 and rejects +257/+511/+512 & double-consume");
                    q_unit.clear();
                    int32_t tok_clr = q_unit.enqueue(c_unit);
                    q_unit.clear();
                    *out_c_ptr = {};
                    CHECK(!q_unit.consume(tok_clr, *out_c_ptr) && q_unit.pending_count() == 0u,
                          "V01(unit): CompCommandQueue clear invalidates pending token");

                    // Real CompKit.aux2 dispatch receipt TTL checks (+256 alive, +257/+511/+512 unavailable)
                    auto check_dll_ttl = [&](int extra, int expected_status) -> bool {
                        g_call = MockModCall{};
                        fn_prep_zdef(&mp);
                        const int tok_a = g_call.res_int;
                        for (int i = 0; i < extra; ++i) {
                            g_call = MockModCall{};
                            fn_prep_zdef(&mp);
                        }
                        dispatch_tok(tok_a, 0);
                        g_call = MockModCall{};
                        g_call.num_args = { static_cast<double>(tok_a) };
                        status(&mp);
                        return g_call.res_int == expected_status;
                    };
                    CHECK(check_dll_ttl(256, aul2_dispatch::submitted) &&
                          check_dll_ttl(257, aul2_dispatch::unavailable) &&
                          check_dll_ttl(511, aul2_dispatch::unavailable) &&
                          check_dll_ttl(512, aul2_dispatch::unavailable),
                          "V01(dll): CompKit queue receipt accepts +256 and rejects +257/+511/+512");
                }

                // V17: SmartFX RGBA (m, m, m, 1) matte reading in cs_lap_prep_inputs (0, 0.25, 1, disk + invert) + fallback
                {
                    constexpr uint32_t kMW = 64, kMH = 64;
                    ComPtr<ID3D11ComputeShader> cs_prep;
                    CHECK(SUCCEEDED(raw_dev->CreateComputeShader(g_cs_lap_prep_inputs_dxbc, sizeof(g_cs_lap_prep_inputs_dxbc), nullptr, cs_prep.GetAddressOf())),
                          "V17: Created cs_lap_prep_inputs shader");
                    D3D11_TEXTURE2D_DESC td{};
                    td.Width = kMW; td.Height = kMH; td.MipLevels = 1; td.ArraySize = 1;
                    td.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; td.SampleDesc.Count = 1;
                    td.Usage = D3D11_USAGE_DEFAULT;
                    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
                    ComPtr<ID3D11Texture2D> t_src, t_matte, t_out0, t_out1, t_out2, t_stg;
                    ComPtr<ID3D11ShaderResourceView> s_src, s_matte;
                    ComPtr<ID3D11UnorderedAccessView> u_out0, u_out1, u_out2;
                    raw_dev->CreateTexture2D(&td, nullptr, t_src.GetAddressOf());
                    raw_dev->CreateTexture2D(&td, nullptr, t_matte.GetAddressOf());
                    raw_dev->CreateTexture2D(&td, nullptr, t_out0.GetAddressOf());
                    raw_dev->CreateTexture2D(&td, nullptr, t_out1.GetAddressOf());
                    raw_dev->CreateTexture2D(&td, nullptr, t_out2.GetAddressOf());
                    raw_dev->CreateShaderResourceView(t_src.Get(), nullptr, s_src.GetAddressOf());
                    raw_dev->CreateShaderResourceView(t_matte.Get(), nullptr, s_matte.GetAddressOf());
                    raw_dev->CreateUnorderedAccessView(t_out0.Get(), nullptr, u_out0.GetAddressOf());
                    raw_dev->CreateUnorderedAccessView(t_out1.Get(), nullptr, u_out1.GetAddressOf());
                    raw_dev->CreateUnorderedAccessView(t_out2.Get(), nullptr, u_out2.GetAddressOf());
                    td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                    raw_dev->CreateTexture2D(&td, nullptr, t_stg.GetAddressOf());

                    D3D11_SAMPLER_DESC smp_d{};
                    smp_d.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
                    smp_d.AddressU = smp_d.AddressV = smp_d.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
                    smp_d.MaxLOD = D3D11_FLOAT32_MAX;
                    ComPtr<ID3D11SamplerState> smp;
                    raw_dev->CreateSamplerState(&smp_d, smp.GetAddressOf());

                    struct alignas(16) CBLapTest {
                        uint32_t dst_w, dst_h, src_w, src_h;
                        uint32_t mask_mode, is_coarsest, is_final, has_b_plate;
                        float p0, p1, p2, p3;
                        float bg_tint[4];
                    };
                    D3D11_BUFFER_DESC cbd{};
                    cbd.ByteWidth = sizeof(CBLapTest); cbd.Usage = D3D11_USAGE_DYNAMIC;
                    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER; cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
                    ComPtr<ID3D11Buffer> cb_buf;
                    raw_dev->CreateBuffer(&cbd, nullptr, cb_buf.GetAddressOf());

                    std::vector<Pixel4f> red_a(kMW * kMH, { 1.0f, 0.0f, 0.0f, 1.0f });
                    upload_fp16(raw_ctx, t_src.Get(), kMW, kMH, red_a);

                    auto eval_matte_mask = [&](const std::vector<Pixel4f>& matte_rgba, bool invert_m) {
                        upload_fp16(raw_ctx, t_matte.Get(), kMW, kMH, matte_rgba);
                        CBLapTest cb{ kMW, kMH, kMW, kMH, 3u, 0u, 0u, 0u, 0.5f, 0.5f, 0.3f, 0.08f, { 0.0f, 0.0f, 1.0f, invert_m ? 1.0f : 0.0f } };
                        D3D11_MAPPED_SUBRESOURCE mm{};
                        if (SUCCEEDED(raw_ctx->Map(cb_buf.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mm))) {
                            std::memcpy(mm.pData, &cb, sizeof(cb));
                            raw_ctx->Unmap(cb_buf.Get(), 0);
                        }
                        ID3D11Buffer* cbs[1] = { cb_buf.Get() };
                        ID3D11SamplerState* smps[1] = { smp.Get() };
                        ID3D11ShaderResourceView* srvs[3] = { s_src.Get(), s_src.Get(), s_matte.Get() };
                        ID3D11UnorderedAccessView* uavs[3] = { u_out0.Get(), u_out1.Get(), u_out2.Get() };
                        raw_ctx->CSSetShader(cs_prep.Get(), nullptr, 0);
                        raw_ctx->CSSetConstantBuffers(0, 1, cbs);
                        raw_ctx->CSSetSamplers(0, 1, smps);
                        raw_ctx->CSSetShaderResources(0, 3, srvs);
                        raw_ctx->CSSetUnorderedAccessViews(0, 3, uavs, nullptr);
                        raw_ctx->Dispatch(kMW / 16u, kMH / 16u, 1u);
                        ID3D11ShaderResourceView* null_s[3] = {};
                        ID3D11UnorderedAccessView* null_u[3] = {};
                        ID3D11Buffer* null_cb[1] = {};
                        ID3D11SamplerState* null_smp[1] = {};
                        raw_ctx->CSSetShaderResources(0, 3, null_s);
                        raw_ctx->CSSetUnorderedAccessViews(0, 3, null_u, nullptr);
                        raw_ctx->CSSetConstantBuffers(0, 1, null_cb);
                        raw_ctx->CSSetSamplers(0, 1, null_smp);
                        raw_ctx->CSSetShader(nullptr, nullptr, 0);
                        return readback_fp16(raw_ctx, t_out2.Get(), t_stg.Get(), kMW, kMH);
                    };

                    // SmartFX shared matte texture writes (m, m, m, 1.0)!
                    auto m0    = eval_matte_mask(std::vector<Pixel4f>(kMW * kMH, { 0.0f,  0.0f,  0.0f,  1.0f }), false);
                    auto m025  = eval_matte_mask(std::vector<Pixel4f>(kMW * kMH, { 0.25f, 0.25f, 0.25f, 1.0f }), false);
                    auto m1    = eval_matte_mask(std::vector<Pixel4f>(kMW * kMH, { 1.0f,  1.0f,  1.0f,  1.0f }), false);
                    auto m0_iv = eval_matte_mask(std::vector<Pixel4f>(kMW * kMH, { 0.0f,  0.0f,  0.0f,  1.0f }), true);
                    std::vector<Pixel4f> disk(kMW * kMH, { 0.0f, 0.0f, 0.0f, 1.0f });
                    for (uint32_t y = 0; y < kMH; ++y) {
                        for (uint32_t x = 0; x < kMW; ++x) {
                            float dx = static_cast<float>(x) - 32.0f, dy = static_cast<float>(y) - 32.0f;
                            if (dx * dx + dy * dy <= 14.0f * 14.0f) disk[y * kMW + x] = { 1.0f, 1.0f, 1.0f, 1.0f };
                        }
                    }
                    auto mdisk    = eval_matte_mask(disk, false);
                    auto mdisk_iv = eval_matte_mask(disk, true);
                    CHECK(std::abs(m0[32 * kMW + 32].r - 0.0f) < 0.01f &&
                          std::abs(m025[32 * kMW + 32].r - 0.25f) < 0.01f &&
                          std::abs(m1[32 * kMW + 32].r - 1.0f) < 0.01f &&
                          std::abs(m0_iv[32 * kMW + 32].r - 1.0f) < 0.01f &&
                          mdisk[32 * kMW + 32].r > 0.99f && mdisk[4 * kMW + 4].r < 0.01f &&
                          mdisk_iv[32 * kMW + 32].r < 0.01f && mdisk_iv[4 * kMW + 4].r > 0.99f,
                          "V17: Laplacian SmartFX matte reads sm.r cleanly for 0/0.25/1/disk + invert despite alpha==1");

                    // Missing SmartFX matte fallback: mask_mode=3 falls back to SrcAlpha cleanly
                    std::vector<Pixel4f> half_a(kW * kH, { 0.0f, 0.0f, 0.0f, 0.0f });
                    upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, half_a);
                    g_call = MockModCall{}; g_call.arg0_is_table = true;
                    g_call.tbl_num["mask_mode"] = 3.0; g_call.tbl_num["levels"] = 2.0;
                    g_call.tbl_num["bg_r"] = 0.0; g_call.tbl_num["has_bg_r"] = 1.0;
                    g_call.tbl_num["bg_g"] = 0.0; g_call.tbl_num["has_bg_g"] = 1.0;
                    g_call.tbl_num["bg_b"] = 1.0;
                    fn_prep_lap(&mp);
                    CHECK(g_call.res_int > 0 && dispatch_tok(g_call.res_int, 0), "V17: Missing SmartFX matte fallback dispatched");
                    auto lap_fb = readback_fp16(raw_ctx, hdr_tex.Get(), stg_tex.Get(), kW, kH);
                    CHECK(count_non_finite(lap_fb) == 0 && lap_fb[64 * kW + 64].b > 0.90f,
                          "V17: Missing SmartFX matte falls back to source alpha (bg blue when src.a==0)");
                }

                // V18: Datamosh profile=78 exact pairwise block swap + amp=0 zero displacement + incomplete tail clamp
                {
                    auto run_p78 = [&](uint32_t bw_px, uint32_t bh_px, double amp, int inst_id, int frames,
                                       std::vector<Pixel4f>& out_f1, std::vector<Pixel4f>& out_f2) {
                        ComPtr<ID3D11Texture2D> t_m, t_ms;
                        D3D11_TEXTURE2D_DESC td{};
                        td.Width = bw_px; td.Height = bh_px; td.MipLevels = 1; td.ArraySize = 1;
                        td.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; td.SampleDesc.Count = 1;
                        td.Usage = D3D11_USAGE_DEFAULT;
                        td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_RENDER_TARGET;
                        raw_dev->CreateTexture2D(&td, nullptr, t_m.GetAddressOf());
                        td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                        raw_dev->CreateTexture2D(&td, nullptr, t_ms.GetAddressOf());

                        std::vector<Pixel4f> grid_img(static_cast<size_t>(bw_px) * bh_px);
                        for (uint32_t y = 0; y < bh_px; ++y) {
                            for (uint32_t x = 0; x < bw_px; ++x) {
                                uint32_t bx = x / 16u, by = y / 16u;
                                grid_img[y * bw_px + x] = {
                                    0.12f + 0.18f * static_cast<float>(bx),
                                    0.12f + 0.18f * static_cast<float>(by),
                                    0.25f, 1.0f
                                };
                            }
                        }

                        g_active_tex = t_m.Get();
                        scene.width = static_cast<int>(bw_px); scene.height = static_cast<int>(bh_px);
                        obj.width = static_cast<int>(bw_px);   obj.height = static_cast<int>(bh_px);

                        for (int fr = 0; fr < frames; ++fr) {
                            upload_fp16(raw_ctx, t_m.Get(), bw_px, bh_px, grid_img);
                            g_call = MockModCall{}; g_call.arg0_is_table = true;
                            g_call.tbl_num["mode"]            = 1.0;
                            g_call.tbl_num["motion_profile"]  = 78.0;
                            g_call.tbl_num["mosh_tile"]       = 16.0;
                            g_call.tbl_num["mosh_amplitude"]  = amp;
                            if (amp == 0.0) g_call.tbl_num["has_mosh_amplitude"] = 1.0;
                            g_call.tbl_num["scatter_density"] = 1.0;
                            g_call.tbl_num["mosh_mix"]        = 1.0;
                            g_call.tbl_num["advect_scale"]    = 1.0;
                            g_call.tbl_num["refresh_rate"]    = 0.0;
                            g_call.tbl_num["has_refresh_rate"] = 1.0;
                            g_call.tbl_num["block_vary"]      = 0.0;
                            g_call.tbl_num["has_block_vary"]  = 1.0;
                            g_call.tbl_num["codec_tear"]      = 0.0;
                            g_call.tbl_num["mosh_hold"]       = 10.0;
                            g_call.tbl_num["mosh_seed"]       = 2.0;
                            g_call.tbl_num["instance_id"]     = static_cast<double>(inst_id);
                            fn_prep_retime(&mp);
                            dispatch_tok(g_call.res_int, fr);
                            if (fr == 1) out_f1 = readback_fp16(raw_ctx, t_m.Get(), t_ms.Get(), bw_px, bh_px);
                            if (fr == 2) out_f2 = readback_fp16(raw_ctx, t_m.Get(), t_ms.Get(), bw_px, bh_px);
                        }
                        g_active_tex = hdr_tex.Get();
                        scene.width = kW; scene.height = kH; obj.width = kW; obj.height = kH;
                        return grid_img;
                    };

                    std::vector<Pixel4f> p78_f1, p78_f2;
                    auto orig64 = run_p78(64, 64, 16.0, 9180, 3, p78_f1, p78_f2);
                    // Determine whether swap occurred along X ((0,1)->(1,0),(2,3)->(3,2)) or Y
                    bool horiz_ok = true, vert_ok = true;
                    for (uint32_t by = 0; by < 4u; ++by) {
                        for (uint32_t bx = 0; bx < 4u; ++bx) {
                            const Pixel4f& got = p78_f1[(by * 16u + 8u) * 64u + (bx * 16u + 8u)];
                            uint32_t sbx = bx ^ 1u, sby = by ^ 1u;
                            const Pixel4f& exp_h = orig64[(by * 16u + 8u) * 64u + (sbx * 16u + 8u)];
                            const Pixel4f& exp_v = orig64[(sby * 16u + 8u) * 64u + (bx * 16u + 8u)];
                            if (std::abs(got.r - exp_h.r) > 0.01f || std::abs(got.g - exp_h.g) > 0.01f) horiz_ok = false;
                            if (std::abs(got.r - exp_v.r) > 0.01f || std::abs(got.g - exp_v.g) > 0.01f) vert_ok = false;
                        }
                    }
                    const double twice_diff = mean_abs_diff(p78_f2, orig64);
                    CHECK((horiz_ok || vert_ok) && twice_diff < 0.005,
                          "V18: Datamosh profile=78 performs exact (0,1)/(2,3) pair-swap and restores original on 2nd pass");

                    std::vector<Pixel4f> p78_z1, p78_z2;
                    auto orig64_z = run_p78(64, 64, 0.0, 9181, 2, p78_z1, p78_z2);
                    CHECK(mean_abs_diff(p78_z1, orig64_z) < 0.002,
                          "V18: Datamosh profile=78 with amp=0 produces zero displacement");

                    std::vector<Pixel4f> p78_t1, p78_t2;
                    auto orig80 = run_p78(80, 80, 16.0, 9182, 2, p78_t1, p78_t2);
                    const Pixel4f& tail_got = p78_t1[(4u * 16u + 8u) * 80u + (4u * 16u + 8u)];
                    const Pixel4f& tail_exp = orig80[(4u * 16u + 8u) * 80u + (4u * 16u + 8u)];
                    CHECK(std::abs(tail_got.r - tail_exp.r) < 0.01f && std::abs(tail_got.g - tail_exp.g) < 0.01f,
                          "V18: Datamosh profile=78 leaves incomplete 5th tail block unswapped");
                }

                // V19: SmartVector & SVGF same-frame redraw invariance (no double decay / no stale history)
                {
                    std::vector<Pixel4f> gray(kW * kH, { 0.5f, 0.5f, 0.5f, 1.0f });
                    auto run_sv_v19 = [&](int fr, bool rst) {
                        upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, gray);
                        g_call = MockModCall{}; g_call.arg0_is_table = true;
                        g_call.tbl_num["output_mode"]  = 2.0;
                        g_call.tbl_num["uv_decay"]     = 0.8;
                        g_call.tbl_bool["reset_ref"]   = rst;
                        g_call.tbl_num["instance_id"]  = 9190.0;
                        fn_prep_sv(&mp);
                        dispatch_tok(g_call.res_int, fr);
                        return readback_fp16(raw_ctx, hdr_tex.Get(), stg_tex.Get(), kW, kH);
                    };
                    (void)run_sv_v19(0, true);
                    auto sv_f1a = run_sv_v19(1, false);
                    auto sv_f1b = run_sv_v19(1, false);
                    const float c1a = sv_f1a[64 * kW + 64].r;
                    const float c1b = sv_f1b[64 * kW + 64].r;
                    CHECK(std::abs(c1a - 0.8f) < 0.03f && std::abs(c1a - c1b) < 0.002f,
                          "V19: SmartVector same-frame redraw preserves exact 0.8 confidence (no 0.64 double decay)");

                    std::vector<Pixel4f> plate_a(kW * kH, { 0.20f, 0.20f, 0.20f, 1.0f });
                    std::vector<Pixel4f> plate_b(kW * kH, { 0.80f, 0.80f, 0.80f, 1.0f });
                    auto run_svgf_v19 = [&](int fr, const std::vector<Pixel4f>& src) {
                        upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, src);
                        g_call = MockModCall{}; g_call.arg0_is_table = true;
                        g_call.tbl_num["temporal_strength"] = 1.0;
                        g_call.tbl_num["spatial_strength"]  = 0.0;
                        g_call.tbl_num["has_spatial_strength"] = 1.0;
                        g_call.tbl_num["deflicker"]         = 0.0;
                        g_call.tbl_num["has_deflicker"]     = 1.0;
                        g_call.tbl_num["atrous_passes"]     = 0.0;
                        g_call.tbl_num["instance_id"]       = 9191.0;
                        fn_prep_svgf(&mp);
                        dispatch_tok(g_call.res_int, fr);
                        return readback_fp16(raw_ctx, hdr_tex.Get(), stg_tex.Get(), kW, kH);
                    };
                    (void)run_svgf_v19(0, plate_a);
                    (void)run_svgf_v19(0, plate_b); // replace frame 0 with B before advancing to frame 1!
                    auto sg_f1a = run_svgf_v19(1, plate_b);
                    auto sg_f1b = run_svgf_v19(1, plate_b);
                    CHECK(std::abs(sg_f1a[64 * kW + 64].r - 0.80f) < 0.02f &&
                          mean_abs_diff(sg_f1a, sg_f1b) == 0.0,
                          "V19: SVGF same-frame redraw overwrites curr cleanly and next frame reads latest B");
                }

                // V20 & V27: 4 alternating async reduction owners (2 Stabilizers + 2 SVGF) deliver without starving
                {
                    int max_async_rb = 0;
                    std::vector<Pixel4f> stab_a_raw, stab_a_out, stab_c_raw, stab_c_out;
                    for (int fr = 0; fr < 8; ++fr) {
                        const float sh_a = (fr & 1) ? 5.0f : -5.0f;
                        const float sh_c = (fr & 1) ? -4.0f : 4.0f;
                        stab_a_raw = make_shifted_scene(kW, kH, sh_a, 0.0f, false);
                        upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, stab_a_raw);
                        g_call = MockModCall{}; g_call.arg0_is_table = true;
                        g_call.tbl_num["strength"] = 1.0; g_call.tbl_num["min_cutoff"] = 0.2;
                        g_call.tbl_bool["auto_zoom"] = false; g_call.tbl_num["instance_id"] = 9201.0;
                        fn_prep_stab(&mp); dispatch_tok(g_call.res_int, fr);
                        stab_a_out = readback_fp16(raw_ctx, hdr_tex.Get(), stg_tex.Get(), kW, kH);
                        g_call = MockModCall{}; fn_caps(&mp);
                        max_async_rb = (std::max)(max_async_rb, g_call.res_table_int["last_readbacks"]);

                        float fl_b = (fr & 1) ? 0.65f : 0.45f;
                        upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, std::vector<Pixel4f>(kW * kH, { fl_b, fl_b, fl_b, 1.0f }));
                        g_call = MockModCall{}; g_call.arg0_is_table = true;
                        g_call.tbl_num["deflicker"] = 1.0; g_call.tbl_num["instance_id"] = 9202.0;
                        fn_prep_svgf(&mp); dispatch_tok(g_call.res_int, fr);
                        raw_ctx->Flush();

                        stab_c_raw = make_shifted_scene(kW, kH, sh_c, 0.0f, false);
                        upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, stab_c_raw);
                        g_call = MockModCall{}; g_call.arg0_is_table = true;
                        g_call.tbl_num["strength"] = 1.0; g_call.tbl_num["min_cutoff"] = 0.2;
                        g_call.tbl_bool["auto_zoom"] = false; g_call.tbl_num["instance_id"] = 9203.0;
                        fn_prep_stab(&mp); dispatch_tok(g_call.res_int, fr);
                        stab_c_out = readback_fp16(raw_ctx, hdr_tex.Get(), stg_tex.Get(), kW, kH);
                        g_call = MockModCall{}; fn_caps(&mp);
                        max_async_rb = (std::max)(max_async_rb, g_call.res_table_int["last_readbacks"]);

                        float fl_d = (fr & 1) ? 0.40f : 0.60f;
                        upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, std::vector<Pixel4f>(kW * kH, { fl_d, fl_d, fl_d, 1.0f }));
                        g_call = MockModCall{}; g_call.arg0_is_table = true;
                        g_call.tbl_num["deflicker"] = 1.0; g_call.tbl_num["instance_id"] = 9204.0;
                        fn_prep_svgf(&mp); dispatch_tok(g_call.res_int, fr);
                        raw_ctx->Flush();
                    }
                    const double da = mean_abs_diff(stab_a_out, stab_a_raw);
                    const double dc = mean_abs_diff(stab_c_out, stab_c_raw);
                    CHECK(da > 0.02 && dc > 0.02 && max_async_rb >= 1,
                          "V20+V27: 4 alternating async reduction owners (A/B/C/D) all receive reductions without starving");
                }

                // V21 & V27: Planar tracker reset establishes new reference (zero dH + 0 readbacks) & live quad edit
                {
                    auto s0 = make_shifted_scene(kW, kH, 0.0f, 0.0f, false);
                    auto s1 = make_shifted_scene(kW, kH, 6.0f, 0.0f, false);
                    auto s2 = make_shifted_scene(kW, kH, 12.0f, 0.0f, false);

                    auto run_pt_script = [&](int fr, const std::vector<Pixel4f>& src, int out_mode, bool rst, double qrad) {
                        upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, src);
                        g_call = MockModCall{}; g_call.arg0_is_table = true;
                        g_call.tbl_num["output_mode"] = static_cast<double>(out_mode);
                        g_call.tbl_bool["reset_track"] = rst;
                        g_call.tbl_num["quad_radius"] = qrad;
                        g_call.tbl_num["instance_id"] = 9210.0;
                        fn_prep_ptrack(&mp);
                        dispatch_tok(g_call.res_int, fr);
                        auto img = readback_fp16(raw_ctx, hdr_tex.Get(), stg_tex.Get(), kW, kH);
                        g_call = MockModCall{}; fn_caps(&mp);
                        return std::pair<std::vector<Pixel4f>, int>{ std::move(img), g_call.res_table_int["last_readbacks"] };
                    };

                    auto [pt0, rb0] = run_pt_script(0, s0, 1, false, 0.25);
                    auto [pt1_rst, rb1_rst] = run_pt_script(1, s1, 1, true, 0.25);
                    auto [pt1_red, rb1_red] = run_pt_script(1, s1, 1, true, 0.25);
                    auto [pt2_trk, rb2_trk] = run_pt_script(2, s2, 1, false, 0.25);
                    auto [pt3_ed,  rb3_ed]  = run_pt_script(3, s2, 2, false, 0.12); // edited quad corners mid-playback!
                    auto [pt3_old, rb3_old] = run_pt_script(0, s2, 2, true,  0.25);
                    CHECK(!pt0.empty() && rb0 == 0 && rb1_rst == 0 && rb1_red == 0 && rb2_trk == 1 && rb3_ed == 0 && rb3_old == 0 &&
                          mean_abs_diff(pt1_rst, s1) < 0.002 && mean_abs_diff(pt1_rst, pt1_red) == 0.0 &&
                          mean_abs_diff(pt2_trk, s2) > 0.02 && mean_abs_diff(pt3_ed, pt3_old) > 0.005,
                          "V21+V27: Planar tracker reset/edit establishes reference (0 dH, 0 readbacks), tracks next frame (1 readback), updates quad immediately");
                }

                // V22: Linked Bezier Mask planar matrix isolation across objects, scenes, reference frames, destroy, eviction
                {
                    auto measure_roto_centroid_x = [&](int fr, int64_t oid, int32_t sid, int sflag, int explicit_src = 0) {
                        std::vector<Pixel4f> wht(kW * kH, { 1.0f, 1.0f, 1.0f, 1.0f });
                        upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, wht);
                        obj.id = oid; scene.id = sid; scene.flag = sflag;
                        g_call = MockModCall{}; g_call.arg0_is_table = true;
                        g_call.tbl_num["shape_count"] = 1.0; g_call.tbl_num["s0_rad"] = 0.22;
                        g_call.tbl_bool["link_planar_track"] = true;
                        if (explicit_src > 0) g_call.tbl_num["planar_source_id"] = static_cast<double>(explicit_src);
                        fn_prep_roto(&mp);
                        dispatch_tok(g_call.res_int, fr);
                        auto out = readback_fp16(raw_ctx, hdr_tex.Get(), stg_tex.Get(), kW, kH);
                        double sa = 0.0, sx = 0.0;
                        for (uint32_t y = 0; y < kH; ++y) {
                            for (uint32_t x = 0; x < kW; ++x) {
                                double a = out[y * kW + x].a;
                                sa += a; sx += a * (static_cast<double>(x) + 0.5);
                            }
                        }
                        return (sa > 1e-3) ? (sx / sa) : 0.0;
                    };

                    void* ud_a = f_ptrack->func_create(9221);
                    void* ud_b = f_ptrack->func_create(9222);
                    void* ud_s1 = f_ptrack->func_create(9223);
                    auto track_obj = [&](void* ud, int64_t oid, int32_t sid, int sflag, float step_x) {
                        fpv.userdata = ud; obj.id = oid; scene.id = sid; scene.flag = sflag;
                        for (int fr = 0; fr < 3; ++fr) {
                            auto sf = make_shifted_scene(kW, kH, step_x * static_cast<float>(fr), 0.0f, false);
                            upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, sf);
                            obj.frame = fr;
                            f_ptrack->func_proc_video(&fpv);
                        }
                        fpv.userdata = nullptr;
                    };

                    track_obj(ud_a,  9221, 0, 0, +5.0f); // Object A shifts +10 px
                    track_obj(ud_b,  9222, 0, 0, -5.0f); // Object B shifts -10 px
                    track_obj(ud_s1, 9221, 1, 0, -5.0f); // Scene 1 same oid shifts -10 px
                    track_obj(ud_a,  9221, 0, SCENE_INFO::FLAG_REFERENCE_FRAME, -5.0f); // Reference render shifts -10 px

                    const double cx_a  = measure_roto_centroid_x(2, 9221, 0, 0);
                    const double cx_b  = measure_roto_centroid_x(2, 9222, 0, 0);
                    const double cx_s1 = measure_roto_centroid_x(2, 9221, 1, 0);

                    f_ptrack->func_destroy(9222, ud_b);
                    const double cx_b_after_destroy = measure_roto_centroid_x(2, 9222, 0, 0);

                    // Explicit source link across objects
                    for (int fr = 0; fr < 3; ++fr) {
                        auto sf = make_shifted_scene(kW, kH, 5.0f * static_cast<float>(fr), 0.0f, false);
                        upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, sf);
                        obj.id = 9225; scene.id = 0; scene.flag = 0;
                        g_call = MockModCall{}; g_call.arg0_is_table = true;
                        g_call.tbl_num["instance_id"] = 9229.0;
                        fn_prep_ptrack(&mp);
                        dispatch_tok(g_call.res_int, fr);
                    }
                    const double cx_explicit = measure_roto_centroid_x(2, 9226, 0, 0, 9229);

                    ctrl(aul2box_ctrl::kCtrlEvictCache, 0, nullptr, 0);
                    const double cx_a_after_evict = measure_roto_centroid_x(2, 9221, 0, 0);

                    f_ptrack->func_destroy(9221, ud_a);
                    f_ptrack->func_destroy(9223, ud_s1);
                    obj.id = 101; scene.id = 0; scene.flag = 0;

                    CHECK(cx_a > 70.0 && cx_b < 58.0 && cx_s1 < 58.0 &&
                          std::abs(cx_b_after_destroy - 64.0) < 1.5 &&
                          cx_explicit > 70.0 &&
                          std::abs(cx_a_after_evict - 64.0) < 1.5,
                          "V22: Linked Bezier Roto planar matrix isolated per (object, scene, reference), cleared on destroy/evict, supports explicit link");
                }

                // V23: Stabilizer strength 1 -> 0 -> 0.5 while paused updates immediately (strength=0 -> exact identity)
                {
                    auto sf0 = make_shifted_scene(kW, kH, 0.0f, 0.0f, false);
                    auto sf1 = make_shifted_scene(kW, kH, 5.0f, -3.0f, false);
                    auto sf2 = make_shifted_scene(kW, kH, -4.0f, 4.0f, false);
                    auto run_st_v23 = [&](int fr, const std::vector<Pixel4f>& src, double str_val) {
                        upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, src);
                        g_call = MockModCall{}; g_call.arg0_is_table = true;
                        g_call.tbl_num["strength"] = str_val;
                        if (str_val == 0.0) g_call.tbl_num["has_strength"] = 1.0;
                        g_call.tbl_num["grid_strength"] = 1.0;
                        g_call.tbl_bool["auto_zoom"] = false;
                        g_call.tbl_num["instance_id"] = 9230.0;
                        fn_prep_stab(&mp);
                        dispatch_tok(g_call.res_int, fr);
                        return readback_fp16(raw_ctx, hdr_tex.Get(), stg_tex.Get(), kW, kH);
                    };
                    (void)run_st_v23(0, sf0, 1.0);
                    (void)run_st_v23(1, sf1, 1.0);
                    auto s_1a = run_st_v23(2, sf2, 1.0);
                    auto s_0  = run_st_v23(2, sf2, 0.0); // paused: 1 -> 0
                    auto s_05 = run_st_v23(2, sf2, 0.5); // paused: 0 -> 0.5
                    auto s_1b = run_st_v23(2, sf2, 1.0); // paused: 0.5 -> 1
                    CHECK(mean_abs_diff(s_1a, sf2) > 0.02 &&
                          mean_abs_diff(s_0, sf2) < 0.001 &&
                          mean_abs_diff(s_05, sf2) > 0.01 &&
                          mean_abs_diff(s_05, s_1a) > 0.01 &&
                          mean_abs_diff(s_1a, s_1b) == 0.0,
                          "V23: Paused stabilizer strength scrub 1->0->0.5->1 updates immediately (strength=0 exact identity)");
                }

                // V24: Non-grid stabilizer exact 4-corner auto-zoom enclosure (zoom >= 1.25 for dx=100, cx=500 + rot/scale/shear)
                {
                    scomp::StabilizerTrajectory tr;
                    tr.raw_corr_x = 100.0; tr.raw_corr_y = 0.0;
                    tr.raw_corr_rot = 0.0; tr.raw_corr_log_sx = 0.0; tr.raw_corr_log_sy = 0.0; tr.raw_corr_shear = 0.0;
                    tr.max_shift_x = 350.0; tr.max_shift_y = 350.0;
                    tr.apply_strength(1.0);
                    float h_tr[9] = {};
                    tr.build_inverse_warp_matrix(1000, 1000, true, 2.0, h_tr, 1.0);
                    auto corners_inside = [](const float H[9], float w, float h) -> bool {
                        const float pts[4][2] = { { 0.5f, 0.5f }, { w - 0.5f, 0.5f }, { w - 0.5f, h - 0.5f }, { 0.5f, h - 0.5f } };
                        for (int i = 0; i < 4; ++i) {
                            float sx = H[0] * pts[i][0] + H[1] * pts[i][1] + H[2];
                            float sy = H[3] * pts[i][0] + H[4] * pts[i][1] + H[5];
                            if (sx < 0.49f || sx > w - 0.49f || sy < 0.49f || sy > h - 0.49f) return false;
                        }
                        return true;
                    };
                    const bool pure_tx_ok = (h_tr[0] <= 0.8001f) && corners_inside(h_tr, 1000.0f, 1000.0f);

                    tr.raw_corr_x = -60.0; tr.raw_corr_y = 50.0;
                    tr.raw_corr_rot = 0.06; tr.raw_corr_log_sx = std::log(0.92); tr.raw_corr_log_sy = std::log(0.94);
                    tr.raw_corr_shear = 0.04;
                    tr.apply_strength(1.0);
                    float h_comb[9] = {};
                    tr.build_inverse_warp_matrix(1000, 1000, true, 2.0, h_comb, 1.0);
                    CHECK(pure_tx_ok && corners_inside(h_comb, 1000.0f, 1000.0f),
                          "V24: Non-grid auto-zoom encloses all 4 corners (>=1.25 for dx=100/cx=500 & combined 6-DOF affine)");
                }

                // V25: SVGF local deflicker unified Rec.709 luminance (zero brightness drift on pure primaries & HDR)
                {
                    auto check_svgf_stationary = [&](Pixel4f col, int inst_id) -> bool {
                        std::vector<Pixel4f> plate(kW * kH, col);
                        std::vector<Pixel4f> out;
                        for (int fr = 0; fr < 6; ++fr) {
                            upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, plate);
                            g_call = MockModCall{}; g_call.arg0_is_table = true;
                            g_call.tbl_num["temporal_strength"]    = 1.0;
                            g_call.tbl_num["spatial_strength"]     = 0.0;
                            g_call.tbl_num["has_spatial_strength"] = 1.0;
                            g_call.tbl_num["deflicker"]            = 1.0;
                            g_call.tbl_num["atrous_passes"]        = 0.0;
                            g_call.tbl_num["instance_id"]          = static_cast<double>(inst_id);
                            fn_prep_svgf(&mp);
                            dispatch_tok(g_call.res_int, fr);
                            out = readback_fp16(raw_ctx, hdr_tex.Get(), stg_tex.Get(), kW, kH);
                        }
                        const Pixel4f c = out[64 * kW + 64];
                        const float tol = 0.01f * (std::max)(1.0f, (std::max)(col.r, (std::max)(col.g, col.b)));
                        return std::abs(c.r - col.r) < tol && std::abs(c.g - col.g) < tol && std::abs(c.b - col.b) < tol;
                    };
                    CHECK(check_svgf_stationary({ 0.0f, 0.0f, 1.0f, 1.0f }, 9250) &&
                          check_svgf_stationary({ 1.0f, 0.0f, 0.0f, 1.0f }, 9251) &&
                          check_svgf_stationary({ 0.0f, 1.0f, 0.0f, 1.0f }, 9252) &&
                          check_svgf_stationary({ 4.0f, 2.0f, 8.0f, 1.0f }, 9253),
                          "V25: SVGF deflicker has zero brightness drift on stationary pure blue/red/green/HDR plates");
                }

                // V26: IBK edge choke/expand supports full [-6, +6] and smooth fractional interpolation
                {
                    std::vector<Pixel4f> rect_gs(kW * kH, { 0.05f, 0.90f, 0.05f, 1.0f });
                    for (uint32_t y = 32; y < 96; ++y) {
                        for (uint32_t x = 32; x < 96; ++x) {
                            rect_gs[y * kW + x] = { 0.90f, 0.25f, 0.20f, 1.0f };
                        }
                    }
                    auto ibk_matte_area = [&](double choke_val) -> double {
                        upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, rect_gs);
                        g_call = MockModCall{}; g_call.arg0_is_table = true;
                        g_call.tbl_num["screen_type"]          = 0.0;
                        g_call.tbl_num["clean_plate"]          = 0.0; g_call.tbl_num["has_clean_plate"] = 1.0;
                        g_call.tbl_num["edge_softness"]        = 0.0; g_call.tbl_num["has_edge_softness"] = 1.0;
                        g_call.tbl_num["despill"]              = 0.0; g_call.tbl_num["has_despill"] = 1.0;
                        g_call.tbl_num["edge_extend"]          = 0.0; g_call.tbl_num["has_edge_extend"] = 1.0;
                        g_call.tbl_num["light_wrap"]           = 0.0; g_call.tbl_num["has_light_wrap"] = 1.0;
                        g_call.tbl_num["choke"]                = choke_val;
                        g_call.tbl_num["view_mode"]            = 1.0; // Alpha Matte
                        fn_prep_ibk(&mp);
                        dispatch_tok(g_call.res_int, 0);
                        auto out = readback_fp16(raw_ctx, hdr_tex.Get(), stg_tex.Get(), kW, kH);
                        double area = 0.0;
                        for (const auto& p : out) area += p.r;
                        return area;
                    };
                    const double vals[] = { -6.0, -5.0, -4.0, -2.0, -1.05, -1.0, -0.5, 0.0, 0.5, 1.0, 1.05, 2.0, 4.0, 5.0, 6.0 };
                    double prev_area = 1e18;
                    bool strictly_dec = true;
                    for (double cv : vals) {
                        double a = ibk_matte_area(cv);
                        if (!(a < prev_area - 1.0)) strictly_dec = false;
                        prev_area = a;
                    }
                    CHECK(strictly_dec,
                          "V26: IBK edge choke/expand is strictly monotonic and distinct across [-6,-5,-4,-2,-1.05,-1,-0.5,0,0.5,1,1.05,2,4,5,6]");
                }

                // V28: Native Bezier Roto panel creates distinct 2nd shape points, preserves per-shape op, updates node count
                {
                    void* ud_r = f_roto->func_create(9280);
                    fpv.userdata = ud_r;
                    auto* tr_sh  = find_track_item(f_roto, L"Active Shape");
                    auto* ck_on  = find_check_item(f_roto, L"Shape Enabled");
                    auto* sl_op  = find_select_item(f_roto, L"Shape Op");
                    auto* tr_nc  = find_track_item(f_roto, L"Node Count");
                    auto* btn_rs = find_button_item(f_roto, L"Reset Bezier Polygon");
                    CHECK(tr_sh && ck_on && sl_op && tr_nc && btn_rs, "V28: Located native Bezier Roto UI controls");
                    if (tr_sh && ck_on && sl_op && tr_nc && btn_rs) {
                        if (btn_rs->callback2) btn_rs->callback2(nullptr, nullptr, nullptr, nullptr);
                        std::vector<Pixel4f> wht(kW * kH, { 1.0f, 1.0f, 1.0f, 1.0f });
                        tr_sh->value = 1.0; ck_on->value = true; sl_op->value = 0; tr_nc->value = 4.0;
                        upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, wht);
                        f_roto->func_proc_video(&fpv);

                        // Switch to uncreated Shape 2: must initialize distinct non-collapsed anchors!
                        g_anchors.clear();
                        tr_sh->value = 2.0;
                        upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, wht);
                        f_roto->func_proc_video(&fpv);
                        std::vector<RecordedAnchor> s2_pts;
                        for (const auto& a : g_anchors) if (a.index >= 0 && a.index < 8) s2_pts.push_back(a);
                        bool s2_distinct = (s2_pts.size() == 4);
                        if (s2_distinct) {
                            for (size_t i = 0; i < s2_pts.size(); ++i) {
                                for (size_t j = i + 1; j < s2_pts.size(); ++j) {
                                    float d = std::hypot(s2_pts[i].x - s2_pts[j].x, s2_pts[i].y - s2_pts[j].y);
                                    if (d < 5.0f) s2_distinct = false;
                                }
                            }
                        }

                        // Set Shape 2 to Subtract -> punches center hole
                        sl_op->value = 1;
                        upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, wht);
                        f_roto->func_proc_video(&fpv);
                        auto hole_img = readback_fp16(raw_ctx, hdr_tex.Get(), stg_tex.Get(), kW, kH);

                        // Switch back to Shape 1 WITHOUT changing sl_op -> must load Shape 1's Add (0) & preserve hole!
                        tr_sh->value = 1.0;
                        upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, wht);
                        f_roto->func_proc_video(&fpv);
                        const int op_after_switch_back = sl_op->value;
                        auto preserved_img = readback_fp16(raw_ctx, hdr_tex.Get(), stg_tex.Get(), kW, kH);

                        // Switch back to Shape 2 -> must reload Subtract (1)
                        tr_sh->value = 2.0;
                        upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, wht);
                        f_roto->func_proc_video(&fpv);
                        const int op_s2_reloaded = sl_op->value;

                        // Change Node Count to 6 on Shape 1 -> must publish 6 distinct anchors
                        tr_sh->value = 1.0;
                        upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, wht);
                        f_roto->func_proc_video(&fpv);
                        g_anchors.clear();
                        tr_nc->value = 6.0;
                        upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, wht);
                        f_roto->func_proc_video(&fpv);
                        int s1_6_cnt = 0;
                        for (const auto& a : g_anchors) if (a.index >= 0 && a.index < 8) ++s1_6_cnt;

                        CHECK(s2_distinct && hole_img[64 * kW + 64].a < 0.05f &&
                              op_after_switch_back == 0 && op_s2_reloaded == 1 &&
                              preserved_img[64 * kW + 64].a < 0.05f && preserved_img[64 * kW + 94].a > 0.90f &&
                              s1_6_cnt == 6,
                              "V28: Bezier Roto panel creates distinct 2nd shape, preserves ops across switching, and updates node_count");

                        tr_nc->value = 4.0;
                        if (btn_rs->callback2) btn_rs->callback2(nullptr, nullptr, nullptr, nullptr);
                    }
                    f_roto->func_destroy(9280, ud_r);
                    fpv.userdata = nullptr;
                }

                // V29: Script Bezier Roto propagates global expansion (-8, 0, +8)
                {
                    auto measure_right_edge = [&](double exp_px) -> int {
                        std::vector<Pixel4f> wht(kW * kH, { 1.0f, 1.0f, 1.0f, 1.0f });
                        upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, wht);
                        g_call = MockModCall{}; g_call.arg0_is_table = true;
                        g_call.tbl_num["shape_count"]   = 1.0;
                        g_call.tbl_num["s0_rad"]        = 0.25;
                        g_call.tbl_num["feather_inner"] = 0.0; g_call.tbl_num["has_feather_inner"] = 1.0;
                        g_call.tbl_num["feather_outer"] = 0.0; g_call.tbl_num["has_feather_outer"] = 1.0;
                        g_call.tbl_num["expansion"]     = exp_px;
                        g_call.tbl_num["view_mode"]     = 1.0;
                        fn_prep_roto(&mp);
                        dispatch_tok(g_call.res_int, 0);
                        auto out = readback_fp16(raw_ctx, hdr_tex.Get(), stg_tex.Get(), kW, kH);
                        int rightmost = 0;
                        for (uint32_t x = 64; x < kW; ++x) {
                            if (out[64 * kW + x].r > 0.5f) rightmost = static_cast<int>(x);
                        }
                        return rightmost;
                    };
                    const int x_neg  = measure_right_edge(-8.0);
                    const int x_zero = measure_right_edge( 0.0);
                    const int x_pos  = measure_right_edge(+8.0);
                    CHECK(std::abs(x_neg - 87) <= 2 && std::abs(x_zero - 95) <= 2 && std::abs(x_pos - 103) <= 2,
                          "V29: Script Bezier Roto global expansion (-8, 0, +8) shifts circle boundary to ~88, ~96, ~104");
                }

                // V30: Explicit pure black color (0x000000 + has_* flag) respected instead of falling back to default
                {
                    auto eval_lap_bg = [&](auto&& fill_tbl) -> Pixel4f {
                        std::vector<Pixel4f> wht(kW * kH, { 1.0f, 1.0f, 1.0f, 1.0f });
                        upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, wht);
                        g_call = MockModCall{}; g_call.arg0_is_table = true;
                        g_call.tbl_num["mask_mode"] = 0.0;
                        g_call.tbl_bool["invert_mask"] = true;
                        g_call.tbl_num["levels"] = 2.0;
                        g_call.tbl_num["instance_id"] = 9300.0;
                        fill_tbl();
                        fn_prep_lap(&mp);
                        dispatch_tok(g_call.res_int, 0);
                        auto out = readback_fp16(raw_ctx, hdr_tex.Get(), stg_tex.Get(), kW, kH);
                        return out[64 * kW + 64];
                    };
                    const Pixel4f p_def = eval_lap_bg([]() {});
                    const Pixel4f p_blk = eval_lap_bg([]() { g_call.tbl_num["bg_hex"] = 0.0; g_call.tbl_num["has_bg_hex"] = 1.0; });
                    const Pixel4f p_db  = eval_lap_bg([]() { g_call.tbl_num["bg_hex"] = 1.0; });
                    const Pixel4f p_wht = eval_lap_bg([]() { g_call.tbl_num["bg_hex"] = static_cast<double>(0xFFFFFF); });
                    const Pixel4f p_rgb = eval_lap_bg([]() {
                        g_call.tbl_num["bg_r"] = 0.0; g_call.tbl_num["has_bg_r"] = 1.0;
                        g_call.tbl_num["bg_g"] = 0.0; g_call.tbl_num["has_bg_g"] = 1.0;
                        g_call.tbl_num["bg_b"] = 0.0; g_call.tbl_num["has_bg_b"] = 1.0;
                    });
                    CHECK(std::abs(p_def.r - 0.12f) < 0.02f &&
                          p_blk.r < 0.005f && p_blk.g < 0.005f && p_blk.b < 0.005f &&
                          p_db.r  < 0.002f && p_db.b  > 0.002f && p_db.b  < 0.01f &&
                          p_wht.r > 0.98f  && p_wht.g > 0.98f  && p_wht.b > 0.98f &&
                          p_rgb.r < 0.005f && p_rgb.g < 0.005f && p_rgb.b < 0.005f,
                          "V30: Explicit pure black (bg_hex=0+has_bg_hex=1 & RGB zeros), 0x000001, 0xFFFFFF, and default all honored");
                }

                // V31: Script instance_id=42 stays strictly isolated across RSMB vs Retime and Scene 0 vs Scene 1
                {
                    std::vector<Pixel4f> red(kW * kH,   { 1.0f, 0.0f, 0.0f, 1.0f });
                    std::vector<Pixel4f> blue(kW * kH,  { 0.0f, 0.0f, 1.0f, 1.0f });
                    std::vector<Pixel4f> green(kW * kH, { 0.0f, 1.0f, 0.0f, 1.0f });
                    std::vector<Pixel4f> white(kW * kH, { 1.0f, 1.0f, 1.0f, 1.0f });

                    scene.id = 0;
                    upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, red);
                    g_call = MockModCall{}; g_call.arg0_is_table = true;
                    g_call.tbl_num["instance_id"] = 42.0;
                    fn_prep_rsmb(&mp); dispatch_tok(g_call.res_int, 0);

                    upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, blue);
                    g_call = MockModCall{}; g_call.arg0_is_table = true;
                    g_call.tbl_num["mode"] = 0.0; g_call.tbl_num["blend_t"] = 0.0; g_call.tbl_num["has_blend_t"] = 1.0;
                    g_call.tbl_num["instance_id"] = 42.0;
                    fn_prep_retime(&mp); dispatch_tok(g_call.res_int, 1);
                    auto rt_f1 = readback_fp16(raw_ctx, hdr_tex.Get(), stg_tex.Get(), kW, kH);

                    // Frame 2 in same scene & op MUST still have continuity (outputs frame 1 blue!)
                    upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, green);
                    g_call = MockModCall{}; g_call.arg0_is_table = true;
                    g_call.tbl_num["mode"] = 0.0; g_call.tbl_num["blend_t"] = 0.0; g_call.tbl_num["has_blend_t"] = 1.0;
                    g_call.tbl_num["instance_id"] = 42.0;
                    fn_prep_retime(&mp); dispatch_tok(g_call.res_int, 2);
                    auto rt_f2 = readback_fp16(raw_ctx, hdr_tex.Get(), stg_tex.Get(), kW, kH);

                    // Scene 1 with same instance_id=42 MUST NOT inherit Scene 0's history!
                    scene.id = 1;
                    upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, white);
                    g_call = MockModCall{}; g_call.arg0_is_table = true;
                    g_call.tbl_num["mode"] = 0.0; g_call.tbl_num["blend_t"] = 0.0; g_call.tbl_num["has_blend_t"] = 1.0;
                    g_call.tbl_num["instance_id"] = 42.0;
                    fn_prep_retime(&mp); dispatch_tok(g_call.res_int, 2);
                    auto rt_s1 = readback_fp16(raw_ctx, hdr_tex.Get(), stg_tex.Get(), kW, kH);
                    scene.id = 0;

                    const Pixel4f p1 = rt_f1[64 * kW + 64];
                    const Pixel4f p2 = rt_f2[64 * kW + 64];
                    const Pixel4f ps = rt_s1[64 * kW + 64];
                    CHECK(p1.b > 0.95f && p1.r < 0.05f &&
                          p2.b > 0.95f && p2.g < 0.05f &&
                          ps.r > 0.95f && ps.g > 0.95f && ps.b > 0.95f,
                          "V31: instance_id=42 isolated across RSMB vs Retime and Scene 0 vs Scene 1 while keeping per-op continuity");
                }

                // V32 & V27: Production grid stabilizer wires real luma_diff so low-texture hard cut resets to identity
                {
                    auto dark_scene = [&](float sx, float sy) {
                        auto im = make_shifted_scene(kW, kH, sx, sy, false);
                        for (auto& p : im) { p.r *= 0.35f; p.g *= 0.35f; p.b *= 0.35f; }
                        return im;
                    };
                    auto run_grid_v32 = [&](int fr, const std::vector<Pixel4f>& src, double inst_id) {
                        upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, src);
                        g_call = MockModCall{}; g_call.arg0_is_table = true;
                        g_call.tbl_num["strength"]      = 1.0;
                        g_call.tbl_num["grid_strength"] = 1.0;
                        g_call.tbl_bool["automatic"]    = false;
                        g_call.tbl_bool["auto_zoom"]    = false;
                        g_call.tbl_num["border_mode"]   = 2.0; // Transparent Black exposes any residual warp!
                        g_call.tbl_num["instance_id"]   = inst_id;
                        fn_prep_stab(&mp);
                        dispatch_tok(g_call.res_int, fr);
                        auto img = readback_fp16(raw_ctx, hdr_tex.Get(), stg_tex.Get(), kW, kH);
                        g_call = MockModCall{}; fn_caps(&mp);
                        return std::pair<std::vector<Pixel4f>, int>{ std::move(img), g_call.res_table_int["last_readbacks"] };
                    };
                    auto d0 = dark_scene(0.0f, 0.0f);
                    auto d1 = dark_scene(5.0f, -3.0f);
                    auto d2 = dark_scene(-4.0f, 4.0f);
                    (void)run_grid_v32(0, d0, 9320.0);
                    auto [g1, rb1] = run_grid_v32(1, d1, 9320.0);
                    auto [g2, rb2] = run_grid_v32(2, d2, 9320.0);
                    std::vector<Pixel4f> bright_flat(kW * kH, { 0.95f, 0.95f, 0.95f, 1.0f });
                    auto [g3_cut, rb3] = run_grid_v32(3, bright_flat, 9320.0);
                    float min_alpha_g2 = 1.0f, min_alpha_cut = 1.0f;
                    for (const auto& p : g2)     min_alpha_g2  = (std::min)(min_alpha_g2,  p.a);
                    for (const auto& p : g3_cut) min_alpha_cut = (std::min)(min_alpha_cut, p.a);
                    const double diff_g2  = mean_abs_diff(g2, d2);
                    const double diff_cut = mean_abs_diff(g3_cut, bright_flat);

                    // Contrast with same-luma flat defocus (no hard cut): smooth decay preserves residual warp
                    (void)run_grid_v32(0, d0, 9321.0);
                    (void)run_grid_v32(1, d1, 9321.0);
                    (void)run_grid_v32(2, d2, 9321.0);
                    std::vector<Pixel4f> same_luma_flat(kW * kH, { 0.18f, 0.18f, 0.18f, 1.0f });
                    auto [g3_blur, rb3_b] = run_grid_v32(3, same_luma_flat, 9321.0);
                    float min_alpha_blur = 1.0f;
                    for (const auto& p : g3_blur) min_alpha_blur = (std::min)(min_alpha_blur, p.a);

                    std::printf("  [INFO] V32+V27 Grid Hard-Cut: rb=(%d,%d,%d,%d) diff_g2=%.4f min_a_g2=%.3f | diff_cut=%.5f min_a_cut=%.3f | min_a_blur=%.3f\n",
                                rb1, rb2, rb3, rb3_b, diff_g2, min_alpha_g2, diff_cut, min_alpha_cut, min_alpha_blur);
                    CHECK(!g1.empty() && rb1 == 1 && rb2 == 1 && rb3 == 1 && rb3_b == 1 &&
                          diff_g2 > 0.01 && min_alpha_g2 < 0.5f &&
                          diff_cut < 0.002 && min_alpha_cut > 0.99f &&
                          min_alpha_blur < 0.5f,
                          "V32+V27: Production grid stabilizer detects low-texture luma hard cut -> instant identity reset (while same-luma defocus smoothly decays) & counts blocking readback");
                }

                // V33: Group-float cs_flow_reduce accuracy (subpixel 0.25 & low-conf 0.35), near-zero W guard & overflow bound
                {
                    constexpr uint32_t kRW = 64, kRH = 64;
                    ComPtr<ID3D11ComputeShader> cs_red;
                    CHECK(SUCCEEDED(raw_dev->CreateComputeShader(g_cs_flow_reduce_dxbc, sizeof(g_cs_flow_reduce_dxbc), nullptr, cs_red.GetAddressOf())),
                          "V33: Created cs_flow_reduce shader");

                    auto make_tex = [&](DXGI_FORMAT fmt, const void* data, uint32_t pitch,
                                        ComPtr<ID3D11Texture2D>& tex, ComPtr<ID3D11ShaderResourceView>& srv) {
                        D3D11_TEXTURE2D_DESC td{};
                        td.Width = kRW; td.Height = kRH; td.MipLevels = 1; td.ArraySize = 1;
                        td.Format = fmt; td.SampleDesc.Count = 1;
                        td.Usage = D3D11_USAGE_IMMUTABLE; td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                        D3D11_SUBRESOURCE_DATA init{ data, pitch, 0 };
                        raw_dev->CreateTexture2D(&td, &init, tex.GetAddressOf());
                        raw_dev->CreateShaderResourceView(tex.Get(), nullptr, srv.GetAddressOf());
                    };

                    D3D11_BUFFER_DESC rbd{};
                    rbd.ByteWidth = 64; rbd.Usage = D3D11_USAGE_DEFAULT;
                    rbd.BindFlags = D3D11_BIND_UNORDERED_ACCESS; rbd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;
                    ComPtr<ID3D11Buffer> r_buf, r_stg;
                    ComPtr<ID3D11UnorderedAccessView> r_uav;
                    raw_dev->CreateBuffer(&rbd, nullptr, r_buf.GetAddressOf());
                    D3D11_UNORDERED_ACCESS_VIEW_DESC uavd{};
                    uavd.Format = DXGI_FORMAT_R32_TYPELESS; uavd.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
                    uavd.Buffer.NumElements = 16; uavd.Buffer.Flags = D3D11_BUFFER_UAV_FLAG_RAW;
                    raw_dev->CreateUnorderedAccessView(r_buf.Get(), &uavd, r_uav.GetAddressOf());
                    rbd.Usage = D3D11_USAGE_STAGING; rbd.BindFlags = 0; rbd.MiscFlags = 0; rbd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                    raw_dev->CreateBuffer(&rbd, nullptr, r_stg.GetAddressOf());

                    struct alignas(16) CBFlowTest {
                        uint32_t width, height, has_coarse, iters;
                        float scale_x, scale_y, max_disp; uint32_t patch_rad;
                        float reg_lambda, smooth_sigma, pred_tx, pred_ty;
                        float pred_a0, pred_a1, pred_b0, pred_b1;
                        uint32_t use_irls; float irls_sigma, pad0, pad1;
                        float q01[4], q23[4];
                    };
                    D3D11_BUFFER_DESC cbd{};
                    cbd.ByteWidth = sizeof(CBFlowTest); cbd.Usage = D3D11_USAGE_DYNAMIC;
                    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER; cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
                    ComPtr<ID3D11Buffer> cb_f;
                    raw_dev->CreateBuffer(&cbd, nullptr, cb_f.GetAddressOf());

                    auto run_reduce_case = [&](float vx, float vy, float conf_val) {
                        std::vector<uint16_t> luma_h(kRW * kRH, float_to_half(0.5f));
                        std::vector<uint16_t> conf_h(kRW * kRH, float_to_half(conf_val));
                        std::vector<uint16_t> flow_h(kRW * kRH * 2u);
                        for (size_t i = 0; i < kRW * kRH; ++i) {
                            flow_h[i * 2 + 0] = float_to_half(vx);
                            flow_h[i * 2 + 1] = float_to_half(vy);
                        }
                        ComPtr<ID3D11Texture2D> tl, tf, tc;
                        ComPtr<ID3D11ShaderResourceView> sl, sf, sc;
                        make_tex(DXGI_FORMAT_R16_FLOAT,    luma_h.data(), kRW * 2u, tl, sl);
                        make_tex(DXGI_FORMAT_R16G16_FLOAT, flow_h.data(), kRW * 4u, tf, sf);
                        make_tex(DXGI_FORMAT_R16_FLOAT,    conf_h.data(), kRW * 2u, tc, sc);

                        const UINT zeros[4] = {};
                        raw_ctx->ClearUnorderedAccessViewUint(r_uav.Get(), zeros);
                        const uint32_t stride = scomp::compute_flow_reduce_stride(kRW, kRH);
                        const double rhs_s = scomp::compute_flow_reduce_rhs_scale(kRW, kRH, stride, 64.0);
                        CBFlowTest cb{};
                        cb.width = kRW; cb.height = kRH; cb.max_disp = 64.0f; cb.patch_rad = stride;
                        cb.pad0 = static_cast<float>(rhs_s);
                        D3D11_MAPPED_SUBRESOURCE mm{};
                        if (SUCCEEDED(raw_ctx->Map(cb_f.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mm))) {
                            std::memcpy(mm.pData, &cb, sizeof(cb));
                            raw_ctx->Unmap(cb_f.Get(), 0);
                        }
                        ID3D11Buffer* cbs[1] = { cb_f.Get() };
                        ID3D11ShaderResourceView* srvs[4] = { sl.Get(), nullptr, sf.Get(), sc.Get() };
                        ID3D11UnorderedAccessView* uavs[3] = { nullptr, nullptr, r_uav.Get() };
                        raw_ctx->CSSetShader(cs_red.Get(), nullptr, 0);
                        raw_ctx->CSSetConstantBuffers(0, 1, cbs);
                        raw_ctx->CSSetShaderResources(0, 4, srvs);
                        raw_ctx->CSSetUnorderedAccessViews(0, 3, uavs, nullptr);
                        raw_ctx->Dispatch((kRW / stride + 15u) / 16u, (kRH / stride + 15u) / 16u, 1u);
                        ID3D11ShaderResourceView* null_s[4] = {};
                        ID3D11UnorderedAccessView* null_u[3] = {};
                        ID3D11Buffer* null_cb[1] = {};
                        raw_ctx->CSSetShaderResources(0, 4, null_s);
                        raw_ctx->CSSetUnorderedAccessViews(0, 3, null_u, nullptr);
                        raw_ctx->CSSetConstantBuffers(0, 1, null_cb);
                        raw_ctx->CSSetShader(nullptr, nullptr, 0);

                        raw_ctx->CopyResource(r_stg.Get(), r_buf.Get());
                        int32_t raw_out[14]{};
                        if (SUCCEEDED(raw_ctx->Map(r_stg.Get(), 0, D3D11_MAP_READ, 0, &mm))) {
                            std::memcpy(raw_out, mm.pData, sizeof(raw_out));
                            raw_ctx->Unmap(r_stg.Get(), 0);
                        }
                        return scomp::solve_affine_6dof_wls(raw_out, kRW, kRH, false, false, false, stride, rhs_s);
                    };

                    const auto r_5   = run_reduce_case(5.0f, -3.0f, 0.35f);
                    const auto r_sub = run_reduce_case(0.25f, -0.25f, 0.35f);
                    int32_t raw_zero_w[14]{};
                    raw_zero_w[0] = 0; raw_zero_w[12] = 100;
                    const auto r_zw = scomp::solve_affine_6dof_wls(raw_zero_w, 128, 128, false, false, false, 2u, 256.0);
                    const uint32_t st_16k = scomp::compute_flow_reduce_stride(16384u, 16384u);
                    const double rs_16k   = scomp::compute_flow_reduce_rhs_scale(16384u, 16384u, st_16k, 512.0);
                    const double max_16k  = static_cast<double>((16384u / st_16k) * (16384u / st_16k)) * 512.0 * rs_16k;
                    CHECK(r_5.valid_motion && std::abs(r_5.tx - 5.0) < 0.05 && std::abs(r_5.ty - (-3.0)) < 0.05 &&
                          r_sub.valid_motion && std::abs(r_sub.tx - 0.25) < 0.02 && std::abs(r_sub.ty - (-0.25)) < 0.02 &&
                          !r_zw.valid_motion && r_zw.valid_pixels == 0 && max_16k <= 1073741825.0,
                          "V33: Group-float affine reduction recovers 5px/0.25px at conf=0.35, rejects W<=1e-4, and stays int32-safe at 16K");
                }

                // Control Center Runtime Settings Wiring (isolated temp INI):
                auto fn_init_cfg = reinterpret_cast<void (*)(CONFIG_HANDLE*)>(GetProcAddress(hmod, "InitializeConfig"));
                if (fn_init_cfg) {
                    wchar_t tmp_root[MAX_PATH] = {};
                    GetTempPathW(MAX_PATH, tmp_root);
                    std::wstring cfg_dir = std::wstring(tmp_root) + L"CompKit_CtrlTest_" + std::to_wstring(GetCurrentProcessId());
                    CreateDirectoryW(cfg_dir.c_str(), nullptr);
                    CONFIG_HANDLE mock_cfg{};
                    mock_cfg.app_data_path = cfg_dir.c_str();
                    fn_init_cfg(&mock_cfg);
                    aul2box_ctrl::set_app_data_path(cfg_dir.c_str());

                    // 1. Toggle use_half_float=0 -> FP32 flow texture + flow_quality=0 + flow_cache_mb=32 (V34)
                    aul2box_ctrl::write_setting(aul2box_ctrl::kPluginCompKit, 1, 0);  // Fast quality
                    aul2box_ctrl::write_setting(aul2box_ctrl::kPluginCompKit, 2, 32); // 32 MB budget
                    aul2box_ctrl::write_setting(aul2box_ctrl::kPluginCompKit, 3, 0);  // FP32 flow
                    CHECK(ctrl(aul2box_ctrl::kCtrlReloadSettings, 0, nullptr, 0), "CompKit reloaded FP32/Fast/32MB settings");

                    // V34: Verify active flow_cache_mb budget propagates to get_capabilities() & Control Center status (32/128/512)
                    {
                        auto check_budget = [&](int target_mb, const wchar_t* expect_str) -> bool {
                            aul2box_ctrl::write_setting(aul2box_ctrl::kPluginCompKit, 2, target_mb);
                            if (!ctrl(aul2box_ctrl::kCtrlReloadSettings, 0, nullptr, 0)) return false;
                            g_call = MockModCall{};
                            fn_caps(&mp);
                            wchar_t st_buf[160] = {};
                            if (!ctrl(aul2box_ctrl::kCtrlGetStatus, 0, st_buf, 160)) return false;
                            return g_call.res_table_int["vram_budget_mb"] == target_mb &&
                                   std::wcsstr(st_buf, expect_str) != nullptr;
                        };
                        CHECK(check_budget(32,  L"32 MB") &&
                              check_budget(128, L"128 MB") &&
                              check_budget(512, L"512 MB"),
                              "V34: get_capabilities().vram_budget_mb and status report live 32/128/512 MB budget");
                        aul2box_ctrl::write_setting(aul2box_ctrl::kPluginCompKit, 2, 32);
                        ctrl(aul2box_ctrl::kCtrlReloadSettings, 0, nullptr, 0);
                    }

                    void* ud_fp32 = f_rsmb->func_create(3001);
                    fpv.userdata = ud_fp32;
                    auto fs0 = make_shifted_scene(kW, kH, 0.0f, 0.0f, false);
                    auto fs1 = make_shifted_scene(kW, kH, 3.0f, -1.0f, false);
                    obj.frame = 0; upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, fs0);
                    CHECK(f_rsmb->func_proc_video(&fpv), "RSMB FP32 Frame 0 executed");
                    obj.frame = 1; upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, fs1);
                    CHECK(f_rsmb->func_proc_video(&fpv), "RSMB FP32 Frame 1 executed");
                    ComPtr<ID3D11ShaderResourceView> flow_fp32;
                    flow_fp32.Attach(fn_flow());
                    DXGI_FORMAT flow_fmt_fp32 = DXGI_FORMAT_UNKNOWN;
                    if (flow_fp32) {
                        ComPtr<ID3D11Resource> res;
                        flow_fp32->GetResource(res.GetAddressOf());
                        ComPtr<ID3D11Texture2D> t2d;
                        if (res && SUCCEEDED(res.As(&t2d))) {
                            D3D11_TEXTURE2D_DESC d{}; t2d->GetDesc(&d);
                            flow_fmt_fp32 = d.Format;
                        }
                    }
                    CHECK(flow_fmt_fp32 == DXGI_FORMAT_R32G32_FLOAT,
                          "use_half_float=0 switched CompKit flow texture to DXGI_FORMAT_R32G32_FLOAT");
                    flow_fp32.Reset();

                    // Switch back to FP16 & verify clean recreation without leaks
                    aul2box_ctrl::write_setting(aul2box_ctrl::kPluginCompKit, 3, 1);
                    aul2box_ctrl::write_setting(aul2box_ctrl::kPluginCompKit, 1, 2); // Cinema High
                    CHECK(ctrl(aul2box_ctrl::kCtrlReloadSettings, 0, nullptr, 0), "CompKit reloaded FP16/Cinema settings");
                    obj.frame = 2; upload_fp16(raw_ctx, hdr_tex.Get(), kW, kH, fs0);
                    CHECK(f_rsmb->func_proc_video(&fpv), "RSMB FP16 switched frame executed");
                    ComPtr<ID3D11ShaderResourceView> flow_fp16;
                    flow_fp16.Attach(fn_flow());
                    DXGI_FORMAT flow_fmt_fp16 = DXGI_FORMAT_UNKNOWN;
                    if (flow_fp16) {
                        ComPtr<ID3D11Resource> res;
                        flow_fp16->GetResource(res.GetAddressOf());
                        ComPtr<ID3D11Texture2D> t2d;
                        if (res && SUCCEEDED(res.As(&t2d))) {
                            D3D11_TEXTURE2D_DESC d{}; t2d->GetDesc(&d);
                            flow_fmt_fp16 = d.Format;
                        }
                    }
                    CHECK(flow_fmt_fp16 == DXGI_FORMAT_R16G16_FLOAT,
                          "use_half_float=1 switched CompKit flow texture back to DXGI_FORMAT_R16G16_FLOAT");
                    flow_fp16.Reset();
                    f_rsmb->func_destroy(3001, ud_fp32);
                    fpv.userdata = nullptr;

                    // 2. enabled=0 -> Dispatch marks unavailable, direct filter passthroughs cleanly
                    CHECK(ctrl(aul2box_ctrl::kCtrlSetEnabled, 0, nullptr, 0), "CompKit disabled via Control Center");
                    g_call = MockModCall{};
                    fn_prep_zdef(&mp);
                    const int dis_tok = g_call.res_int;
                    CHECK(dis_tok > 0 && dispatch_tok(dis_tok, 0), "Disabled CompKit dispatch returned passthrough");
                    g_call = MockModCall{};
                    g_call.num_args = { static_cast<double>(dis_tok) };
                    status(&mp);
                    CHECK(g_call.res_int == aul2_dispatch::unavailable,
                          "Disabled CompKit explicitly marked dispatch receipt unavailable");
                    CHECK(ctrl(aul2box_ctrl::kCtrlSetEnabled, 1, nullptr, 0), "CompKit re-enabled cleanly");

                    DeleteFileW((cfg_dir + L"\\Aul2Box\\settings.ini").c_str());
                    RemoveDirectoryW((cfg_dir + L"\\Aul2Box").c_str());
                    RemoveDirectoryW(cfg_dir.c_str());
                }
            }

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

    if (test_device.debug_layer) {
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
    ULONG ctx_rc = test_device.context.Reset();
    ULONG dev_rc = test_device.device.Reset();
    std::printf("  [INFO] Final COM Refcounts: ctx_rc=%lu, dev_rc=%lu\n", ctx_rc, dev_rc);
    CHECK(ctx_rc == 0 && dev_rc == 0, "ZERO COM LEAKS (ctx_rc == 0 && dev_rc == 0)");

    if (g_failures == 0) {
        std::printf("\n=== ALL COMPKIT D3D11 TESTS PASSED (0 FAILURES) ===\n");
        return 0;
    }
    std::printf("\n=== COMPKIT VERIFICATION FAILED (%d FAILURES) ===\n", g_failures);
    return 1;
}
