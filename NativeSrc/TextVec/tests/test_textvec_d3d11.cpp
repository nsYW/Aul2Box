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
#include "../../PublicSDK/aul2box_control.hpp"
#include "../../PublicSDK/aul2_dispatch.hpp"

#include "vec_tri_vs_dxbc.hpp"
#include "vec_tri_ps_dxbc.hpp"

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
    int    soft_aa_px = 0;
    float  corner_a   = 0.0f;
    float  max_rgb    = 0.0f;
};

FrameStats analyze_frame(const std::vector<Pixel4f>& img) {
    FrameStats st{};
    if (!img.empty()) st.corner_a = img[0].a;
    for (const auto& p : img) {
        if (!std::isfinite(p.r) || !std::isfinite(p.g) || !std::isfinite(p.b) || !std::isfinite(p.a)) {
            ++st.non_finite;
            continue;
        }
        if (p.a > 0.5f) ++st.lit_pixels;
        if (p.a > 0.95f) ++st.opaque_px;
        if (p.a > 0.05f && p.a < 0.95f) ++st.soft_aa_px;
        st.max_rgb = (std::max)(st.max_rgb, (std::max)(p.r, (std::max)(p.g, p.b)));
    }
    return st;
}

double compute_frame_diff(const std::vector<Pixel4f>& a, const std::vector<Pixel4f>& b) {
    if (a.size() != b.size() || a.empty()) return 0.0;
    double sum = 0.0;
    for (size_t i = 0; i < a.size(); ++i) {
        sum += std::abs(a[i].r - b[i].r) + std::abs(a[i].g - b[i].g) +
               std::abs(a[i].b - b[i].b) + std::abs(a[i].a - b[i].a);
    }
    return sum / (static_cast<double>(a.size()) * 4.0);
}

bool write_text_w(const std::wstring& path, const char* text) {
    FILE* fp = nullptr;
    if (_wfopen_s(&fp, path.c_str(), L"wb") != 0 || !fp) return false;
    size_t len = std::strlen(text);
    bool ok = (len == 0) || (std::fwrite(text, 1, len, fp) == len);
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

struct MockHostState {
    std::wstring                      plugin_info;
    std::wstring                      mod_name;
    SCRIPT_MODULE_TABLE*              mod_table = nullptr;
    std::vector<FILTER_PLUGIN_TABLE*> filters;
    void (*clear_cache_fn)(EDIT_SECTION*) = nullptr;
    void (*file_drop_fn)(EDIT_SECTION*, LPCWSTR) = nullptr;
    std::wstring                      file_drop_name;
} g_host;

void mock_log_msg(LOG_HANDLE*, LPCWSTR msg) {
    if (msg) std::wprintf(L"  [PluginLog] %ls\n", msg);
}
void mock_set_info(LPCWSTR info) { if (info) g_host.plugin_info = info; }
void mock_reg_filter(FILTER_PLUGIN_TABLE* ft) { if (ft) g_host.filters.push_back(ft); }
void mock_reg_mod(SCRIPT_MODULE_TABLE* mt) { g_host.mod_table = mt; g_host.mod_name = L"TextVec"; }
void mock_reg_mod_name(SCRIPT_MODULE_TABLE* mt, LPCWSTR name) { g_host.mod_table = mt; g_host.mod_name = name ? name : L""; }
void mock_reg_clear_cache(void (*fn)(EDIT_SECTION*)) { g_host.clear_cache_fn = fn; }
void mock_reg_file_drop(LPCWSTR name, LPCWSTR , void (*fn)(EDIT_SECTION*, LPCWSTR)) {
    g_host.file_drop_name = name ? name : L"";
    g_host.file_drop_fn   = fn;
}

struct MockDropResult {
    std::wstring created_effect;
    std::string  set_path_utf8;
    int          length = -1;
    bool         focused = false;
} g_drop_res;

bool mock_get_mouse_lf(int* layer, int* frame) {
    if (layer) *layer = 2;
    if (frame) *frame = 15;
    return true;
}
OBJECT_HANDLE mock_create_object(LPCWSTR effect, int , int , int length) {
    g_drop_res.created_effect = effect ? effect : L"";
    g_drop_res.length = length;
    return reinterpret_cast<OBJECT_HANDLE>(0xCAFE);
}
bool mock_set_obj_item(OBJECT_HANDLE obj, LPCWSTR , LPCWSTR item, LPCSTR val) {
    if (obj && item && std::wcscmp(item, L"Vector File") == 0 && val) {
        g_drop_res.set_path_utf8 = val;
        return true;
    }
    return false;
}
void mock_set_focus(OBJECT_HANDLE obj) { g_drop_res.focused = (obj != nullptr); }

struct MockArg {
    PARAM_TYPE          type = PARAM_TYPE::NONE;
    int                 ival = 0;
    double              dval = 0.0;
    bool                bval = false;
    std::string         sval;
    void*               pval = nullptr;
    std::vector<double> arr_dbl;
    std::unordered_map<std::string, int> tbl_int;
};

struct MockModCall {
    std::string                                  str_arg0;
    std::unordered_map<std::string, double>      tbl_num;
    std::unordered_map<std::string, std::string> tbl_str;
    std::unordered_map<std::string, bool>        tbl_bool;
    bool                                         arg0_is_table = false;
    std::vector<MockArg>                         pos_args;

    int                                     res_int  = 0;
    bool                                    res_bool = false;
    std::vector<double>                     res_doubles;
    std::vector<double>                     res_arr_dbl;
    std::string                             last_error;
    std::unordered_map<std::string, int>    res_table_int;
    std::unordered_map<std::string, double> res_table_dbl;
    META_METHOD_FUNCTION*                   res_meta_funcs = nullptr;
    void*                                   res_meta_ud    = nullptr;
} g_call;

int mock_get_param_num() {
    if (!g_call.pos_args.empty()) return static_cast<int>(g_call.pos_args.size());
    return (g_call.arg0_is_table || !g_call.str_arg0.empty()) ? 1 : 0;
}
int mock_get_param_int(int idx) {
    if (!g_call.pos_args.empty()) {
        if (idx >= 0 && idx < static_cast<int>(g_call.pos_args.size())) {
            const auto& a = g_call.pos_args[static_cast<size_t>(idx)];
            if (a.type == PARAM_TYPE::NUMBER) return (a.ival != 0) ? a.ival : static_cast<int>(a.dval);
            if (a.type == PARAM_TYPE::BOOLEAN) return a.bval ? 1 : 0;
        }
        return 0;
    }
    return 0;
}
double mock_get_param_double(int idx) {
    if (!g_call.pos_args.empty()) {
        if (idx >= 0 && idx < static_cast<int>(g_call.pos_args.size())) {
            const auto& a = g_call.pos_args[static_cast<size_t>(idx)];
            if (a.type == PARAM_TYPE::NUMBER) return (a.dval != 0.0) ? a.dval : static_cast<double>(a.ival);
        }
        return 0.0;
    }
    return 0.0;
}
bool mock_get_param_boolean(int idx) {
    if (!g_call.pos_args.empty()) {
        if (idx >= 0 && idx < static_cast<int>(g_call.pos_args.size())) {
            const auto& a = g_call.pos_args[static_cast<size_t>(idx)];
            if (a.type == PARAM_TYPE::BOOLEAN) return a.bval;
            if (a.type == PARAM_TYPE::NUMBER) return (a.ival != 0 || a.dval != 0.0);
        }
        return false;
    }
    return false;
}
void* mock_get_param_data(int idx) {
    if (!g_call.pos_args.empty() && idx >= 0 && idx < static_cast<int>(g_call.pos_args.size())) {
        return g_call.pos_args[static_cast<size_t>(idx)].pval;
    }
    return nullptr;
}
LPCSTR mock_get_param_string(int idx) {
    if (!g_call.pos_args.empty()) {
        if (idx >= 0 && idx < static_cast<int>(g_call.pos_args.size()) &&
            g_call.pos_args[static_cast<size_t>(idx)].type == PARAM_TYPE::STRING) {
            return g_call.pos_args[static_cast<size_t>(idx)].sval.c_str();
        }
        return nullptr;
    }
    return (idx == 0) ? g_call.str_arg0.c_str() : nullptr;
}
int mock_get_param_table_int(int idx, LPCSTR key) {
    if (!key) return 0;
    if (!g_call.pos_args.empty()) {
        if (idx >= 0 && idx < static_cast<int>(g_call.pos_args.size())) {
            const auto& m = g_call.pos_args[static_cast<size_t>(idx)].tbl_int;
            auto it = m.find(key);
            return (it != m.end()) ? it->second : 0;
        }
        return 0;
    }
    if (idx != 0) return 0;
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
int mock_get_param_array_num(int idx) {
    if (!g_call.pos_args.empty() && idx >= 0 && idx < static_cast<int>(g_call.pos_args.size())) {
        return static_cast<int>(g_call.pos_args[static_cast<size_t>(idx)].arr_dbl.size());
    }
    return 0;
}
double mock_get_param_array_double(int idx, int key) {
    if (!g_call.pos_args.empty() && idx >= 0 && idx < static_cast<int>(g_call.pos_args.size())) {
        const auto& a = g_call.pos_args[static_cast<size_t>(idx)].arr_dbl;
        if (key >= 0 && key < static_cast<int>(a.size())) return a[static_cast<size_t>(key)];
    }
    return 0.0;
}
PARAM_TYPE mock_get_param_type(int idx) {
    if (!g_call.pos_args.empty()) {
        if (idx >= 0 && idx < static_cast<int>(g_call.pos_args.size())) {
            return g_call.pos_args[static_cast<size_t>(idx)].type;
        }
        return PARAM_TYPE::NONE;
    }
    if (idx == 0 && g_call.arg0_is_table) return PARAM_TYPE::TABLE;
    if (idx == 0 && !g_call.str_arg0.empty()) return PARAM_TYPE::STRING;
    return PARAM_TYPE::NONE;
}
void mock_push_result_int(int v) { g_call.res_int = v; }
void mock_push_result_double(double v) { g_call.res_doubles.push_back(v); }
void mock_push_result_boolean(bool v) { g_call.res_bool = v; }
void mock_push_result_table_int(LPCSTR* keys, int* vals, int num) {
    g_call.res_table_int.clear();
    for (int i = 0; i < num; ++i) g_call.res_table_int[keys[i]] = vals[i];
}
void mock_push_result_table_double(LPCSTR* keys, double* vals, int num) {
    g_call.res_table_dbl.clear();
    for (int i = 0; i < num; ++i) g_call.res_table_dbl[keys[i]] = vals[i];
}
void mock_push_result_array_double(double* vals, int num) {
    g_call.res_arr_dbl.clear();
    if (vals && num > 0) g_call.res_arr_dbl.assign(vals, vals + num);
}
void mock_push_result_meta_table(META_METHOD_FUNCTION* funcs, void* ud) {
    g_call.res_meta_funcs = funcs;
    g_call.res_meta_ud    = ud;
}
void mock_set_error(LPCSTR msg) { g_call.last_error = msg ? msg : "unknown"; }

SCRIPT_MODULE_PARAM make_mock_mod_param() {
    SCRIPT_MODULE_PARAM p{};
    p.get_param_num            = &mock_get_param_num;
    p.get_param_int            = &mock_get_param_int;
    p.get_param_double         = &mock_get_param_double;
    p.get_param_string         = &mock_get_param_string;
    p.get_param_data           = &mock_get_param_data;
    p.get_param_boolean        = &mock_get_param_boolean;
    p.get_param_table_int      = &mock_get_param_table_int;
    p.get_param_table_double   = &mock_get_param_table_double;
    p.get_param_table_string   = &mock_get_param_table_string;
    p.get_param_table_boolean  = &mock_get_param_table_boolean;
    p.get_param_array_num      = &mock_get_param_array_num;
    p.get_param_array_double   = &mock_get_param_array_double;
    p.get_param_type           = &mock_get_param_type;
    p.push_result_int          = &mock_push_result_int;
    p.push_result_double       = &mock_push_result_double;
    p.push_result_boolean      = &mock_push_result_boolean;
    p.push_result_table_int    = &mock_push_result_table_int;
    p.push_result_table_double = &mock_push_result_table_double;
    p.push_result_array_double = &mock_push_result_array_double;
    p.push_result_meta_table   = &mock_push_result_meta_table;
    p.set_error                = &mock_set_error;
    return p;
}

void (*find_meta_fn(META_METHOD_FUNCTION* tbl, const char* method))(SCRIPT_MODULE_PARAM*) {
    if (!tbl || !method) return nullptr;
    for (auto* m = tbl; m->method != nullptr; ++m) {
        if (std::strcmp(m->method, method) == 0) return m->func;
    }
    return nullptr;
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
int g_set_image_w = 0, g_set_image_h = 0;
ID3D11Texture2D* mock_get_image_texture2d() { return g_active_tex; }
void mock_set_image_data(const PIXEL_RGBA*, int w, int h) { g_set_image_w = w; g_set_image_h = h; }

}

int wmain(int argc, wchar_t** argv) {
    const wchar_t* dll_path = (argc >= 2) ? argv[1] : L"TextVec.aux2";
    std::wprintf(L"=== TextVec.aux2 Live Hardware D3D11 Verification Suite ===\n");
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
        if (SUCCEEDED(hr)) {
            debug_layer = true;
        } else {
            hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr,
                                   D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, 2,
                                   D3D11_SDK_VERSION, &raw_dev, &fl, &raw_ctx);
        }
    }
    CHECK(SUCCEEDED(hr) && raw_dev && raw_ctx, "Created D3D11 device & immediate context (Hardware or WARP)");
    if (FAILED(hr) || !raw_dev || !raw_ctx) return 1;

    ComPtr<ID3D11InfoQueue> info_queue;
    if (debug_layer) {
        raw_dev->QueryInterface(IID_PPV_ARGS(info_queue.GetAddressOf()));
        if (info_queue) {
            info_queue->ClearStoredMessages();
        }
    }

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
    CHECK(hmod != nullptr, "LoadLibraryW(TextVec.aux2)");
    if (!hmod) return 1;

    auto fn_req    = reinterpret_cast<DWORD (*)()>(GetProcAddress(hmod, "RequiredVersion"));
    auto fn_log    = reinterpret_cast<void (*)(LOG_HANDLE*)>(GetProcAddress(hmod, "InitializeLogger"));
    auto fn_cfg    = reinterpret_cast<void (*)(CONFIG_HANDLE*)>(GetProcAddress(hmod, "InitializeConfig"));
    auto fn_cache  = reinterpret_cast<void (*)(CACHE_HANDLE*)>(GetProcAddress(hmod, "InitializeCache"));
    auto fn_init   = reinterpret_cast<bool (*)(DWORD)>(GetProcAddress(hmod, "InitializePlugin"));
    auto fn_uninit = reinterpret_cast<void (*)()>(GetProcAddress(hmod, "UninitializePlugin"));
    auto fn_reg    = reinterpret_cast<void (*)(HOST_APP_TABLE*)>(GetProcAddress(hmod, "RegisterPlugin"));

    CHECK(fn_req && fn_log && fn_cfg && fn_cache && fn_init && fn_uninit && fn_reg,
          "All 7 official .aux2 exports resolved");
    CHECK(fn_req() == 2003500, "RequiredVersion() == 2003500");

    LOG_HANDLE mock_logger{ &mock_log_msg, &mock_log_msg, &mock_log_msg, &mock_log_msg, &mock_log_msg };
    CONFIG_HANDLE mock_config{};
    CACHE_HANDLE  mock_cache{};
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
    mock_host.register_file_drop_handler   = &mock_reg_file_drop;
    fn_reg(&mock_host);

    CHECK(g_host.mod_table != nullptr && g_host.mod_name == L"TextVec", "Registered script module 'TextVec'");
    CHECK(g_host.filters.size() == 4, "Registered 4 filters (SVG&Lottie + MTSDF Text + Shape Layer + Dispatch)");
    CHECK(g_host.clear_cache_fn != nullptr, "Registered clear_cache handler");
    CHECK(g_host.file_drop_fn != nullptr, "Registered file_drop handler for .svg/.json");

    auto* f_svg   = find_filter(L"TextVec SVG & Lottie");
    auto* f_text  = find_filter(L"TextVec Rich MTSDF Text");
    auto* f_shape = find_filter(L"TextVec Shape Layer");
    auto* f_disp  = find_filter(L"TextVec::Dispatch");
    CHECK(f_svg && f_text && f_shape && f_disp, "Found all 4 registered filter tables");
    CHECK(f_disp && (f_disp->flag & FILTER_PLUGIN_TABLE::FLAG_HIDEMENU) != 0,
          "'TextVec::Dispatch' has FLAG_HIDEMENU set on host 2012300");

    SCRIPT_MODULE_PARAM mp = make_mock_mod_param();
    auto fn_dispatch     = find_mod_fn(L"dispatch_status");
    auto fn_prep_svg     = find_mod_fn(L"prepare_svg_lottie");
    auto fn_prep_text    = find_mod_fn(L"prepare_mtsdf_text");
    auto fn_prep_shape   = find_mod_fn(L"prepare_shape");
    auto fn_file_info    = find_mod_fn(L"get_file_info");
    auto fn_clear        = find_mod_fn(L"clear_cache");
    auto fn_caps         = find_mod_fn(L"get_capabilities");
    auto fn_split_stroke = find_mod_fn(L"split_text_strokes");
    auto fn_render_unit  = find_mod_fn(L"render_stroke_units");
    int mod_export_count = 0;
    if (g_host.mod_table && g_host.mod_table->functions) {
        for (auto* f = g_host.mod_table->functions; f->name != nullptr; ++f) ++mod_export_count;
    }
    CHECK(mod_export_count == 9 && fn_dispatch && fn_prep_svg && fn_prep_text && fn_prep_shape &&
          fn_file_info && fn_clear && fn_caps && fn_split_stroke && fn_render_unit,
          "Resolved all 9 TextVec script module functions (including split_text_strokes & render_stroke_units)");

    if (fn_caps) {
        g_call = MockModCall{};
        fn_caps(&mp);
        std::printf("  [INFO] Capabilities: shaders=%d msaa=%dx dwrite=%d varfont=%d colr=%d tile=%d\n",
                    g_call.res_table_int["shader_count"], g_call.res_table_int["msaa_samples"],
                    g_call.res_table_int["dwrite_available"], g_call.res_table_int["varfont_available"],
                    g_call.res_table_int["colr_available"], g_call.res_table_int["mtsdf_tile_size"]);
        const int tile_sz = g_call.res_table_int["mtsdf_tile_size"];
        const int exp_slots = (tile_sz > 0) ? ((2048 / tile_sz) * (2048 / tile_sz)) : 0;
        CHECK(g_call.res_table_int["shader_count"] == 8 &&
              g_call.res_table_int["dwrite_available"] == 1 &&
              g_call.res_table_int["colr_available"] == 1 &&
              g_call.res_table_int["atlas_size"] == 2048 &&
              (tile_sz == 32 || tile_sz == 48 || tile_sz == 64) &&
              g_call.res_table_int["atlas_slots"] == exp_slots &&
              g_call.res_table_int["has_hidemenu"] == 1 &&
              g_call.res_table_int["has_file_drop"] == 1,
              "get_capabilities() reports 8 DXBC shaders, DirectWrite=1, COLR=1, dynamic 2048x2048 LRU atlas, hidemenu=1, file_drop=1");
    }

    auto* disp_tok_track = static_cast<FILTER_ITEM_TRACK*>(f_disp->items[0]);

    // Shared 1280x720 HDR FP16 Target & Staging Textures
    const uint32_t kW = 1280, kH = 720;
    ComPtr<ID3D11Texture2D> tex_hdr, stg_hdr;
    {
        D3D11_TEXTURE2D_DESC td{};
        td.Width = kW; td.Height = kH; td.MipLevels = 1; td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        CHECK(SUCCEEDED(raw_dev->CreateTexture2D(&td, nullptr, tex_hdr.GetAddressOf())),
              "Created 1280x720 DXGI_FORMAT_R16G16B16A16_FLOAT HDR target");

        td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        CHECK(SUCCEEDED(raw_dev->CreateTexture2D(&td, nullptr, stg_hdr.GetAddressOf())),
              "Created 1280x720 FP16 readback staging texture");
    }

    auto dispatch_token = [&](int tok, double obj_time, ID3D11Texture2D* dst_tex) -> bool {
        g_active_tex = dst_tex;
        disp_tok_track->value = static_cast<double>(tok);
        SCENE_INFO sc{ static_cast<int>(kW), static_cast<int>(kH), 60, 1, 48000, 0, 0, 0, 1 };
        OBJECT_INFO ob{};
        ob.width = static_cast<int>(kW); ob.height = static_cast<int>(kH);
        ob.time = obj_time; ob.time_total = 10.0;
        FILTER_PROC_VIDEO v{};
        v.scene = &sc; v.object = &ob;
        v.get_image_texture2d = &mock_get_image_texture2d;
        v.set_image_data      = &mock_set_image_data;
        return f_disp->func_proc_video(&v);
    };

    wchar_t tmp_dir[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, tmp_dir);
    std::wstring asset_dir = std::wstring(tmp_dir) + L"TextVec_TestAssets";
    CreateDirectoryW(asset_dir.c_str(), nullptr);

    std::wstring svg_path = asset_dir + L"\\测试_矢量.svg";
    {
        const char* svg_xml =
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
            "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 400 400\" width=\"400\" height=\"400\">\n"
            "  <defs>\n"
            "    <linearGradient id=\"grad1\" x1=\"0%\" y1=\"0%\" x2=\"100%\" y2=\"100%\">\n"
            "      <stop offset=\"0%\" stop-color=\"#38ccff\"/>\n"
            "      <stop offset=\"100%\" stop-color=\"#ff3a88\"/>\n"
            "    </linearGradient>\n"
            "  </defs>\n"
            "  <g transform=\"translate(20, 20)\">\n"
            "    <path d=\"M 40,180 C 40,60 180,40 220,120 Q 260,200 320,140 A 75,75 0 1,1 140,280 Z\" "
            "          fill=\"url(#grad1)\" stroke=\"#ffffff\" stroke-width=\"10\" stroke-linecap=\"round\" stroke-linejoin=\"round\"/>\n"
            "    <circle cx=\"260\" cy=\"250\" r=\"55\" fill=\"#ffd84d\" stroke=\"#112233\" stroke-width=\"8\"/>\n"
            "  </g>\n"
            "</svg>\n";
        CHECK(write_text_w(svg_path, svg_xml), "Wrote UTF-8 Chinese-path SVG (测试_矢量.svg)");

        g_call = MockModCall{};
        g_call.str_arg0 = wide_to_utf8(svg_path);
        fn_file_info(&mp);
        CHECK(g_call.res_table_int["valid"] == 1 &&
              g_call.res_table_int["format"] == 1 &&
              g_call.res_table_int["width"] == 400 &&
              g_call.res_table_int["shapes"] >= 2,
              "get_file_info(测试_矢量.svg) detected valid SVG 400x400 with >= 2 shapes");

        int lit_trim[3] = { 0, 0, 0 };
        const double trims[3] = { 0.0, 50.0, 100.0 };
        for (int ti = 0; ti < 3; ++ti) {
            g_call = MockModCall{};
            g_call.arg0_is_table = true;
            g_call.tbl_num["width"]  = kW;
            g_call.tbl_num["height"] = kH;
            g_call.tbl_str["file_path"] = wide_to_utf8(svg_path);
            g_call.tbl_num["trim_start"] = 0.0;
            g_call.tbl_num["trim_end"]   = trims[ti];
            g_call.tbl_bool["has_trim_end"] = true;
            if (ti == 0) g_call.tbl_bool["trim_end_zero"] = true;
            fn_prep_svg(&mp);
            CHECK(g_call.res_int > 0, "prepare_svg_lottie returned valid token");
            CHECK(dispatch_token(g_call.res_int, 0.0, tex_hdr.Get()), "Dispatched SVG render");

            auto img = readback_fp16(raw_ctx, tex_hdr.Get(), stg_hdr.Get(), kW, kH);
            auto st  = analyze_frame(img);
            lit_trim[ti] = st.lit_pixels;
            std::printf("  [INFO] SVG TrimEnd=%.0f%% -> lit_px=%d opaque_px=%d corner_a=%.4f non_finite=%d\n",
                        trims[ti], st.lit_pixels, st.opaque_px, st.corner_a, st.non_finite);
            CHECK(st.non_finite == 0 && st.corner_a < 0.001f, "SVG frame finite & transparent corner");
        }
        CHECK(lit_trim[0] == 0 && lit_trim[1] > 1000 && lit_trim[2] > lit_trim[1],
              "SVG Trim Paths monotonic growth: lit_px(0%) == 0 < lit_px(50%) < lit_px(100%)");

        EDIT_INFO ei{}; ei.rate = 60; ei.scale = 1; ei.layer = 0; ei.frame = 0;
        EDIT_SECTION es{};
        es.info = &ei;
        es.get_mouse_layer_frame = &mock_get_mouse_lf;
        es.create_object         = &mock_create_object;
        es.set_object_item_value = &mock_set_obj_item;
        es.set_focus_object      = &mock_set_focus;
        g_drop_res = MockDropResult{};
        g_host.file_drop_fn(&es, svg_path.c_str());
        CHECK(g_drop_res.created_effect == L"TextVec SVG & Lottie" &&
              g_drop_res.set_path_utf8 == wide_to_utf8(svg_path) && g_drop_res.focused,
              "File drop handler created 'TextVec SVG & Lottie' object with UTF-8 CJK path");
    }

    std::wstring lottie_path = asset_dir + L"\\动画_测试.json";
    {
        const char* lottie_json =
            "{"
            "\"v\":\"5.9.0\",\"fr\":30,\"ip\":0,\"op\":60,\"w\":512,\"h\":512,"
            "\"layers\":["
            "  {\"ind\":1,\"ty\":3,\"ip\":0,\"op\":60,\"st\":0,"
            "   \"ks\":{\"a\":{\"a\":0,\"k\":[0,0]},\"s\":{\"a\":0,\"k\":[100,100]},\"o\":{\"a\":0,\"k\":100},"
            "           \"p\":{\"a\":1,\"k\":[{\"t\":0,\"s\":[160,256],\"o\":{\"x\":0.42,\"y\":0},\"i\":{\"x\":0.58,\"y\":1}},"
            "                                 {\"t\":30,\"s\":[352,256]}]},"
            "           \"r\":{\"a\":1,\"k\":[{\"t\":0,\"s\":[0],\"o\":{\"x\":0.25,\"y\":0.1},\"i\":{\"x\":0.25,\"y\":1}},"
            "                                 {\"t\":30,\"s\":[90]}]}}},"
            "  {\"ind\":2,\"ty\":4,\"parent\":1,\"ip\":0,\"op\":60,\"st\":0,"
            "   \"ks\":{\"a\":{\"a\":0,\"k\":[0,0]},\"p\":{\"a\":0,\"k\":[0,0]},\"s\":{\"a\":0,\"k\":[100,100]},\"r\":{\"a\":0,\"k\":0},\"o\":{\"a\":0,\"k\":100}},"
            "   \"shapes\":[{"
            "     \"ty\":\"gr\",\"it\":["
            "       {\"ty\":\"rc\",\"p\":{\"a\":0,\"k\":[0,0]},\"s\":{\"a\":0,\"k\":[180,180]},\"r\":{\"a\":0,\"k\":24}},"
            "       {\"ty\":\"tm\",\"s\":{\"a\":0,\"k\":0},\"e\":{\"a\":1,\"k\":[{\"t\":0,\"s\":[25],\"o\":{\"x\":0.33,\"y\":0},\"i\":{\"x\":0.67,\"y\":1}},{\"t\":30,\"s\":[100]}]},\"o\":{\"a\":0,\"k\":0},\"m\":1},"
            "       {\"ty\":\"fl\",\"c\":{\"a\":0,\"k\":[0.2,0.8,1.0,1.0]},\"o\":{\"a\":0,\"k\":90},\"r\":1},"
            "       {\"ty\":\"st\",\"c\":{\"a\":0,\"k\":[1.0,0.4,0.6,1.0]},\"o\":{\"a\":0,\"k\":100},\"w\":{\"a\":0,\"k\":14},\"lc\":2,\"lj\":2},"
            "       {\"ty\":\"tr\",\"a\":{\"a\":0,\"k\":[0,0]},\"p\":{\"a\":0,\"k\":[0,0]},\"s\":{\"a\":0,\"k\":[100,100]},\"r\":{\"a\":0,\"k\":0},\"o\":{\"a\":0,\"k\":100}}"
            "     ]"
            "   }]}"
            "]"
            "}";
        CHECK(write_text_w(lottie_path, lottie_json), "Wrote real Lottie JSON animation (动画_测试.json)");

        g_call = MockModCall{};
        g_call.str_arg0 = wide_to_utf8(lottie_path);
        fn_file_info(&mp);
        CHECK(g_call.res_table_int["valid"] == 1 &&
              g_call.res_table_int["format"] == 2 &&
              g_call.res_table_int["fps"] == 30 &&
              g_call.res_table_int["duration_ms"] == 2000 &&
              g_call.res_table_int["layers"] == 2,
              "get_file_info(动画_测试.json) detected Lottie 512x512 @ 30fps, 2000ms, 2 layers");

        auto render_lottie_at = [&](double t_sec) -> std::vector<Pixel4f> {
            g_call = MockModCall{};
            g_call.arg0_is_table = true;
            g_call.tbl_num["width"]  = kW;
            g_call.tbl_num["height"] = kH;
            g_call.tbl_str["file_path"] = wide_to_utf8(lottie_path);
            g_call.tbl_num["time"]   = t_sec;
            g_call.tbl_num["speed"]  = 1.0;
            fn_prep_svg(&mp);
            dispatch_token(g_call.res_int, t_sec, tex_hdr.Get());
            return readback_fp16(raw_ctx, tex_hdr.Get(), stg_hdr.Get(), kW, kH);
        };

        auto img_t0  = render_lottie_at(0.0);
        auto img_t05 = render_lottie_at(0.5);
        auto st0     = analyze_frame(img_t0);
        auto st05    = analyze_frame(img_t05);
        double diff  = compute_frame_diff(img_t0, img_t05);
        std::printf("  [INFO] Lottie t=0.0s lit=%d | t=0.5s lit=%d | frame_diff=%.5f | non_finite=%d\n",
                    st0.lit_pixels, st05.lit_pixels, diff, st0.non_finite + st05.non_finite);
        CHECK(st0.non_finite == 0 && st05.non_finite == 0 && st0.corner_a < 0.001f && st05.corner_a < 0.001f,
              "Lottie frames finite with transparent corners");
        CHECK(st0.lit_pixels > 500 && st05.lit_pixels > 500 && diff > 0.01,
              "Lottie t=0.0s vs t=0.5s renders distinctly (frame_diff > 0.01)");
    }

    {
        // UTF-8 string: "AviUtl2 矢量✨"
        const std::string text_utf8 = "AviUtl2 \xE7\x9F\xA2\xE9\x87\x8F\xE2\x9C\xA8";

        auto render_text_pure = [&](double wght, double zoom_v) -> FrameStats {
            g_call = MockModCall{};
            g_call.arg0_is_table = true;
            g_call.tbl_num["width"]      = kW;
            g_call.tbl_num["height"]     = kH;
            g_call.tbl_str["text"]       = text_utf8;
            g_call.tbl_str["font"]       = "Segoe UI";
            g_call.tbl_num["weight"]     = wght;
            g_call.tbl_num["font_size"]  = 72.0;
            g_call.tbl_num["zoom"]       = zoom_v;
            g_call.tbl_num["fill_hex"]   = 0xFFFFFF;
            g_call.tbl_num["outline_width"]  = 0.0;
            g_call.tbl_num["glow_radius"]    = 0.0;
            g_call.tbl_num["glow_intensity"] = 0.0;
            g_call.tbl_num["shadow_opacity"] = 0.0;
            fn_prep_text(&mp);
            dispatch_token(g_call.res_int, 0.0, tex_hdr.Get());
            auto img = readback_fp16(raw_ctx, tex_hdr.Get(), stg_hdr.Get(), kW, kH);
            return analyze_frame(img);
        };

        auto st_w400 = render_text_pure(400.0, 1.0);
        auto st_w800 = render_text_pure(800.0, 1.0);
        std::printf("  [INFO] MTSDF Text ('AviUtl2 矢量✨') 1x: W400 lit=%d (opaque=%d) | W800 lit=%d (opaque=%d) | non_finite=%d\n",
                    st_w400.lit_pixels, st_w400.opaque_px, st_w800.lit_pixels, st_w800.opaque_px,
                    st_w400.non_finite + st_w800.non_finite);
        CHECK(st_w400.non_finite == 0 && st_w800.non_finite == 0 && st_w400.corner_a < 0.001f,
              "MTSDF text finite & transparent background");
        CHECK(st_w400.lit_pixels > 2000 && st_w800.lit_pixels > st_w400.lit_pixels,
              "Weight 800 has strictly more filled pixels than Weight 400");

        g_call = MockModCall{};
        g_call.arg0_is_table = true;
        g_call.tbl_num["width"]          = kW;
        g_call.tbl_num["height"]         = kH;
        g_call.tbl_str["text"]           = text_utf8;
        g_call.tbl_str["font"]           = "Segoe UI";
        g_call.tbl_num["weight"]         = 800.0;
        g_call.tbl_num["font_size"]      = 64.0;
        g_call.tbl_num["zoom"]           = 5.0;
        g_call.tbl_num["fill_hex"]       = 0xFFFFFF;
        g_call.tbl_num["hdr_boost"]      = 1.6;
        g_call.tbl_num["outline_width"]  = 3.0;
        g_call.tbl_num["outline_hex1"]   = 0x182438;
        g_call.tbl_num["outline_hex2"]   = 0x38CCFF;
        g_call.tbl_num["bevel"]          = 0.3;
        g_call.tbl_num["glow_radius"]    = 5.0;
        g_call.tbl_num["glow_intensity"] = 1.2;
        g_call.tbl_num["glow_hex"]       = 0x44AAFF;
        g_call.tbl_num["shadow_opacity"] = 0.6;
        g_call.tbl_num["shadow_blur"]    = 6.0;
        g_call.tbl_num["shadow_dx"]      = 6.0;
        g_call.tbl_num["shadow_dy"]      = 8.0;
        fn_prep_text(&mp);

        auto t0 = std::chrono::high_resolution_clock::now();
        CHECK(dispatch_token(g_call.res_int, 0.0, tex_hdr.Get()), "Rendered 5x Zoom Styled MTSDF Typography");
        raw_ctx->Flush();
        auto t1 = std::chrono::high_resolution_clock::now();
        double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();

        auto img_5x = readback_fp16(raw_ctx, tex_hdr.Get(), stg_hdr.Get(), kW, kH);
        auto st_5x  = analyze_frame(img_5x);
        double aa_ratio = static_cast<double>(st_5x.soft_aa_px) / static_cast<double>((std::max)(st_5x.opaque_px, 1));
        std::printf("  [INFO] MTSDF 5x Zoom Styled: lit=%d opaque=%d soft_aa=%d max_hdr=%.2f time=%.2fms\n",
                    st_5x.lit_pixels, st_5x.opaque_px, st_5x.soft_aa_px, st_5x.max_rgb, ms);
        CHECK(st_5x.non_finite == 0 && st_5x.opaque_px > 40000 && st_5x.max_rgb > 1.0f && aa_ratio < 0.75,
              "5x Zoom MTSDF Typography renders razor-sharp HDR edges with zero staircasing");

        g_call = MockModCall{};
        fn_caps(&mp);
        CHECK(g_call.res_table_int["cached_glyphs"] >= 8, "GPU MTSDF Atlas cached all glyphs (>= 8)");
    }

    // [V2-A] SVG 1.1/2 Mastery (<style>, <use>, <clipPath>, <mask>, <text>) + Static Geometry Cache
    {
        auto render_inline_svg = [&](const std::string& xml) -> std::vector<Pixel4f> {
            g_call = MockModCall{};
            g_call.arg0_is_table = true;
            g_call.tbl_num["width"]  = kW;
            g_call.tbl_num["height"] = kH;
            g_call.tbl_str["svg_text"] = xml;
            fn_prep_svg(&mp);
            dispatch_token(g_call.res_int, 0.0, tex_hdr.Get());
            return readback_fp16(raw_ctx, tex_hdr.Get(), stg_hdr.Get(), kW, kH);
        };

        const std::string svg_unclipped =
            "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 400 400\">"
            "<style>.box { fill: #38ccff; } #accent { fill: #ff4488; }</style>"
            "<rect class=\"box\" x=\"40\" y=\"40\" width=\"320\" height=\"320\"/>"
            "</svg>";

        const std::string svg_v2_full =
            "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 400 400\">"
            "<style>"
            "  .box { fill: #38ccff; }"
            "  #dot { fill: #ffd84d; }"
            "  text { fill: #ffffff; }"
            "</style>"
            "<defs>"
            "  <circle id=\"dot\" cx=\"0\" cy=\"0\" r=\"36\"/>"
            "  <clipPath id=\"halfClip\"><rect x=\"40\" y=\"40\" width=\"160\" height=\"320\"/></clipPath>"
            "  <mask id=\"lumMask\"><rect x=\"0\" y=\"0\" width=\"400\" height=\"400\" fill=\"#808080\"/></mask>"
            "</defs>"
            "<rect class=\"box\" x=\"40\" y=\"40\" width=\"320\" height=\"320\" clip-path=\"url(#halfClip)\"/>"
            "<g mask=\"url(#lumMask)\"><use href=\"#dot\" x=\"300\" y=\"120\"/></g>"
            "<text x=\"200\" y=\"330\" font-size=\"48\" text-anchor=\"middle\">SVG2</text>"
            "</svg>";

        auto img_full = render_inline_svg(svg_unclipped);
        auto st_full  = analyze_frame(img_full);

        g_call = MockModCall{}; fn_caps(&mp);
        int tess_before = g_call.res_table_int["svg_tess_count"];
        int hits_before = g_call.res_table_int["svg_cache_hits"];

        auto img_v2_1 = render_inline_svg(svg_v2_full);
        auto img_v2_2 = render_inline_svg(svg_v2_full);
        auto img_v2_3 = render_inline_svg(svg_v2_full);
        auto st_v2    = analyze_frame(img_v2_1);

        g_call = MockModCall{}; fn_caps(&mp);
        int tess_after = g_call.res_table_int["svg_tess_count"];
        int hits_after = g_call.res_table_int["svg_cache_hits"];

        std::printf("  [INFO] SVG2 (<style>/<use>/<clipPath>/<mask>/<text>): unclipped_lit=%d clipped_lit=%d tess_delta=%d cache_hits_delta=%d\n",
                    st_full.lit_pixels, st_v2.lit_pixels, tess_after - tess_before, hits_after - hits_before);
        CHECK(st_v2.non_finite == 0 && st_v2.lit_pixels > 50000 && st_v2.lit_pixels < static_cast<int>(st_full.lit_pixels * 0.72),
              "SVG2 <clipPath> + <mask> + <style> + <use> + <text> renders accurately with stencil clip & luma mask");
        CHECK((tess_after - tess_before) == 1 && (hits_after - hits_before) >= 2,
              "Static SVG hash-keyed geometry + immutable VB/IB cache: 1 tessellation, >= 2 cache hits across 3 identical frames");
    }

    // [V2-B] Lottie Engine Upgrade (Precomp ty=0, Track Mattes tt=1..2, Vector Mask, Repeater rp, Gradient gf/gs)
    std::wstring lottie_v2_path = asset_dir + L"\\lottie_v2_adv.json";
    std::wstring lottie_v2_inv_path = asset_dir + L"\\lottie_v2_inv.json";
    {
        auto make_adv_lottie = [](int tt_mode) -> std::string {
            return std::string(
                "{"
                "\"v\":\"5.9.0\",\"fr\":30,\"ip\":0,\"op\":60,\"w\":512,\"h\":512,"
                "\"assets\":[{"
                "  \"id\":\"comp_sub\",\"w\":512,\"h\":512,"
                "  \"layers\":[{"
                "    \"ind\":10,\"ty\":4,\"ip\":0,\"op\":60,\"st\":0,"
                "    \"ks\":{\"a\":{\"a\":0,\"k\":[0,0]},\"p\":{\"a\":0,\"k\":[256,256]},\"s\":{\"a\":0,\"k\":[100,100]},\"r\":{\"a\":0,\"k\":0},\"o\":{\"a\":0,\"k\":100}},"
                "    \"shapes\":[{\"ty\":\"gr\",\"it\":["
                "      {\"ty\":\"rc\",\"p\":{\"a\":0,\"k\":[-120,0]},\"s\":{\"a\":0,\"k\":[80,180]},\"r\":{\"a\":0,\"k\":10}},"
                "      {\"ty\":\"rp\",\"c\":{\"a\":0,\"k\":4},\"o\":{\"a\":0,\"k\":0},\"m\":1,"
                "       \"tr\":{\"a\":{\"a\":0,\"k\":[0,0]},\"p\":{\"a\":0,\"k\":[80,0]},\"s\":{\"a\":0,\"k\":[100,100]},\"r\":{\"a\":0,\"k\":0},\"so\":{\"a\":0,\"k\":100},\"eo\":{\"a\":0,\"k\":80}}},"
                "      {\"ty\":\"gf\",\"t\":1,\"s\":{\"a\":0,\"k\":[-160,-90]},\"e\":{\"a\":0,\"k\":[160,90]},\"o\":{\"a\":0,\"k\":100},"
                "       \"g\":{\"p\":2,\"k\":{\"a\":0,\"k\":[0,0.2,0.8,1.0,1,1.0,0.3,0.6]}}},"
                "      {\"ty\":\"gs\",\"t\":2,\"s\":{\"a\":0,\"k\":[0,0]},\"e\":{\"a\":0,\"k\":[140,0]},\"o\":{\"a\":0,\"k\":100},\"w\":{\"a\":0,\"k\":6},"
                "       \"g\":{\"p\":2,\"k\":{\"a\":0,\"k\":[0,1,1,1,1,0.4,0.8,1]}}},"
                "      {\"ty\":\"tr\",\"a\":{\"a\":0,\"k\":[0,0]},\"p\":{\"a\":0,\"k\":[0,0]},\"s\":{\"a\":0,\"k\":[100,100]},\"r\":{\"a\":0,\"k\":0},\"o\":{\"a\":0,\"k\":100}}"
                "    ]}]"
                "  }]"
                "}],"
                "\"layers\":["
                "  {\"ind\":1,\"ty\":4,\"td\":1,\"ip\":0,\"op\":60,\"st\":0,"
                "   \"ks\":{\"a\":{\"a\":0,\"k\":[0,0]},\"p\":{\"a\":0,\"k\":[256,256]},\"s\":{\"a\":0,\"k\":[100,100]},\"r\":{\"a\":0,\"k\":0},\"o\":{\"a\":0,\"k\":100}},"
                "   \"shapes\":[{\"ty\":\"gr\",\"it\":["
                "     {\"ty\":\"el\",\"p\":{\"a\":0,\"k\":[0,0]},\"s\":{\"a\":0,\"k\":[260,260]}},"
                "     {\"ty\":\"fl\",\"c\":{\"a\":0,\"k\":[1,1,1,1]},\"o\":{\"a\":0,\"k\":100}},"
                "     {\"ty\":\"tr\",\"a\":{\"a\":0,\"k\":[0,0]},\"p\":{\"a\":0,\"k\":[0,0]},\"s\":{\"a\":0,\"k\":[100,100]},\"r\":{\"a\":0,\"k\":0},\"o\":{\"a\":0,\"k\":100}}"
                "   ]}]},"
                "  {\"ind\":2,\"ty\":0,\"refId\":\"comp_sub\",\"w\":512,\"h\":512,\"tt\":") + std::to_string(tt_mode) +
                ",\"ip\":0,\"op\":60,\"st\":0,"
                "   \"masksProperties\":[{\"mode\":\"s\",\"inv\":false,\"o\":{\"a\":0,\"k\":100},"
                "     \"pt\":{\"a\":0,\"k\":{\"c\":true,\"v\":[[220,220],[292,220],[292,292],[220,292]],\"i\":[[0,0],[0,0],[0,0],[0,0]],\"o\":[[0,0],[0,0],[0,0],[0,0]]}}}],"
                "   \"ks\":{\"a\":{\"a\":0,\"k\":[0,0]},\"p\":{\"a\":0,\"k\":[0,0]},\"s\":{\"a\":0,\"k\":[100,100]},\"r\":{\"a\":0,\"k\":0},\"o\":{\"a\":0,\"k\":100}}}"
                "]"
                "}";
        };
        write_text_w(lottie_v2_path,     make_adv_lottie(1).c_str());
        write_text_w(lottie_v2_inv_path, make_adv_lottie(2).c_str());

        auto render_lfile = [&](const std::wstring& path) -> std::vector<Pixel4f> {
            g_call = MockModCall{};
            g_call.arg0_is_table = true;
            g_call.tbl_num["width"] = kW; g_call.tbl_num["height"] = kH;
            g_call.tbl_str["file_path"] = wide_to_utf8(path);
            fn_prep_svg(&mp);
            dispatch_token(g_call.res_int, 0.2, tex_hdr.Get());
            return readback_fp16(raw_ctx, tex_hdr.Get(), stg_hdr.Get(), kW, kH);
        };
        auto img_tt1 = render_lfile(lottie_v2_path);
        auto img_tt2 = render_lfile(lottie_v2_inv_path);
        auto st_tt1  = analyze_frame(img_tt1);
        auto st_tt2  = analyze_frame(img_tt2);
        double mdiff = compute_frame_diff(img_tt1, img_tt2);
        std::printf("  [INFO] Lottie v2 (Precomp+Repeater+Gradient+Mask+TrackMatte): tt1_lit=%d tt2_lit=%d diff=%.5f non_finite=%d\n",
                    st_tt1.lit_pixels, st_tt2.lit_pixels, mdiff, st_tt1.non_finite + st_tt2.non_finite);
        CHECK(st_tt1.non_finite == 0 && st_tt2.non_finite == 0 && st_tt1.lit_pixels > 5000 && st_tt2.lit_pixels > 5000 && mdiff > 0.01,
              "Lottie v2 Precomp + Track Matte (tt=1 vs tt=2) + Vector Mask + Repeater + Linear/Radial Gradients verified");
    }

    // [V2-C] DirectWrite Vertical CJK, Word-Wrap, Per-Character Animator & 560-Glyph LRU 2048 Atlas
    {
        auto measure_lit_bbox = [&](const std::vector<Pixel4f>& img, int& out_w, int& out_h) {
            int min_x = static_cast<int>(kW), max_x = -1, min_y = static_cast<int>(kH), max_y = -1;
            for (uint32_t y = 0; y < kH; ++y) {
                for (uint32_t x = 0; x < kW; ++x) {
                    if (img[static_cast<size_t>(y) * kW + x].a > 0.25f) {
                        min_x = (std::min)(min_x, static_cast<int>(x));
                        max_x = (std::max)(max_x, static_cast<int>(x));
                        min_y = (std::min)(min_y, static_cast<int>(y));
                        max_y = (std::max)(max_y, static_cast<int>(y));
                    }
                }
            }
            out_w = (max_x >= min_x) ? (max_x - min_x + 1) : 0;
            out_h = (max_y >= min_y) ? (max_y - min_y + 1) : 0;
        };

        // 1. Vertical CJK ("縦書き日本語表示") vs Horizontal
        const std::string cjk_utf8 = "\xE7\xB8\xA6\xE6\x9B\xB8\xE3\x81\x8D\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E\xE8\xA1\xA8\xE7\xA4\xBA";
        auto render_dir = [&](bool vert) -> std::vector<Pixel4f> {
            g_call = MockModCall{};
            g_call.arg0_is_table = true;
            g_call.tbl_num["width"] = kW; g_call.tbl_num["height"] = kH;
            g_call.tbl_str["text"] = cjk_utf8;
            g_call.tbl_str["font"] = "Yu Gothic UI";
            g_call.tbl_num["font_size"] = 56.0;
            g_call.tbl_bool["vertical"] = vert;
            g_call.tbl_num["outline_width"] = 0.0;
            g_call.tbl_num["shadow_opacity"] = 0.0;
            fn_prep_text(&mp);
            dispatch_token(g_call.res_int, 0.0, tex_hdr.Get());
            return readback_fp16(raw_ctx, tex_hdr.Get(), stg_hdr.Get(), kW, kH);
        };
        auto img_h = render_dir(false);
        auto img_v = render_dir(true);
        int hw = 0, hh = 0, vw = 0, vh = 0;
        measure_lit_bbox(img_h, hw, hh);
        measure_lit_bbox(img_v, vw, vh);
        std::printf("  [INFO] CJK Layout: Horizontal bbox=%dx%d | Vertical(Tategaki) bbox=%dx%d\n", hw, hh, vw, vh);
        CHECK(hw > hh * 2 && vh > vw * 2, "DirectWrite Vertical CJK (Tategaki) lays out tall column vs wide horizontal row");

        // 2. Word-Wrap + Per-Character Range Animator
        auto render_anim = [&](double prog) -> std::vector<Pixel4f> {
            g_call = MockModCall{};
            g_call.arg0_is_table = true;
            g_call.tbl_num["width"] = kW; g_call.tbl_num["height"] = kH;
            g_call.tbl_str["text"] = "AviUtl2 Studio WordWrap PerChar Animator";
            g_call.tbl_str["font"] = "Segoe UI";
            g_call.tbl_num["font_size"] = 48.0;
            g_call.tbl_bool["word_wrap"] = true;
            g_call.tbl_num["box_width"] = 360.0;
            g_call.tbl_bool["has_anim_progress"] = true;
            g_call.tbl_num["anim_progress"] = prog;
            g_call.tbl_num["anim_stagger"] = 0.5;
            g_call.tbl_num["anim_offset_y"] = 90.0;
            g_call.tbl_bool["has_anim_scale"] = true;
            g_call.tbl_num["anim_scale"] = 0.5;
            g_call.tbl_num["anim_rotate"] = 25.0;
            g_call.tbl_bool["has_anim_alpha"] = true;
            g_call.tbl_num["anim_alpha"] = 0.2;
            fn_prep_text(&mp);
            dispatch_token(g_call.res_int, 0.0, tex_hdr.Get());
            return readback_fp16(raw_ctx, tex_hdr.Get(), stg_hdr.Get(), kW, kH);
        };
        auto img_a0 = render_anim(0.0);
        auto img_a1 = render_anim(1.0);
        auto st_a0 = analyze_frame(img_a0);
        auto st_a1 = analyze_frame(img_a1);
        double adiff = compute_frame_diff(img_a0, img_a1);
        std::printf("  [INFO] WordWrap + Per-Char Animator: prog0_lit=%d prog1_lit=%d diff=%.5f\n",
                    st_a0.lit_pixels, st_a1.lit_pixels, adiff);
        CHECK(st_a0.non_finite == 0 && st_a1.non_finite == 0 && st_a1.lit_pixels > 5000 && adiff > 0.005,
              "Word-Wrap + Per-Character Animator (offset/scale/rotate/alpha) renders cleanly & distinctly");

        // 3. 560 Unique CJK Glyphs Zero-Thrashing 2048^2 LRU MTSDF Atlas Verification
        g_call = MockModCall{};
        fn_clear(&mp);

        std::string cjk_560;
        cjk_560.reserve(560 * 4);
        for (uint32_t cp = 0x4E00u; cp < 0x4E00u + 560u; ++cp) {
            if (((cp - 0x4E00u) % 28u) == 0u && cp > 0x4E00u) cjk_560.push_back('\n');
            cjk_560.push_back(static_cast<char>(0xE0u | ((cp >> 12) & 0x0Fu)));
            cjk_560.push_back(static_cast<char>(0x80u | ((cp >>  6) & 0x3Fu)));
            cjk_560.push_back(static_cast<char>(0x80u | ( cp        & 0x3Fu)));
        }

        g_call = MockModCall{}; fn_caps(&mp);
        int evicts_0 = g_call.res_table_int["atlas_evictions"];

        auto render_560 = [&]() {
            g_call = MockModCall{};
            g_call.arg0_is_table = true;
            g_call.tbl_num["width"] = kW; g_call.tbl_num["height"] = kH;
            g_call.tbl_str["text"] = cjk_560;
            g_call.tbl_str["font"] = "Yu Gothic UI";
            g_call.tbl_num["font_size"] = 24.0;
            g_call.tbl_num["outline_width"] = 1.5;
            g_call.tbl_num["glow_radius"] = 3.0;
            g_call.tbl_num["glow_intensity"] = 0.8;
            g_call.tbl_num["shadow_opacity"] = 0.5;
            fn_prep_text(&mp);
            dispatch_token(g_call.res_int, 0.0, tex_hdr.Get());
        };
        render_560();
        g_call = MockModCall{}; fn_caps(&mp);
        int glyphs_1 = g_call.res_table_int["cached_glyphs"];
        int bakes_1  = g_call.res_table_int["atlas_bakes"];
        int evicts_1 = g_call.res_table_int["atlas_evictions"];

        render_560();
        g_call = MockModCall{}; fn_caps(&mp);
        int bakes_2  = g_call.res_table_int["atlas_bakes"];
        int evicts_2 = g_call.res_table_int["atlas_evictions"];

        std::printf("  [INFO] 560-Glyph CJK LRU 2048^2 Atlas: cached=%d bakes_f1=%d bakes_f2=%d evictions_delta=%d\n",
                    glyphs_1, bakes_1, bakes_2, evicts_2 - evicts_0);
        CHECK(glyphs_1 >= 512 && (evicts_1 - evicts_0) == 0 && bakes_2 == bakes_1,
              "560+ CJK glyphs fit cleanly in 2048^2 LRU MTSDF Atlas with ZERO evictions and ZERO frame-2 re-bakes");
    }

    {
        // 4A. TextVec Shape Layer on HDR FP16
        void* ud = f_shape->func_create(42);
        CHECK(ud != nullptr, "TextVec Shape Layer func_create(42) allocated userdata");
        g_active_tex = tex_hdr.Get();
        SCENE_INFO sc{ static_cast<int>(kW), static_cast<int>(kH), 60, 1, 48000, 0, 0, 0, 2 };
        OBJECT_INFO ob{};
        ob.width = static_cast<int>(kW); ob.height = static_cast<int>(kH);
        ob.time = 1.25; ob.frame = 75;
        FILTER_PROC_VIDEO v{};
        v.scene = &sc; v.object = &ob; v.userdata = ud;
        v.get_image_texture2d = &mock_get_image_texture2d;
        v.set_image_data      = &mock_set_image_data;
        CHECK(f_shape->func_proc_video(&v), "Direct 'TextVec Shape Layer' rendered cleanly");
        auto st_sh = analyze_frame(readback_fp16(raw_ctx, tex_hdr.Get(), stg_hdr.Get(), kW, kH));
        CHECK(st_sh.non_finite == 0 && st_sh.lit_pixels > 5000 && st_sh.corner_a < 0.001f,
              "Direct Shape Layer output valid, lit, transparent corner, 0 non-finite");
        f_shape->func_destroy(42, ud);

        // 4B. Non-FP16 RGBA8 format validation & blit fallback
        ComPtr<ID3D11Texture2D> tex_rgba8;
        D3D11_TEXTURE2D_DESC td{};
        td.Width = 512; td.Height = 512; td.MipLevels = 1; td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        CHECK(SUCCEEDED(raw_dev->CreateTexture2D(&td, nullptr, tex_rgba8.GetAddressOf())),
              "Created 512x512 RGBA8_UNORM target for format fallback verification");
        g_call = MockModCall{};
        g_call.arg0_is_table = true;
        g_call.tbl_num["width"]  = 512;
        g_call.tbl_num["height"] = 512;
        g_call.tbl_num["shape_type"] = 3; // Ring with Earcut hole!
        fn_prep_shape(&mp);
        CHECK(dispatch_token(g_call.res_int, 0.2, tex_rgba8.Get()),
              "Runtime desc.Format RGBA8_UNORM fallback blit succeeded");
    }

    {
        ComPtr<ID3D11VertexShader> sentinel_vs;
        ComPtr<ID3D11PixelShader>  sentinel_ps;
        ComPtr<ID3D11Buffer>       sentinel_cb;
        ComPtr<ID3D11SamplerState> sentinel_samp;
        ComPtr<ID3D11RenderTargetView> sentinel_rtv;

        raw_dev->CreateVertexShader(g_vec_tri_vs_dxbc, sizeof(g_vec_tri_vs_dxbc), nullptr, sentinel_vs.GetAddressOf());
        raw_dev->CreatePixelShader(g_vec_tri_ps_dxbc,  sizeof(g_vec_tri_ps_dxbc),  nullptr, sentinel_ps.GetAddressOf());
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = 64; bd.Usage = D3D11_USAGE_DEFAULT; bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        raw_dev->CreateBuffer(&bd, nullptr, sentinel_cb.GetAddressOf());
        D3D11_SAMPLER_DESC sd{};
        sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
        raw_dev->CreateSamplerState(&sd, sentinel_samp.GetAddressOf());

        ComPtr<ID3D11Texture2D> sentinel_rt_tex;
        D3D11_TEXTURE2D_DESC rtd{};
        rtd.Width = 64; rtd.Height = 64; rtd.MipLevels = 1; rtd.ArraySize = 1;
        rtd.Format = DXGI_FORMAT_R8G8B8A8_UNORM; rtd.SampleDesc.Count = 1;
        rtd.Usage = D3D11_USAGE_DEFAULT; rtd.BindFlags = D3D11_BIND_RENDER_TARGET;
        raw_dev->CreateTexture2D(&rtd, nullptr, sentinel_rt_tex.GetAddressOf());
        raw_dev->CreateRenderTargetView(sentinel_rt_tex.Get(), nullptr, sentinel_rtv.GetAddressOf());

        ID3D11RenderTargetView* rtv0 = sentinel_rtv.Get();
        ID3D11Buffer* cb0 = sentinel_cb.Get();
        ID3D11SamplerState* smp0 = sentinel_samp.Get();
        D3D11_VIEWPORT vp0{ 3.0f, 7.0f, 51.0f, 49.0f, 0.0f, 1.0f };

        raw_ctx->OMSetRenderTargets(1, &rtv0, nullptr);
        raw_ctx->RSSetViewports(1, &vp0);
        raw_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINELIST);
        raw_ctx->VSSetShader(sentinel_vs.Get(), nullptr, 0);
        raw_ctx->PSSetShader(sentinel_ps.Get(), nullptr, 0);
        raw_ctx->VSSetConstantBuffers(0, 1, &cb0);
        raw_ctx->PSSetSamplers(0, 1, &smp0);

        // Run BOTH ClearCache (triggers ClearState()+Flush() inside StateGuard!) AND MTSDF Compute + Graphics render!
        g_host.clear_cache_fn(nullptr);

        g_call = MockModCall{};
        g_call.arg0_is_table = true;
        g_call.tbl_num["width"]  = kW;
        g_call.tbl_num["height"] = kH;
        g_call.tbl_str["text"]   = "Guard!";
        g_call.tbl_num["weight"] = 700.0;
        fn_prep_text(&mp);
        CHECK(dispatch_token(g_call.res_int, 0.0, tex_hdr.Get()),
              "Dispatched post-clear_cache Compute+Graphics MTSDF render under sentinel state");

        ComPtr<ID3D11VertexShader> got_vs; UINT ci = 0; raw_ctx->VSGetShader(got_vs.GetAddressOf(), nullptr, &ci);
        ComPtr<ID3D11PixelShader>  got_ps; ci = 0;      raw_ctx->PSGetShader(got_ps.GetAddressOf(), nullptr, &ci);
        ComPtr<ID3D11Buffer>       got_cb;              raw_ctx->VSGetConstantBuffers(0, 1, got_cb.GetAddressOf());
        ComPtr<ID3D11SamplerState> got_smp;             raw_ctx->PSGetSamplers(0, 1, got_smp.GetAddressOf());
        ComPtr<ID3D11RenderTargetView> got_rtv;         raw_ctx->OMGetRenderTargets(1, got_rtv.GetAddressOf(), nullptr);
        D3D11_PRIMITIVE_TOPOLOGY got_topo = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
        raw_ctx->IAGetPrimitiveTopology(&got_topo);
        D3D11_VIEWPORT got_vp{}; UINT nvp = 1;
        raw_ctx->RSGetViewports(&nvp, &got_vp);

        CHECK(got_vs.Get() == sentinel_vs.Get() &&
              got_ps.Get() == sentinel_ps.Get() &&
              got_cb.Get() == sentinel_cb.Get() &&
              got_smp.Get() == sentinel_samp.Get() &&
              got_rtv.Get() == sentinel_rtv.Get() &&
              got_topo == D3D11_PRIMITIVE_TOPOLOGY_LINELIST &&
              nvp == 1 && got_vp.TopLeftX == 3.0f && got_vp.Width == 51.0f,
              "D3D11StateGuard restored ALL sentinels (VS/PS/CB/Sampler/RTV/Topology/Viewport) after ClearState()+Flush()+Compute+MSAA");

        raw_ctx->ClearState();
        raw_ctx->Flush();
    }

    // [V3] Native Vector Chinese/Unicode Stroke & Contour Splitter + Per-Unit AA Transformed Renderer
    if (fn_split_stroke && fn_render_unit) {
        auto make_str_arg = [](const std::string& s) {
            MockArg a{}; a.type = PARAM_TYPE::STRING; a.sval = s; return a;
        };
        auto make_num_arg = [](double d) {
            MockArg a{}; a.type = PARAM_TYPE::NUMBER; a.dval = d; a.ival = static_cast<int>(d); return a;
        };
        auto make_bool_arg = [](bool b) {
            MockArg a{}; a.type = PARAM_TYPE::BOOLEAN; a.bval = b; return a;
        };
        auto make_ptr_arg = [](void* ptr) {
            MockArg a{}; a.type = PARAM_TYPE::LIGHTUSERDATA; a.pval = ptr; return a;
        };
        auto make_arr_arg = [](std::vector<double> arr) {
            MockArg a{}; a.type = PARAM_TYPE::TABLE; a.arr_dbl = std::move(arr); return a;
        };

        auto call_split = [&](const std::string& utf8_text, const std::string& font,
                              double fsize, double weight, bool italic, int mode,
                              int& out_count, double& out_tw, double& out_th,
                              bool& out_all_valid_bbox) {
            out_count = 0; out_tw = 0.0; out_th = 0.0; out_all_valid_bbox = true;
            g_call = MockModCall{};
            g_call.pos_args = {
                make_str_arg(utf8_text), make_str_arg(font),
                make_num_arg(fsize), make_num_arg(weight),
                make_bool_arg(italic), make_num_arg(mode)
            };
            fn_split_stroke(&mp);
            auto* meta = g_call.res_meta_funcs;
            void* ud   = g_call.res_meta_ud;
            if (!meta || !ud) { out_all_valid_bbox = false; return; }
            if (g_call.res_doubles.size() >= 2) {
                out_tw = g_call.res_doubles[0];
                out_th = g_call.res_doubles[1];
            }

            auto fn_len = find_meta_fn(meta, "__len");
            auto fn_idx = find_meta_fn(meta, "__index");
            auto fn_gc  = find_meta_fn(meta, "__gc");

            SCRIPT_MODULE_PARAM mp_meta = mp;
            mp_meta.userdata = ud;

            if (fn_len) {
                g_call = MockModCall{};
                fn_len(&mp_meta);
                out_count = g_call.res_int;
            }
            if (fn_idx) {
                int prev_char = 0;
                for (int i = 1; i <= out_count; ++i) {
                    g_call = MockModCall{};
                    g_call.pos_args = { MockArg{}, make_num_arg(i) };
                    fn_idx(&mp_meta);
                    const auto& t = g_call.res_table_dbl;
                    if (t.size() != 10) { out_all_valid_bbox = false; break; }
                    double id = t.at("id"), ci = t.at("char_idx");
                    double cx = t.at("cx"), cy = t.at("cy");
                    double x0 = t.at("min_x"), y0 = t.at("min_y"), x1 = t.at("max_x"), y1 = t.at("max_y");
                    double uw = t.at("w"), uh = t.at("h");
                    if (static_cast<int>(id) != i || ci < prev_char ||
                        uw <= 0.0 || uh <= 0.0 || x1 <= x0 || y1 <= y0 ||
                        cx < x0 - 1e-3 || cx > x1 + 1e-3 || cy < y0 - 1e-3 || cy > y1 + 1e-3) {
                        out_all_valid_bbox = false;
                        break;
                    }
                    prev_char = static_cast<int>(ci);
                }
                // Verify .flat property returns count * 10 doubles
                g_call = MockModCall{};
                g_call.pos_args = { MockArg{}, make_str_arg("flat") };
                fn_idx(&mp_meta);
                if (static_cast<int>(g_call.res_arr_dbl.size()) != out_count * 10) {
                    out_all_valid_bbox = false;
                }
            }
            if (fn_gc) {
                g_call = MockModCall{};
                fn_gc(&mp_meta);
            }
        };

        // UTF-8: "三明十" = \xE4\xB8\x89 \xE6\x98\x8E \xE5\x8D\x81
        const std::string s_sanmingshi = "\xE4\xB8\x89\xE6\x98\x8E\xE5\x8D\x81";
        int cnt_m0 = 0; double tw0 = 0.0, th0 = 0.0; bool valid0 = false;
        call_split(s_sanmingshi, "Microsoft YaHei", 96.0, 400.0, false, 0, cnt_m0, tw0, th0, valid0);
        std::printf("  [INFO] split_text_strokes('三明十', mode=0): units=%d layout=%.1fx%.1f valid_bbox=%d\n",
                    cnt_m0, tw0, th0, valid0 ? 1 : 0);
        CHECK(cnt_m0 >= 5 && valid0 && tw0 > 100.0 && th0 > 40.0,
              "split_text_strokes('三明十', Microsoft YaHei, 96, 400, false, 0) returned >= 5 units with valid bboxes");

        // UTF-8: "十木" = \xE5\x8D\x81 \xE6\x9C\xA8
        const std::string s_shimu = "\xE5\x8D\x81\xE6\x9C\xA8";
        int cnt_sm0 = 0, cnt_sm1 = 0; double tw1 = 0.0, th1 = 0.0; bool valid_sm0 = false, valid_sm1 = false;
        call_split(s_shimu, "Microsoft YaHei", 96.0, 400.0, false, 0, cnt_sm0, tw1, th1, valid_sm0);
        call_split(s_shimu, "Microsoft YaHei", 96.0, 400.0, false, 1, cnt_sm1, tw1, th1, valid_sm1);
        std::printf("  [INFO] split_text_strokes('十木'): mode0_units=%d -> mode1_units=%d valid_bbox=%d\n",
                    cnt_sm0, cnt_sm1, valid_sm1 ? 1 : 0);
        CHECK(cnt_sm1 >= 3 && cnt_sm1 > cnt_sm0 && valid_sm1,
              "split_text_strokes('十木', Microsoft YaHei, 96, 400, false, 1) cleanly sub-split intersecting strokes (>= 3 units)");

        // Verify render_stroke_units into RGBA8 buffer (identity vs transformed + color override + alpha=0)
        const int rw = 512, rh = 256;
        std::vector<uint8_t> rgba_id(static_cast<size_t>(rw) * rh * 4, 0xCC);
        std::vector<uint8_t> rgba_xf(static_cast<size_t>(rw) * rh * 4, 0xCC);
        std::vector<uint8_t> rgba_zero(static_cast<size_t>(rw) * rh * 4, 0xCC);

        auto call_render = [&](std::vector<uint8_t>& buf, const std::string& txt, int mode,
                               const std::vector<double>& flat_xforms) -> bool {
            g_call = MockModCall{};
            g_call.pos_args = {
                make_ptr_arg(buf.data()), make_num_arg(rw), make_num_arg(rh),
                make_str_arg(txt), make_str_arg("Microsoft YaHei"),
                make_num_arg(96.0), make_num_arg(400.0), make_bool_arg(false), make_num_arg(mode),
                make_num_arg(255.0), make_num_arg(255.0), make_num_arg(255.0),
                make_arr_arg(flat_xforms)
            };
            fn_render_unit(&mp);
            return g_call.res_bool;
        };

        CHECK(call_render(rgba_id, s_sanmingshi, 0, {}), "render_stroke_units('三明十', identity) returned true");

        int id_opaque = 0, id_aa = 0;
        for (size_t i = 0; i < static_cast<size_t>(rw) * rh; ++i) {
            uint8_t a = rgba_id[i * 4 + 3];
            if (a >= 250) ++id_opaque;
            else if (a > 5 && a < 250) ++id_aa;
        }
        bool corner_clear = (rgba_id[0] == 0 && rgba_id[1] == 0 && rgba_id[2] == 0 && rgba_id[3] == 0);
        std::printf("  [INFO] render_stroke_units identity: opaque_px=%d aa_edge_px=%d corner_clear=%d\n",
                    id_opaque, id_aa, corner_clear ? 1 : 0);
        CHECK(corner_clear && id_opaque > 1500 && id_aa > 200,
              "render_stroke_units produced crisp AA RGBA8 pixels with transparent corner");

        // Per-unit transformed render: shift, rotate, Puyopuyo squash/stretch (sx, sy), partial alpha, RGB override
        std::vector<double> xforms;
        for (int i = 0; i < cnt_m0; ++i) {
            double dx = (i - cnt_m0 * 0.5) * 18.0;
            double dy = ((i & 1) ? -22.0 : 22.0);
            double rot = (i - 2) * 14.0;
            double sx = 1.30;
            double sy = 0.75;
            double alpha = (i == 0) ? 0.5 : 1.0;
            double ur = (i == 0) ? 255.0 : -1.0;
            double ug = (i == 0) ? 40.0  : -1.0;
            double ub = (i == 0) ? 120.0 : -1.0;
            xforms.insert(xforms.end(), { dx, dy, rot, sx, sy, alpha, ur, ug, ub });
        }
        CHECK(call_render(rgba_xf, s_sanmingshi, 0, xforms), "render_stroke_units('三明十', per-unit transforms) returned true");

        int xf_diff_px = 0, xf_pink_px = 0;
        for (size_t i = 0; i < static_cast<size_t>(rw) * rh; ++i) {
            const uint8_t* a = &rgba_id[i * 4];
            const uint8_t* b = &rgba_xf[i * 4];
            if (std::abs(int(a[0]) - int(b[0])) + std::abs(int(a[1]) - int(b[1])) +
                std::abs(int(a[2]) - int(b[2])) + std::abs(int(a[3]) - int(b[3])) > 32) {
                ++xf_diff_px;
            }
            if (b[3] > 60 && b[0] > 200 && b[1] < 80 && b[2] > 80) {
                ++xf_pink_px;
            }
        }
        std::printf("  [INFO] render_stroke_units transformed: diff_px=%d color_override_px=%d\n",
                    xf_diff_px, xf_pink_px);
        CHECK(xf_diff_px > 1000 && xf_pink_px > 50,
              "render_stroke_units accurately responded to per-unit (dx, dy, rot_deg, sx, sy, alpha, rgb)");

        // All-zero alpha test
        std::vector<double> zero_xforms;
        for (int i = 0; i < cnt_m0; ++i) {
            zero_xforms.insert(zero_xforms.end(), { 0, 0, 0, 1, 1, 0.0, -1, -1, -1 });
        }
        CHECK(call_render(rgba_zero, s_sanmingshi, 0, zero_xforms), "render_stroke_units(alpha=0) returned true");
        int zero_lit = 0;
        for (size_t i = 0; i < static_cast<size_t>(rw) * rh; ++i) {
            if (rgba_zero[i * 4 + 3] > 0) ++zero_lit;
        }
        CHECK(zero_lit == 0, "render_stroke_units with alpha=0 produced 0 visible pixels");

        // Mode 1 render check
        std::vector<uint8_t> rgba_m1(static_cast<size_t>(rw) * rh * 4, 0);
        CHECK(call_render(rgba_m1, s_shimu, 1, {}), "render_stroke_units('十木', mode=1) returned true");
        int m1_lit = 0;
        for (size_t i = 0; i < static_cast<size_t>(rw) * rh; ++i) {
            if (rgba_m1[i * 4 + 3] > 128) ++m1_lit;
        }
        CHECK(m1_lit > 1000, "render_stroke_units('十木', mode=1) rendered > 1000 lit pixels");

        // Verify stroke LRU cache populated before clear_cache
        g_call = MockModCall{};
        fn_caps(&mp);
        CHECK(g_call.res_table_int["cached_stroke_splits"] >= 3,
              "Stroke split LRU cache holds >= 3 decompositions before clear_cache()");

        // Regression: empty text, whitespace-only text, and extreme/NaN transforms in render_stroke_units
        {
            int cnt_empty = -1, cnt_ws = -1;
            double tw_e = 0.0, th_e = 0.0;
            bool v_e = false, v_ws = false;
            call_split("", "Microsoft YaHei", 96.0, 400.0, false, 0, cnt_empty, tw_e, th_e, v_e);
            call_split("   ", "Microsoft YaHei", 96.0, 400.0, false, 0, cnt_ws, tw_e, th_e, v_ws);
            CHECK(cnt_empty == 0 && cnt_ws == 0,
                  "split_text_strokes handles empty and whitespace-only strings cleanly (0 units)");

            std::vector<uint8_t> rgba_bad(static_cast<size_t>(rw) * rh * 4, 0x77);
            const double qnan = std::numeric_limits<double>::quiet_NaN();
            std::vector<double> bad_xforms = {
                1.0e12, -1.0e12, qnan, qnan, 1.0e9, 1.0, 0.0, 0.0, 0.0
            };
            CHECK(call_render(rgba_bad, s_sanmingshi, 0, bad_xforms),
                  "render_stroke_units survives extreme/NaN unit transforms without overflow or crash");
        }
    }

    // [V4] Audit Regressions: Explicit Pure-Black (0x000000), Empty Text, Malformed SVG/Lottie, Nested Masks & Repeaters
    {
        // 1. Explicit pure-black fill_hex=0 + has_fill_hex=1 in prepare_mtsdf_text
        g_call = MockModCall{};
        g_call.arg0_is_table = true;
        g_call.tbl_num["width"]        = kW;
        g_call.tbl_num["height"]       = kH;
        g_call.tbl_str["text"]         = "BLACK";
        g_call.tbl_str["font"]         = "Segoe UI";
        g_call.tbl_num["font_size"]    = 96.0;
        g_call.tbl_num["fill_hex"]     = 0.0;
        g_call.tbl_num["has_fill_hex"] = 1.0;
        g_call.tbl_num["outline_width"]  = 0.0;
        g_call.tbl_num["glow_radius"]    = 0.0;
        g_call.tbl_num["glow_intensity"] = 0.0;
        g_call.tbl_num["shadow_opacity"] = 0.0;
        fn_prep_text(&mp);
        CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, 0.0, tex_hdr.Get()),
              "Rendered explicit pure-black MTSDF text (fill_hex=0, has_fill_hex=1)");
        auto img_blk_txt = readback_fp16(raw_ctx, tex_hdr.Get(), stg_hdr.Get(), kW, kH);
        auto st_blk_txt  = analyze_frame(img_blk_txt);
        CHECK(st_blk_txt.non_finite == 0 && st_blk_txt.opaque_px > 1000 && st_blk_txt.max_rgb < 0.01f,
              "Pure-black MTSDF text preserved RGB==0 instead of falling back to white");

        // 2. Explicit pure-black fill_hex1=0 + has_fill_hex1=1 in prepare_shape
        g_call = MockModCall{};
        g_call.arg0_is_table = true;
        g_call.tbl_num["width"]         = kW;
        g_call.tbl_num["height"]        = kH;
        g_call.tbl_num["shape_type"]    = 0.0;
        g_call.tbl_num["fill_mode"]     = 0.0;
        g_call.tbl_num["fill_hex1"]     = 0.0;
        g_call.tbl_num["has_fill_hex1"] = 1.0;
        g_call.tbl_num["stroke_width"]  = 0.0;
        fn_prep_shape(&mp);
        CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, 0.0, tex_hdr.Get()),
              "Rendered explicit pure-black Shape Layer (fill_hex1=0, has_fill_hex1=1)");
        auto img_blk_sh = readback_fp16(raw_ctx, tex_hdr.Get(), stg_hdr.Get(), kW, kH);
        auto st_blk_sh  = analyze_frame(img_blk_sh);
        CHECK(st_blk_sh.non_finite == 0 && st_blk_sh.lit_pixels > 5000 && st_blk_sh.max_rgb < 0.01f,
              "Pure-black Shape Layer preserved RGB==0 instead of default blue");

        // 3. Explicit empty text="" in prepare_mtsdf_text must render 0 lit pixels (not default placeholder)
        g_call = MockModCall{};
        g_call.arg0_is_table = true;
        g_call.tbl_num["width"]  = kW;
        g_call.tbl_num["height"] = kH;
        g_call.tbl_str["text"]   = "";
        fn_prep_text(&mp);
        CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, 0.0, tex_hdr.Get()),
              "Rendered explicit empty string text=\"\" cleanly");
        auto st_empty_txt = analyze_frame(readback_fp16(raw_ctx, tex_hdr.Get(), stg_hdr.Get(), kW, kH));
        CHECK(st_empty_txt.non_finite == 0 && st_empty_txt.lit_pixels == 0,
              "Explicit empty text=\"\" produced 0 lit pixels (did not render default placeholder)");

        // 4. SVG edge cases: rgb(r g b / 50%), large-radius arc, skewX(90), malformed entities, >4 nested masks
        const std::string svg_edge =
            "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 400 400\">"
            "<defs>"
            "  <mask id=\"m1\"><rect width=\"400\" height=\"400\" fill=\"white\"/></mask>"
            "  <mask id=\"m2\"><rect width=\"400\" height=\"400\" fill=\"white\"/></mask>"
            "  <mask id=\"m3\"><rect width=\"400\" height=\"400\" fill=\"white\"/></mask>"
            "  <mask id=\"m4\"><rect width=\"400\" height=\"400\" fill=\"white\"/></mask>"
            "  <mask id=\"m5\"><rect width=\"400\" height=\"400\" fill=\"white\"/></mask>"
            "</defs>"
            "<g mask=\"url(#m1)\"><g mask=\"url(#m2)\"><g mask=\"url(#m3)\"><g mask=\"url(#m4)\"><g mask=\"url(#m5)\">"
            "  <rect x=\"40\" y=\"40\" width=\"200\" height=\"200\" fill=\"rgb(255 0 0 / 50%)\"/>"
            "  <path d=\"M 50,50 A 1000000,1000000 0 0,1 350,350 L 50,350 Z\" fill=\"#22aa44\"/>"
            "  <rect x=\"10\" y=\"10\" width=\"20\" height=\"20\" transform=\"skewX(90)\" fill=\"#ffffff\"/>"
            "  <text x=\"100\" y=\"200\" font-size=\"24\">&#xD800;&#x100000001;&#x12ZZ;OK</text>"
            "</g></g></g></g></g>"
            "</svg>";
        g_call = MockModCall{};
        g_call.arg0_is_table = true;
        g_call.tbl_num["width"]    = kW;
        g_call.tbl_num["height"]   = kH;
        g_call.tbl_str["svg_text"] = svg_edge;
        fn_prep_svg(&mp);
        CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, 0.0, tex_hdr.Get()),
              "Rendered SVG with 5x nested masks, huge arc radius, skewX(90), alpha %, and malformed entities");
        auto st_svg_edge = analyze_frame(readback_fp16(raw_ctx, tex_hdr.Get(), stg_hdr.Get(), kW, kH));
        CHECK(st_svg_edge.non_finite == 0 && st_svg_edge.lit_pixels > 5000,
              "Edge-case SVG produced valid finite pixels without exceeding GPU mask depth");

        // 5. Malformed Lottie JSON (trailing garbage / -nan) must be rejected; nested repeaters must be bounded
        std::wstring bad_lottie_1 = asset_dir + L"\\bad_trailing.json";
        std::wstring bad_lottie_2 = asset_dir + L"\\bad_nan.json";
        std::wstring rep_lottie   = asset_dir + L"\\nested_repeater.json";
        write_text_w(bad_lottie_1, "{\"layers\":[]} trailing_garbage");
        write_text_w(bad_lottie_2, "{\"w\":-nan,\"layers\":[{\"ind\":1,\"ty\":4,\"ip\":0,\"op\":10,\"shapes\":[]}]}");
        write_text_w(rep_lottie,
            "{\"fr\":30,\"ip\":0,\"op\":60,\"w\":512,\"h\":512,\"layers\":[{\"ind\":1,\"ty\":4,\"ip\":0,\"op\":60,"
            "\"ks\":{\"a\":{\"a\":0,\"k\":[0,0]},\"p\":{\"a\":0,\"k\":[256,256]},\"s\":{\"a\":0,\"k\":[100,100]},\"r\":{\"a\":0,\"k\":0},\"o\":{\"a\":0,\"k\":100}},"
            "\"shapes\":[{\"ty\":\"gr\",\"it\":["
            "  {\"ty\":\"rc\",\"p\":{\"a\":0,\"k\":[0,0]},\"s\":{\"a\":0,\"k\":[40,40]},\"r\":{\"a\":0,\"k\":4}},"
            "  {\"ty\":\"rp\",\"c\":{\"a\":0,\"k\":100},\"o\":{\"a\":0,\"k\":0},\"m\":1,\"tr\":{\"p\":{\"a\":0,\"k\":[1,0]},\"s\":{\"a\":0,\"k\":[100,100]},\"r\":{\"a\":0,\"k\":0},\"so\":{\"a\":0,\"k\":100},\"eo\":{\"a\":0,\"k\":100}}},"
            "  {\"ty\":\"rp\",\"c\":{\"a\":0,\"k\":100},\"o\":{\"a\":0,\"k\":0},\"m\":1,\"tr\":{\"p\":{\"a\":0,\"k\":[0,1]},\"s\":{\"a\":0,\"k\":[100,100]},\"r\":{\"a\":0,\"k\":0},\"so\":{\"a\":0,\"k\":100},\"eo\":{\"a\":0,\"k\":100}}},"
            "  {\"ty\":\"fl\",\"c\":{\"a\":0,\"k\":[0.2,0.8,1.0,1.0]},\"o\":{\"a\":0,\"k\":100}},"
            "  {\"ty\":\"tr\",\"a\":{\"a\":0,\"k\":[0,0]},\"p\":{\"a\":0,\"k\":[0,0]},\"s\":{\"a\":0,\"k\":[100,100]},\"r\":{\"a\":0,\"k\":0},\"o\":{\"a\":0,\"k\":100}}"
            "]}]}]}");

        g_call = MockModCall{};
        g_call.str_arg0 = wide_to_utf8(bad_lottie_1);
        fn_file_info(&mp);
        CHECK(g_call.res_table_int["valid"] == 0, "Malformed Lottie with trailing garbage rejected (valid == 0)");

        g_call = MockModCall{};
        g_call.str_arg0 = wide_to_utf8(bad_lottie_2);
        fn_file_info(&mp);
        CHECK(g_call.res_table_int["valid"] == 0, "Malformed Lottie with -nan token rejected (valid == 0)");

        g_call = MockModCall{};
        g_call.arg0_is_table = true;
        g_call.tbl_num["width"]     = kW;
        g_call.tbl_num["height"]    = kH;
        g_call.tbl_str["file_path"] = wide_to_utf8(rep_lottie);
        fn_prep_svg(&mp);
        CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, 0.0, tex_hdr.Get()),
              "Lottie nested 100x100 repeaters capped cleanly without OOM");
        auto st_rep = analyze_frame(readback_fp16(raw_ctx, tex_hdr.Get(), stg_hdr.Get(), kW, kH));
        CHECK(st_rep.non_finite == 0 && st_rep.lit_pixels > 1000,
              "Bounded nested-repeater Lottie rendered finite pixels");

        DeleteFileW(bad_lottie_1.c_str());
        DeleteFileW(bad_lottie_2.c_str());
        DeleteFileW(rep_lottie.c_str());
    }

    // Control Center Runtime Settings Wiring (enabled, glyph_cache_max, stroke_precision, mtsdf_size 32/48/64px)
    {
        auto ctrl = reinterpret_cast<aul2box_ctrl::PluginControlFn>(GetProcAddress(hmod, "Aul2Box_PluginControl"));
        auto fn_init_cfg = reinterpret_cast<void (*)(CONFIG_HANDLE*)>(GetProcAddress(hmod, "InitializeConfig"));
        CHECK(ctrl && fn_init_cfg, "TextVec exposes Aul2Box_PluginControl and InitializeConfig");
        if (ctrl && fn_init_cfg) {
            wchar_t tmp_root[MAX_PATH] = {};
            GetTempPathW(MAX_PATH, tmp_root);
            std::wstring cfg_dir = std::wstring(tmp_root) + L"TextVec_CtrlTest_" + std::to_wstring(GetCurrentProcessId());
            CreateDirectoryW(cfg_dir.c_str(), nullptr);
            CONFIG_HANDLE mock_cfg{};
            mock_cfg.app_data_path = cfg_dir.c_str();
            fn_init_cfg(&mock_cfg);
            aul2box_ctrl::set_app_data_path(cfg_dir.c_str());

            const int sizes[3] = { 32, 64, 48 };
            const int idxs[3]  = { 0, 2, 1 };
            for (int k = 0; k < 3; ++k) {
                aul2box_ctrl::write_setting(aul2box_ctrl::kPluginTextVec, 1, 256);     // glyph_cache_max = 256
                aul2box_ctrl::write_setting(aul2box_ctrl::kPluginTextVec, 2, k);       // stroke_precision = 0/1/2
                aul2box_ctrl::write_setting(aul2box_ctrl::kPluginTextVec, 3, idxs[k]); // mtsdf_size = 32/64/48
                CHECK(ctrl(aul2box_ctrl::kCtrlReloadSettings, 0, nullptr, 0), "TextVec reloaded MTSDF/cache/precision settings");

                g_call = MockModCall{};
                fn_caps(&mp);
                const int exp_slots = (2048 / sizes[k]) * (2048 / sizes[k]);
                CHECK(g_call.res_table_int["mtsdf_tile_size"] == sizes[k] &&
                      g_call.res_table_int["atlas_slots"] == exp_slots &&
                      g_call.res_table_int["cached_glyphs"] == 0,
                      "TextVec flushed atlas & reported live mtsdf_tile_size and atlas_slots on tile switch");

                g_call = MockModCall{};
                g_call.arg0_is_table = true;
                g_call.tbl_num["width"]     = kW;
                g_call.tbl_num["height"]    = kH;
                g_call.tbl_str["text"]      = "MTSDF Tile Switch 32/48/64";
                g_call.tbl_str["font"]      = "Segoe UI";
                g_call.tbl_num["font_size"] = 64.0;
                fn_prep_text(&mp);
                CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, 0.0, tex_hdr.Get()),
                      "Rendered MTSDF text cleanly after dynamic tile size switch");
                auto img = readback_fp16(raw_ctx, tex_hdr.Get(), stg_hdr.Get(), kW, kH);
                auto st = analyze_frame(img);
                CHECK(st.non_finite == 0 && st.lit_pixels > 500,
                      "Dynamic MTSDF tile render produced finite, crisp glyphs");
            }

            // Disabled state: dispatch marks receipt unavailable
            CHECK(ctrl(aul2box_ctrl::kCtrlSetEnabled, 0, nullptr, 0), "TextVec disabled via Control Center");
            g_call = MockModCall{};
            g_call.arg0_is_table = true;
            g_call.tbl_num["width"]  = kW;
            g_call.tbl_num["height"] = kH;
            g_call.tbl_str["text"]   = "Disabled Test";
            fn_prep_text(&mp);
            const int dis_tok = g_call.res_int;
            CHECK(dis_tok > 0 && dispatch_token(dis_tok, 0.0, tex_hdr.Get()), "Disabled TextVec dispatch returned cleanly");
            g_call = MockModCall{};
            MockArg tok_arg{};
            tok_arg.type = PARAM_TYPE::NUMBER;
            tok_arg.ival = dis_tok;
            tok_arg.dval = static_cast<double>(dis_tok);
            g_call.pos_args.push_back(tok_arg);
            fn_dispatch(&mp);
            CHECK(g_call.res_int == aul2_dispatch::unavailable,
                  "Disabled TextVec explicitly marked dispatch receipt unavailable");
            CHECK(ctrl(aul2box_ctrl::kCtrlSetEnabled, 1, nullptr, 0), "TextVec re-enabled cleanly");

            DeleteFileW((cfg_dir + L"\\Aul2Box\\settings.ini").c_str());
            RemoveDirectoryW((cfg_dir + L"\\Aul2Box").c_str());
            RemoveDirectoryW(cfg_dir.c_str());
        }
    }

    g_call = MockModCall{};
    fn_clear(&mp);
    CHECK(g_call.res_bool, "TextVec.clear_cache() returned true");

    g_call = MockModCall{};
    fn_caps(&mp);
    CHECK(g_call.res_table_int["cached_stroke_splits"] == 0,
          "TextVec.clear_cache() freed all cached stroke decompositions (cached_stroke_splits == 0)");

    fn_uninit();
    FreeLibrary(hmod);

    tex_hdr.Reset();
    stg_hdr.Reset();
    raw_ctx->ClearState();
    raw_ctx->Flush();

    if (info_queue) {
        UINT64 msg_cnt = info_queue->GetNumStoredMessages();
        int err_warn = 0;
        for (UINT64 i = 0; i < msg_cnt; ++i) {
            SIZE_T len = 0;
            info_queue->GetMessage(i, nullptr, &len);
            if (len == 0) continue;
            std::vector<uint8_t> buf(len);
            auto* m = reinterpret_cast<D3D11_MESSAGE*>(buf.data());
            if (SUCCEEDED(info_queue->GetMessage(i, m, &len))) {
                if (m->Severity == D3D11_MESSAGE_SEVERITY_CORRUPTION ||
                    m->Severity == D3D11_MESSAGE_SEVERITY_ERROR ||
                    m->Severity == D3D11_MESSAGE_SEVERITY_WARNING) {
                    ++err_warn;
                    std::printf("  [D3D11 DEBUG] Sev=%d ID=%d: %s\n",
                                static_cast<int>(m->Severity), static_cast<int>(m->ID), m->pDescription);
                }
            }
        }
        CHECK(err_warn == 0, "D3D11 Debug Layer reported 0 errors & 0 warnings");
        info_queue.Reset();
    }

    DeleteFileW(svg_path.c_str());
    DeleteFileW(lottie_path.c_str());
    DeleteFileW(lottie_v2_path.c_str());
    DeleteFileW(lottie_v2_inv_path.c_str());
    RemoveDirectoryW(asset_dir.c_str());

    ULONG ctx_rc = raw_ctx->Release();
    ULONG dev_rc = raw_dev->Release();
    std::printf("  [INFO] Final COM Refcounts: ctx_rc=%lu, dev_rc=%lu\n", ctx_rc, dev_rc);
    CHECK(ctx_rc == 0 && dev_rc == 0, "ZERO COM LEAKS (ctx_rc == 0 && dev_rc == 0)");

    std::printf("\n=== TextVec Verification Summary: %d failures ===\n", g_failures);
    return (g_failures == 0) ? 0 : 1;
}
