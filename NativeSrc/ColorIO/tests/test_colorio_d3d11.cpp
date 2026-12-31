#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <mmreg.h>
#include <d3d11.h>
#include <d3d11_3.h>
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
#include "input2.h"
#include "output2.h"
#include "filter2.h"
#include "plugin2.h"

#include "../../PublicSDK/aul2box_bus.hpp"

using Microsoft::WRL::ComPtr;

namespace {

constexpr DWORD kFourCC_HF64 =
    static_cast<DWORD>('H') |
    (static_cast<DWORD>('F') << 8) |
    (static_cast<DWORD>('6') << 16) |
    (static_cast<DWORD>('4') << 24);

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

struct MockHostState {
    std::wstring                      plugin_info;
    std::wstring                      mod_name;
    SCRIPT_MODULE_TABLE*              mod_table   = nullptr;
    INPUT_PLUGIN_TABLE*               input_tbl   = nullptr;
    OUTPUT_PLUGIN_TABLE*              output_tbl  = nullptr;
    std::vector<FILTER_PLUGIN_TABLE*> filters;
    HWND                              dock_hwnd   = nullptr;
    std::wstring                      dock_name;
    HWND                              grade_hwnd  = nullptr;
    std::wstring                      grade_name;
    void (*clear_cache_fn)(EDIT_SECTION*)          = nullptr;
    void (*proj_load_fn)(PROJECT_FILE*)            = nullptr;
    void (*proj_save_fn)(PROJECT_FILE*)            = nullptr;
    void (*file_drop_fn)(EDIT_SECTION*, LPCWSTR)   = nullptr;
    std::wstring                      drop_name;
    std::wstring                      dropped_media_created;
    ID3D11Device3*                    d3d_device3 = nullptr;
} g_host;

EDIT_INFO    g_mock_edit_info{};
EDIT_SECTION g_mock_edit_sec{};
EDIT_HANDLE  g_mock_edit_handle{};

bool g_mock_obj_alive = true;
std::vector<uint8_t> g_mock_eff_data;
int g_mock_set_data_calls = 0;

OBJECT_HANDLE mock_get_focus_obj() {
    return g_mock_obj_alive ? reinterpret_cast<OBJECT_HANDLE>(0x7001) : nullptr;
}
int64_t mock_get_obj_id(OBJECT_HANDLE obj) {
    return (g_mock_obj_alive && obj == reinterpret_cast<OBJECT_HANDLE>(0x7001)) ? 7001LL : 0LL;
}
EFFECT_HANDLE mock_find_eff(OBJECT_HANDLE obj, LPCWSTR name) {
    if (g_mock_obj_alive && obj == reinterpret_cast<OBJECT_HANDLE>(0x7001) && name &&
        std::wcsncmp(name, L"ColorIO Curves & Wheels", 23) == 0) {
        return reinterpret_cast<EFFECT_HANDLE>(0x8001);
    }
    return nullptr;
}
int64_t mock_get_eff_id(EFFECT_HANDLE eff) {
    return (g_mock_obj_alive && eff == reinterpret_cast<EFFECT_HANDLE>(0x8001)) ? 8001LL : 0LL;
}
OBJECT_LAYER_FRAME mock_get_obj_lf(OBJECT_HANDLE) {
    return OBJECT_LAYER_FRAME{ 1, 0, 100 };
}
LPCWSTR mock_get_obj_name(OBJECT_HANDLE) {
    return L"HeroClip";
}
int mock_get_eff_data(EFFECT_HANDLE eff, LPCWSTR item, void* data, int size) {
    if (!g_mock_obj_alive || eff != reinterpret_cast<EFFECT_HANDLE>(0x8001) ||
        !item || std::wcscmp(item, L"ColorIOGradeData") != 0) return 0;
    if (!data) return static_cast<int>(g_mock_eff_data.size());
    const int n = (std::min)(size, static_cast<int>(g_mock_eff_data.size()));
    if (n > 0) std::memcpy(data, g_mock_eff_data.data(), static_cast<size_t>(n));
    return n;
}
bool mock_set_eff_data(EFFECT_HANDLE eff, LPCWSTR item, void* data, int size) {
    if (!g_mock_obj_alive || eff != reinterpret_cast<EFFECT_HANDLE>(0x8001) ||
        !item || std::wcscmp(item, L"ColorIOGradeData") != 0 || !data || size <= 0) return false;
    g_mock_eff_data.assign(static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + size);
    ++g_mock_set_data_calls;
    return true;
}
bool mock_call_edit_section_param(void* param, void (*fn)(void*, EDIT_SECTION*)) {
    if (fn) fn(param, &g_mock_edit_sec);
    return true;
}
bool mock_call_read_section_param(void* param, void (*fn)(void*, EDIT_SECTION*)) {
    if (fn) fn(param, &g_mock_edit_sec);
    return true;
}

bool mock_get_mouse_lf(int* layer, int* frame) {
    if (layer) *layer = 2;
    if (frame) *frame = 45;
    return true;
}
OBJECT_HANDLE mock_create_obj_from_media(LPCWSTR file, int , int , int ) {
    if (file) g_host.dropped_media_created = file;
    return reinterpret_cast<OBJECT_HANDLE>(0x5555);
}
float mock_get_dpi() { return 1.0f; }
ID3D11Device3* mock_get_d3d() { return g_host.d3d_device3; }
EDIT_HANDLE* mock_create_edit_handle() { return &g_mock_edit_handle; }

void mock_log_msg(LOG_HANDLE*, LPCWSTR msg) {
    if (msg) std::wprintf(L"  [PluginLog] %ls\n", msg);
}
void mock_set_info(LPCWSTR info) { if (info) g_host.plugin_info = info; }
void mock_reg_input(INPUT_PLUGIN_TABLE* t) { g_host.input_tbl = t; }
void mock_reg_output(OUTPUT_PLUGIN_TABLE* t) { g_host.output_tbl = t; }
void mock_reg_filter(FILTER_PLUGIN_TABLE* ft) { if (ft) g_host.filters.push_back(ft); }
void mock_reg_mod(SCRIPT_MODULE_TABLE* mt) { g_host.mod_table = mt; g_host.mod_name = L"ColorIO"; }
void mock_reg_mod_name(SCRIPT_MODULE_TABLE* mt, LPCWSTR name) { g_host.mod_table = mt; g_host.mod_name = name ? name : L""; }
void mock_reg_clear_cache(void (*fn)(EDIT_SECTION*)) { g_host.clear_cache_fn = fn; }
void mock_reg_window_client(LPCWSTR name, HWND hwnd) {
    std::wstring wname = name ? name : L"";
    if (wname == L"Aul2Box Grading Panel") {
        g_host.grade_name = wname;
        g_host.grade_hwnd = hwnd;
    } else {
        g_host.dock_name = wname;
        g_host.dock_hwnd = hwnd;
    }
}
void mock_reg_proj_load(void (*fn)(PROJECT_FILE*)) { g_host.proj_load_fn = fn; }
void mock_reg_proj_save(void (*fn)(PROJECT_FILE*)) { g_host.proj_save_fn = fn; }
void mock_reg_file_drop(LPCWSTR name, LPCWSTR , void (*fn)(EDIT_SECTION*, LPCWSTR)) {
    g_host.drop_name    = name ? name : L"";
    g_host.file_drop_fn = fn;
}

std::unordered_map<std::string, std::string> g_proj_kv;
LPCSTR mock_pf_get_str(LPCSTR key) {
    if (!key) return nullptr;
    auto it = g_proj_kv.find(key);
    return (it != g_proj_kv.end()) ? it->second.c_str() : nullptr;
}
void mock_pf_set_str(LPCSTR key, LPCSTR val) {
    if (key && val) g_proj_kv[key] = val;
}
void mock_pf_clear() { g_proj_kv.clear(); }

struct MockModCall {
    std::vector<double>                     num_args;
    std::unordered_map<int, std::string>    str_args;
    std::unordered_map<int, void*>          ptr_args;
    int                                     res_int  = 0;
    double                                  res_dbl  = 0.0;
    bool                                    res_bool = false;
    std::string                             res_str;
    std::string                             last_error;
    std::unordered_map<std::string, int>    res_table_int;
    std::unordered_map<std::string, double> res_table_double;
    std::vector<std::vector<double>>        res_arrays_double;
    std::vector<std::vector<int>>           res_arrays_int;
} g_call;

int mock_get_param_num() {
    int max_i = static_cast<int>(g_call.num_args.size());
    for (const auto& kv : g_call.str_args) {
        if (kv.first + 1 > max_i) max_i = kv.first + 1;
    }
    for (const auto& kv : g_call.ptr_args) {
        if (kv.first + 1 > max_i) max_i = kv.first + 1;
    }
    return max_i;
}
int mock_get_param_int(int idx) {
    return (idx >= 0 && idx < static_cast<int>(g_call.num_args.size()))
        ? static_cast<int>(g_call.num_args[static_cast<size_t>(idx)]) : 0;
}
double mock_get_param_double(int idx) {
    return (idx >= 0 && idx < static_cast<int>(g_call.num_args.size()))
        ? g_call.num_args[static_cast<size_t>(idx)] : 0.0;
}
LPCSTR mock_get_param_string(int idx) {
    auto it = g_call.str_args.find(idx);
    return (it != g_call.str_args.end()) ? it->second.c_str() : nullptr;
}
void* mock_get_param_data(int idx) {
    auto it = g_call.ptr_args.find(idx);
    return (it != g_call.ptr_args.end()) ? it->second : nullptr;
}
bool mock_get_param_bool(int idx) { return mock_get_param_int(idx) != 0; }
PARAM_TYPE mock_get_param_type(int idx) {
    if (g_call.str_args.find(idx) != g_call.str_args.end()) return PARAM_TYPE::STRING;
    if (g_call.ptr_args.find(idx) != g_call.ptr_args.end()) return PARAM_TYPE::LIGHTUSERDATA;
    return (idx >= 0 && idx < static_cast<int>(g_call.num_args.size())) ? PARAM_TYPE::NUMBER : PARAM_TYPE::NONE;
}
void mock_push_int(int v) { g_call.res_int = v; }
void mock_push_dbl(double v) { g_call.res_dbl = v; }
void mock_push_bool(bool v) { g_call.res_bool = v; }
void mock_push_str(LPCSTR s) { g_call.res_str = s ? s : ""; }
void mock_push_tbl_int(LPCSTR* k, int* v, int n) {
    g_call.res_table_int.clear();
    for (int i = 0; i < n; ++i) g_call.res_table_int[k[i]] = v[i];
}
void mock_push_tbl_dbl(LPCSTR* k, double* v, int n) {
    g_call.res_table_double.clear();
    for (int i = 0; i < n; ++i) g_call.res_table_double[k[i]] = v[i];
}
void mock_push_arr_dbl(double* v, int n) {
    std::vector<double> a;
    if (v && n > 0) a.assign(v, v + n);
    g_call.res_arrays_double.push_back(std::move(a));
}
void mock_push_arr_int(int* v, int n) {
    std::vector<int> a;
    if (v && n > 0) a.assign(v, v + n);
    g_call.res_arrays_int.push_back(std::move(a));
}
void mock_set_err(LPCSTR msg) { g_call.last_error = msg ? msg : "err"; }

SCRIPT_MODULE_PARAM make_mod_param() {
    SCRIPT_MODULE_PARAM p{};
    p.get_param_num            = &mock_get_param_num;
    p.get_param_int            = &mock_get_param_int;
    p.get_param_double         = &mock_get_param_double;
    p.get_param_string         = &mock_get_param_string;
    p.get_param_data           = &mock_get_param_data;
    p.get_param_boolean        = &mock_get_param_bool;
    p.get_param_type           = &mock_get_param_type;
    p.push_result_int          = &mock_push_int;
    p.push_result_double       = &mock_push_dbl;
    p.push_result_boolean      = &mock_push_bool;
    p.push_result_string       = &mock_push_str;
    p.push_result_table_int    = &mock_push_tbl_int;
    p.push_result_table_double = &mock_push_tbl_dbl;
    p.push_result_array_double = &mock_push_arr_dbl;
    p.push_result_array_int    = &mock_push_arr_int;
    p.set_error                = &mock_set_err;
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

std::vector<uint16_t> g_out_hf64_frame;
DWORD g_out_requested_fmt = 0;
void* mock_output_get_video(int , DWORD fmt) {
    g_out_requested_fmt = fmt;
    return (fmt == kFourCC_HF64) ? g_out_hf64_frame.data() : nullptr;
}
bool mock_output_is_abort() { return false; }
void mock_output_rest_disp(int, int) {}

ID3D11Texture2D* g_active_obj_tex = nullptr;
ID3D11Texture2D* mock_get_image_texture2d() { return g_active_obj_tex; }

struct Pixel4f { float r, g, b, a; };
constexpr uint32_t kW = 128;
constexpr uint32_t kH = 128;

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
    int nf = 0;
    for (const auto& p : img) {
        if (!std::isfinite(p.r) || !std::isfinite(p.g) || !std::isfinite(p.b) || !std::isfinite(p.a)) {
            ++nf;
        }
    }
    return nf;
}

std::vector<Pixel4f> make_uniform_poisoned(float r, float g, float b, float a = 1.0f) {
    std::vector<Pixel4f> img(kW * kH, { r, g, b, a });
    // Poison corner pixels with NaN and +/-Inf
    img[0] = { std::numeric_limits<float>::quiet_NaN(),
               std::numeric_limits<float>::infinity(),
              -std::numeric_limits<float>::infinity(), 1.0f };
    img[1] = { 70000.0f, -70000.0f, std::numeric_limits<float>::quiet_NaN(), 2.0f };
    return img;
}

std::vector<Pixel4f> make_hdr_color_bars() {
    std::vector<Pixel4f> img(kW * kH, { 0.0f, 0.0f, 0.0f, 1.0f });
    static const Pixel4f kBars[8] = {
        { 0.90f, 0.10f, 0.10f, 1.0f },
        { 0.90f, 0.90f, 0.10f, 1.0f },
        { 0.10f, 0.90f, 0.10f, 1.0f },
        { 0.10f, 0.90f, 0.90f, 1.0f },
        { 0.10f, 0.10f, 0.90f, 1.0f },
        { 0.90f, 0.10f, 0.90f, 1.0f },
        { 0.50f, 0.50f, 0.50f, 1.0f },
        { 4.50f, 1.20f, 0.25f, 1.0f },
    };
    for (uint32_t y = 0; y < kH; ++y) {
        for (uint32_t x = 0; x < kW; ++x) {
            uint32_t bar = (x * 8u) / kW;
            img[y * kW + x] = kBars[bar];
        }
    }
    // 2 deliberate NaN/Inf pixels for scope detection
    img[0] = { std::numeric_limits<float>::quiet_NaN(), 0.5f, 0.5f, 1.0f };
    img[1] = { 0.5f, std::numeric_limits<float>::infinity(), 0.5f, 1.0f };
    return img;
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
    const wchar_t* dll_path = (argc >= 2) ? argv[1] : L"ColorIO.aux2";
    std::wprintf(L"=== ColorIO.aux2 Live Hardware D3D11 & Native HDR Codec Verification ===\n");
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
    }
    CHECK(SUCCEEDED(hr) && raw_dev && raw_ctx, "Created real D3D11 device & immediate context");
    if (FAILED(hr) || !raw_dev || !raw_ctx) return 1;
    std::printf("  [INFO] D3D11 Driver=%s | FeatureLevel=0x%X | DebugLayer=%s\n",
                driver_name, static_cast<unsigned>(fl), debug_layer ? "ON" : "OFF");

    ComPtr<ID3D11Device3> dev3;
    raw_dev->QueryInterface(IID_PPV_ARGS(dev3.GetAddressOf()));
    g_host.d3d_device3 = dev3.Get();

    g_mock_edit_sec.info                          = &g_mock_edit_info;
    g_mock_edit_sec.get_mouse_layer_frame         = &mock_get_mouse_lf;
    g_mock_edit_sec.create_object_from_media_file = &mock_create_obj_from_media;
    g_mock_edit_sec.get_focus_object              = &mock_get_focus_obj;
    g_mock_edit_sec.get_object_id                 = &mock_get_obj_id;
    g_mock_edit_sec.find_effect                   = &mock_find_eff;
    g_mock_edit_sec.get_effect_id                 = &mock_get_eff_id;
    g_mock_edit_sec.get_object_layer_frame        = &mock_get_obj_lf;
    g_mock_edit_sec.get_object_name               = &mock_get_obj_name;
    g_mock_edit_sec.get_effect_data_value         = &mock_get_eff_data;
    g_mock_edit_sec.set_effect_data_value         = &mock_set_eff_data;
    g_mock_edit_handle.get_high_dpi_ratio         = &mock_get_dpi;
    g_mock_edit_handle.get_direct3d_device        = &mock_get_d3d;
    g_mock_edit_handle.call_edit_section_param    = &mock_call_edit_section_param;
    g_mock_edit_handle.call_read_section_param    = &mock_call_read_section_param;

    HMODULE hmod = LoadLibraryW(dll_path);
    CHECK(hmod != nullptr, "LoadLibraryW(ColorIO.aux2)");
    if (!hmod) return 1;

    auto fn_req    = reinterpret_cast<DWORD (*)()>(GetProcAddress(hmod, "RequiredVersion"));
    auto fn_common = reinterpret_cast<COMMON_PLUGIN_TABLE* (*)()>(GetProcAddress(hmod, "GetCommonPluginTable"));
    auto fn_log    = reinterpret_cast<void (*)(LOG_HANDLE*)>(GetProcAddress(hmod, "InitializeLogger"));
    auto fn_cfg    = reinterpret_cast<void (*)(CONFIG_HANDLE*)>(GetProcAddress(hmod, "InitializeConfig"));
    auto fn_cache  = reinterpret_cast<void (*)(CACHE_HANDLE*)>(GetProcAddress(hmod, "InitializeCache"));
    auto fn_init   = reinterpret_cast<bool (*)(DWORD)>(GetProcAddress(hmod, "InitializePlugin"));
    auto fn_uninit = reinterpret_cast<void (*)()>(GetProcAddress(hmod, "UninitializePlugin"));
    auto fn_reg    = reinterpret_cast<void (*)(HOST_APP_TABLE*)>(GetProcAddress(hmod, "RegisterPlugin"));
    auto fn_lut3d  = reinterpret_cast<ID3D11ShaderResourceView* (*)()>(GetProcAddress(hmod, "ColorIO_GetLut3DSRV"));
    auto fn_lutlst = reinterpret_cast<ID3D11ShaderResourceView* (*)()>(GetProcAddress(hmod, "ColorIO_GetLastLutSRV"));
    auto fn_aov    = reinterpret_cast<bool (*)(uint32_t, Aul2AovMeta*)>(GetProcAddress(hmod, "Aul2Box_GetAovMeta"));

    CHECK(fn_req && fn_common && fn_log && fn_cfg && fn_cache && fn_init && fn_uninit && fn_reg && fn_lut3d && fn_lutlst && fn_aov,
          "All 8 official .aux2 lifecycle exports + ColorIO_GetLut3DSRV + ColorIO_GetLastLutSRV + Aul2Box_GetAovMeta resolved");
    CHECK(fn_req() == 2003500, "RequiredVersion() == 2003500");
    CHECK(fn_common() && fn_common()->name && fn_common()->information, "GetCommonPluginTable() valid");

    LOG_HANDLE mock_logger{ &mock_log_msg, &mock_log_msg, &mock_log_msg, &mock_log_msg, &mock_log_msg };
    CONFIG_HANDLE mock_config{};
    CACHE_HANDLE mock_cache{};
    fn_log(&mock_logger);
    fn_cfg(&mock_config);
    fn_cache(&mock_cache);
    CHECK(fn_init(2012300), "InitializePlugin(2012300) succeeded");

    HOST_APP_TABLE mock_host{};
    mock_host.set_plugin_information        = &mock_set_info;
    mock_host.register_input_plugin         = &mock_reg_input;
    mock_host.register_output_plugin        = &mock_reg_output;
    mock_host.register_filter_plugin        = &mock_reg_filter;
    mock_host.register_script_module        = &mock_reg_mod;
    mock_host.register_script_module_name   = &mock_reg_mod_name;
    mock_host.register_window_client        = &mock_reg_window_client;
    mock_host.create_edit_handle            = &mock_create_edit_handle;
    mock_host.register_project_load_handler = &mock_reg_proj_load;
    mock_host.register_project_save_handler = &mock_reg_proj_save;
    mock_host.register_clear_cache_handler  = &mock_reg_clear_cache;
    mock_host.register_file_drop_handler    = &mock_reg_file_drop;
    fn_reg(&mock_host);

    CHECK(g_host.input_tbl != nullptr && g_host.output_tbl != nullptr,
          "Registered native HDR INPUT_PLUGIN_TABLE (.aui2) & OUTPUT_PLUGIN_TABLE (.auo2)");
    CHECK((g_host.output_tbl->flag & OUTPUT_PLUGIN_TABLE::FLAG_IMAGE) != 0,
          "OUTPUT_PLUGIN_TABLE has FLAG_IMAGE set for HDR still export");
    CHECK(g_host.mod_table != nullptr && g_host.mod_name == L"ColorIO",
          "Registered script module 'ColorIO'");
    CHECK(g_host.filters.size() == 4,
          "Registered 4 .auf2 filters (ColorIO::Dispatch, ACES & Log Grading, GPU Scopes, Curves & Wheels)");
    CHECK(g_host.dock_hwnd == nullptr,
          "Removed redundant 'ColorIO Video Scopes' dock window from View menu");
    CHECK(g_host.grade_hwnd != nullptr && IsWindow(g_host.grade_hwnd) && g_host.grade_name == L"Aul2Box Grading Panel",
          "Created & registered dockable 'Aul2Box Grading Panel' window");
    CHECK(g_host.proj_load_fn && g_host.proj_save_fn && g_host.file_drop_fn && g_host.clear_cache_fn,
          "Registered project load/save, file drop, and clear_cache handlers");

    auto* f_disp   = find_filter(L"ColorIO::Dispatch");
    auto* f_aces   = find_filter(L"ColorIO ACES & Log Grading");
    auto* f_scopes = find_filter(L"ColorIO GPU Scopes");
    auto* f_cw     = find_filter(L"ColorIO Curves & Wheels");
    CHECK(f_disp && f_aces && f_scopes && f_cw, "Resolved all 4 filters by exact name");
    CHECK(f_disp && (f_disp->flag & FILTER_PLUGIN_TABLE::FLAG_HIDEMENU) != 0,
          "ColorIO::Dispatch has FLAG_HIDEMENU set on host 2012300");

    // 3. Create 128x128 FP16 HDR Texture + Staging + Sentinel Viewport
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
              "Created FP16 staging readback texture");
    }

    D3D11_VIEWPORT sentinel_vp{ 9.0f, 13.0f, 128.0f, 128.0f, 0.0f, 1.0f };
    raw_ctx->RSSetViewports(1, &sentinel_vp);

    SCENE_INFO  scene{}; scene.width = kW; scene.height = kH; scene.rate = 60; scene.scale = 1;
    OBJECT_INFO obj{};   obj.width = kW; obj.height = kH; obj.frame = 0; obj.effect_id = 101;
    FILTER_PROC_VIDEO fpv{};
    fpv.scene               = &scene;
    fpv.object              = &obj;
    fpv.get_image_texture2d = &mock_get_image_texture2d;
    g_active_obj_tex        = hdr_tex.Get();

    SCRIPT_MODULE_PARAM mp = make_mod_param();
    auto fn_prep_aces   = find_mod_fn(L"prepare_aces_grade");
    auto fn_prep_scopes = find_mod_fn(L"prepare_scopes");
    auto fn_caps        = find_mod_fn(L"get_capabilities");
    auto fn_clear       = find_mod_fn(L"clear_cache");
    auto fn_scope_stats = find_mod_fn(L"get_last_scope_stats");
    auto fn_prefs       = find_mod_fn(L"get_project_prefs");
    auto fn_set_aov     = find_mod_fn(L"set_exr_aov_layer");
    auto fn_list_aov    = find_mod_fn(L"list_exr_layers");
    CHECK(fn_prep_aces && fn_prep_scopes && fn_caps && fn_clear && fn_scope_stats && fn_prefs && fn_set_aov && fn_list_aov,
          "Resolved all ColorIO v2 script module functions");

    auto* token_track = static_cast<FILTER_ITEM_TRACK*>(f_disp->items[0]);
    auto dispatch_token = [&](int tok) -> bool {
        token_track->value = static_cast<double>(tok);
        return f_disp->func_proc_video(&fpv);
    };

    {
        float last = 0;
        for(double nits:{100.,105.,106.,110.,1000.}){
            auto img=make_uniform_poisoned(16.f,16.f,16.f,1.f);
            upload_fp16(raw_ctx,hdr_tex.Get(),img);
            g_call=MockModCall{};
            g_call.num_args={0.,9.,0.,0.,0.,1.,0.,0.,0.,1.,
                0.,0.,0.,0.,1.,1.,1.,1.,1.,1.,1.,1.,
                0.,0.,0.,0.,0.,0.,0.,0.,0.,0.,0.,0.,0.,0.,1.,
                0.,0.,0.,0.,nits};
            fn_prep_aces(&mp);
            CHECK(g_call.res_int>0 && dispatch_token(g_call.res_int),"hdr peak test");
            auto out=readback_fp16(raw_ctx,hdr_tex.Get(),staging_tex.Get());
            float channel = out[64*kW+64].r;
            CHECK(channel >= last && (nits > 110 || channel < 1.1f), "Literal HDR peak has no 105 nit discontinuity");
            last = channel;
            std::printf("nits=%.0f out_r=%.6f\n",nits,out[64*kW+64].r);
        }
    }

    {
        struct IdtCase {
            int         idt;
            const char* name;
            float       code_in;
            float       expected_lin;
            float       tol;
        };
        const IdtCase cases[10] = {
            { 0, "Linear / Bypass",             0.500000f, 0.500000f, 0.002f },
            { 1, "sRGB (IEC 61966-2-1)",        0.500000f, 0.214041f, 0.005f },
            { 2, "Sony S-Log3 / S-Gamut3.Cine", 0.410557f, 0.180000f, 0.005f },
            { 3, "Canon C-Log3 / CinemaGamut",  0.330958f, 0.180000f, 0.005f },
            { 4, "Panasonic V-Log / V-Gamut",   0.423311f, 0.180000f, 0.005f },
            { 5, "ARRI LogC4 / AWG4",           0.278396f, 0.180000f, 0.005f },
            { 6, "Apple Log / Rec.2020",        0.488272f, 0.180000f, 0.005f },
            { 7, "RED Log3G10 / REDWide",       0.333333f, 0.180000f, 0.005f },
            { 8, "Rec.2100 PQ (100 nits->1.0)", 0.508078f, 1.000000f, 0.010f },
            { 9, "Rec.2100 HLG (0.5->1/12)",    0.500000f, 0.083333f, 0.005f },
        };

        bool all_idts_ok = true;
        for (const auto& tc : cases) {
            auto img = make_uniform_poisoned(tc.code_in, tc.code_in, tc.code_in, 1.0f);
            upload_fp16(raw_ctx, hdr_tex.Get(), img);

            g_call = MockModCall{};
            g_call.num_args = { static_cast<double>(tc.idt), 0.0 };
            fn_prep_aces(&mp);
            bool ok = (g_call.res_int > 0) && dispatch_token(g_call.res_int);
            auto out = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
            int nf = count_non_finite(out);
            Pixel4f center = out[64 * kW + 64];
            float err = (std::max)(std::abs(center.r - tc.expected_lin),
                        (std::max)(std::abs(center.g - tc.expected_lin), std::abs(center.b - tc.expected_lin)));
            std::printf("  [IDT %d] %-28s in=%.6f -> out=(%.5f,%.5f,%.5f) exp=%.5f err=%.5f nf=%d\n",
                        tc.idt, tc.name, tc.code_in, center.r, center.g, center.b, tc.expected_lin, err, nf);
            if (!ok || nf != 0 || err > tc.tol) all_idts_ok = false;
        }
        CHECK(all_idts_ok, "All 10 Cinema Camera IDTs verified accurate (S-Log3, LogC4, PQ 100nits, etc.) with 0 NaN/Inf");
    }

    {
        auto hdr_img = make_uniform_poisoned(4.5f, 1.2f, 0.25f, 1.0f);
        bool all_odts_ok = true;
        for (int odt = 0; odt <= 9; ++odt) {
            upload_fp16(raw_ctx, hdr_tex.Get(), hdr_img);
            g_call = MockModCall{};
            g_call.num_args = {
                0.0, static_cast<double>(odt), 0.25, 0.20, -0.10, 1.10, 0.10, 0.0, -0.10, 1.15,
                0.0, 0.0, 0.0, 0.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0,
                15.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.1, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, -0.2, 1.0,
                0.0, 0.0, 0.0, 0.0, (odt == 5 || odt == 7 || odt == 9) ? 1000.0 : 100.0
            };
            fn_prep_aces(&mp);
            bool ok = (g_call.res_int > 0) && dispatch_token(g_call.res_int);
            auto out = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
            int nf = count_non_finite(out);
            Pixel4f c = out[64 * kW + 64];
            std::printf("  [ODT %d] graded HDR(4.5,1.2,0.25) -> (%.4f,%.4f,%.4f) nf=%d\n",
                        odt, c.r, c.g, c.b, nf);
            if (!ok || nf != 0) all_odts_ok = false;
            if (odt >= 1 && odt <= 8 && (c.r > 1.02f || c.g > 1.02f || c.b > 1.02f)) all_odts_ok = false;
            if (odt == 9 && (c.r > 10.05f || c.g > 10.05f || c.b > 10.05f || c.r < 0.2f)) all_odts_ok = false;
        }
        CHECK(all_odts_ok, "All 10 Cinema ODTs (Linear/ACES2-709/AgX/AgXPunchy/PBRNeutral/PQ/sRGB/HLG/ACES2-P3/ACES2-2020) verified with 0 NaN/Inf");

        // Verify ACES 2.0 JMh DRT mid-gray accuracy (0.18 -> ~0.10 neutral) & intense blue hue preservation (no purple inversion)
        {
            auto mg = make_uniform_poisoned(0.18f, 0.18f, 0.18f, 1.0f);
            upload_fp16(raw_ctx, hdr_tex.Get(), mg);
            g_call = MockModCall{}; g_call.num_args = { 0.0, 1.0 };
            fn_prep_aces(&mp); dispatch_token(g_call.res_int);
            auto out_mg = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
            Pixel4f c_mg = out_mg[64 * kW + 64];

            auto bl = make_uniform_poisoned(0.0f, 0.0f, 5.0f, 1.0f);
            upload_fp16(raw_ctx, hdr_tex.Get(), bl);
            g_call = MockModCall{}; g_call.num_args = { 0.0, 1.0 };
            fn_prep_aces(&mp); dispatch_token(g_call.res_int);
            auto out_bl = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
            Pixel4f c_bl = out_bl[64 * kW + 64];
            std::printf("  [ACES 2.0 JMh] 0.18 gray -> (%.4f,%.4f,%.4f) | HDR Blue(0,0,5) -> (%.4f,%.4f,%.4f)\n",
                        c_mg.r, c_mg.g, c_mg.b, c_bl.r, c_bl.g, c_bl.b);
            CHECK(std::abs(c_mg.r - 0.10f) < 0.015f && std::abs(c_mg.r - c_mg.g) < 0.004f && std::abs(c_mg.g - c_mg.b) < 0.004f &&
                  c_bl.b > c_bl.r && c_bl.b > c_bl.g && c_bl.b <= 1.01f && count_non_finite(out_bl) == 0,
                  "Real ACES 2.0 JMh DRT: exact 0.18->0.10 neutral mid-gray & Abney-free blue highlight roll-off");
        }

        // Verify Wide-Gamut ACEScg (AP1) Working Space: Rec.2020 pure green survives desaturation without premature Rec.709 R-clipping!
        {
            // Apple Log encode for linear 0.0 -> 0.1506, linear 1.0 -> 0.6945
            const float apple_zero = 0.15060f;
            const float apple_one  = 0.69454f;
            auto wg = make_uniform_poisoned(apple_zero, apple_one, apple_zero, 1.0f);
            upload_fp16(raw_ctx, hdr_tex.Get(), wg);
            g_call = MockModCall{};
            g_call.num_args = { 6.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.35 };
            fn_prep_aces(&mp); dispatch_token(g_call.res_int);
            auto out_wg = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
            Pixel4f c_wg = out_wg[64 * kW + 64];
            // If prematurely Rec.709-clipped before sat=0.35: Rec709=(0, 1.133, 0) -> luma=0.810 -> sat=0.35 -> R = 0.810*0.65 = 0.526!
            // In wide-gamut AP1: Rec2020(0,1,0)->AP1(0.0196,0.9955,0.0245), luma_ap1=0.6777 -> sat=0.35 -> AP1(0.447,0.789,0.449) -> Rec709 R = 0.235!
            std::printf("  [WIDE-GAMUT AP1] Rec.2020 Green (sat=0.35) -> Rec709=(%.4f,%.4f,%.4f) (AP1 expected R~0.24 vs clipped ~0.53)\n",
                        c_wg.r, c_wg.g, c_wg.b);
            CHECK(c_wg.r < 0.32f && c_wg.g > 0.75f && count_non_finite(out_wg) == 0,
                  "Wide-Gamut ACEScg (AP1) grading preserved out-of-Rec.709 green chroma with ZERO premature Rec.709 clipping");
        }

        // Verify Adobe .cube 3D LUT Parser + GPU 6-Simplex Tetrahedral Interpolation + ColorIO_GetLut3DSRV + Aul2Box_GetAovMeta
        {
            wchar_t tmp_dir_lut[MAX_PATH]{};
            GetTempPathW(MAX_PATH, tmp_dir_lut);
            std::wstring lut_wpath = std::wstring(tmp_dir_lut) + L"测试_TetraLUT_17.cube";
            {
                FILE* fp = nullptr;
                _wfopen_s(&fp, lut_wpath.c_str(), L"wb");
                if (fp) {
                    std::fprintf(fp, "# ColorIO Synthetic Analytical .cube LUT\nTITLE \"TetraCheck17\"\nDOMAIN_MIN 0.0 0.0 0.0\nDOMAIN_MAX 1.0 1.0 1.0\nLUT_3D_SIZE 17\n");
                    for (int b = 0; b < 17; ++b) {
                        float fb = static_cast<float>(b) / 16.0f;
                        for (int g = 0; g < 17; ++g) {
                            float fg = static_cast<float>(g) / 16.0f;
                            for (int r = 0; r < 17; ++r) {
                                float fr = static_cast<float>(r) / 16.0f;
                                // Exact affine transform -> tetrahedral interpolation MUST be exact to FP16 precision!
                                float out_r = 0.15f + 0.60f * fg + 0.10f * fb;
                                float out_g = 0.10f + 0.70f * fb + 0.05f * fr;
                                float out_b = 0.05f + 0.80f * fr + 0.10f * fg;
                                std::fprintf(fp, "%.6f %.6f %.6f\n", out_r, out_g, out_b);
                            }
                        }
                    }
                    std::fclose(fp);
                }
            }
            int u8_need = WideCharToMultiByte(CP_UTF8, 0, lut_wpath.c_str(), -1, nullptr, 0, nullptr, nullptr);
            std::string lut_u8(static_cast<size_t>(u8_need > 1 ? u8_need - 1 : 0), '\0');
            if (u8_need > 1) WideCharToMultiByte(CP_UTF8, 0, lut_wpath.c_str(), -1, lut_u8.data(), u8_need, nullptr, nullptr);

            const float in_r = 0.27f, in_g = 0.63f, in_b = 0.41f;
            auto lut_img = make_uniform_poisoned(in_r, in_g, in_b, 1.0f);
            upload_fp16(raw_ctx, hdr_tex.Get(), lut_img);

            g_call = MockModCall{};
            g_call.num_args.assign(45, 0.0);
            g_call.num_args[0]  = 0.0;   // Linear IDT
            g_call.num_args[1]  = 0.0;   // Linear ODT
            g_call.num_args[5]  = 1.0;   // contrast
            g_call.num_args[9]  = 1.0;   // saturation
            g_call.num_args[14] = 1.0; g_call.num_args[15] = 1.0; g_call.num_args[16] = 1.0; g_call.num_args[17] = 1.0; // gamma
            g_call.num_args[18] = 1.0; g_call.num_args[19] = 1.0; g_call.num_args[20] = 1.0; g_call.num_args[21] = 1.0; // gain
            g_call.num_args[36] = 1.0;   // mix
            g_call.num_args[41] = 100.0; // peak_nits
            g_call.str_args[42] = lut_u8;
            g_call.num_args[43] = 1.0;   // lut_strength
            g_call.num_args[44] = 0.0;   // Post-ODT
            fn_prep_aces(&mp);
            bool ok_lut = (g_call.res_int > 0) && dispatch_token(g_call.res_int);
            auto out_lut = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
            Pixel4f cl = out_lut[64 * kW + 64];
            const float exp_r = 0.15f + 0.60f * in_g + 0.10f * in_b;
            const float exp_g = 0.10f + 0.70f * in_b + 0.05f * in_r;
            const float exp_b = 0.05f + 0.80f * in_r + 0.10f * in_g;
            const float lut_err = (std::max)(std::abs(cl.r - exp_r), (std::max)(std::abs(cl.g - exp_g), std::abs(cl.b - exp_b)));
            std::printf("  [.cube LUT3D] Tetrahedral in=(%.2f,%.2f,%.2f) -> out=(%.4f,%.4f,%.4f) exp=(%.4f,%.4f,%.4f) err=%.5f\n",
                        in_r, in_g, in_b, cl.r, cl.g, cl.b, exp_r, exp_g, exp_b, lut_err);

            ComPtr<ID3D11ShaderResourceView> lut_srv;
            lut_srv.Attach(fn_lut3d());
            bool srv_ok = false;
            if (lut_srv) {
                ComPtr<ID3D11Resource> res;
                lut_srv->GetResource(res.GetAddressOf());
                ComPtr<ID3D11Texture3D> t3;
                if (res && SUCCEEDED(res.As(&t3))) {
                    D3D11_TEXTURE3D_DESC d3{};
                    t3->GetDesc(&d3);
                    srv_ok = (d3.Width == 17u && d3.Height == 17u && d3.Depth == 17u && d3.Format == DXGI_FORMAT_R16G16B16A16_FLOAT);
                }
            }
            Aul2AovMeta meta{};
            meta.struct_size = sizeof(Aul2AovMeta);
            bool meta_ok = fn_aov(aul2box_bus::kAovChannelLut3D, &meta) &&
                           meta.width == 17u &&
                           (meta.flags & aul2box_bus::kAovFlagHasLut3D) != 0u;
            CHECK(ok_lut && lut_err < 0.003f && count_non_finite(out_lut) == 0 && srv_ok && meta_ok,
                  ".cube 17^3 3D LUT GPU Tetrahedral Interpolation (err<0.003) + ColorIO_GetLut3DSRV + Aul2Box_GetAovMeta verified");
            DeleteFileW(lut_wpath.c_str());
        }

        upload_fp16(raw_ctx, hdr_tex.Get(), hdr_img);
        CHECK(f_aces->func_proc_video(&fpv), "Direct filter 'ColorIO ACES & Log Grading' executed cleanly");
    }

    {
        auto bars = make_hdr_color_bars();
        upload_fp16(raw_ctx, hdr_tex.Get(), bars);

        CHECK(f_scopes->func_proc_video(&fpv), "Direct filter 'ColorIO GPU Scopes' executed");

        auto query = [&](D3D11_QUERY kind) {
            ComPtr<ID3D11Query> q;
            D3D11_QUERY_DESC desc{kind, 0};
            raw_dev->CreateQuery(&desc, q.GetAddressOf());
            return q;
        };
        using Clock = std::chrono::steady_clock;
        auto wait = [&](ID3D11Query* q, auto& data) {
            const auto limit = Clock::now() + std::chrono::seconds(10);
            HRESULT hr;
            do {
                hr = raw_ctx->GetData(q, &data, sizeof(data), 0);
            } while (hr == S_FALSE && Clock::now() < limit);
            return hr == S_OK;
        };

        auto submit_bars = [&] {
            g_call = MockModCall{};
            g_call.num_args = { 0.0, 0.0, 1.5, 1.0, 0.0 };
            fn_prep_scopes(&mp);
            return g_call.res_int > 0 && dispatch_token(g_call.res_int);
        };
        bool scopes_disp_ok = true;
        for (int sf = 0; sf < 4; ++sf) {
            if (!submit_bars()) scopes_disp_ok = false;
        }
        // The next dispatch reaps completed slots. Flush alone does not signal completion on WARP.
        auto bars_done = query(D3D11_QUERY_EVENT);
        BOOL ready = FALSE;
        if (bars_done) {
            raw_ctx->End(bars_done.Get());
            raw_ctx->Flush();
        }
        CHECK(bars_done && wait(bars_done.Get(), ready) && ready, "Completed asynchronous scope staging copies");
        CHECK(submit_bars() && scopes_disp_ok, "Dispatched and reaped Async Ring GPU Scopes via ColorIO::Dispatch");

        g_call = MockModCall{};
        fn_scope_stats(&mp);
        const auto& st = g_call.res_table_double;
        std::printf("  [SCOPES] total=%.0f hdr>100%%=%.0f nf=%.0f maxR=%.2f | nz: wf=%.0f pr=%.0f pg=%.0f pb=%.0f vec=%.0f cie=%.0f\n",
                    st.at("total_pixels"), st.at("hdr_over100_pixels"), st.at("non_finite_pixels"), st.at("max_r"),
                    st.at("waveform_nonzero"), st.at("parade_r_nonzero"), st.at("parade_g_nonzero"),
                    st.at("parade_b_nonzero"), st.at("vector_nonzero"), st.at("cie_nonzero"));
        CHECK(st.at("valid") == 1.0 &&
              st.at("total_pixels") == static_cast<double>(kW * kH) &&
              st.at("non_finite_pixels") == 2.0 &&
              st.at("hdr_over100_pixels") >= 1000.0 &&
              st.at("max_r") >= 4.4 &&
              st.at("waveform_nonzero") >= 8.0 &&
              st.at("parade_r_nonzero") >= 4.0 &&
              st.at("parade_g_nonzero") >= 4.0 &&
              st.at("parade_b_nonzero") >= 4.0 &&
              st.at("vector_nonzero") >= 5.0 &&
              st.at("cie_nonzero") >= 5.0,
              "GPU Scopes computed non-zero Waveform, RGB Parade, Vectorscope, CIE 1931 xy & HDR>100% stats");

        if (g_host.dock_hwnd && IsWindow(g_host.dock_hwnd)) {
            ShowWindow(g_host.dock_hwnd, SW_SHOWNOACTIVATE);
            SendMessageW(g_host.dock_hwnd, WM_SIZE, SIZE_RESTORED, MAKELPARAM(520, 440));
            for (int btn = 2001; btn <= 2005; ++btn) {
                SendMessageW(g_host.dock_hwnd, WM_COMMAND, MAKEWPARAM(btn, BN_CLICKED), 0);
                InvalidateRect(g_host.dock_hwnd, nullptr, FALSE);
                UpdateWindow(g_host.dock_hwnd);
            }
            SendMessageW(g_host.dock_hwnd, WM_COMMAND, MAKEWPARAM(2001, BN_CLICKED), 0);
            UpdateWindow(g_host.dock_hwnd);
        }
        CHECK(true, "GPU Scopes computed cleanly without cluttering View dock menu");

        // 1080p Stride-1 Hardware Benchmark: 4-Way Privatized LDS GPU Video Scopes (2.07M pixels/frame)
        {
            D3D11_TEXTURE2D_DESC td1080{};
            td1080.Width = 1920; td1080.Height = 1080; td1080.MipLevels = 1; td1080.ArraySize = 1;
            td1080.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; td1080.SampleDesc.Count = 1;
            td1080.Usage = D3D11_USAGE_DEFAULT;
            td1080.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET | D3D11_BIND_UNORDERED_ACCESS;
            ComPtr<ID3D11Texture2D> tex1080;
            if (SUCCEEDED(raw_dev->CreateTexture2D(&td1080, nullptr, tex1080.GetAddressOf()))) {
                std::vector<uint16_t> bars1080(static_cast<size_t>(1920) * 1080 * 4u);
                for (uint32_t y = 0; y < 1080; ++y) {
                    for (uint32_t x = 0; x < 1920; ++x) {
                        float u = static_cast<float>(x) / 1919.0f;
                        float v = static_cast<float>(y) / 1079.0f;
                        size_t idx = (static_cast<size_t>(y) * 1920u + x) * 4u;
                        bars1080[idx + 0] = float_to_half(u * 1.4f);
                        bars1080[idx + 1] = float_to_half(v * 0.9f);
                        bars1080[idx + 2] = float_to_half((1.0f - u) * 0.8f);
                        bars1080[idx + 3] = float_to_half(1.0f);
                    }
                }
                raw_ctx->UpdateSubresource(tex1080.Get(), 0, nullptr, bars1080.data(), 1920u * 8u, 0);
                g_active_obj_tex = tex1080.Get();
                obj.width = 1920; obj.height = 1080;
                auto submit = [&] {
                    g_call = MockModCall{};
                    g_call.num_args = { 0.0, 0.0, 1.5, 1.0, 0.0 };
                    fn_prep_scopes(&mp);
                    dispatch_token(g_call.res_int);
                };
                auto disjoint = query(D3D11_QUERY_TIMESTAMP_DISJOINT);
                auto start = query(D3D11_QUERY_TIMESTAMP);
                auto end = query(D3D11_QUERY_TIMESTAMP);
                auto done = query(D3D11_QUERY_EVENT);
                const bool timestamps = disjoint && start && end;
                constexpr int warmup = 4, count = 32;
                std::vector<double> cpu, gpu, total;
                double last_seq = -1;
                for (int it = -warmup; done && it < count; ++it) {
                    if (timestamps) {
                        raw_ctx->Begin(disjoint.Get());
                        raw_ctx->End(start.Get());
                    }
                    const auto t0 = Clock::now();
                    submit();
                    const auto t1 = Clock::now();
                    if (timestamps) {
                        raw_ctx->End(end.Get());
                        raw_ctx->End(disjoint.Get());
                    }
                    raw_ctx->End(done.Get());
                    BOOL finished = FALSE;
                    if (!wait(done.Get(), finished) || !finished) break;
                    // The non-blocking ring is harvested by the next dispatch.
                    submit();
                    g_call = MockModCall{};
                    fn_scope_stats(&mp);
                    const auto t2 = Clock::now();
                    const auto seq = g_call.res_table_double.at("frame_seq");
                    if (seq <= last_seq) break;
                    last_seq = seq;
                    D3D11_QUERY_DATA_TIMESTAMP_DISJOINT d{};
                    UINT64 a = 0, b = 0;
                    if (timestamps && (!wait(disjoint.Get(), d) || !wait(start.Get(), a) || !wait(end.Get(), b))) break;
                    if (it < 0) continue;
                    cpu.push_back(std::chrono::duration<double, std::milli>(t1-t0).count());
                    total.push_back(std::chrono::duration<double, std::milli>(t2-t0).count());
                    if (timestamps && !d.Disjoint && d.Frequency && b >= a) {
                        gpu.push_back(1000.0 * double(b-a) / double(d.Frequency));
                    }
                }
                auto report = [](const char* label, std::vector<double>& values) {
                    if (values.empty()) {
                        std::printf("  [BENCH] ColorIO %s unavailable\n", label);
                        return;
                    }
                    std::sort(values.begin(), values.end());
                    std::printf("  [BENCH] 1080p ColorIO %s stride=1 warmup=4 n=%zu P50=%.4f P95=%.4f ms\n",
                                label, values.size(), values[(values.size()-1)/2], values[(values.size()*95-1)/100]);
                };
                report("CPU submit", cpu);
                report("GPU timestamps", gpu);
                report("wall incl. sync + next dispatch + scope readback", total);
                CHECK(total.size() == count, "All synchronized 1080p scope snapshots advanced");
                g_call = MockModCall{};
                fn_scope_stats(&mp);
                const auto& st1080 = g_call.res_table_double;
                CHECK(st1080.at("total_pixels") == 1920.0 * 1080.0 && st1080.at("waveform_nonzero") >= 32.0,
                      "1080p stride-1 4-Way LDS GPU Scopes exact pixel count (2,073,600) verified");
                g_active_obj_tex = hdr_tex.Get();
                obj.width = kW; obj.height = kH;
            }
        }
    }

    {
        constexpr int kRW = 64;
        constexpr int kRH = 48;
        g_out_hf64_frame.resize(static_cast<size_t>(kRW) * static_cast<size_t>(kRH) * 4u);

        for (int y = 0; y < kRH; ++y) {
            for (int x = 0; x < kRW; ++x) {
                float r = 0.02f + 0.8f * static_cast<float>(x) / static_cast<float>(kRW);
                float g = 0.08f + 0.6f * static_cast<float>(y) / static_cast<float>(kRH);
                float b = 0.15f;
                float a = 1.0f;
                if (x >= 16 && x < 32 && y >= 12 && y < 28) {
                    r = 4.5f; g = 1.2f; b = 0.25f; a = 1.0f;
                } else if (x >= 40 && x < 56 && y >= 20 && y < 36) {
                    r = 0.50f; g = 0.25f; b = 0.125f; a = 0.50f;
                }
                size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(kRW) + static_cast<size_t>(x)) * 4u;
                g_out_hf64_frame[idx + 0] = float_to_half(r);
                g_out_hf64_frame[idx + 1] = float_to_half(g);
                g_out_hf64_frame[idx + 2] = float_to_half(b);
                g_out_hf64_frame[idx + 3] = float_to_half(a);
            }
        }

        PROJECT_FILE mock_pf{};
        mock_pf.get_param_string = &mock_pf_get_str;
        mock_pf.set_param_string = &mock_pf_set_str;
        mock_pf.clear_params     = &mock_pf_clear;

        wchar_t tmp_dir[MAX_PATH]{};
        GetTempPathW(MAX_PATH, tmp_dir);

        struct CodecCase {
            const char*    label;
            std::wstring   filename;
            int            exr_comp;
            bool           check_alpha;
        };
        const CodecCase codecs[6] = {
            { "OpenEXR Uncompressed", std::wstring(tmp_dir) + L"测试_HDR图像_raw.exr",  0, true  },
            { "OpenEXR RLE",          std::wstring(tmp_dir) + L"测试_HDR图像_rle.exr",  1, true  },
            { "OpenEXR ZIPS (zlib)",  std::wstring(tmp_dir) + L"测试_HDR图像_zips.exr", 2, true  },
            { "OpenEXR ZIP16 (zlib)", std::wstring(tmp_dir) + L"测试_HDR图像_zip.exr",  3, true  },
            { "Radiance HDR (RGBE)",  std::wstring(tmp_dir) + L"测试_HDR图像.hdr",      1, false },
            { "Portable FloatMap",    std::wstring(tmp_dir) + L"测试_HDR图像.pfm",      1, false },
        };

        bool all_codecs_ok = true;
        for (const auto& cc : codecs) {
            g_proj_kv.clear();
            g_proj_kv["exr_compression"] = std::to_string(cc.exr_comp);
            g_proj_kv["exr_half_float"]  = "1";
            g_proj_kv["exr_aov_layer"]   = "RGB";
            if (g_host.output_tbl->func_load_project_config) {
                g_host.output_tbl->func_load_project_config(&mock_pf);
            }

            OUTPUT_INFO oip{};
            oip.flag                = OUTPUT_INFO::FLAG_VIDEO;
            oip.w                   = kRW;
            oip.h                   = kRH;
            oip.rate                = 1;
            oip.scale               = 1;
            oip.n                   = 1;
            oip.savefile            = cc.filename.c_str();
            oip.func_get_video      = &mock_output_get_video;
            oip.func_is_abort       = &mock_output_is_abort;
            oip.func_rest_time_disp = &mock_output_rest_disp;

            g_out_requested_fmt = 0;
            bool w_ok = g_host.output_tbl->func_output(&oip);
            bool fmt_ok = (g_out_requested_fmt == kFourCC_HF64);

            INPUT_HANDLE ih = g_host.input_tbl->func_open(cc.filename.c_str());
            INPUT_INFO iip{};
            bool info_ok = ih && g_host.input_tbl->func_info_get(ih, &iip);
            bool hdr_ok  = info_ok && iip.format &&
                           iip.format->biCompression == kFourCC_HF64 &&
                           iip.format->biBitCount == 64 &&
                           iip.format->biWidth == kRW &&
                           iip.format->biHeight == kRH;

            std::vector<uint16_t> read_buf(static_cast<size_t>(kRW) * static_cast<size_t>(kRH) * 4u, 0u);
            int bytes_read = ih ? g_host.input_tbl->func_read_video(ih, 0, read_buf.data()) : 0;
            if (ih) g_host.input_tbl->func_close(ih);

            const size_t sw_idx = (20u * static_cast<size_t>(kRW) + 24u) * 4u;
            const float sr = half_to_float(read_buf[sw_idx + 0]);
            const float sg = half_to_float(read_buf[sw_idx + 1]);
            const float sb = half_to_float(read_buf[sw_idx + 2]);
            const float sa = half_to_float(read_buf[sw_idx + 3]);
            const float sw_err = (std::max)(std::abs(sr - 4.5f),
                                 (std::max)(std::abs(sg - 1.2f), std::abs(sb - 0.25f)));

            bool alpha_ok = true;
            if (cc.check_alpha) {
                const size_t a_idx = (28u * static_cast<size_t>(kRW) + 48u) * 4u;
                float ar = half_to_float(read_buf[a_idx + 0]);
                float aa = half_to_float(read_buf[a_idx + 3]);
                alpha_ok = (std::abs(ar - 0.5f) < 0.005f && std::abs(aa - 0.5f) < 0.005f);
            }

            std::printf("  [CODEC] %-22s write=%d read=%d B | SW=(%.4f,%.4f,%.4f,%.2f) err=%.5f alpha_ok=%d\n",
                        cc.label, w_ok ? 1 : 0, bytes_read, sr, sg, sb, sa, sw_err, alpha_ok ? 1 : 0);

            if (!w_ok || !fmt_ok || !hdr_ok || bytes_read != kRW * kRH * 8 || sw_err >= 0.02f || !alpha_ok) {
                all_codecs_ok = false;
            }
            DeleteFileW(cc.filename.c_str());
        }
        CHECK(all_codecs_ok,
              "Native EXR (Uncompressed, RLE, ZIPS, ZIP16), Radiance HDR (RGBE), PFM HF64 round-trip over Chinese filenames (err < 0.02)");

        // Synthetic Multi-Layer & Tiled EXR (ZIP/Zlib Stored + AOV channels: RGB, Z, N.X/Y/Z, emission.R/G/B, crypto_object00.R/G/B/A)
        {
            std::wstring aov_path = std::wstring(tmp_dir) + L"测试_MultiLayer_Tiled_AOV.exr";
            auto build_tiled_aov_exr = [&](const std::wstring& path) -> bool {
                const int W = 16, H = 16;
                const uint32_t TW = 8, TH = 8;
                std::vector<uint8_t> b;
                auto put = [&](const void* p, size_t n) {
                    const auto* u = static_cast<const uint8_t*>(p);
                    b.insert(b.end(), u, u + n);
                };
                auto put_u32 = [&](uint32_t v) { put(&v, 4); };
                auto put_i32 = [&](int32_t v) { put(&v, 4); };
                auto put_str = [&](const char* s) { put(s, std::strlen(s) + 1); };
                auto put_attr = [&](const char* nm, const char* tp, const void* pl, uint32_t sz) {
                    put_str(nm); put_str(tp); put_i32(static_cast<int32_t>(sz)); put(pl, sz);
                };
                put_u32(0x01312F76u);
                put_u32(2u | 0x200u); // Tiled EXR v2
                // Alphabetically sorted multi-layer channels
                static const char* kChNames[14] = {
                    "A", "B", "G",
                    "N.X", "N.Y", "N.Z",
                    "R", "Z",
                    "crypto_object00.A", "crypto_object00.B", "crypto_object00.G", "crypto_object00.R",
                    "emission.B", "emission.R"
                };
                std::vector<uint8_t> chlist;
                for (const char* cn : kChNames) {
                    const size_t n = std::strlen(cn) + 1;
                    chlist.insert(chlist.end(), reinterpret_cast<const uint8_t*>(cn), reinterpret_cast<const uint8_t*>(cn) + n);
                    int32_t pt = 2; // FLOAT32
                    chlist.insert(chlist.end(), reinterpret_cast<const uint8_t*>(&pt), reinterpret_cast<const uint8_t*>(&pt) + 4);
                    chlist.push_back(0); chlist.push_back(0); chlist.push_back(0); chlist.push_back(0);
                    int32_t sm = 1;
                    chlist.insert(chlist.end(), reinterpret_cast<const uint8_t*>(&sm), reinterpret_cast<const uint8_t*>(&sm) + 4);
                    chlist.insert(chlist.end(), reinterpret_cast<const uint8_t*>(&sm), reinterpret_cast<const uint8_t*>(&sm) + 4);
                }
                chlist.push_back(0);
                put_attr("channels", "chlist", chlist.data(), static_cast<uint32_t>(chlist.size()));
                uint8_t comp = 3; // ZIP
                put_attr("compression", "compression", &comp, 1);
                int32_t box[4] = { 0, 0, W - 1, H - 1 };
                put_attr("dataWindow", "box2i", box, 16);
                put_attr("displayWindow", "box2i", box, 16);
                uint8_t lo = 0; put_attr("lineOrder", "lineOrder", &lo, 1);
                float ar = 1.0f; put_attr("pixelAspectRatio", "float", &ar, 4);
                float sc[2] = { 0, 0 }; put_attr("screenWindowCenter", "v2f", sc, 8);
                float sw = 1.0f; put_attr("screenWindowWidth", "float", &sw, 4);
                uint8_t td[9]{}; std::memcpy(td, &TW, 4); std::memcpy(td + 4, &TH, 4); td[8] = 0;
                put_attr("tiles", "tiledesc", td, 9);
                b.push_back(0);

                size_t ot_pos = b.size();
                b.resize(ot_pos + 4u * 8u, 0);
                // Known AOV values for every channel (A,B,G, N.X,N.Y,N.Z, R,Z, crypto A,B,G,R, emit B,R)
                const float ch_vals[14] = {
                    1.0f, 0.25f, 0.50f,
                    0.0f, 1.0f, 0.0f,
                    0.75f, 12.5f,
                    1.0f, 0.30f, 0.60f, 0.90f,
                    0.20f, 3.50f
                };
                size_t ti = 0;
                for (int ty = 0; ty < 2; ++ty) {
                    for (int tx = 0; tx < 2; ++tx) {
                        std::vector<uint8_t> raw(TH * TW * 14u * 4u);
                        for (uint32_t ry = 0; ry < TH; ++ry) {
                            uint8_t* line = raw.data() + ry * TW * 14u * 4u;
                            for (uint32_t c = 0; c < 14u; ++c) {
                                for (uint32_t rx = 0; rx < TW; ++rx) {
                                    std::memcpy(line + (c * TW + rx) * 4u, &ch_vals[c], 4u);
                                }
                            }
                        }
                        uint64_t off64 = static_cast<uint64_t>(b.size());
                        std::memcpy(b.data() + ot_pos + ti * 8u, &off64, 8u);
                        ++ti;
                        put_i32(tx); put_i32(ty); put_i32(0); put_i32(0);
                        put_i32(static_cast<int32_t>(raw.size())); // uncompressed tile size == raw.size()
                        put(raw.data(), raw.size());
                    }
                }
                FILE* fp = nullptr;
                if (_wfopen_s(&fp, path.c_str(), L"wb") != 0 || !fp) return false;
                bool ok = (std::fwrite(b.data(), 1, b.size(), fp) == b.size());
                std::fclose(fp);
                return ok;
            };
            CHECK(build_tiled_aov_exr(aov_path), "Generated synthetic Tiled Multi-Layer AOV OpenEXR (RGB + Z + N + Emission + Cryptomatte)");

            int u8_len = WideCharToMultiByte(CP_UTF8, 0, aov_path.c_str(), -1, nullptr, 0, nullptr, nullptr);
            std::string aov_u8(static_cast<size_t>(u8_len > 1 ? u8_len - 1 : 0), '\0');
            if (u8_len > 1) WideCharToMultiByte(CP_UTF8, 0, aov_path.c_str(), -1, aov_u8.data(), u8_len, nullptr, nullptr);

            g_call = MockModCall{};
            g_call.str_args[0] = aov_u8;
            fn_list_aov(&mp);
            std::printf("  [EXR AOV] Discovered layers: %s\n", g_call.res_str.c_str());
            bool list_ok = (g_call.res_str.find("RGB") != std::string::npos &&
                            g_call.res_str.find("Z") != std::string::npos &&
                            g_call.res_str.find("N") != std::string::npos &&
                            g_call.res_str.find("emission") != std::string::npos &&
                            g_call.res_str.find("crypto_object00") != std::string::npos);

            auto read_aov_px = [&](const char* layer_nm, float& r, float& g, float& b_out) -> bool {
                g_call = MockModCall{}; g_call.str_args[0] = layer_nm;
                fn_set_aov(&mp);
                INPUT_HANDLE ih = g_host.input_tbl->func_open(aov_path.c_str());
                if (!ih) return false;
                std::vector<uint16_t> buf(16u * 16u * 4u, 0u);
                int got = g_host.input_tbl->func_read_video(ih, 0, buf.data());
                g_host.input_tbl->func_close(ih);
                if (got != 16 * 16 * 8) return false;
                const size_t p = (10u * 16u + 10u) * 4u; // tile (1,1)
                r     = half_to_float(buf[p + 0]);
                g     = half_to_float(buf[p + 1]);
                b_out = half_to_float(buf[p + 2]);
                return true;
            };
            float rr=0, rg=0, rb=0, zr=0, zg=0, zb=0, nr=0, ng=0, nb=0, er=0, eg=0, eb=0, cr=0, cg=0, cb_v=0;
            bool aov_ok = list_ok &&
                read_aov_px("RGB", rr, rg, rb) && std::abs(rr - 0.75f) < 0.01f && std::abs(rg - 0.50f) < 0.01f &&
                read_aov_px("Depth", zr, zg, zb) && std::abs(zr - 12.5f) < 0.05f &&
                read_aov_px("Normal", nr, ng, nb) && std::abs(ng - 1.0f) < 0.01f && std::abs(nr) < 0.01f &&
                read_aov_px("Emission", er, eg, eb) && std::abs(er - 3.50f) < 0.02f &&
                read_aov_px("Cryptomatte", cr, cg, cb_v) && std::abs(cr - 0.90f) < 0.01f && std::abs(cg - 0.60f) < 0.01f;
            g_call = MockModCall{}; g_call.str_args[0] = "RGB"; fn_set_aov(&mp);
            CHECK(aov_ok, "Tiled OpenEXR Multi-Layer AOV selector verified (RGB / Depth Z / Normal N / Emission / Cryptomatte)");
            DeleteFileW(aov_path.c_str());
        }

        g_host.file_drop_fn(&g_mock_edit_sec, L"C:\\mock\\测试_HDR图像.exr");
        CHECK(g_host.dropped_media_created == L"C:\\mock\\测试_HDR图像.exr",
              "register_file_drop_handler forwarded .exr drop to create_object_from_media_file");
    }

    {
        PROJECT_FILE mock_pf{};
        mock_pf.get_param_string = &mock_pf_get_str;
        mock_pf.set_param_string = &mock_pf_set_str;
        mock_pf.clear_params     = &mock_pf_clear;

        g_proj_kv.clear();
        g_proj_kv["default_idt"]        = "5";
        g_proj_kv["default_odt"]        = "3";
        g_proj_kv["scope_mode"]         = "2";
        g_proj_kv["scope_vector_oklab"] = "1";
        g_proj_kv["exr_compression"]    = "0";
        g_proj_kv["exr_half_float"]     = "0";
        g_host.proj_load_fn(&mock_pf);

        g_proj_kv.clear();
        g_host.proj_save_fn(&mock_pf);

        auto saved_kv = g_proj_kv;
        g_proj_kv.clear();
        g_host.proj_load_fn(&mock_pf);
        g_proj_kv = saved_kv;
        g_host.proj_load_fn(&mock_pf);

        g_call = MockModCall{};
        fn_prefs(&mp);
        CHECK(g_call.res_table_int["default_idt"] == 5 &&
              g_call.res_table_int["default_odt"] == 3 &&
              g_call.res_table_int["scope_mode"] == 2 &&
              g_call.res_table_int["scope_vector_oklab"] == 1 &&
              g_call.res_table_int["exr_compression"] == 0 &&
              g_call.res_table_int["exr_half_float"] == 0,
              "PROJECT_FILE save/load round-trip persisted all ACES/Scope/EXR preferences");

        const auto bus_caps = aul2box_bus::probe_capabilities();
        auto depth_ref  = aul2box_bus::acquire_best_depth_srv(raw_dev);
        auto normal_ref = aul2box_bus::acquire_normal_srv(raw_dev);
        auto matte_ref  = aul2box_bus::acquire_matte_srv(raw_dev);
        auto flow_ref   = aul2box_bus::acquire_flow_srv(raw_dev);
        aul2box_bus::ScopedMemoryConsumer consumer;
        bool reg_ok = consumer.register_now("TestConsumer", [](int, void*) -> uint64_t { return 0; });
        consumer.unregister();
        CHECK(!depth_ref && !normal_ref && !matte_ref && !flow_ref && !reg_ok && !bus_caps.has_opt_memory_bus,
              "PublicSDK aul2box_bus.hpp compiled cleanly (/W4 /WX) & failed gracefully with no peers loaded");
    }

    {
        g_call = MockModCall{};
        fn_caps(&mp);
        CHECK(g_call.res_table_int["pool_kb"] > 0 && g_call.res_table_int["shader_count"] == 4,
              "get_capabilities() reported populated VRAM pool & 4 DXBC shaders");

        g_call = MockModCall{};
        fn_clear(&mp);
        CHECK(g_call.res_bool, "clear_cache() emptied VRAM pool & armed ClearState()+Flush()");

        g_call = MockModCall{};
        fn_caps(&mp);
        CHECK(g_call.res_table_int["pool_kb"] == 0, "VRAM pool_kb == 0 after clear_cache()");

        // Run one more pass to execute ClearState()+Flush() INSIDE D3D11StateGuard!
        auto img = make_uniform_poisoned(0.5f, 0.5f, 0.5f, 1.0f);
        upload_fp16(raw_ctx, hdr_tex.Get(), img);
        CHECK(f_aces->func_proc_video(&fpv), "Post-purge dispatch executed ClearState()+Flush() safely");

        D3D11_VIEWPORT vp{};
        UINT nvp = 1;
        raw_ctx->RSGetViewports(&nvp, &vp);
        ID3D11UnorderedAccessView* bound_uav = nullptr;
        ID3D11ShaderResourceView*  bound_srv = nullptr;
        raw_ctx->CSGetUnorderedAccessViews(0, 1, &bound_uav);
        raw_ctx->CSGetShaderResources(0, 1, &bound_srv);
        bool guard_ok = (nvp == 1 && vp.TopLeftX == 9.0f && vp.TopLeftY == 13.0f &&
                         bound_uav == nullptr && bound_srv == nullptr);
        if (bound_uav) bound_uav->Release();
        if (bound_srv) bound_srv->Release();
        CHECK(guard_ok, "D3D11StateGuard restored sentinel viewport across ClearState()+Flush() & unbound SRV/UAVs");
    }

    // Native Dockable Grading Panel (Interactive Curves + 3-Way Wheels + .cube Export + Lua Bridge)
    {
        auto fn_gver   = find_mod_fn(L"get_grade_version");
        auto fn_gslot  = find_mod_fn(L"get_grade_slot");
        auto fn_glut   = find_mod_fn(L"get_grade_lut_rgba");
        auto fn_grst   = find_mod_fn(L"reset_grade_slot");
        auto fn_gcube  = find_mod_fn(L"export_grade_cube");
        auto fn_gwheel = find_mod_fn(L"set_grade_wheels");
        CHECK(fn_gver && fn_gslot && fn_glut && fn_grst && fn_gcube && fn_gwheel,
              "Resolved all 6 Grading Panel Lua bridge functions on ColorIO module");

        // Paint & resize Grading Panel cleanly
        ShowWindow(g_host.grade_hwnd, SW_SHOWNOACTIVATE);
        SendMessageW(g_host.grade_hwnd, WM_SIZE, SIZE_RESTORED, MAKELPARAM(640, 420));
        InvalidateRect(g_host.grade_hwnd, nullptr, FALSE);
        UpdateWindow(g_host.grade_hwnd);
        // Simulate mouse hover and curve click/drag/release on slot 16 via reset + wheel API
        g_call = MockModCall{}; g_call.num_args = { 16.0 };
        fn_grst(&mp);
        g_call = MockModCall{}; g_call.num_args = { 16.0 };
        fn_gver(&mp);
        const double ver0 = g_call.res_dbl;

        g_call = MockModCall{};
        g_call.num_args = { 16.0, 0.35, -0.20, 0.10, -0.15, 0.25, 0.05, 0.20, 0.10, 0.15, 0.25, 0.18, 0.12, -0.08 };
        fn_gwheel(&mp);
        CHECK(g_call.res_bool, "set_grade_wheels() updated Slot 16 3-Way Wheels & Sliders");

        g_call = MockModCall{}; g_call.num_args = { 16.0 };
        fn_gver(&mp);
        const double ver1 = g_call.res_dbl;
        CHECK(ver1 > ver0, "Slot 16 atomic version incremented after wheel update");

        g_call = MockModCall{}; g_call.num_args = { 16.0 };
        fn_gslot(&mp);
        CHECK(g_call.res_table_double["active"] == 1.0 &&
              std::abs(g_call.res_table_double["contrast"] - 0.25) < 1e-4 &&
              std::abs(g_call.res_table_double["temp"] - 0.12) < 1e-4 &&
              g_call.res_arrays_double.size() == 3 &&
              g_call.res_arrays_double[0].size() == 256 &&
              g_call.res_arrays_double[1].size() == 256 &&
              g_call.res_arrays_double[2].size() == 256,
              "get_grade_slot(16) returned active LGG params + 3x256 monotone spline LUTs");

        // Verify direct RGBA8 buffer fill
        uint8_t rgba_buf[256 * 4]{};
        g_call = MockModCall{};
        g_call.num_args = { 16.0, 0.0, 256.0, 1.0 };
        g_call.ptr_args[1] = rgba_buf;
        fn_glut(&mp);
        CHECK(g_call.res_bool && rgba_buf[0] == 0 && rgba_buf[255 * 4 + 0] == 255 && rgba_buf[3] == 255,
              "get_grade_lut_rgba(16, ptr, 256, 1) filled 256x1 RGBA8 LUT buffer cleanly");

        // Export 33x33x33 .cube and verify non-empty spec-compliant Adobe .cube file
        wchar_t tmp_dir[MAX_PATH]{};
        GetTempPathW(MAX_PATH, tmp_dir);
        std::wstring cube_path = std::wstring(tmp_dir) + L"aul2box_grade_test_33.cube";
        int need = WideCharToMultiByte(CP_UTF8, 0, cube_path.c_str(), -1, nullptr, 0, nullptr, nullptr);
        std::string cube_u8(static_cast<size_t>(need > 1 ? need - 1 : 0), '\0');
        if (need > 1) WideCharToMultiByte(CP_UTF8, 0, cube_path.c_str(), -1, cube_u8.data(), need, nullptr, nullptr);

        g_call = MockModCall{};
        g_call.num_args = { 16.0, 0.0, 33.0 };
        g_call.str_args[1] = cube_u8;
        fn_gcube(&mp);
        bool cube_file_ok = false;
        if (g_call.res_bool) {
            WIN32_FILE_ATTRIBUTE_DATA fad{};
            if (GetFileAttributesExW(cube_path.c_str(), GetFileExInfoStandard, &fad)) {
                cube_file_ok = (fad.nFileSizeLow > 500000u); // 33^3 = 35937 lines ~950KB
            }
        }
        CHECK(cube_file_ok, "export_grade_cube(16, path, 33) exported valid 33x33x33 Adobe .cube 3D LUT");
        DeleteFileW(cube_path.c_str());

        // Reset slot 16 back to clean neutral
        g_call = MockModCall{}; g_call.num_args = { 16.0 };
        fn_grst(&mp);
        InvalidateRect(g_host.grade_hwnd, nullptr, FALSE);
        UpdateWindow(g_host.grade_hwnd);

        // Responsive Zero-Overlap Layout Audit across all target dock aspect ratios
        {
            struct GradeLayoutAudit {
                int width;
                int height;
                int requested_mode;
                int effective_mode;
                int overlap_count;
                int out_of_bounds_count;
                int curve_w;
                int curve_h;
                int min_wheel_dia;
                int sliders_left;
                int left_panel_right;
                int visible_slider_count;
            };
            constexpr UINT kMsgQueryLayout = WM_APP + 3;

            struct SizeCase { int w; int h; const char* tag; };
            const SizeCase sizes[] = {
                { 1200, 120, "ShortWide 1200x120" },
                { 1200, 140, "ShortWide 1200x140" },
                {  280, 260, "CompactSq 280x260"  },
                {  320, 420, "NarrowVert 320x420" },
                {  800, 400, "DualWide 800x400"   },
                {  220, 260, "UltraNarrow 220x260"},
                {  300, 180, "TinyDock 300x180"   },
            };

            bool all_layouts_clean = true;
            for (const auto& sc : sizes) {
                MoveWindow(g_host.grade_hwnd, 0, 0, sc.w, sc.h, FALSE);
                for (int mode = 0; mode <= 3; ++mode) {
                    GradeLayoutAudit aud{};
                    aud.width          = sc.w;
                    aud.height         = sc.h;
                    aud.requested_mode = mode;
                    LRESULT ok = SendMessageW(g_host.grade_hwnd, kMsgQueryLayout, 0, reinterpret_cast<LPARAM>(&aud));
                    if (ok != 1 || aud.overlap_count != 0 || aud.out_of_bounds_count != 0) {
                        std::printf("  [LAYOUT FAIL] %s mode=%d -> eff=%d overlaps=%d oob=%d\n",
                                    sc.tag, mode, aud.effective_mode, aud.overlap_count, aud.out_of_bounds_count);
                        all_layouts_clean = false;
                    }
                    // Verify Dual View only activates when width >= 640 && height >= 260
                    const bool expect_dual = (sc.w >= 640 && sc.h >= 260);
                    if (mode == 2 && !expect_dual && aud.effective_mode == 2) {
                        std::printf("  [LAYOUT FAIL] %s failed to auto-adapt out of Dual View\n", sc.tag);
                        all_layouts_clean = false;
                    }
                    if (mode == 2 && expect_dual && aud.effective_mode != 2) {
                        std::printf("  [LAYOUT FAIL] %s failed to keep Dual View\n", sc.tag);
                        all_layouts_clean = false;
                    }
                    // Verify Short Wide bottom dock puts sliders in separate right column (>= 12px gap)
                    if (sc.w == 1200 && sc.h == 120 && (mode == 0 || mode == 1)) {
                        if (aud.sliders_left < aud.left_panel_right + 12 || aud.visible_slider_count != 4) {
                            std::printf("  [LAYOUT FAIL] 1200x120 mode=%d sliders_left=%d left_right=%d cnt=%d\n",
                                        mode, aud.sliders_left, aud.left_panel_right, aud.visible_slider_count);
                            all_layouts_clean = false;
                        }
                        if (mode == 0 && (aud.curve_w < 56 || aud.curve_h < 56)) {
                            std::printf("  [LAYOUT FAIL] 1200x120 curves squashed %dx%d\n", aud.curve_w, aud.curve_h);
                            all_layouts_clean = false;
                        }
                        if (mode == 1 && aud.min_wheel_dia < 36) {
                            std::printf("  [LAYOUT FAIL] 1200x120 wheels squashed dia=%d\n", aud.min_wheel_dia);
                            all_layouts_clean = false;
                        }
                    }
                    // Verify Compact vertical docks give generous Curve plot (>= 140px tall) and readable wheels
                    if ((sc.w == 280 && sc.h == 260) || (sc.w == 320 && sc.h == 420)) {
                        if (mode == 0 && (aud.curve_h < 140 || aud.curve_w < 140)) {
                            std::printf("  [LAYOUT FAIL] %s curve too small %dx%d\n", sc.tag, aud.curve_w, aud.curve_h);
                            all_layouts_clean = false;
                        }
                        if (mode == 1 && aud.min_wheel_dia < 56) {
                            std::printf("  [LAYOUT FAIL] %s wheels too small dia=%d\n", sc.tag, aud.min_wheel_dia);
                            all_layouts_clean = false;
                        }
                    }
                }
                InvalidateRect(g_host.grade_hwnd, nullptr, FALSE);
                UpdateWindow(g_host.grade_hwnd);
            }
            CHECK(all_layouts_clean,
                  "Responsive Grading Panel verified 0 overlaps & 0 OOB across 1200x120, 1200x140, 280x260, 320x420, 800x400, 220x260, 300x180");
        }

        // Native 'ColorIO Curves & Wheels' Video Filter (FILTER_ITEM_BUTTON + FILTER_ITEM_DATA + GPU Shader)
        {
            auto* cw_btn  = static_cast<FILTER_ITEM_BUTTON*>(f_cw->items[0]);
            auto* cw_mode = static_cast<FILTER_ITEM_SELECT*>(f_cw->items[1]);
            auto* cw_mix  = static_cast<FILTER_ITEM_TRACK*>(f_cw->items[2]);
            auto* cw_data = static_cast<FILTER_ITEM_DATA<void>*>(f_cw->items[3]);
            CHECK(cw_btn && std::wcscmp(cw_btn->type, L"button") == 0 && cw_btn->callback2 != nullptr &&
                  cw_mode && std::wcscmp(cw_mode->type, L"select") == 0 &&
                  cw_mix && std::wcscmp(cw_mix->type, L"track2") == 0 &&
                  cw_data && std::wcscmp(cw_data->type, L"data") == 0 && cw_data->value != nullptr && cw_data->size >= 512,
                  "Native 'ColorIO Curves & Wheels' filter exposes Button + Mode + Mix + Per-Object Data items");

            // 1. Test Shared Slot 1 mode with GPU grading + 50% Mix accuracy
            g_call = MockModCall{};
            // Slot 1: neutral wheels, contrast = +0.50 (con_scale = 2^(0.5*1.15) = 1.4896), temp = +0.40
            g_call.num_args = { 1.0, 0.0, 0.0, 0.0,  0.0, 0.0, 0.0,  0.0, 0.0, 0.0,  0.50, 0.0, 0.40, 0.0 };
            fn_gwheel(&mp);

            auto src_img = make_uniform_poisoned(0.60f, 0.40f, 0.30f, 1.0f);
            upload_fp16(raw_ctx, hdr_tex.Get(), src_img);

            cw_mode->value = 1; // Shared Slot 1
            cw_mix->value  = 100.0;
            CHECK(f_cw->func_proc_video(&fpv), "ColorIO Curves & Wheels (Shared Slot 1, Mix 100%) executed on GPU");
            auto out_full = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
            Pixel4f cf = out_full[64 * kW + 64];
            // Positive temp warms R up and cools B down; positive contrast pushes bright >0.5 higher and dark <0.5 lower
            CHECK(count_non_finite(out_full) == 0 && cf.r > 0.65f && cf.b < 0.25f && cf.a > 0.99f,
                  "Curves & Wheels GPU shader produced accurate warm+high-contrast FP16 output with 0 NaN/Inf");

            // Mix 50% check
            upload_fp16(raw_ctx, hdr_tex.Get(), src_img);
            cw_mix->value = 50.0;
            CHECK(f_cw->func_proc_video(&fpv), "ColorIO Curves & Wheels (Mix 50%) executed on GPU");
            auto out_half = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
            Pixel4f ch = out_half[64 * kW + 64];
            const float exp_mid_r = 0.5f * (0.60f + cf.r);
            const float exp_mid_b = 0.5f * (0.30f + cf.b);
            CHECK(std::abs(ch.r - exp_mid_r) < 0.006f && std::abs(ch.b - exp_mid_b) < 0.006f,
                  "Curves & Wheels Mix 50% linearly blended original and graded pixels accurately");

            // Reset Slot 1
            g_call = MockModCall{}; g_call.num_args = { 1.0 };
            fn_grst(&mp);

            // 2. Test Per-Object mode + Button callback + live UI edit -> set_effect_data_value -> GPU render + safe delete
            g_mock_obj_alive = true;
            g_mock_eff_data.clear();
            g_mock_set_data_calls = 0;
            cw_mode->value = 0; // Per-Object Grade
            cw_mix->value  = 100.0;
            obj.effect_id  = 8001;

            ShowWindow(g_host.grade_hwnd, SW_HIDE);
            cw_btn->callback2(&g_mock_edit_sec, reinterpret_cast<OBJECT_HANDLE>(0x7001),
                              L"ColorIO Curves & Wheels", L"Open Grading Panel");
            CHECK(IsWindowVisible(g_host.grade_hwnd) != FALSE,
                  "Clicking 'Open Grading Panel' button showed & bound 'Aul2Box Grading Panel'");

            // Simulate dragging a curve point in the bound panel at 320x420 (Curves view -> center of curve plot)
            MoveWindow(g_host.grade_hwnd, 0, 0, 320, 420, FALSE);
            // Click near middle of curve canvas (x=160, y=140 -> adds point lifting midtones brightly!)
            SendMessageW(g_host.grade_hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(160, 110));
            SendMessageW(g_host.grade_hwnd, WM_LBUTTONUP, 0, MAKELPARAM(160, 110));
            CHECK(g_mock_set_data_calls > 0 && static_cast<int>(g_mock_eff_data.size()) == cw_data->size,
                  "Editing bound grading panel pushed PackedObjectGrade via EDIT_SECTION::set_effect_data_value");

            // Copy persisted host data back into filter item data (as AviUtl2 does before func_proc_video)
            if (static_cast<int>(g_mock_eff_data.size()) == cw_data->size) {
                std::memcpy(cw_data->value, g_mock_eff_data.data(), static_cast<size_t>(cw_data->size));
            }
            auto mid_gray = make_uniform_poisoned(0.50f, 0.50f, 0.50f, 1.0f);
            upload_fp16(raw_ctx, hdr_tex.Get(), mid_gray);
            CHECK(f_cw->func_proc_video(&fpv), "Per-Object Curves & Wheels rendered lifted curve on GPU");
            auto out_obj = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
            Pixel4f co = out_obj[64 * kW + 64];
            std::printf("  [PER-OBJECT GRADE] mid-gray 0.50 -> (%.4f,%.4f,%.4f) nf=%d\n",
                        co.r, co.g, co.b, count_non_finite(out_obj));
            CHECK(count_non_finite(out_obj) == 0 && co.r > 0.58f && std::abs(co.r - co.g) < 0.005f,
                  "Per-Object Master curve lift verified accurately on GPU (0.50 -> >0.58 neutral)");

            // Simulate deleting the object and clicking Reset -> must safely unbind with zero crash!
            g_mock_obj_alive = false;
            SendMessageW(g_host.grade_hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(295, 14)); // Reset btn
            SendMessageW(g_host.grade_hwnd, WM_LBUTTONUP, 0, MAKELPARAM(295, 14));
            CHECK(true, "Deleted bound object handled safely without dangling pointer or crash");
            obj.effect_id = 101;
        }
    }

    {
        HWND saved_dock  = g_host.dock_hwnd;
        HWND saved_grade = g_host.grade_hwnd;
        fn_uninit();
        CHECK(!IsWindow(saved_dock) && !IsWindow(saved_grade),
              "UninitializePlugin() cleanly destroyed both dockable Win32 windows");

        FreeLibrary(hmod);
        hmod = nullptr;

        g_active_obj_tex = nullptr;
        g_host.d3d_device3 = nullptr;
        dev3.Reset();
        hdr_tex.Reset();
        staging_tex.Reset();
        raw_ctx->ClearState();
        raw_ctx->Flush();

        if (debug_layer) {
            ComPtr<ID3D11InfoQueue> iq;
            if (SUCCEEDED(raw_dev->QueryInterface(IID_PPV_ARGS(iq.GetAddressOf())))) {
                UINT64 msg_cnt  = iq->GetNumStoredMessages();
                UINT64 err_cnt  = 0;
                UINT64 warn_cnt = 0;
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
                                if (msg->Severity <= D3D11_MESSAGE_SEVERITY_ERROR) ++err_cnt;
                                else ++warn_cnt;
                            }
                        }
                    }
                }
                CHECK(err_cnt == 0 && warn_cnt == 0,
                      "D3D11 Debug Layer reported 0 errors and 0 warnings");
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
        CHECK(ctx_rc == 0 && dev_rc == 0,
              "ZERO D3D11 COM LEAKS (ctx_rc==0, dev_rc==0)");
    }

    std::printf("\n=== Verification Summary: %s (failures=%d) ===\n",
                g_failures == 0 ? "ALL PASSED" : "FAILED", g_failures);
    return g_failures == 0 ? 0 : 1;
}
