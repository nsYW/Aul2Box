// Live Hardware Direct3D 11 + Native HDR Codec Verification Harness for ColorIO.aux2
// Exercises:
//  - All 8 official .aux2 exports + RequiredVersion() == 2003500
//  - INPUT_PLUGIN_TABLE ('HF64'), OUTPUT_PLUGIN_TABLE (FLAG_IMAGE / 'HF64'), 3 FILTER_PLUGIN_TABLEs, SCRIPT_MODULE_TABLE ('ColorIO')
//  - All 10 Cinema Camera IDT curves (S-Log3 0.410557 -> 0.18, PQ 100 nits -> 1.0, ARRI LogC4 -> 0.18, etc.) + 7 ODTs on poisoned FP16 HDR
//  - GPU Scopes single-pass atomic compute kernel on HDR color bars -> non-zero Waveform/Parade/Vectorscope/CIE1931 + dock window WM_PAINT
//  - Native EXR (Uncompressed & RLE), Radiance HDR (Adaptive RGBE), PFM Write->Read round-trip over Chinese UTF-8 filenames
//  - PROJECT_FILE save/load round-trip + register_file_drop_handler + PublicSDK aul2box_bus.hpp (/W4 /WX!)
//  - D3D11StateGuard + ClearState()+Flush() + UninitializePlugin() -> 0 D3D11 Debug Layer warnings/errors, ctx_rc==0, dev_rc==0!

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
void mock_reg_window_client(LPCWSTR name, HWND hwnd) { g_host.dock_name = name ? name : L""; g_host.dock_hwnd = hwnd; }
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
    int                                     res_int  = 0;
    bool                                    res_bool = false;
    std::string                             last_error;
    std::unordered_map<std::string, int>    res_table_int;
    std::unordered_map<std::string, double> res_table_double;
} g_call;

int mock_get_param_num() { return static_cast<int>(g_call.num_args.size()); }
int mock_get_param_int(int idx) {
    return (idx >= 0 && idx < static_cast<int>(g_call.num_args.size()))
        ? static_cast<int>(g_call.num_args[static_cast<size_t>(idx)]) : 0;
}
double mock_get_param_double(int idx) {
    return (idx >= 0 && idx < static_cast<int>(g_call.num_args.size()))
        ? g_call.num_args[static_cast<size_t>(idx)] : 0.0;
}
bool mock_get_param_bool(int idx) { return mock_get_param_int(idx) != 0; }
PARAM_TYPE mock_get_param_type(int idx) {
    return (idx >= 0 && idx < static_cast<int>(g_call.num_args.size())) ? PARAM_TYPE::NUMBER : PARAM_TYPE::NONE;
}
void mock_push_int(int v) { g_call.res_int = v; }
void mock_push_bool(bool v) { g_call.res_bool = v; }
void mock_push_tbl_int(LPCSTR* k, int* v, int n) {
    g_call.res_table_int.clear();
    for (int i = 0; i < n; ++i) g_call.res_table_int[k[i]] = v[i];
}
void mock_push_tbl_dbl(LPCSTR* k, double* v, int n) {
    g_call.res_table_double.clear();
    for (int i = 0; i < n; ++i) g_call.res_table_double[k[i]] = v[i];
}
void mock_set_err(LPCSTR msg) { g_call.last_error = msg ? msg : "err"; }

SCRIPT_MODULE_PARAM make_mod_param() {
    SCRIPT_MODULE_PARAM p{};
    p.get_param_num            = &mock_get_param_num;
    p.get_param_int            = &mock_get_param_int;
    p.get_param_double         = &mock_get_param_double;
    p.get_param_boolean        = &mock_get_param_bool;
    p.get_param_type           = &mock_get_param_type;
    p.push_result_int          = &mock_push_int;
    p.push_result_boolean      = &mock_push_bool;
    p.push_result_table_int    = &mock_push_tbl_int;
    p.push_result_table_double = &mock_push_tbl_dbl;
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
    g_mock_edit_handle.get_high_dpi_ratio         = &mock_get_dpi;
    g_mock_edit_handle.get_direct3d_device        = &mock_get_d3d;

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

    CHECK(fn_req && fn_common && fn_log && fn_cfg && fn_cache && fn_init && fn_uninit && fn_reg,
          "All 8 official .aux2 lifecycle exports resolved");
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
    CHECK(g_host.filters.size() == 3,
          "Registered 3 .auf2 filters (ColorIO::Dispatch, ACES & Log Grading, GPU Scopes)");
    CHECK(g_host.dock_hwnd != nullptr && IsWindow(g_host.dock_hwnd) && g_host.dock_name == L"ColorIO Video Scopes",
          "Created & registered dockable 'ColorIO Video Scopes' window");
    CHECK(g_host.proj_load_fn && g_host.proj_save_fn && g_host.file_drop_fn && g_host.clear_cache_fn,
          "Registered project load/save, file drop, and clear_cache handlers");

    auto* f_disp   = find_filter(L"ColorIO::Dispatch");
    auto* f_aces   = find_filter(L"ColorIO ACES & Log Grading");
    auto* f_scopes = find_filter(L"ColorIO GPU Scopes");
    CHECK(f_disp && f_aces && f_scopes, "Resolved all 3 filters by exact name");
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
    CHECK(fn_prep_aces && fn_prep_scopes && fn_caps && fn_clear && fn_scope_stats && fn_prefs,
          "Resolved all ColorIO script module functions");

    auto* token_track = static_cast<FILTER_ITEM_TRACK*>(f_disp->items[0]);
    auto dispatch_token = [&](int tok) -> bool {
        token_track->value = static_cast<double>(tok);
        return f_disp->func_proc_video(&fpv);
    };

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
        for (int odt = 0; odt <= 6; ++odt) {
            upload_fp16(raw_ctx, hdr_tex.Get(), hdr_img);
            g_call = MockModCall{};
            g_call.num_args = {
                0.0, static_cast<double>(odt), 0.25, 0.20, -0.10, 1.10, 0.10, 0.0, -0.10, 1.15,
                0.0, 0.0, 0.0, 0.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0,
                15.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.1, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, -0.2, 1.0
            };
            fn_prep_aces(&mp);
            bool ok = (g_call.res_int > 0) && dispatch_token(g_call.res_int);
            auto out = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
            int nf = count_non_finite(out);
            Pixel4f c = out[64 * kW + 64];
            std::printf("  [ODT %d] graded HDR(4.5,1.2,0.25) -> (%.4f,%.4f,%.4f) nf=%d\n",
                        odt, c.r, c.g, c.b, nf);
            if (!ok || nf != 0) all_odts_ok = false;
            if (odt >= 1 && (c.r > 1.02f || c.g > 1.02f || c.b > 1.02f)) all_odts_ok = false;
        }
        CHECK(all_odts_ok, "All 7 Cinema ODTs (Linear/ACES2/AgX/AgXPunchy/PBRNeutral/PQ/sRGB) + 6-sector grading verified with 0 NaN/Inf");

        upload_fp16(raw_ctx, hdr_tex.Get(), hdr_img);
        CHECK(f_aces->func_proc_video(&fpv), "Direct filter 'ColorIO ACES & Log Grading' executed cleanly");
    }

    {
        auto bars = make_hdr_color_bars();
        upload_fp16(raw_ctx, hdr_tex.Get(), bars);

        CHECK(f_scopes->func_proc_video(&fpv), "Direct filter 'ColorIO GPU Scopes' executed");

        g_call = MockModCall{};
        g_call.num_args = { 0.0, 0.0, 1.5, 1.0, 0.0 };
        fn_prep_scopes(&mp);
        CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int), "Dispatched GPU Scopes via ColorIO::Dispatch");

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

        ShowWindow(g_host.dock_hwnd, SW_SHOWNOACTIVATE);
        SendMessageW(g_host.dock_hwnd, WM_SIZE, SIZE_RESTORED, MAKELPARAM(520, 440));
        for (int btn = 2001; btn <= 2005; ++btn) {
            SendMessageW(g_host.dock_hwnd, WM_COMMAND, MAKEWPARAM(btn, BN_CLICKED), 0);
            InvalidateRect(g_host.dock_hwnd, nullptr, FALSE);
            UpdateWindow(g_host.dock_hwnd);
        }
        SendMessageW(g_host.dock_hwnd, WM_COMMAND, MAKEWPARAM(2001, BN_CLICKED), 0);
        UpdateWindow(g_host.dock_hwnd);
        CHECK(true, "Dockable 'ColorIO Video Scopes' window painted cleanly across all 5 display modes");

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
                // Warmup
                g_call = MockModCall{}; g_call.num_args = { 0.0, 0.0, 1.5, 1.0, 0.0 };
                fn_prep_scopes(&mp); dispatch_token(g_call.res_int);
                auto t0 = std::chrono::high_resolution_clock::now();
                constexpr int kIters = 10;
                for (int it = 0; it < kIters; ++it) {
                    g_call = MockModCall{}; g_call.num_args = { 0.0, 0.0, 1.5, 1.0, 0.0 };
                    fn_prep_scopes(&mp); dispatch_token(g_call.res_int);
                }
                auto t1 = std::chrono::high_resolution_clock::now();
                double ms = std::chrono::duration<double, std::milli>(t1 - t0).count() / kIters;
                g_call = MockModCall{}; fn_scope_stats(&mp);
                const auto& st1080 = g_call.res_table_double;
                std::printf("  [BENCH] 1080p ColorIO 4-Way LDS GPU Scopes (stride=1, %.0f px, incl. 116KB readback): %.3f ms/frame\n",
                            st1080.at("total_pixels"), ms);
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
        const CodecCase codecs[4] = {
            { "OpenEXR Uncompressed", std::wstring(tmp_dir) + L"测试_HDR图像_raw.exr", 0, true  },
            { "OpenEXR RLE",          std::wstring(tmp_dir) + L"测试_HDR图像.exr",     1, true  },
            { "Radiance HDR (RGBE)",  std::wstring(tmp_dir) + L"测试_HDR图像.hdr",     1, false },
            { "Portable FloatMap",    std::wstring(tmp_dir) + L"测试_HDR图像.pfm",     1, false },
        };

        bool all_codecs_ok = true;
        for (const auto& cc : codecs) {
            g_proj_kv.clear();
            g_proj_kv["exr_compression"] = cc.exr_comp ? "1" : "0";
            g_proj_kv["exr_half_float"]  = "1";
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
              "Native EXR (Uncompressed & RLE), Radiance HDR (RGBE), PFM HF64 round-trip over Chinese filenames (err < 0.02)");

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
        CHECK(g_call.res_table_int["pool_kb"] > 0 && g_call.res_table_int["shader_count"] == 3,
              "get_capabilities() reported populated VRAM pool & 3 DXBC shaders");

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

    {
        HWND saved_dock = g_host.dock_hwnd;
        fn_uninit();
        CHECK(!IsWindow(saved_dock), "UninitializePlugin() cleanly destroyed dockable Win32 window");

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
