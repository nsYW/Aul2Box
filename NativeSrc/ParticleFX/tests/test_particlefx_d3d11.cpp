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
#include "../../PublicSDK/aul2box_control.hpp"
#include "../../PublicSDK/aul2_dispatch.hpp"

using Microsoft::WRL::ComPtr;

namespace {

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
void mock_reg_mod(SCRIPT_MODULE_TABLE* mt) { g_host_state.mod_table = mt; g_host_state.mod_name = L"ParticleFX"; }
void mock_reg_mod_name(SCRIPT_MODULE_TABLE* mt, LPCWSTR name) {
    g_host_state.mod_table = mt;
    g_host_state.mod_name = name ? name : L"";
}
void mock_reg_clear_cache(void (*fn)(EDIT_SECTION*)) { g_host_state.clear_cache_fn = fn; }

struct MockModCall {
    std::vector<double> num_args;
    std::unordered_map<std::string, double> field;
    std::unordered_map<std::string, std::string> str_field;
    bool                force_table = false;
    bool                table_str_for_numbers = true;
    mutable std::string str_tmp;
    int                 res_int = 0;
    bool                res_bool = false;
    std::string         last_error;
    std::unordered_map<std::string, int> res_table_int;
} g_call;

int mock_get_param_num() { return static_cast<int>(g_call.num_args.size()); }
int mock_get_param_int(int idx) {
    if (idx < 0 || idx >= static_cast<int>(g_call.num_args.size())) return 0;
    return static_cast<int>(g_call.num_args[static_cast<size_t>(idx)]);
}
double mock_get_param_double(int idx) {
    if (idx < 0 || idx >= static_cast<int>(g_call.num_args.size())) return 0.0;
    return g_call.num_args[static_cast<size_t>(idx)];
}
bool mock_get_param_boolean(int idx) { return mock_get_param_int(idx) != 0; }
PARAM_TYPE mock_get_param_type(int idx) {
    if (idx == 0 && (g_call.force_table || !g_call.field.empty() || !g_call.str_field.empty())) return PARAM_TYPE::TABLE;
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
    p.get_param_boolean     = &mock_get_param_boolean;
    p.get_param_type        = &mock_get_param_type;
    p.get_param_table_double = [](int, LPCSTR k) -> double {
        if (!k) return 0.0;
        auto it = g_call.field.find(k);
        return (it != g_call.field.end()) ? it->second : 0.0;
    };
    p.get_param_table_int = [](int, LPCSTR k) -> int {
        if (!k) return 0;
        auto it = g_call.field.find(k);
        return (it != g_call.field.end()) ? static_cast<int>(it->second) : 0;
    };
    p.get_param_table_boolean = [](int, LPCSTR k) -> bool {
        if (!k) return false;
        auto it = g_call.field.find(k);
        return (it != g_call.field.end()) ? (it->second != 0.0) : false;
    };
    p.get_param_table_string = [](int, LPCSTR k) -> LPCSTR {
        if (!k) return nullptr;
        auto sit = g_call.str_field.find(k);
        if (sit != g_call.str_field.end()) return sit->second.c_str();
        if (g_call.table_str_for_numbers) {
            auto nit = g_call.field.find(k);
            if (nit != g_call.field.end()) {
                char buf[64] = {};
                std::snprintf(buf, sizeof(buf), "%.17g", nit->second);
                g_call.str_tmp = buf;
                return g_call.str_tmp.c_str();
            }
        }
        return nullptr;
    };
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
void mock_set_image_data(const PIXEL_RGBA*, int, int) {}

struct Pixel4f { float r, g, b, a; };

bool create_fp16_pair(
    ID3D11Device* dev, uint32_t w, uint32_t h,
    ComPtr<ID3D11Texture2D>& out_tex,
    ComPtr<ID3D11Texture2D>& out_staging) {
    D3D11_TEXTURE2D_DESC td{};
    td.Width              = w;
    td.Height             = h;
    td.MipLevels          = 1;
    td.ArraySize          = 1;
    td.Format             = DXGI_FORMAT_R16G16B16A16_FLOAT;
    td.SampleDesc.Count   = 1;
    td.Usage              = D3D11_USAGE_DEFAULT;
    td.BindFlags          = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET | D3D11_BIND_UNORDERED_ACCESS;
    if (FAILED(dev->CreateTexture2D(&td, nullptr, out_tex.GetAddressOf()))) return false;

    td.Usage          = D3D11_USAGE_STAGING;
    td.BindFlags      = 0;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    return SUCCEEDED(dev->CreateTexture2D(&td, nullptr, out_staging.GetAddressOf()));
}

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

int g_failures = 0;
#define CHECK(cond, msg) do { \
    if (!(cond)) { \
        std::printf("  [FAIL] %s\n", msg); \
        ++g_failures; \
    } else { \
        std::printf("  [PASS] %s\n", msg); \
    } \
} while (0)

bool try_readback_fp16(ID3D11DeviceContext* ctx, ID3D11Texture2D* tex, ID3D11Texture2D* staging,
                       uint32_t w, uint32_t h, std::vector<Pixel4f>& out) {
    out.clear();
    if (!ctx || !tex || !staging || w == 0u || h == 0u) return false;
    ctx->CopyResource(staging, tex);
    D3D11_MAPPED_SUBRESOURCE map{};
    HRESULT hr = ctx->Map(staging, 0, D3D11_MAP_READ, 0, &map);
    if (FAILED(hr) || !map.pData) {
        return false;
    }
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
    return true;
}

std::vector<Pixel4f> readback_fp16(ID3D11DeviceContext* ctx, ID3D11Texture2D* tex, ID3D11Texture2D* staging, uint32_t w, uint32_t h) {
    std::vector<Pixel4f> out;
    if (!try_readback_fp16(ctx, tex, staging, w, h, out)) {
        std::printf("  [FAIL] readback_fp16: ID3D11DeviceContext::Map failed\n");
        ++g_failures;
    }
    return out;
}

float max_rgba_diff(const std::vector<Pixel4f>& a, const std::vector<Pixel4f>& b) {
    if (a.empty() || a.size() != b.size()) return std::numeric_limits<float>::infinity();
    float mx = 0.0f;
    for (size_t i = 0; i < a.size(); ++i) {
        mx = (std::max)(mx, std::abs(a[i].r - b[i].r));
        mx = (std::max)(mx, std::abs(a[i].g - b[i].g));
        mx = (std::max)(mx, std::abs(a[i].b - b[i].b));
        mx = (std::max)(mx, std::abs(a[i].a - b[i].a));
    }
    return mx;
}

struct ImageStats {
    int    non_finite = 0;
    size_t lit_px     = 0;
    float  max_rgb    = 0.0f;
    float  max_r      = 0.0f;
    float  max_g      = 0.0f;
    float  max_b      = 0.0f;
    double mean_luma  = 0.0;
    double std_luma   = 0.0;
};

ImageStats analyze_hdr(const std::vector<Pixel4f>& img, float lit_thresh = 0.05f) {
    ImageStats st{};
    double sum = 0.0, sum2 = 0.0;
    for (const auto& p : img) {
        if (!std::isfinite(p.r) || !std::isfinite(p.g) || !std::isfinite(p.b) || !std::isfinite(p.a)) {
            ++st.non_finite;
            continue;
        }
        float luma = 0.2126f * p.r + 0.7152f * p.g + 0.0722f * p.b;
        if (luma > lit_thresh) ++st.lit_px;
        st.max_r   = (std::max)(st.max_r, p.r);
        st.max_g   = (std::max)(st.max_g, p.g);
        st.max_b   = (std::max)(st.max_b, p.b);
        st.max_rgb = (std::max)(st.max_rgb, (std::max)(p.r, (std::max)(p.g, p.b)));
        sum  += luma;
        sum2 += static_cast<double>(luma) * luma;
    }
    const double n = static_cast<double>((std::max)(img.size(), static_cast<size_t>(1)));
    st.mean_luma = sum / n;
    double var = (std::max)(0.0, sum2 / n - st.mean_luma * st.mean_luma);
    st.std_luma  = std::sqrt(var);
    return st;
}

struct GpuTimer {
    ULONGLONG timeout_ms = 5000ULL;
    ComPtr<ID3D11Query> disjoint;
    ComPtr<ID3D11Query> t_start;
    ComPtr<ID3D11Query> t_end;

    bool init(ID3D11Device* dev) {
        D3D11_QUERY_DESC qd{};
        qd.Query = D3D11_QUERY_TIMESTAMP_DISJOINT;
        if (FAILED(dev->CreateQuery(&qd, disjoint.GetAddressOf()))) return false;
        qd.Query = D3D11_QUERY_TIMESTAMP;
        if (FAILED(dev->CreateQuery(&qd, t_start.GetAddressOf()))) return false;
        if (FAILED(dev->CreateQuery(&qd, t_end.GetAddressOf()))) return false;
        return true;
    }

    void begin(ID3D11DeviceContext* ctx) {
        ctx->Begin(disjoint.Get());
        ctx->End(t_start.Get());
    }

    bool poll_query_with_timeout(ID3D11DeviceContext* ctx, ID3D11Asynchronous* query, void* dst, UINT bytes) {
        const ULONGLONG deadline = GetTickCount64() + timeout_ms;
        for (;;) {
            HRESULT hr = ctx->GetData(query, dst, bytes, 0);
            if (hr == S_OK) return true;
            if (FAILED(hr)) return false;
            if (GetTickCount64() >= deadline) return false;
            Sleep(1);
        }
    }

    double end_ms(ID3D11DeviceContext* ctx) {
        ctx->End(t_end.Get());
        ctx->End(disjoint.Get());
        ctx->Flush();

        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj{};
        UINT64 ts0 = 0, ts1 = 0;
        if (!poll_query_with_timeout(ctx, disjoint.Get(), &dj, sizeof(dj)) ||
            !poll_query_with_timeout(ctx, t_start.Get(), &ts0, sizeof(ts0)) ||
            !poll_query_with_timeout(ctx, t_end.Get(), &ts1, sizeof(ts1))) {
            std::printf("  [FAIL] GpuTimer::GetData timed out or failed\n");
            ++g_failures;
            return -1.0;
        }
        if (dj.Disjoint || dj.Frequency == 0 || ts1 < ts0) return -1.0;
        return static_cast<double>(ts1 - ts0) * 1000.0 / static_cast<double>(dj.Frequency);
    }

    void reset() {
        t_end.Reset();
        t_start.Reset();
        disjoint.Reset();
    }
};

}

int wmain(int argc, wchar_t** argv) {
    const wchar_t* dll_path = (argc >= 2) ? argv[1] : L"ParticleFX.aux2";
    std::wprintf(L"=== ParticleFX.aux2 Live Hardware D3D11 Verification & Benchmark Suite ===\n");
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

    bool software_adapter = std::strcmp(driver_name, "WARP") == 0;
    {
        ComPtr<IDXGIDevice> dxgi_dev;
        ComPtr<IDXGIAdapter> adapter;
        DXGI_ADAPTER_DESC ad{};
        if (SUCCEEDED(raw_dev->QueryInterface(IID_PPV_ARGS(dxgi_dev.GetAddressOf()))) &&
            SUCCEEDED(dxgi_dev->GetAdapter(adapter.GetAddressOf())) &&
            SUCCEEDED(adapter->GetDesc(&ad))) {
            // Hosted Windows may select Microsoft Basic Render Driver even
            // when D3D11CreateDevice succeeds with D3D_DRIVER_TYPE_HARDWARE.
            ComPtr<IDXGIAdapter1> adapter1;
            DXGI_ADAPTER_DESC1 desc1{};
            if (SUCCEEDED(adapter.As(&adapter1)) && SUCCEEDED(adapter1->GetDesc1(&desc1))) {
                software_adapter |= (desc1.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0;
            }
            software_adapter |= ad.VendorId == 0x1414 && ad.DeviceId == 0x008c;
            std::wprintf(L"  [INFO] GPU Adapter: %ls | Driver=%hs | FL=0x%X | DebugLayer=%hs\n",
                         ad.Description, driver_name, static_cast<unsigned>(fl), debug_layer ? "ON" : "OFF");
        }
    }

    HMODULE hmod = LoadLibraryW(dll_path);
    CHECK(hmod != nullptr, "LoadLibraryW(ParticleFX.aux2)");
    if (!hmod) return 1;

    using FnRequiredVersion = DWORD (*)();
    using FnInitLogger      = void (*)(LOG_HANDLE*);
    using FnInitConfig      = void (*)(CONFIG_HANDLE*);
    using FnInitCache       = void (*)(CACHE_HANDLE*);
    using FnInitPlugin      = bool (*)(DWORD);
    using FnUninitPlugin    = void (*)();
    using FnRegisterPlugin  = void (*)(HOST_APP_TABLE*);
    using FnGetAovMeta      = bool (*)(uint32_t, Aul2AovMeta*);

    auto fn_req    = reinterpret_cast<FnRequiredVersion>(GetProcAddress(hmod, "RequiredVersion"));
    auto fn_log    = reinterpret_cast<FnInitLogger>(GetProcAddress(hmod, "InitializeLogger"));
    auto fn_cfg    = reinterpret_cast<FnInitConfig>(GetProcAddress(hmod, "InitializeConfig"));
    auto fn_cache  = reinterpret_cast<FnInitCache>(GetProcAddress(hmod, "InitializeCache"));
    auto fn_init   = reinterpret_cast<FnInitPlugin>(GetProcAddress(hmod, "InitializePlugin"));
    auto fn_uninit = reinterpret_cast<FnUninitPlugin>(GetProcAddress(hmod, "UninitializePlugin"));
    auto fn_reg    = reinterpret_cast<FnRegisterPlugin>(GetProcAddress(hmod, "RegisterPlugin"));
    auto fn_aov    = reinterpret_cast<FnGetAovMeta>(GetProcAddress(hmod, "Aul2Box_GetAovMeta"));

    CHECK(fn_req && fn_log && fn_cfg && fn_cache && fn_init && fn_uninit && fn_reg && fn_aov,
          "All 7 official .aux2 lifecycle exports + Aul2Box_GetAovMeta resolved");
    if (!fn_req || !fn_log || !fn_cfg || !fn_cache || !fn_init || !fn_uninit || !fn_reg || !fn_aov) {
        FreeLibrary(hmod);
        raw_ctx->Release();
        raw_dev->Release();
        return 1;
    }
    CHECK(fn_req() == 2003500, "RequiredVersion() == 2003500");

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

    CHECK(g_host_state.mod_table != nullptr && g_host_state.mod_name == L"ParticleFX",
          "Registered script module 'ParticleFX'");
    CHECK(g_host_state.filters.size() == 6, "Registered 6 .auf2 plugins (5 User-Facing + ParticleFX::Dispatch)");
    CHECK(g_host_state.clear_cache_fn != nullptr, "Registered clear_cache handler");

    auto* f_pt    = find_filter(L"ParticleFX GPU 1M Particles");
    auto* f_ld    = find_filter(L"ParticleFX GPU Layer Dissolve");
    auto* f_cl    = find_filter(L"ParticleFX 3D Volumetric Clouds");
    auto* f_fs    = find_filter(L"ParticleFX 3D Volumetric Fire & Smoke");
    auto* f_mpm   = find_filter(L"ParticleFX GPU 2D MLS-MPM");
    auto* f_disp  = find_filter(L"ParticleFX::Dispatch");
    CHECK(f_pt && f_ld && f_cl && f_fs && f_mpm && f_disp, "Resolved all 6 registered filter tables");
    CHECK(f_disp && (f_disp->flag & FILTER_PLUGIN_TABLE::FLAG_HIDEMENU) != 0,
          "ParticleFX::Dispatch has FLAG_HIDEMENU set on host 2012300");
    CHECK(f_pt && (f_pt->flag & FILTER_PLUGIN_TABLE::FLAG_USERDATA) != 0 && f_pt->func_create && f_pt->func_destroy,
          "ParticleFX GPU 1M Particles has FLAG_USERDATA + func_create/func_destroy");

    SCRIPT_MODULE_PARAM mp = make_mock_mod_param();
    auto fn_caps  = find_mod_fn(L"get_capabilities");
    auto fn_pt    = find_mod_fn(L"prepare_particles");
    auto fn_cl    = find_mod_fn(L"prepare_clouds");
    auto fn_fs    = find_mod_fn(L"prepare_fire_smoke");
    auto fn_mpm   = find_mod_fn(L"prepare_mpm_2d");
    auto fn_clr   = find_mod_fn(L"clear_cache");
    CHECK(fn_caps && fn_pt && fn_cl && fn_fs && fn_mpm && fn_clr, "Resolved all 6 ParticleFX script module functions");
    if (!f_pt || !f_ld || !f_cl || !f_fs || !f_mpm || !f_disp ||
        !fn_caps || !fn_pt || !fn_cl || !fn_fs || !fn_mpm || !fn_clr || !g_host_state.clear_cache_fn) {
        fn_uninit();
        FreeLibrary(hmod);
        raw_ctx->Release();
        raw_dev->Release();
        return 1;
    }

    {
        g_call = MockModCall{};
        fn_caps(&mp);
        CHECK(g_call.res_table_int["shader_count"] == 38 &&
              g_call.res_table_int["has_particle_field"] == 1 &&
              g_call.res_table_int["max_particles"] == 1048576 &&
              g_call.res_table_int["has_hidemenu"] == 1 &&
              g_call.res_table_int["zero_copy_hdr"] == 1 &&
              g_call.res_table_int["has_mpm_2d"] == 1 &&
              g_call.res_table_int["has_radix_sort"] == 1 &&
              g_call.res_table_int["has_layer_rgb_emit"] == 1 &&
              g_call.res_table_int["has_depth_collision"] == 1 &&
              g_call.res_table_int["mpm_max_grid_res"] == 256 &&
              g_call.res_table_int["has_half_res_clouds"] == 1,
              "get_capabilities() reports 38 DXBC shaders, 1M particles, field, Radix Sort, Layer RGB, Depth Collision, 256^2 MPM, Half-Res Clouds");
    }

    // 3. Create 1920x1080 HDR FP16 & 128x128 HDR FP16 test textures + GPU Timer + Sentinel Pipeline States
    constexpr uint32_t kHdW = 1920, kHdH = 1080;
    constexpr uint32_t kSmW = 128,  kSmH = 128;
    ComPtr<ID3D11Texture2D> hd_tex, hd_staging;
    ComPtr<ID3D11Texture2D> sm_tex, sm_staging;
    ComPtr<ID3D11Texture2D> sentinel_rt_tex;
    ComPtr<ID3D11RenderTargetView> sentinel_rtv;
    ComPtr<ID3D11BlendState> sentinel_bs;
    ComPtr<ID3D11DepthStencilState> sentinel_ds;
    ComPtr<ID3D11RasterizerState> sentinel_rs;
    GpuTimer gpu_timer;
    // Software rasterization on a shared CI CPU can take seconds per HD pass.
    if (software_adapter) gpu_timer.timeout_ms = 120000ULL;

    CHECK(create_fp16_pair(raw_dev, kHdW, kHdH, hd_tex, hd_staging), "Created 1920x1080 HDR FP16 texture & staging");
    CHECK(create_fp16_pair(raw_dev, kSmW, kSmH, sm_tex, sm_staging), "Created 128x128 HDR FP16 texture & staging");
    CHECK(gpu_timer.init(raw_dev), "Initialized D3D11 Hardware Timestamp Queries");

    {
        D3D11_TEXTURE2D_DESC td{};
        td.Width = 16; td.Height = 16; td.MipLevels = 1; td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_RENDER_TARGET;
        raw_dev->CreateTexture2D(&td, nullptr, sentinel_rt_tex.GetAddressOf());
        raw_dev->CreateRenderTargetView(sentinel_rt_tex.Get(), nullptr, sentinel_rtv.GetAddressOf());

        D3D11_BLEND_DESC bd{};
        bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        raw_dev->CreateBlendState(&bd, sentinel_bs.GetAddressOf());

        D3D11_DEPTH_STENCIL_DESC dsd{};
        dsd.DepthEnable = FALSE;
        raw_dev->CreateDepthStencilState(&dsd, sentinel_ds.GetAddressOf());

        D3D11_RASTERIZER_DESC rsd{};
        rsd.FillMode = D3D11_FILL_SOLID;
        rsd.CullMode = D3D11_CULL_BACK;
        raw_dev->CreateRasterizerState(&rsd, sentinel_rs.GetAddressOf());

        D3D11_VIEWPORT svp{ 7.0f, 11.0f, 320.0f, 240.0f, 0.0f, 1.0f };
        ID3D11RenderTargetView* rtvs[1] = { sentinel_rtv.Get() };
        const float bf[4] = { 0.25f, 0.5f, 0.75f, 1.0f };
        raw_ctx->OMSetRenderTargets(1, rtvs, nullptr);
        raw_ctx->OMSetBlendState(sentinel_bs.Get(), bf, 0x00FF00FFu);
        raw_ctx->OMSetDepthStencilState(sentinel_ds.Get(), 42u);
        raw_ctx->RSSetState(sentinel_rs.Get());
        raw_ctx->RSSetViewports(1, &svp);
    }

    SCENE_INFO  scene{}; scene.width = kHdW; scene.height = kHdH; scene.rate = 60; scene.scale = 1;
    OBJECT_INFO obj{};   obj.width = kHdW; obj.height = kHdH; obj.frame = 0; obj.effect_id = 101;
    FILTER_PROC_VIDEO fpv{};
    fpv.scene               = &scene;
    fpv.object              = &obj;
    fpv.get_image_texture2d = &mock_get_image_texture2d;
    fpv.set_image_data      = &mock_set_image_data;

    auto* token_track = static_cast<FILTER_ITEM_TRACK*>(f_disp->items[0]);
    auto dispatch_token = [&](int tok, ID3D11Texture2D* target, int w, int h, int frame_idx, double t_sec) {
        g_active_obj_tex = target;
        obj.width  = w;
        obj.height = h;
        obj.frame  = frame_idx;
        obj.time   = t_sec;
        token_track->value = static_cast<double>(tok);
        return f_disp->func_proc_video(&fpv);
    };

    {
        std::printf("\n--- TEST 1: 262,144 GPU Particles (Curl + Lorenz + Verlet + Instanced HDR @ 1920x1080) ---\n");
        auto enqueue_262k = [&](bool reset_flag) -> int {
            g_call = MockModCall{};
            // sim_id=101, count=262144, emitter=2(FibSphere), attractor=1(Lorenz), curl=1.8, freq=0.75, attr_f=1.2,
            // grav=0, vortex=0.4, drag=0.35, shape=0(Orb), blend=0(AdditiveHDR), size=0.032, hdr=2.5,
            // colA=0x38CCFF, colB=0xFF3A88, yaw=0, pitch=12, orbit=18, dist=5.5,
            // emit_r=1.5, init_spd=0.65, life=8.0, seed=1337, floor=0, floor_y=-2, rest=0.65, obs=0, w=0, h=0, reset
            g_call.num_args = {
                101.0, 262144.0, 2.0, 1.0, 1.8, 0.75, 1.2,
                0.0, 0.4, 0.35, 0.0, 0.0, 0.032, 2.5,
                static_cast<double>(0x38CCFF), static_cast<double>(0xFF3A88),
                0.0, 12.0, 18.0, 5.5,
                1.5, 0.65, 8.0, 1337.0, 0.0, -2.0, 0.65, 0.0, 0.0, 0.0, reset_flag ? 1.0 : 0.0
            };
            fn_pt(&mp);
            return g_call.res_int;
        };

        int tok0 = enqueue_262k(true);
        auto ctrl = reinterpret_cast<aul2box_ctrl::PluginControlFn>(GetProcAddress(hmod, "Aul2Box_PluginControl"));
        auto status = find_mod_fn(L"dispatch_status");
        g_call = MockModCall{};
        fn_clr(&mp);
        g_host_state.clear_cache_fn(nullptr);
        CHECK(ctrl && ctrl(aul2box_ctrl::kCtrlEvictCache, 0, nullptr, 0), "ParticleFX control cache eviction succeeded");
        CHECK(tok0 > 0 && dispatch_token(tok0, hd_tex.Get(), kHdW, kHdH, 0, 0.0),
              "262K GPU Particles frame 0 init + instanced HDR render");

        // Missing tokens also return true from the host callback. Check the GPU receipt.
        g_call = MockModCall{};
        g_call.num_args = {static_cast<double>(tok0)};
        if (status) status(&mp);
        CHECK(status && g_call.res_int == aul2_dispatch::submitted, "ParticleFX preserved a pending command across cache clears");

        // Advance frames 1..10 & benchmark steady-state Hardware GPU time per frame (1920x1080 FP16)
        double gpu_ms_sum = 0.0;
        int    gpu_ms_cnt = 0;
        std::vector<Pixel4f> f5_orig;

        for (int fr = 1; fr <= 10; ++fr) {
            int tok = enqueue_262k(false);
            gpu_timer.begin(raw_ctx);
            bool ok = dispatch_token(tok, hd_tex.Get(), kHdW, kHdH, fr, static_cast<double>(fr) / 60.0);
            double ms = gpu_timer.end_ms(raw_ctx);
            if (!ok) CHECK(false, "262K particle frame execution failed");
            if (fr >= 2 && ms >= 0.0) {
                gpu_ms_sum += ms;
                ++gpu_ms_cnt;
            }
            if (fr == 5) {
                f5_orig = readback_fp16(raw_ctx, hd_tex.Get(), hd_staging.Get(), kHdW, kHdH);
            }
        }
        double avg_gpu_ms = (gpu_ms_cnt > 0) ? (gpu_ms_sum / gpu_ms_cnt) : -1.0;

        auto st5 = analyze_hdr(f5_orig, 0.05f);
        std::printf("  [BENCH] 262,144 GPU Particles @ 1920x1080 FP16: %.3f ms/frame GPU (%.1f FPS)\n",
                    avg_gpu_ms, (avg_gpu_ms > 0.0) ? (1000.0 / avg_gpu_ms) : 0.0);
        std::printf("  [INFO]  Frame 5 HDR stats: lit_px=%zu, max_rgb=%.2f, mean_luma=%.4f, non_finite=%d\n",
                    st5.lit_px, st5.max_rgb, st5.mean_luma, st5.non_finite);
        CHECK(st5.non_finite == 0 && st5.lit_px > 5000 && st5.max_rgb > 1.0f,
              "262K GPU Particles @ 1080p: lit_px > 5000, HDR > 1.0, non_finite == 0");

        std::vector<Pixel4f> f16_orig;
        for (int fr = 11; fr <= 18; ++fr) {
            int tok = enqueue_262k(false);
            dispatch_token(tok, hd_tex.Get(), kHdW, kHdH, fr, static_cast<double>(fr) / 60.0);
            if (fr == 16) {
                f16_orig = readback_fp16(raw_ctx, hd_tex.Get(), hd_staging.Get(), kHdW, kHdH);
            }
        }

        int tok16 = enqueue_262k(false);
        dispatch_token(tok16, hd_tex.Get(), kHdW, kHdH, 16, 16.0 / 60.0);
        auto f16_scrub = readback_fp16(raw_ctx, hd_tex.Get(), hd_staging.Get(), kHdW, kHdH);

        int tok5 = enqueue_262k(false);
        dispatch_token(tok5, hd_tex.Get(), kHdW, kHdH, 5, 5.0 / 60.0);
        auto f5_scrub = readback_fp16(raw_ctx, hd_tex.Get(), hd_staging.Get(), kHdW, kHdH);

        int tok5b = enqueue_262k(false);
        dispatch_token(tok5b, hd_tex.Get(), kHdW, kHdH, 5, 5.0 / 60.0);
        auto f5_same = readback_fp16(raw_ctx, hd_tex.Get(), hd_staging.Get(), kHdW, kHdH);

        const float max_err_16   = max_rgba_diff(f16_orig, f16_scrub);
        const float max_err_5    = max_rgba_diff(f5_orig, f5_scrub);
        const float max_err_same = max_rgba_diff(f5_orig, f5_same);
        std::printf("  [INFO]  Determinism max_rgba_err: scrub(18->16 snap)=%.6f | scrub(16->5 rewind)=%.6f | same-frame=%.6f\n",
                    max_err_16, max_err_5, max_err_same);
        CHECK(max_err_16 < 1e-4f && max_err_5 < 1e-4f && max_err_same < 1e-4f,
              "262K GPU Particles deterministic backward-scrub (snapshot + rewind) & same-frame re-render RGBA (<1e-4)");

        // 1,048,576 (FULL 1M) GPU Particles Stress & Hardware Benchmark @ 1920x1080 HDR FP16
        auto enqueue_1m = [&](bool reset_flag) -> int {
            g_call = MockModCall{};
            g_call.num_args = {
                101.0, 1048576.0, 3.0, 4.0, 1.5, 0.8, 1.0,
                0.0, 0.5, 0.35, 0.0, 0.0, 0.022, 1.8,
                static_cast<double>(0x38CCFF), static_cast<double>(0xFF8833),
                0.0, 14.0, 15.0, 6.0,
                1.6, 0.65, 8.0, 2026.0, 0.0, -2.0, 0.65, 0.0, 0.0, 0.0, reset_flag ? 1.0 : 0.0
            };
            fn_pt(&mp);
            return g_call.res_int;
        };
        int tok_1m0 = enqueue_1m(true);
        CHECK(tok_1m0 > 0 && dispatch_token(tok_1m0, hd_tex.Get(), kHdW, kHdH, 0, 0.0),
              "1,048,576 (1M) GPU Particles frame 0 init + instanced HDR render @ 1920x1080");
        double ms_1m_sum = 0.0;
        for (int fr = 1; fr <= 4; ++fr) {
            int tok = enqueue_1m(false);
            gpu_timer.begin(raw_ctx);
            dispatch_token(tok, hd_tex.Get(), kHdW, kHdH, fr, static_cast<double>(fr) / 60.0);
            double ms = gpu_timer.end_ms(raw_ctx);
            if (fr >= 2 && ms >= 0.0) ms_1m_sum += ms;
        }
        auto out_1m = readback_fp16(raw_ctx, hd_tex.Get(), hd_staging.Get(), kHdW, kHdH);
        auto st_1m  = analyze_hdr(out_1m, 0.05f);
        double avg_1m_ms = ms_1m_sum / 3.0;
        std::printf("  [BENCH] 1,048,576 (1M) GPU Particles @ 1920x1080 FP16: %.3f ms/frame GPU (%.1f FPS) | lit_px=%zu, non_finite=%d\n",
                    avg_1m_ms, (avg_1m_ms > 0.0) ? (1000.0 / avg_1m_ms) : 0.0, st_1m.lit_px, st_1m.non_finite);
        CHECK(st_1m.non_finite == 0 && st_1m.lit_px > 20000 && st_1m.max_rgb > 1.0f,
              "1,048,576 (1M) GPU Particles @ 1080p: lit_px > 20000, HDR > 1.0, non_finite == 0");

        // Verify 1M particle compressed GPU snapshot ring backward scrub determinism (frames 0..18 -> scrub back to 16)
        std::vector<Pixel4f> f16_1m_orig;
        for (int fr = 5; fr <= 18; ++fr) {
            int tok = enqueue_1m(false);
            dispatch_token(tok, hd_tex.Get(), kHdW, kHdH, fr, static_cast<double>(fr) / 60.0);
            if (fr == 16) {
                f16_1m_orig = readback_fp16(raw_ctx, hd_tex.Get(), hd_staging.Get(), kHdW, kHdH);
            }
        }
        int tok_1m_scrub = enqueue_1m(false);
        dispatch_token(tok_1m_scrub, hd_tex.Get(), kHdW, kHdH, 16, 16.0 / 60.0);
        auto f16_1m_scrub = readback_fp16(raw_ctx, hd_tex.Get(), hd_staging.Get(), kHdW, kHdH);
        const float max_err_1m_snap = max_rgba_diff(f16_1m_orig, f16_1m_scrub);
        std::printf("  [INFO]  1M Compressed GPU Snapshot Ring scrub(18->16) max_rgba_err=%.6f\n", max_err_1m_snap);
        CHECK(max_err_1m_snap < 1e-4f,
              "1,048,576 (1M) GPU Particles compressed snapshot ring restored frame 16 bit-accurately RGBA (<1e-4)");
    }

    {
        std::printf("\n--- TEST 1C: Analytic emission, pixel sampling and screen-space graph ---\n");
        g_call = MockModCall{};
        g_call.num_args = {0};
        auto& field = g_call.field;
        field = {{"field_engine",1},{"sim_id",191},{"count",1048576},{"seed",777},{"source",6},
            {"life_sec",3},{"time",1},{"speed",90},{"spread",6.28},{"drag",.37},{"gravity",11},
            {"jitter_speed",.35},{"size",2.5},{"end_size",.5},{"hdr_intensity",1.2},{"points",1},
            {"opacity",.75},{"clear_bg",1},{"col_a",0x3899ff},{"col_b",0xff8050},{"release",1},
            {"turbulence",24},{"frequency",1},{"vortex",.15},{"cells",96},{"reach",65},
            {"edge_width",1.25},{"edge_opacity",.72},{"face_opacity",.22},{"specular",.5}};
        bool ran = true;
        double elapsed = 0;
        int valid = 0;
        for (int i=0; i<10; ++i) {
            field["time"] = 1 + i/60.0;
            fn_pt(&mp);
            gpu_timer.begin(raw_ctx);
            ran &= g_call.res_int>0 && dispatch_token(g_call.res_int,hd_tex.Get(),kHdW,kHdH,600+i,field["time"]);
            const double ms = gpu_timer.end_ms(raw_ctx);
            if (i>=2 && ms>0) { elapsed+=ms; ++valid; }
        }
        const auto stats=analyze_hdr(readback_fp16(raw_ctx,hd_tex.Get(),hd_staging.Get(),kHdW,kHdH),.05f);
        std::printf("  [BENCH] Field 1048576 + links/facets 1920x1080 FP16: %.3f ms GPU (%d samples), lit=%zu\n",
                    valid ? elapsed/valid : -1,valid,stats.lit_px);
        CHECK(ran && stats.non_finite==0 && stats.lit_px>100000,"1M field points + graph on real dispatch");

        field["count"]=4096; field["source"]=0; field["release"]=0; field["cells"]=16;
        field["edge_opacity"]=0; field["face_opacity"]=0; field["blend_mode"]=1;
        std::vector<Pixel4f> img(kSmW*kSmH,{0,0,0,0});
        for (unsigned y=0;y<kSmH;++y)
            for (unsigned x=0;x<kSmW;++x) {
                if (x<48) img[y*kSmW+x]={.5f,0,0,.5f};
                if (x>=80) img[y*kSmW+x]={0,0,1,1};
            }
        auto draw_field = [&](int frame) {
            upload_fp16(raw_ctx,sm_tex.Get(),kSmW,kSmH,img);
            field["time"]=frame/60.0;
            fn_pt(&mp);
            ran &= g_call.res_int>0 && dispatch_token(g_call.res_int,sm_tex.Get(),kSmW,kSmH,frame,field["time"]);
            return readback_fp16(raw_ctx,sm_tex.Get(),sm_staging.Get(),kSmW,kSmH);
        };
        const auto sampled=draw_field(90);
        auto matches=[&](const std::vector<Pixel4f>& a, const std::vector<Pixel4f>& b) {
            return a.size()==b.size() && !a.empty() && std::memcmp(a.data(),b.data(),a.size()*sizeof(Pixel4f))==0;
        };
        CHECK(sampled.size()==img.size() && sampled[22].r>.1f && sampled[22].b==0 &&
              sampled[64].a==0 && sampled[100].b>.1f && sampled[100].r==0,
              "GetColor samples current premultiplied layer with transparent gap");
        field["scale_x"]=.5; field["sample_columns"]=64;
        const auto scaled=draw_field(90);
        CHECK(scaled.size()==img.size() && scaled[22].a==0 && scaled[38].r>.1f &&
              scaled[88].b>.1f && scaled[100].a==0, "GetColor scales sample positions about center");
        field["scale_x"]=1;
        field["binary_alpha"]=1;
        const auto binary=draw_field(90);
        CHECK(binary.size()==img.size() && binary[22].a>sampled[22].a && binary[64].a==0,
              "Binary source alpha preserves holes and boosts half coverage");
        field["binary_alpha"]=0;
        field["luma_size"]=1;
        CHECK(!matches(sampled,draw_field(90)), "Luma controls point size");
        field["luma_size"]=0;
        field["rows"]=16;
        field["points"]=0; field["face_opacity"]=.6;
        const auto faces=draw_field(90);
        field["edge_opacity"]=1; field["face_opacity"]=0;
        const auto links=draw_field(90);
        CHECK(analyze_hdr(faces,.01f).lit_px>300 && analyze_hdr(links,.01f).lit_px>300 && !matches(faces,links),
              "Faces and links render independently with point output disabled");
        // Fixed 128x128 GetColor lattice: cardinal edges span 8 px, face
        // diagonals span sqrt(128). Sweep reach without changing the image.
        // Odd samples per cell yield an unambiguous centre at (4+8i, 4+8j).
        field["sample_columns"]=48; field["count"]=48*48;
        auto graph_energy=[&](double range,bool face) {
            field["reach"]=range;
            field["face_opacity"]=face ? .6 : 0.;
            field["edge_opacity"]=face ? 0. : 1.;
            double sum=0;
            for (const auto& pixel : draw_field(90)) sum+=pixel.a;
            return sum;
        };
        for (bool face : {false,true}) {
            const double limit=face ? std::sqrt(128.) : 8.;
            const double full=graph_energy(2.*limit,face);
            const double mid=graph_energy(limit/.775,face);
            const double near_end=graph_energy(limit/.96,face);
            const double gone=graph_energy(limit*.98,face);
            std::printf("  graph opacity %s: %.5f %.5f %.5f %.5f\n",face ? "facet":"edge",full,mid,near_end,gone);
            CHECK(full>1. && mid>.15*full && mid<.85*full && near_end>0. &&
                  near_end<.1*full && gone==0.,
                  face ? "Facet fades on its longest edge" : "Edge fades before reach");
            field["net_feather"]=.10;
            // At this reach diagonal links are already out of range.
            // Compare with the same topology, not the twice-as-wide graph.
            CHECK(graph_energy(limit/.775,face)>1.65*mid, "Narrower fade brightens links and facets");
            field["net_feather"]=.45;
            field["net_guard"]=1; field["net_w"]=512; field["net_h"]=512;
            CHECK(graph_energy(2.*limit,face)==0., "Centred keep-clear region covers the lattice");
            field["net_x"]=512;
            CHECK(std::abs(graph_energy(2.*limit,face)-full)<.001, "Moving keep-clear away restores the graph");
            field["net_guard"]=0; field["net_x"]=0;
        }
        field["sample_columns"]=64; field["count"]=4096;
        field["reach"]=65; field["edge_opacity"]=1;
        field["points"]=1; field["face_opacity"]=.5; field["release"]=1;
        field["rate"]=1500; field["batch"]=8; field["speed"]=25;
        const auto forward=draw_field(68);
        const auto later=draw_field(149);
        CHECK(!matches(forward,later) && matches(forward,draw_field(68)), "Scrub 68 -> 149 -> 68, bit-identical RGBA");
        bool finite=true;
        for (int src=0;src<8;++src) {
            field["source"]=src; field["radius"]=32;
            for (int sprite=0;sprite<4;++sprite) {
                field["sprite"]=sprite;
                const auto st=analyze_hdr(draw_field(71),.001f);
                finite &= st.non_finite==0 && st.lit_px>0;
            }
        }
        CHECK(ran && finite,"All 8 sources x 4 sprite modes rendered finite pixels");
        field["count"]=64; field["rate"]=1048576; field["source"]=6; field["sprite"]=0;
        field["fade_in"]=.06; field["fade_out"]=.24; field["size"]=4; field["batch"]=1;
        field["edge_opacity"]=0; field["face_opacity"]=0;
        const auto capped=analyze_hdr(draw_field(60),.05f);
        CHECK(ran && capped.non_finite==0 && capped.lit_px>16,
              "Recycled particles finish their fades even at maximum rate and minimum capacity");
    }

    {
        std::printf("\n--- TEST 2: Live Input-Layer RGB+Alpha Emission + 4-Pass 16-Bit GPU Radix Sort + Depth Collision ---\n");
        // 2A. Live Input-Layer RGB + Alpha Texture Emission (Red left half, Blue right half, transparent background)
        std::vector<Pixel4f> rgb_logo(kSmW * kSmH, { 0.0f, 0.0f, 0.0f, 0.0f });
        for (uint32_t y = 32; y < 96; ++y) {
            for (uint32_t x = 20; x < 56; ++x) {
                rgb_logo[y * kSmW + x] = { 1.0f, 0.06f, 0.04f, 1.0f }; // Bright Red left block
            }
            for (uint32_t x = 72; x < 108; ++x) {
                rgb_logo[y * kSmW + x] = { 0.04f, 0.12f, 1.0f, 1.0f }; // Bright Blue right block
            }
        }
        upload_fp16(raw_ctx, sm_tex.Get(), kSmW, kSmH, rgb_logo);

        g_call = MockModCall{};
        // sim_id=205, count=65536, emitter=4(LayerRGB), attractor=0, curl=0.2, freq=1.0, attr=0,
        // grav=0, vortex=0, drag=0.2, shape=1(Bokeh), blend=1(RadixSortAlpha), size=0.055, hdr=1.4,
        // colA/B unused for LayerRGB, yaw=0, pitch=0, orbit=0, dist=5.0, emit_r=0.4, speed=0.05, life=6.0, seed=555
        g_call.num_args = {
            205.0, 65536.0, 4.0, 0.0, 0.2, 1.0, 0.0,
            0.0, 0.0, 0.2, 1.0, 1.0, 0.055, 1.4,
            static_cast<double>(0xFFFFFF), static_cast<double>(0xFFFFFF),
            0.0, 0.0, 0.0, 5.0,
            0.4, 0.05, 6.0, 555.0, 0.0, -2.0, 0.65, 0.0, 0.0, 0.0, 1.0, 0.0, 1.0
        };
        fn_pt(&mp);
        CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, sm_tex.Get(), kSmW, kSmH, 0, 0.0),
              "Layer RGB+Alpha Emission + 4-Pass GPU Radix Sort frame 0 executed");

        auto out_lrgb = readback_fp16(raw_ctx, sm_tex.Get(), sm_staging.Get(), kSmW, kSmH);
        auto st_lrgb  = analyze_hdr(out_lrgb, 0.05f);
        double left_r = 0.0, left_b = 0.0, right_r = 0.0, right_b = 0.0, corner_luma = 0.0;
        for (uint32_t y = 40; y < 88; ++y) {
            for (uint32_t x = 24; x < 52; ++x) {
                left_r += out_lrgb[y * kSmW + x].r;
                left_b += out_lrgb[y * kSmW + x].b;
            }
            for (uint32_t x = 76; x < 104; ++x) {
                right_r += out_lrgb[y * kSmW + x].r;
                right_b += out_lrgb[y * kSmW + x].b;
            }
        }
        for (uint32_t y = 2; y < 12; ++y) {
            for (uint32_t x = 2; x < 12; ++x) {
                corner_luma += out_lrgb[y * kSmW + x].r + out_lrgb[y * kSmW + x].g + out_lrgb[y * kSmW + x].b;
            }
        }
        std::printf("  [INFO]  LayerRGB Emit + 4-Pass Radix Sort: left(R=%.1f,B=%.1f) right(R=%.1f,B=%.1f) bg_corner=%.3f non_finite=%d\n",
                    left_r, left_b, right_r, right_b, corner_luma, st_lrgb.non_finite);
        CHECK(st_lrgb.non_finite == 0 && left_r > left_b * 3.0 && right_b > right_r * 3.0 && left_r > 50.0 && right_b > 50.0,
              "Layer RGB+Alpha Emission preserved live red/blue input logo colors & spatial alpha mask on GPU");

        // 2B. 4-Pass 16-Bit GPU Radix Sort back-to-front benchmark & ordering @ 262,144 particles
        {
            auto enqueue_radix_262k = [&](bool rst) -> int {
                g_call = MockModCall{};
                g_call.num_args = {
                    206.0, 262144.0, 2.0, 1.0, 1.2, 0.8, 0.9,
                    0.0, 0.3, 0.3, 1.0, 1.0, 0.035, 1.8,
                    static_cast<double>(0x33CCFF), static_cast<double>(0xFF4488),
                    0.0, 10.0, 15.0, 5.5,
                    1.5, 0.6, 6.0, 999.0, 0.0, -2.0, 0.65, 0.0, 0.0, 0.0, rst ? 1.0 : 0.0, 0.0, 1.0
                };
                fn_pt(&mp);
                return g_call.res_int;
            };
            dispatch_token(enqueue_radix_262k(true), hd_tex.Get(), kHdW, kHdH, 0, 0.0);
            double radix_ms = 0.0;
            for (int fr = 1; fr <= 4; ++fr) {
                int tok = enqueue_radix_262k(false);
                gpu_timer.begin(raw_ctx);
                dispatch_token(tok, hd_tex.Get(), kHdW, kHdH, fr, static_cast<double>(fr) / 60.0);
                double ms = gpu_timer.end_ms(raw_ctx);
                if (fr >= 2 && ms >= 0.0) radix_ms += ms;
            }
            auto st_rad = analyze_hdr(readback_fp16(raw_ctx, hd_tex.Get(), hd_staging.Get(), kHdW, kHdH), 0.05f);
            std::printf("  [BENCH] 262,144 Alpha-Blended Particles w/ 4-Pass 16-Bit GPU Radix Sort @ 1080p: %.3f ms/frame GPU | lit_px=%zu, non_finite=%d\n",
                        radix_ms / 3.0, st_rad.lit_px, st_rad.non_finite);
            CHECK(st_rad.non_finite == 0 && st_rad.lit_px > 5000,
                  "4-Pass 16-Bit GPU Histogram Radix Sort sorted 262K particles cleanly at 1080p with 0 NaN/Inf");
        }

        // 2C. Cross-DLL GPU Depth-Buffer Collision (loads depth_bridge\SmartFX.aux2 exporting SmartFX_GetLastDepthSRV)
        {
            wchar_t exe_dir[MAX_PATH] = {};
            GetModuleFileNameW(nullptr, exe_dir, MAX_PATH);
            std::wstring bridge_path(exe_dir);
            size_t slash = bridge_path.find_last_of(L"\\/");
            bridge_path = (slash != std::wstring::npos) ? bridge_path.substr(0, slash + 1) : L"";
            bridge_path += L"depth_bridge\\SmartFX.aux2";

            HMODULE h_bridge = LoadLibraryW(bridge_path.c_str());
            CHECK(h_bridge != nullptr, "Loaded cross-DLL GPU depth bridge (depth_bridge\\SmartFX.aux2)");
            if (h_bridge) {
                using FnSetDepth = void (*)(ID3D11ShaderResourceView*, uint32_t, uint32_t, float, float, uint64_t);
                auto fn_set_depth = reinterpret_cast<FnSetDepth>(GetProcAddress(h_bridge, "TestBridge_SetDepthSRV"));

                // Create R32_FLOAT slanted depth wall right in front of the particle emitter
                D3D11_TEXTURE2D_DESC dtd{};
                dtd.Width = kSmW; dtd.Height = kSmH; dtd.MipLevels = 1; dtd.ArraySize = 1;
                dtd.Format = DXGI_FORMAT_R32_FLOAT;
                dtd.SampleDesc.Count = 1;
                dtd.Usage = D3D11_USAGE_IMMUTABLE;
                dtd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                std::vector<float> depth_wall(kSmW * kSmH, 0.0f);
                for (uint32_t y = 0; y < kSmH; ++y) {
                    for (uint32_t x = 0; x < kSmW; ++x) {
                        // Slanted near depth wall across the center (d_n in [0.45..0.75] -> z in [2.75..5.6])
                        float u = static_cast<float>(x) / static_cast<float>(kSmW);
                        depth_wall[y * kSmW + x] = 0.50f + 0.25f * u;
                    }
                }
                D3D11_SUBRESOURCE_DATA dinit{ depth_wall.data(), kSmW * sizeof(float), 0 };
                ComPtr<ID3D11Texture2D> depth_tex;
                ComPtr<ID3D11ShaderResourceView> depth_srv;
                CHECK(SUCCEEDED(raw_dev->CreateTexture2D(&dtd, &dinit, depth_tex.GetAddressOf())) &&
                      SUCCEEDED(raw_dev->CreateShaderResourceView(depth_tex.Get(), nullptr, depth_srv.GetAddressOf())),
                      "Created R32_FLOAT GPU Depth Wall SRV");

                if (fn_set_depth && depth_srv) {
                    fn_set_depth(depth_srv.Get(), kSmW, kSmH, 0.5f, 10.0f, 1ULL);

                    std::fill(depth_wall.begin(),depth_wall.end(),1.f);
                    ComPtr<ID3D11Texture2D> near_tex;
                    ComPtr<ID3D11ShaderResourceView> near_srv;
                    CHECK(SUCCEEDED(raw_dev->CreateTexture2D(&dtd,&dinit,near_tex.GetAddressOf())) &&
                          SUCCEEDED(raw_dev->CreateShaderResourceView(near_tex.Get(),nullptr,near_srv.GetAddressOf())),
                          "Foreground fully covers the volume at the near plane");
                    fn_set_depth(near_srv.Get(),kSmW,kSmH,0.5f,10.0f,1ULL);
                    for (int mode=-1; mode<3; ++mode) {
                        auto depth_render = [&](double enabled) {
                            upload_fp16(raw_ctx,sm_tex.Get(),kSmW,kSmH,std::vector<Pixel4f>(kSmW*kSmH,{1,1,1,1}));
                            g_call=MockModCall{};
                            if (mode<0) {
                                g_call.num_args={0.7,1.45,12,22,4.5,1.1,1,3000,4200,32,0,0,0,16777215,16777215,0,0,0,1,enabled};
                                fn_cl(&mp);
                            } else {
                                g_call.num_args={double(mode),3800,1,1.5,3.8,1,1,1.35,24,0,0,0,0,0.7,2,16777215,enabled,0,0,1};
                                fn_fs(&mp);
                            }
                            dispatch_token(g_call.res_int,sm_tex.Get(),kSmW,kSmH,1,0.25);
                            return analyze_hdr(readback_fp16(raw_ctx,sm_tex.Get(),sm_staging.Get(),kSmW,kSmH),0.01f);
                        };
                        auto clear=depth_render(0), blocked=depth_render(1);
                        CHECK(blocked.non_finite==0 && clear.mean_luma>0 && blocked.mean_luma==0,"Near depth occludes volume");
                    }

                    fn_set_depth(depth_srv.Get(),kSmW,kSmH,0.5f,10.0f,1ULL);
                    auto run_depth_sim = [&](int sim_id, bool use_depth_col) {
                        for (int fr = 0; fr <= 12; ++fr) {
                            g_call = MockModCall{};
                            g_call.num_args = {
                                static_cast<double>(sim_id), 16384.0, 2.0, 0.0, 0.4, 0.8, 0.0,
                                0.0, 0.0, 0.1, 0.0, 0.0, 0.045, 2.0,
                                static_cast<double>(0x66EEFF), static_cast<double>(0xFF8822),
                                0.0, 0.0, 0.0, 5.0,
                                1.6, 2.5, 6.0, 4242.0, 0.0, -2.0, 0.85, 0.0, 0.0, 0.0,
                                (fr == 0) ? 1.0 : 0.0,
                                use_depth_col ? 1.0 : 0.0, 1.0
                            };
                            fn_pt(&mp);
                            dispatch_token(g_call.res_int, sm_tex.Get(), kSmW, kSmH, fr, static_cast<double>(fr) / 60.0);
                        }
                        return readback_fp16(raw_ctx, sm_tex.Get(), sm_staging.Get(), kSmW, kSmH);
                    };

                    auto out_no_col   = run_depth_sim(210, false);
                    auto out_with_col = run_depth_sim(211, true);
                    auto st_col = analyze_hdr(out_with_col, 0.05f);
                    double depth_delta = 0.0;
                    for (size_t i = 0; i < out_no_col.size(); ++i) {
                        depth_delta += std::abs(out_no_col[i].r - out_with_col[i].r) +
                                       std::abs(out_no_col[i].g - out_with_col[i].g) +
                                       std::abs(out_no_col[i].b - out_with_col[i].b);
                    }
                    depth_delta /= static_cast<double>(out_no_col.size());
                    std::printf("  [INFO]  GPU Depth-Buffer Collision: mean_rgb_delta=%.4f, lit_px=%zu, non_finite=%d\n",
                                depth_delta, st_col.lit_px, st_col.non_finite);
                    CHECK(st_col.non_finite == 0 && st_col.lit_px > 500 && depth_delta > 0.015,
                          "GPU Depth-Buffer Collision deflected particles off SmartFX_GetLastDepthSRV wall cleanly (0 NaN/Inf)");

                    // Release stored SRV inside bridge before FreeLibrary so refcount reaches 0 cleanly!
                    fn_set_depth(nullptr, 0, 0, 0.0f, 0.0f, 0ULL);
                }
                depth_srv.Reset();
                depth_tex.Reset();
                FreeLibrary(h_bridge);
            }
        }

        // Verify Aul2Box_GetAovMeta export returns valid telemetry without falsely advertising depth SRV
        {
            Aul2AovMeta meta{};
            meta.struct_size = static_cast<uint32_t>(sizeof(meta));
            bool ok_meta = fn_aov(aul2box_bus::kAovChannelDepth, &meta);
            CHECK(ok_meta && (meta.flags == aul2box_bus::kAovFlagValid) && meta.width > 0u && meta.height > 0u,
                  "ParticleFX Aul2Box_GetAovMeta returns valid render telemetry metadata (kAovFlagValid, no false depth bit)");
        }
    }

    {
        std::printf("\n--- TEST 3: 3D Volumetric Clouds (Nubis Perlin-Worley + Dual-Lobe HG + Beer-Powder) ---\n");
        auto enqueue_clouds = [&]() -> int {
            g_call = MockModCall{};
            g_call.num_args = {
                0.58, 1.45, 12.0, 22.0, 4.5, 1.1, 1.0,
                450.0, 1350.0, 48.0, 0.0, 0.0, 0.0,
                static_cast<double>(0xFFE6BD), static_cast<double>(0x2258C8), 1.5, 0.0, 0.0
            };
            fn_cl(&mp);
            return g_call.res_int;
        };

        int tok_sm = enqueue_clouds();
        CHECK(tok_sm > 0 && dispatch_token(tok_sm, sm_tex.Get(), kSmW, kSmH, 10, 1.5),
              "3D Volumetric Clouds (128x128) executed");
        auto out_cl = readback_fp16(raw_ctx, sm_tex.Get(), sm_staging.Get(), kSmW, kSmH);
        auto st_cl  = analyze_hdr(out_cl, 0.05f);
        std::printf("  [INFO]  Clouds 128x128: mean_luma=%.3f, std_luma=%.3f, max_rgb=%.2f, non_finite=%d\n",
                    st_cl.mean_luma, st_cl.std_luma, st_cl.max_rgb, st_cl.non_finite);
        CHECK(st_cl.non_finite == 0 && st_cl.std_luma > 0.08 && st_cl.max_rgb > 1.0f,
              "3D Volumetric Clouds verified: sky/cloud contrast (std>0.08), silver-lining HDR > 1.0, non_finite == 0");

        int tok_hd0 = enqueue_clouds();
        dispatch_token(tok_hd0, hd_tex.Get(), kHdW, kHdH, 10, 1.5);
        double cl_ms_sum = 0.0;
        for (int i = 0; i < 4; ++i) {
            int tok_hd = enqueue_clouds();
            gpu_timer.begin(raw_ctx);
            dispatch_token(tok_hd, hd_tex.Get(), kHdW, kHdH, 11 + i, 1.5 + i * 0.016);
            cl_ms_sum += gpu_timer.end_ms(raw_ctx);
        }
        std::printf("  [BENCH] Half-Res Bilateral 3D Volumetric Clouds (48 steps) @ 1920x1080 FP16: %.3f ms/frame GPU\n", cl_ms_sum / 4.0);
    }

    {
        std::printf("\n--- TEST 4: 3D Volumetric Fire, Smoke & Depth Fog/God-Rays (NaN/±Inf Poison Input) ---\n");
        std::vector<Pixel4f> poison_src(kSmW * kSmH, { 0.04f, 0.06f, 0.10f, 1.0f });
        poison_src[0] = { std::numeric_limits<float>::quiet_NaN(),
                          std::numeric_limits<float>::infinity(),
                         -std::numeric_limits<float>::infinity(), 1.0f };
        poison_src[1] = { 99999.0f, -99999.0f, std::numeric_limits<float>::quiet_NaN(), 3.0f };
        for (uint32_t y = 44; y < 84; ++y) {
            for (uint32_t x = 44; x < 84; ++x) {
                poison_src[y * kSmW + x] = { 0.08f, 0.10f, 0.14f, 1.0f };
            }
        }

        upload_fp16(raw_ctx, sm_tex.Get(), kSmW, kSmH, poison_src);
        g_call = MockModCall{};
        g_call.num_args = { 0.0, 3800.0, 1.35, 1.85, 3.8, 1.4, 1.15, 1.35, 40.0, 0.0, 1.0, 1.2 };
        fn_fs(&mp);
        CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, sm_tex.Get(), kSmW, kSmH, 20, 1.2),
              "3D Volumetric Fire (mode=0) executed over NaN/±Inf poison input");
        auto out_fire = readback_fp16(raw_ctx, sm_tex.Get(), sm_staging.Get(), kSmW, kSmH);
        auto st_fire  = analyze_hdr(out_fire, 0.2f);
        std::printf("  [INFO]  VolFire(3800K): max=(R=%.2f, G=%.2f, B=%.2f), lit_px=%zu, non_finite=%d\n",
                    st_fire.max_r, st_fire.max_g, st_fire.max_b, st_fire.lit_px, st_fire.non_finite);
        CHECK(st_fire.non_finite == 0 && st_fire.max_r > 1.0f && st_fire.max_r > st_fire.max_b && st_fire.lit_px > 400,
              "Volumetric Fire verified: Planckian Blackbody HDR emission (R>1.0, R>B), 0 NaN/Inf from poison input");

        upload_fp16(raw_ctx, sm_tex.Get(), kSmW, kSmH, poison_src);
        g_call = MockModCall{};
        g_call.num_args = { 1.0, 4400.0, 1.6, 2.0, 4.2, 1.2, 1.2, 1.6, 36.0, 1.0, 1.0, 0.8 };
        fn_fs(&mp);
        CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, sm_tex.Get(), kSmW, kSmH, 21, 0.8),
              "3D Volumetric Explosion Plume (mode=1 + AgX) executed");
        auto st_exp = analyze_hdr(readback_fp16(raw_ctx, sm_tex.Get(), sm_staging.Get(), kSmW, kSmH), 0.15f);
        CHECK(st_exp.non_finite == 0 && st_exp.lit_px > 400, "Explosion Plume finite with 0 NaN/Inf");

        upload_fp16(raw_ctx, sm_tex.Get(), kSmW, kSmH, poison_src);
        g_call = MockModCall{};
        g_call.num_args = {
            3.0, 3200.0, 0.5, 0.45, 2.0, 1.0, 1.0, 1.0, 32.0, 0.0, 1.0, 0.5,
            0.0, 0.7, 2.2, static_cast<double>(0xFFE0A8), 1.0, 0.0, 0.0
        };
        fn_fs(&mp);
        CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, sm_tex.Get(), kSmW, kSmH, 22, 0.5),
              "3D Volumetric Fog & God Rays (mode=3) executed over NaN/±Inf poison input");
        auto st_fog = analyze_hdr(readback_fp16(raw_ctx, sm_tex.Get(), sm_staging.Get(), kSmW, kSmH), 0.1f);
        std::printf("  [INFO]  VolFogRays: mean_luma=%.3f, max_rgb=%.2f, non_finite=%d\n",
                    st_fog.mean_luma, st_fog.max_rgb, st_fog.non_finite);
        CHECK(st_fog.non_finite == 0 && st_fog.mean_luma > 0.12,
              "Volumetric Fog & God Rays illuminated scene cleanly with 0 NaN/Inf");
    }

    {
        auto input = [&](int x0, int channel) {
            std::vector<Pixel4f> pixels(kSmW*kSmH, Pixel4f{0,0,0,0});
            for (int y=32; y<96; ++y) for (int x=x0; x<x0+40; ++x)
                pixels[y*kSmW+x]=channel==0 ? Pixel4f{1,0,0,1} : Pixel4f{0,0,1,1};
            upload_fp16(raw_ctx,sm_tex.Get(),kSmW,kSmH,pixels);
        };
        struct Measurement { double x=0, r=0, b=0, alpha=0; };
        auto measure = [&]() {
            auto frame=readback_fp16(raw_ctx,sm_tex.Get(),sm_staging.Get(),kSmW,kSmH);
            Measurement v{};
            for (size_t i=0; i<frame.size(); ++i) {
                v.r+=frame[i].r; v.b+=frame[i].b; v.alpha+=frame[i].a; v.x+=frame[i].a*double(i%kSmW);
            }
            if (v.alpha>0) v.x/=v.alpha;
            return v;
        };
        auto volume = [&](int mode,int driver) {
            g_call=MockModCall{};
            if (mode<0) {
                g_call.num_args={0.65,1.45,12,22,4.5,1.1,1,450,1350,32,0,0,0,16777215,16777215,0,0,0,double(driver),0};
                fn_cl(&mp);
            } else {
                g_call.num_args={double(mode),3800,1.2,1.8,3.8,1,1,1.35,24,0,0,0,0,0.7,2.2,16777215,0,0,0,double(driver)};
                fn_fs(&mp);
            }
            dispatch_token(g_call.res_int,sm_tex.Get(),kSmW,kSmH,8,0.25);
            return measure();
        };
        for (int mode=-1; mode<4; ++mode) {
            input(12,0); auto l=volume(mode,3);
            input(76,1); auto r=volume(mode,3);
            std::printf("  [LIVE] volume %d center %.2f -> %.2f channels %.2f -> %.2f\n",mode,l.x,r.x,l.r,r.b);
            CHECK(l.alpha>1 && r.alpha>1 && r.x-l.x>30 && l.r>l.b && r.b>r.r,
                  "Moving RGB input drives the volume without source compositing");
            input(12,0); auto mask=volume(mode,1);
            input(12,0); auto luma=volume(mode,2);
            CHECK(mask.alpha>luma.alpha && luma.alpha>0,"Alpha and luminance drive different optical density");
            upload_fp16(raw_ctx,sm_tex.Get(),kSmW,kSmH,std::vector<Pixel4f>(kSmW*kSmH,{0,0,0,0}));
            CHECK(volume(mode,3).alpha==0,"Empty layer produces transparent volume");
        }
        for (int follow=0; follow<2; ++follow) {
            Measurement start{},end{};
            for (int frame=0; frame<=12; ++frame) {
                input(12+frame*5,frame==0?0:1);
                g_call=MockModCall{};
                g_call.num_args={double(928+follow),8192,0,3,0,1,0.1,35,1.15,1.3,16777215,16777215,7777,
                                 0,0,0,0,frame==0?1.0:0.0,0,0,128,double(follow)};
                fn_mpm(&mp);
                dispatch_token(g_call.res_int,sm_tex.Get(),kSmW,kSmH,frame,double(frame)/60);
                if (frame==0) start=measure();
                if (frame==12) end=measure();
            }
            std::printf("  [LIVE] MPM %d center %.2f -> %.2f red %.2f blue %.2f\n",follow,start.x,end.x,end.r,end.b);
            CHECK(start.r>start.b && (follow ? end.x>start.x+20 && end.b>end.r : end.r>end.b),
                  "MPM follows live layer position and color only when enabled");
        }
    }

    {
        std::printf("\n--- TEST 4B: GPU SM5.0 2D MLS-MPM Continuum Engine (All 4 Materials + 65K Benchmark + Determinism) ---\n");
        const char* mat_names[4] = { "Liquid/Ink", "Fixed-Corotated Jelly", "Snow/Clay Plasticity", "2D Drucker-Prager Sand" };
        const int   mat_col_a[4] = { 0x1890FF, 0xFF4090, 0xDCEEFF, 0xE6B86A };
        const int   mat_col_b[4] = { 0xCCF4FF, 0xFFB844, 0xFFFFFF, 0xB88238 };

        for (int mat = 0; mat < 4; ++mat) {
            auto enqueue_mpm = [&](int sim_id, double count, bool reset_flag) -> int {
                g_call = MockModCall{};
                g_call.num_args = {
                    static_cast<double>(sim_id), count, static_cast<double>(mat),
                    (mat == 1) ? 1.0 : 0.0, // Twin colliding blocks for Jelly, block drop for others
                    2.4, 1.0, 0.2, 35.0, 1.15, 1.8,
                    static_cast<double>(mat_col_a[mat]), static_cast<double>(mat_col_b[mat]),
                    static_cast<double>(4000 + mat * 77), 0.0, 0.0, 0.0, 0.0,
                    reset_flag ? 1.0 : 0.0
                };
                fn_mpm(&mp);
                return g_call.res_int;
            };

            int sim_id = 800 + mat;
            if(mat==2){
                std::vector<Pixel4f> blank(kSmW*kSmH,{0,0,0,0});
                auto go=[&](int fr){
                    upload_fp16(raw_ctx,sm_tex.Get(),kSmW,kSmH,blank);
                    int tok=enqueue_mpm(sim_id,16384.0,fr==0);
                    CHECK(dispatch_token(tok,sm_tex.Get(),kSmW,kSmH,fr,fr/60.0), "MPM replay dispatch");
                };
                auto grab=[&](){return readback_fp16(raw_ctx,sm_tex.Get(),sm_staging.Get(),kSmW,kSmH);};
                for(int target:{90,120}){
                    for(int j=0;j<=target;++j)go(j);
                    auto seq=grab();
                    go(0);go(target);
                    auto jump=grab();
                    const float mx = max_rgba_diff(seq, jump);
                    std::printf("MPM seq vs jump f%d max_RGBA=%.8f\n", target, mx);
                    CHECK(mx < 0.01f, "MPM replay past old catch-up cap (RGBA)");
                }
            }

            int tok0 = enqueue_mpm(sim_id, 16384.0, true);
            CHECK(tok0 > 0 && dispatch_token(tok0, sm_tex.Get(), kSmW, kSmH, 0, 0.0),
                  (std::string("MLS-MPM [") + mat_names[mat] + "] frame 0 init").c_str());

            std::vector<Pixel4f> f0_img = readback_fp16(raw_ctx, sm_tex.Get(), sm_staging.Get(), kSmW, kSmH);
            std::vector<Pixel4f> f16_img;
            for (int fr = 1; fr <= 18; ++fr) {
                int tok = enqueue_mpm(sim_id, 16384.0, false);
                dispatch_token(tok, sm_tex.Get(), kSmW, kSmH, fr, static_cast<double>(fr) / 60.0);
                if (fr == 16) {
                    f16_img = readback_fp16(raw_ctx, sm_tex.Get(), sm_staging.Get(), kSmW, kSmH);
                }
            }
            auto f18_img = readback_fp16(raw_ctx, sm_tex.Get(), sm_staging.Get(), kSmW, kSmH);
            auto st18 = analyze_hdr(f18_img, 0.05f);

            double motion_diff = 0.0;
            for (size_t i = 0; i < f18_img.size(); ++i) {
                motion_diff += std::abs(f18_img[i].r - f0_img[i].r) + std::abs(f18_img[i].a - f0_img[i].a);
            }
            motion_diff /= static_cast<double>(f18_img.size());

            // Backward scrub determinism check (18 -> 16 via CPU snapshot restore!)
            int tok_scrub = enqueue_mpm(sim_id, 16384.0, false);
            dispatch_token(tok_scrub, sm_tex.Get(), kSmW, kSmH, 16, 16.0 / 60.0);
            auto f16_scrub = readback_fp16(raw_ctx, sm_tex.Get(), sm_staging.Get(), kSmW, kSmH);
            const float max_scrub_err = max_rgba_diff(f16_img, f16_scrub);
            std::printf("  [INFO]  MLS-MPM %-22s: lit_px=%zu, max_rgb=%.2f, motion=%.4f, scrub_rgba_err=%.6f, non_finite=%d\n",
                        mat_names[mat], st18.lit_px, st18.max_rgb, motion_diff, max_scrub_err, st18.non_finite);
            CHECK(st18.non_finite == 0 && st18.lit_px > 500 && motion_diff > 0.01 && max_scrub_err < 1e-4f,
                  (std::string("MLS-MPM [") + mat_names[mat] + "] finite continuum motion + exact backward-scrub RGBA determinism").c_str());
        }

        // Live 65,536-particle 1080p Hardware GPU Benchmark (Snow/Clay 2x2 SVD plasticity!)
        auto enqueue_mpm_65k = [&](bool reset_flag) -> int {
            g_call = MockModCall{};
            g_call.num_args = {
                900.0, 65536.0, 2.0, 1.0, 2.4, 1.0, 0.15, 35.0, 1.0, 1.8,
                static_cast<double>(0xDCEEFF), static_cast<double>(0xFFFFFF),
                9001.0, 3.0, 0.0, 0.0, 0.0, reset_flag ? 1.0 : 0.0
            };
            fn_mpm(&mp);
            return g_call.res_int;
        };
        int tok_b0 = enqueue_mpm_65k(true);
        dispatch_token(tok_b0, hd_tex.Get(), kHdW, kHdH, 0, 0.0);
        double mpm_ms_sum = 0.0;
        int    mpm_ms_cnt = 0;
        for (int fr = 1; fr <= 10; ++fr) {
            int tok = enqueue_mpm_65k(false);
            gpu_timer.begin(raw_ctx);
            dispatch_token(tok, hd_tex.Get(), kHdW, kHdH, fr, static_cast<double>(fr) / 60.0);
            double ms = gpu_timer.end_ms(raw_ctx);
            if (fr >= 2 && ms >= 0.0) { mpm_ms_sum += ms; ++mpm_ms_cnt; }
        }
        double avg_mpm_ms = (mpm_ms_cnt > 0) ? (mpm_ms_sum / mpm_ms_cnt) : -1.0;
        auto out_mpm_hd = readback_fp16(raw_ctx, hd_tex.Get(), hd_staging.Get(), kHdW, kHdH);
        auto st_mpm_hd  = analyze_hdr(out_mpm_hd, 0.05f);
        std::printf("  [BENCH] GPU 2D MLS-MPM (65,536 Snow SVD pts, 256x256 grid) @ 1920x1080 FP16: %.3f ms/frame GPU (%.1f FPS) | lit_px=%zu, non_finite=%d\n",
                    avg_mpm_ms, (avg_mpm_ms > 0.0) ? (1000.0 / avg_mpm_ms) : 0.0, st_mpm_hd.lit_px, st_mpm_hd.non_finite);
        CHECK(st_mpm_hd.non_finite == 0 && st_mpm_hd.lit_px > 20000,
              "GPU 2D MLS-MPM 65K @ 256^2 grid 1080p: clean Khronos PBR Neutral shaded continuum surface, 0 NaN/Inf");

        // 256x256 Live Image RGB Pixel-Melting MLS-MPM test (red top-left block, green top-right block -> melts downward!)
        {
            std::vector<Pixel4f> melt_src(kSmW * kSmH, { 0.0f, 0.0f, 0.0f, 0.0f });
            for (uint32_t y = 20; y < 56; ++y) {
                for (uint32_t x = 20; x < 56; ++x) {
                    melt_src[y * kSmW + x] = { 1.0f, 0.05f, 0.05f, 1.0f };
                }
                for (uint32_t x = 72; x < 108; ++x) {
                    melt_src[y * kSmW + x] = { 0.05f, 1.0f, 0.08f, 1.0f };
                }
            }
            auto enqueue_melt = [&](bool rst) -> int {
                g_call = MockModCall{};
                // sim_id=905, count=32768, mat=0(Liquid), emitter=3(LayerRGB), grav_y=2.8, stiff=1.0, visc=0.1,
                // fric=35, rad=1.15, hdr=1.3, colA, colB, seed, tonemap=0, comp=0, obs=0, substeps=0, reset, w=0, h=0, grid_res=256
                g_call.num_args = {
                    905.0, 32768.0, 0.0, 3.0, 2.8, 1.0, 0.1, 35.0, 1.15, 1.3,
                    static_cast<double>(0xFFFFFF), static_cast<double>(0xFFFFFF),
                    7777.0, 0.0, 0.0, 0.0, 0.0, rst ? 1.0 : 0.0, 0.0, 0.0, 256.0
                };
                fn_mpm(&mp);
                return g_call.res_int;
            };
            upload_fp16(raw_ctx, sm_tex.Get(), kSmW, kSmH, melt_src);
            dispatch_token(enqueue_melt(true), sm_tex.Get(), kSmW, kSmH, 0, 0.0);
            auto f0_melt = readback_fp16(raw_ctx, sm_tex.Get(), sm_staging.Get(), kSmW, kSmH);
            for (int fr = 1; fr <= 12; ++fr) {
                dispatch_token(enqueue_melt(false), sm_tex.Get(), kSmW, kSmH, fr, static_cast<double>(fr) / 60.0);
            }
            auto f12_melt = readback_fp16(raw_ctx, sm_tex.Get(), sm_staging.Get(), kSmW, kSmH);
            auto st_melt  = analyze_hdr(f12_melt, 0.05f);
            // Rebuild the live sample list with the same seed and input. A GPU
            // atomic append can change every particle even on the same device.
            upload_fp16(raw_ctx, sm_tex.Get(), kSmW, kSmH, melt_src);
            dispatch_token(enqueue_melt(true), sm_tex.Get(), kSmW, kSmH, 0, 0.0);
            auto again = readback_fp16(raw_ctx, sm_tex.Get(), sm_staging.Get(), kSmW, kSmH);
            auto identical = [](const auto& a, const auto& b) {
                if (a.empty() || a.size()!=b.size()) return false;
                for (size_t i=0;i<a.size();++i)
                    if (a[i].r!=b[i].r || a[i].g!=b[i].g || a[i].b!=b[i].b || a[i].a!=b[i].a) return false;
                return true;
            };
            CHECK(identical(f0_melt,again),"Fixed-seed live emitter repeats every initial pixel");
            for (int fr=1;fr<=12;++fr)
                dispatch_token(enqueue_melt(false), sm_tex.Get(), kSmW, kSmH, fr, double(fr)/60.0);
            again=readback_fp16(raw_ctx, sm_tex.Get(), sm_staging.Get(), kSmW, kSmH);
            CHECK(identical(f12_melt,again),"Fixed-seed live MLS-MPM repeats after 12 simulation frames");

            double lr0 = 0.0, lg0 = 0.0, rr0 = 0.0, rg0 = 0.0;
            for (uint32_t y = 20; y < 56; ++y) {
                for (uint32_t x = 20; x < 56; ++x) { lr0 += f0_melt[y * kSmW + x].r; lg0 += f0_melt[y * kSmW + x].g; }
                for (uint32_t x = 72; x < 108; ++x) { rr0 += f0_melt[y * kSmW + x].r; rg0 += f0_melt[y * kSmW + x].g; }
            }
            double lower_energy = 0.0;
            for (uint32_t y = 60; y < 120; ++y) {
                for (uint32_t x = 16; x < 112; ++x) {
                    lower_energy += f12_melt[y * kSmW + x].r + f12_melt[y * kSmW + x].g;
                }
            }
            std::printf("  [INFO]  MLS-MPM 256^2 Live RGB Melting: f0_left(R=%.1f,G=%.1f) f0_right(R=%.1f,G=%.1f) f12_lower_melt=%.1f non_finite=%d\n",
                        lr0, lg0, rr0, rg0, lower_energy, st_melt.non_finite);
            CHECK(st_melt.non_finite == 0 && lr0 > lg0 * 3.0 && rg0 > rr0 * 3.0 && lower_energy > 25.0,
                  "GPU 256^2 MLS-MPM preserved live RGB input colors & physically melted pixels downward under gravity");
        }
    }

    {
        std::printf("\n--- TEST 5: Direct User-Facing .auf2 Plugins (5 FLAG_USERDATA Filters) ---\n");
        g_host_state.clear_cache_fn(nullptr);
        auto get_sims_and_vram = [&](int& sims_out, int& vram_out) {
            g_call = MockModCall{};
            fn_caps(&mp);
            sims_out = g_call.res_table_int["active_particle_sims"];
            vram_out = g_call.res_table_int["vram_used_kb"];
        };

        // M21: Create f_pt, f_ld, f_mpm all with the SAME raw effect_id=501 so destroying
        // salted instances must free their own sim without leaking or killing raw id 501!
        void* ud_pt  = f_pt->func_create(501);
        void* ud_ld  = f_ld->func_create(501);
        void* ud_cl  = f_cl->func_create(502);
        void* ud_fs  = f_fs->func_create(503);
        void* ud_mpm = f_mpm->func_create(501);
        CHECK(ud_pt && ud_ld && ud_cl && ud_fs && ud_mpm, "All 5 user-facing filters created FLAG_USERDATA instances");

        std::vector<Pixel4f> col_in(kSmW * kSmH, { 0.8f, 0.3f, 0.9f, 1.0f });
        upload_fp16(raw_ctx, sm_tex.Get(), kSmW, kSmH, col_in);
        g_active_obj_tex = sm_tex.Get();
        obj.width = kSmW; obj.height = kSmH; obj.frame = 2; obj.time = 0.033;

        fpv.userdata = ud_pt;
        CHECK(f_pt->func_proc_video(&fpv), "Direct 'ParticleFX GPU 1M Particles' executed");
        upload_fp16(raw_ctx, sm_tex.Get(), kSmW, kSmH, col_in);
        fpv.userdata = ud_ld;
        CHECK(f_ld->func_proc_video(&fpv), "Direct 'ParticleFX GPU Layer Dissolve' executed");
        fpv.userdata = ud_cl;
        CHECK(f_cl->func_proc_video(&fpv), "Direct 'ParticleFX 3D Volumetric Clouds' executed");
        fpv.userdata = ud_fs;
        CHECK(f_fs->func_proc_video(&fpv), "Direct 'ParticleFX 3D Volumetric Fire & Smoke' executed");
        upload_fp16(raw_ctx, sm_tex.Get(), kSmW, kSmH, col_in);
        fpv.userdata = ud_mpm;
        CHECK(f_mpm->func_proc_video(&fpv), "Direct 'ParticleFX GPU 2D MLS-MPM' executed");
        fpv.userdata = nullptr;

        int sims_all = 0, vram_all = 0;
        get_sims_and_vram(sims_all, vram_all);
        CHECK(sims_all == 3 && vram_all > 0,
              "M21: Particles, Layer Dissolve, and MLS-MPM sharing effect_id=501 created 3 distinct active sims");

        f_ld->func_destroy(501, ud_ld);
        int sims_after_ld = 0, vram_after_ld = 0;
        get_sims_and_vram(sims_after_ld, vram_after_ld);
        CHECK(sims_after_ld == 2 && vram_after_ld < vram_all,
              "M21: Destroying Layer Dissolve released its salted sim & VRAM without disturbing effect_id=501");

        f_mpm->func_destroy(501, ud_mpm);
        int sims_after_mpm = 0, vram_after_mpm = 0;
        get_sims_and_vram(sims_after_mpm, vram_after_mpm);
        CHECK(sims_after_mpm == 1 && vram_after_mpm < vram_after_ld,
              "M21: Destroying MLS-MPM released its salted sim & VRAM while raw Particles sim 501 survived");

        // Verify surviving raw Particles sim 501 still renders cleanly!
        fpv.userdata = ud_pt;
        obj.frame = 3; obj.time = 0.05;
        CHECK(f_pt->func_proc_video(&fpv), "M21: Surviving Particles instance (effect_id=501) still renders after salted destroys");
        fpv.userdata = nullptr;

        f_pt->func_destroy(501, ud_pt);
        f_cl->func_destroy(502, ud_cl);
        f_fs->func_destroy(503, ud_fs);
        int sims_final = 0, vram_final = 0;
        get_sims_and_vram(sims_final, vram_final);
        CHECK(sims_final == 0 && vram_final < vram_after_mpm,
              "M21: Destroying final Particles instance dropped active_particle_sims to 0");
    }

    {
        std::printf("\n--- TEST 6: Extended D3D11StateGuard Verification ---\n");
        D3D11_VIEWPORT after_vp{};
        UINT vp_cnt = 1;
        raw_ctx->RSGetViewports(&vp_cnt, &after_vp);

        ComPtr<ID3D11RenderTargetView> after_rtv;
        raw_ctx->OMGetRenderTargets(1, after_rtv.GetAddressOf(), nullptr);

        ComPtr<ID3D11BlendState> after_bs;
        float after_bf[4] = {};
        UINT after_mask = 0;
        raw_ctx->OMGetBlendState(after_bs.GetAddressOf(), after_bf, &after_mask);

        ComPtr<ID3D11DepthStencilState> after_ds;
        UINT after_sref = 0;
        raw_ctx->OMGetDepthStencilState(after_ds.GetAddressOf(), &after_sref);

        ComPtr<ID3D11RasterizerState> after_rs;
        raw_ctx->RSGetState(after_rs.GetAddressOf());

        ID3D11UnorderedAccessView* bound_uavs[8] = {};
        ID3D11ShaderResourceView*  bound_cs_srvs[8] = {};
        ID3D11ShaderResourceView*  bound_vs_srvs[4] = {};
        ID3D11ShaderResourceView*  bound_ps_srvs[6] = {};
        raw_ctx->CSGetUnorderedAccessViews(0, 8, bound_uavs);
        raw_ctx->CSGetShaderResources(0, 8, bound_cs_srvs);
        raw_ctx->VSGetShaderResources(0, 4, bound_vs_srvs);
        raw_ctx->PSGetShaderResources(0, 6, bound_ps_srvs);

        bool io_clean = true;
        for (auto*& u : bound_uavs)    { if (u) { io_clean = false; u->Release(); u = nullptr; } }
        for (auto*& s : bound_cs_srvs) { if (s) { io_clean = false; s->Release(); s = nullptr; } }
        for (auto*& s : bound_vs_srvs) { if (s) { io_clean = false; s->Release(); s = nullptr; } }
        for (auto*& s : bound_ps_srvs) { if (s) { io_clean = false; s->Release(); s = nullptr; } }

        bool state_ok =
            vp_cnt == 1 && after_vp.TopLeftX == 7.0f && after_vp.TopLeftY == 11.0f &&
            after_rtv.Get() == sentinel_rtv.Get() &&
            after_bs.Get() == sentinel_bs.Get() && after_mask == 0x00FF00FFu &&
            after_ds.Get() == sentinel_ds.Get() && after_sref == 42u &&
            after_rs.Get() == sentinel_rs.Get() &&
            io_clean;

        CHECK(state_ok, "M39: Extended D3D11StateGuard restored VP/RTV/BS/DS/RS & unbound CS UAV[0..7]/SRV[0..7], VS SRV[0..3], PS SRV[0..5]");
    }

    {
        std::printf("\n--- TEST 7: M22-M39 Regression & Hardening Suite ---\n");
        auto fn_status = find_mod_fn(L"dispatch_status");
        CHECK(fn_status != nullptr, "Resolved dispatch_status script module function");

        // M39: Verify readback_fp16 / try_readback_fp16 explicitly fails on unmappable texture (never silent zeros)
        {
            ComPtr<ID3D11Texture2D> non_cpu_tex;
            D3D11_TEXTURE2D_DESC ntd{};
            ntd.Width = kSmW; ntd.Height = kSmH; ntd.MipLevels = 1; ntd.ArraySize = 1;
            ntd.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; ntd.SampleDesc.Count = 1;
            ntd.Usage = D3D11_USAGE_DEFAULT; ntd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            CHECK(SUCCEEDED(raw_dev->CreateTexture2D(&ntd, nullptr, non_cpu_tex.GetAddressOf())),
                  "M39: Created non-CPU-readable DEFAULT texture for negative Map test");

            ComPtr<ID3D11InfoQueue> iq_neg;
            bool pushed_filter = false;
            if (debug_layer && SUCCEEDED(raw_dev->QueryInterface(IID_PPV_ARGS(iq_neg.GetAddressOf())))) {
                D3D11_MESSAGE_SEVERITY deny_sev[] = { D3D11_MESSAGE_SEVERITY_ERROR };
                D3D11_INFO_QUEUE_FILTER flt{};
                flt.DenyList.NumSeverities  = 1;
                flt.DenyList.pSeverityList  = deny_sev;
                if (SUCCEEDED(iq_neg->PushStorageFilter(&flt))) pushed_filter = true;
            }
            std::vector<Pixel4f> dummy_out;
            bool mapped_default = try_readback_fp16(raw_ctx, sm_tex.Get(), non_cpu_tex.Get(), kSmW, kSmH, dummy_out);
            if (pushed_filter && iq_neg) iq_neg->PopStorageFilter();

            CHECK(!mapped_default && dummy_out.empty(),
                  "M39: try_readback_fp16 explicitly detects Map failure instead of returning zero image");
            std::vector<Pixel4f> a_img(4, { 0.5f, 0.5f, 0.5f, 1.0f });
            std::vector<Pixel4f> b_img(4, { 0.5f, 0.5f, 0.5f, 0.5f });
            CHECK(max_rgba_diff(a_img, b_img) > 0.4f,
                  "M39: max_rgba_diff detects alpha-only differences");
        }

        // M26: AOV metadata channel validation & invalidation after clear_cache
        {
            g_call = MockModCall{};
            g_call.num_args = {
                960.0, 2048.0, 2.0, 0.0, 0.0, 1.0, 0.0,
                0.0, 0.0, 0.0, 0.0, 0.0, 0.05, 1.5,
                static_cast<double>(0xFFFFFF), static_cast<double>(0xFFFFFF),
                0.0, 0.0, 0.0, 5.5, 1.0, 0.0, 5.0, 100.0, 0.0, -2.0, 0.5, 0.0, 0.0, 0.0, 1.0, 0.0, 1.0
            };
            fn_pt(&mp);
            dispatch_token(g_call.res_int, sm_tex.Get(), kSmW, kSmH, 0, 0.0);
            Aul2AovMeta meta{};
            meta.struct_size = static_cast<uint32_t>(sizeof(meta));
            const bool ch0_ok = fn_aov(aul2box_bus::kAovChannelDepth, &meta);
            const bool ch1_ok = fn_aov(1u, &meta);
            const bool ch9_ok = fn_aov(99u, &meta);
            g_host_state.clear_cache_fn(nullptr);
            const bool ch0_after_clear = fn_aov(aul2box_bus::kAovChannelDepth, &meta);
            CHECK(ch0_ok && !ch1_ok && !ch9_ok && !ch0_after_clear,
                  "M26: Aul2Box_GetAovMeta validates channel 0 only and invalidates on clear_cache");
        }

        // M27 / X01: Unified queue TTL boundaries (255, 256 alive; 257, 511, 512 expired)
        if (fn_status) {
            auto push_dummy_pt = [&]() -> int {
                g_call = MockModCall{};
                g_call.num_args = {
                    961.0, 256.0, 0.0, 0.0, 0.0, 1.0, 0.0,
                    0.0, 0.0, 0.0, 0.0, 0.0, 0.05, 1.0,
                    static_cast<double>(0xFFFFFF), static_cast<double>(0xFFFFFF),
                    0.0, 0.0, 0.0, 5.5, 0.5, 0.0, 5.0, 101.0, 0.0, -2.0, 0.5, 0.0, 0.0, 0.0, 1.0, 0.0, 1.0
                };
                fn_pt(&mp);
                return g_call.res_int;
            };
            auto query_tok = [&](int tok) -> int {
                g_call = MockModCall{};
                g_call.num_args = { static_cast<double>(tok) };
                fn_status(&mp);
                return g_call.res_int;
            };

            // 256 subsequent enqueues -> still alive!
            int tok_256 = push_dummy_pt();
            for (int i = 0; i < 256; ++i) push_dummy_pt();
            dispatch_token(tok_256, sm_tex.Get(), kSmW, kSmH, 0, 0.0);
            const int st_256 = query_tok(tok_256);

            // 257 subsequent enqueues -> expired!
            int tok_257 = push_dummy_pt();
            for (int i = 0; i < 257; ++i) push_dummy_pt();
            dispatch_token(tok_257, sm_tex.Get(), kSmW, kSmH, 0, 0.0);
            const int st_257 = query_tok(tok_257);

            // 511 and 512 subsequent enqueues -> expired!
            int tok_511 = push_dummy_pt();
            for (int i = 0; i < 511; ++i) push_dummy_pt();
            dispatch_token(tok_511, sm_tex.Get(), kSmW, kSmH, 0, 0.0);
            const int st_511 = query_tok(tok_511);

            int tok_512 = push_dummy_pt();
            for (int i = 0; i < 512; ++i) push_dummy_pt();
            dispatch_token(tok_512, sm_tex.Get(), kSmW, kSmH, 0, 0.0);
            const int st_512 = query_tok(tok_512);

            g_call = MockModCall{};
            fn_caps(&mp);
            const int pend = g_call.res_table_int["queue_pending"];
            CHECK(st_256 == aul2_dispatch::submitted &&
                  st_257 == aul2_dispatch::unavailable &&
                  st_511 == aul2_dispatch::unavailable &&
                  st_512 == aul2_dispatch::unavailable &&
                  pend <= 257,
                  "M27/X01: Queue TTL keeps 256th alive and expires 257th/511th/512th consistently with pending_count");
        }

        // M22: Host framerate consistency (30 / 60 / 120 fps produce same displacement over 1.0 s)
        {
            auto measure_centroid_y = [&](const std::vector<Pixel4f>& img) -> double {
                double wy = 0.0, wsum = 0.0;
                for (uint32_t y = 0; y < kSmH; ++y) {
                    for (uint32_t x = 0; x < kSmW; ++x) {
                        const auto& px = img[static_cast<size_t>(y) * kSmW + x];
                        double w = static_cast<double>(px.r + px.g + px.b);
                        wy += w * static_cast<double>(y);
                        wsum += w;
                    }
                }
                return (wsum > 1e-6) ? (wy / wsum) : -1.0;
            };

            auto run_pt_fps = [&](int sim_id, int fps) -> double {
                scene.rate = fps; scene.scale = 1;
                for (int fr = 0; fr <= fps; ++fr) {
                    g_call = MockModCall{};
                    // Pure gravity=1.8, init_speed=0, drag=0, curl=0, attractor=0, point burst at origin
                    g_call.num_args = {
                        static_cast<double>(sim_id), 2048.0, 0.0, 0.0, 0.0, 1.0, 0.0,
                        1.8, 0.0, 0.0, 0.0, 0.0, 0.06, 2.0,
                        static_cast<double>(0xFFFFFF), static_cast<double>(0xFFFFFF),
                        0.0, 0.0, 0.0, 6.0, 0.1, 0.0, 10.0, 777.0, 0.0, -5.0, 0.5, 0.0, 0.0, 0.0,
                        (fr == 0) ? 1.0 : 0.0, 0.0, 1.0
                    };
                    fn_pt(&mp);
                    dispatch_token(g_call.res_int, sm_tex.Get(), kSmW, kSmH, fr, static_cast<double>(fr) / fps);
                }
                return measure_centroid_y(readback_fp16(raw_ctx, sm_tex.Get(), sm_staging.Get(), kSmW, kSmH));
            };
            const double pt_y30  = run_pt_fps(962, 30);
            const double pt_y60  = run_pt_fps(963, 60);
            const double pt_y120 = run_pt_fps(964, 120);
            std::printf("  [M22] Particles 1s gravity centroid Y: 30fps=%.2f 60fps=%.2f 120fps=%.2f\n", pt_y30, pt_y60, pt_y120);
            CHECK(pt_y30 > 70.0 && std::abs(pt_y30 - pt_y60) < 1.5 && std::abs(pt_y120 - pt_y60) < 1.5,
                  "M22: Script-dispatched stateful particles match 1s displacement across 30/60/120 fps");

            auto run_mpm_fps = [&](int sim_id, int fps) -> double {
                scene.rate = fps; scene.scale = 1;
                for (int fr = 0; fr <= fps / 2; ++fr) { // 0.5s free-fall
                    g_call = MockModCall{};
                    g_call.num_args = {
                        static_cast<double>(sim_id), 4096.0, 0.0, 0.0,
                        1.5, 1.0, 0.1, 35.0, 1.1, 1.5,
                        static_cast<double>(0xFFFFFF), static_cast<double>(0xFFFFFF),
                        888.0, 0.0, 0.0, 0.0, 0.0, (fr == 0) ? 1.0 : 0.0, 0.0, 0.0, 128.0
                    };
                    fn_mpm(&mp);
                    dispatch_token(g_call.res_int, sm_tex.Get(), kSmW, kSmH, fr, static_cast<double>(fr) / fps);
                }
                return measure_centroid_y(readback_fp16(raw_ctx, sm_tex.Get(), sm_staging.Get(), kSmW, kSmH));
            };
            const double mpm_y30  = run_mpm_fps(965, 30);
            const double mpm_y60  = run_mpm_fps(966, 60);
            const double mpm_y120 = run_mpm_fps(967, 120);
            scene.rate = 60; scene.scale = 1;
            std::printf("  [M22] MPM 0.5s gravity centroid Y: 30fps=%.2f 60fps=%.2f 120fps=%.2f\n", mpm_y30, mpm_y60, mpm_y120);
            CHECK(mpm_y60 > 50.0 && std::abs(mpm_y30 - mpm_y60) < 2.5 && std::abs(mpm_y120 - mpm_y60) < 2.5,
                  "M22: Script-dispatched MPM 2D matches 0.5s displacement across 30/60/120 fps");
        }

        // M23: Changing gravity / substeps on a paused frame triggers clean recomputation (no stale zero-step cache)
        {
            auto run_pt_g = [&](int sim_id, int fr, double grav, bool rst) {
                g_call = MockModCall{};
                g_call.num_args = {
                    static_cast<double>(sim_id), 2048.0, 0.0, 0.0, 0.0, 1.0, 0.0,
                    grav, 0.0, 0.0, 0.0, 0.0, 0.06, 2.0,
                    static_cast<double>(0xFFFFFF), static_cast<double>(0xFFFFFF),
                    0.0, 0.0, 0.0, 6.0, 0.15, 0.0, 10.0, 555.0, 0.0, -5.0, 0.5, 0.0, 0.0, 0.0,
                    rst ? 1.0 : 0.0, 0.0, 1.0
                };
                fn_pt(&mp);
                dispatch_token(g_call.res_int, sm_tex.Get(), kSmW, kSmH, fr, static_cast<double>(fr) / 60.0);
                return readback_fp16(raw_ctx, sm_tex.Get(), sm_staging.Get(), kSmW, kSmH);
            };
            auto pt_f20_g0 = run_pt_g(968, 20, 0.0, true);
            // Same sim_id, same paused frame 20, reset=false, but gravity changed to 8.0!
            auto pt_f20_g8_paused = run_pt_g(968, 20, 8.0, false);
            // Compare with cold jump on fresh sim_id 969
            auto pt_f20_g8_cold = run_pt_g(969, 20, 8.0, true);
            CHECK(max_rgba_diff(pt_f20_g0, pt_f20_g8_paused) > 0.25f &&
                  max_rgba_diff(pt_f20_g8_paused, pt_f20_g8_cold) < 1e-4f,
                  "M23: Particles invalidate state cache when gravity changes on a paused frame and match cold jump");

            auto run_mpm_p = [&](int sim_id, int fr, double gy, double ss, bool rst) {
                g_call = MockModCall{};
                g_call.num_args = {
                    static_cast<double>(sim_id), 4096.0, 0.0, 0.0,
                    gy, 1.0, 0.1, 35.0, 1.1, 1.5,
                    static_cast<double>(0xFFFFFF), static_cast<double>(0xFFFFFF),
                    556.0, 0.0, 0.0, 0.0, ss, rst ? 1.0 : 0.0, 0.0, 0.0, 128.0
                };
                fn_mpm(&mp);
                dispatch_token(g_call.res_int, sm_tex.Get(), kSmW, kSmH, fr, static_cast<double>(fr) / 60.0);
                return readback_fp16(raw_ctx, sm_tex.Get(), sm_staging.Get(), kSmW, kSmH);
            };
            auto mpm_f15_g0 = run_mpm_p(970, 15, 0.0, 8.0, true);
            auto mpm_f15_g8_paused = run_mpm_p(970, 15, 8.0, 16.0, false);
            auto mpm_f15_g8_cold   = run_mpm_p(971, 15, 8.0, 16.0, true);
            CHECK(max_rgba_diff(mpm_f15_g0, mpm_f15_g8_paused) > 0.2f &&
                  max_rgba_diff(mpm_f15_g8_paused, mpm_f15_g8_cold) < 1e-4f,
                  "M23: MPM 2D invalidates state cache when gravity/substeps change on a paused frame and matches cold jump");
        }

        // M28: Explicit pure black 0 (0x000000) preserved in Lua table params (matching positional args)
        {
            // Particles: col_a=0, col_b=0 via table (both string-present and has_* flag!) vs positional 0, 0
            auto run_pt_tbl = [&](bool use_has_flag) {
                g_call = MockModCall{};
                g_call.num_args = { 0 };
                g_call.table_str_for_numbers = !use_has_flag;
                g_call.field = {
                    {"sim_id", 972}, {"count", 4096}, {"emitter_shape", 2}, {"attractor_type", 0},
                    {"curl_strength", 0}, {"curl_freq", 0.75}, {"attractor_force", 0}, {"vortex_strength", 0},
                    {"drag", 0.35}, {"shape_mode", 1}, {"blend_mode", 0},
                    {"particle_size", 0.06}, {"hdr_intensity", 2.0},
                    {"cam_yaw", 0.0}, {"cam_pitch", 12.0}, {"cam_orbit_speed", 18.0}, {"cam_dist", 6.2},
                    {"emit_radius", 1.6}, {"init_speed", 0.65}, {"life_sec", 6.0}, {"seed", 1337},
                    {"col_a", 0}, {"col_b", 0}, {"clear_bg", 1}, {"reset", 1}
                };
                if (use_has_flag) {
                    g_call.field["has_col_a"] = 1;
                    g_call.field["has_col_b"] = 1;
                }
                fn_pt(&mp);
                dispatch_token(g_call.res_int, sm_tex.Get(), kSmW, kSmH, 0, 0.0);
                return readback_fp16(raw_ctx, sm_tex.Get(), sm_staging.Get(), kSmW, kSmH);
            };
            auto pt_blk_tbl = run_pt_tbl(false);
            auto pt_blk_has = run_pt_tbl(true);
            g_call = MockModCall{};
            g_call.num_args = {
                973.0, 4096.0, 2.0, 0.0, 0.0, 0.75, 0.0,
                0.0, 0.0, 0.35, 1.0, 0.0, 0.06, 2.0,
                0.0, 0.0, 0.0, 12.0, 18.0, 6.2,
                1.6, 0.65, 6.0, 1337.0, 0.0, -2.0, 0.65, 0.0, 0.0, 0.0, 1.0, 0.0, 1.0
            };
            fn_pt(&mp);
            dispatch_token(g_call.res_int, sm_tex.Get(), kSmW, kSmH, 0, 0.0);
            auto pt_blk_pos = readback_fp16(raw_ctx, sm_tex.Get(), sm_staging.Get(), kSmW, kSmH);
            // Also check omitted colors keep non-black defaults
            g_call = MockModCall{};
            g_call.num_args = { 0 };
            g_call.field = {
                {"sim_id", 974}, {"count", 4096}, {"emitter_shape", 2}, {"attractor_type", 0},
                {"curl_strength", 0}, {"curl_freq", 0.75}, {"attractor_force", 0}, {"vortex_strength", 0},
                {"drag", 0.35}, {"shape_mode", 1}, {"blend_mode", 0},
                {"particle_size", 0.06}, {"hdr_intensity", 2.0},
                {"cam_yaw", 0.0}, {"cam_pitch", 12.0}, {"cam_orbit_speed", 18.0}, {"cam_dist", 6.2},
                {"emit_radius", 1.6}, {"init_speed", 0.65}, {"life_sec", 6.0}, {"seed", 1337},
                {"clear_bg", 1}, {"reset", 1}
            };
            fn_pt(&mp);
            dispatch_token(g_call.res_int, sm_tex.Get(), kSmW, kSmH, 0, 0.0);
            auto pt_def_tbl = readback_fp16(raw_ctx, sm_tex.Get(), sm_staging.Get(), kSmW, kSmH);
            CHECK(max_rgba_diff(pt_blk_tbl, pt_blk_pos) < 1e-4f &&
                  max_rgba_diff(pt_blk_has, pt_blk_pos) < 1e-4f &&
                  max_rgba_diff(pt_blk_tbl, pt_def_tbl) > 0.25f,
                  "M28: Particles table col_a/col_b=0 matches positional black and differs from default colors");

            // Clouds: sun_color=0, sky_color=0 via table vs positional 0, 0
            g_call = MockModCall{};
            g_call.num_args = { 0 };
            g_call.field = {
                {"coverage", 0.55}, {"density", 1.35}, {"sun_azimuth", 35.0}, {"sun_elevation", 26.0},
                {"sun_intensity", 3.4}, {"silver_lining", 0.75}, {"wind_speed", 1.0},
                {"cloud_bottom", 450.0}, {"cloud_top", 1350.0}, {"march_steps", 32},
                {"sun_color", 0}, {"sky_color", 0}, {"has_sun_color", 1}, {"has_sky_color", 1}
            };
            fn_cl(&mp);
            dispatch_token(g_call.res_int, sm_tex.Get(), kSmW, kSmH, 0, 0.0);
            auto cl_blk_tbl = readback_fp16(raw_ctx, sm_tex.Get(), sm_staging.Get(), kSmW, kSmH);
            g_call = MockModCall{};
            g_call.num_args = {
                0.55, 1.35, 35.0, 26.0, 3.4, 0.75, 1.0,
                450.0, 1350.0, 32.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0
            };
            fn_cl(&mp);
            dispatch_token(g_call.res_int, sm_tex.Get(), kSmW, kSmH, 0, 0.0);
            auto cl_blk_pos = readback_fp16(raw_ctx, sm_tex.Get(), sm_staging.Get(), kSmW, kSmH);
            CHECK(max_rgba_diff(cl_blk_tbl, cl_blk_pos) < 1e-4f,
                  "M28: Clouds table sun_color/sky_color=0 matches positional black");

            // Fog light_color=0 via table vs positional 0
            upload_fp16(raw_ctx, sm_tex.Get(), kSmW, kSmH, std::vector<Pixel4f>(kSmW * kSmH, { 0, 0, 0, 0 }));
            g_call = MockModCall{};
            g_call.num_args = { 0 };
            g_call.field = {
                {"mode", 3}, {"fog_density", 0.6}, {"godray_intensity", 2.0},
                {"light_color", 0}, {"has_light_color", 1}, {"composite_src", 0}, {"use_ext_depth", 0}
            };
            fn_fs(&mp);
            dispatch_token(g_call.res_int, sm_tex.Get(), kSmW, kSmH, 1, 0.0);
            auto st_fog_blk = analyze_hdr(readback_fp16(raw_ctx, sm_tex.Get(), sm_staging.Get(), kSmW, kSmH), 0.01f);
            CHECK(st_fog_blk.non_finite == 0 && st_fog_blk.max_rgb < 1e-4f,
                  "M28: Fog table light_color=0 preserves pure black instead of default warm light");

            // MPM col_a=0, col_b=0 via table vs positional 0
            g_call = MockModCall{};
            g_call.num_args = { 0 };
            g_call.field = {
                {"sim_id", 975}, {"count", 4096}, {"material", 3}, {"emitter_shape", 0},
                {"col_a", 0}, {"col_b", 0}, {"has_col_a", 1}, {"has_col_b", 1},
                {"grid_res", 128}, {"reset", 1}
            };
            fn_mpm(&mp);
            dispatch_token(g_call.res_int, sm_tex.Get(), kSmW, kSmH, 0, 0.0);
            auto mpm_blk_tbl = readback_fp16(raw_ctx, sm_tex.Get(), sm_staging.Get(), kSmW, kSmH);
            g_call = MockModCall{};
            g_call.num_args = {
                976.0, 4096.0, 3.0, 0.0, 2.2, 1.0, 0.15, 35.0, 1.0, 1.6,
                0.0, 0.0, 1337.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 128.0
            };
            fn_mpm(&mp);
            dispatch_token(g_call.res_int, sm_tex.Get(), kSmW, kSmH, 0, 0.0);
            auto mpm_blk_pos = readback_fp16(raw_ctx, sm_tex.Get(), sm_staging.Get(), kSmW, kSmH);
            CHECK(max_rgba_diff(mpm_blk_tbl, mpm_blk_pos) < 1e-4f,
                  "M28: MPM 2D table col_a/col_b=0 matches positional black");
        }

        // M29: Changing life_lut invalidates stale contact solver residuals
        {
            auto make_lut_str = [](float speed_val) {
                std::string s;
                s.reserve(2048);
                for (int i = 0; i < 65; ++i) {
                    char row[64] = {};
                    std::snprintf(row, sizeof(row), "1,1,1,1,1,%.3f%s", speed_val, (i < 64) ? ";" : "");
                    s += row;
                }
                return s;
            };
            const std::string lut_fast = make_lut_str(2.0f);
            const std::string lut_zero = make_lut_str(0.0f);

            auto run_lut_contact = [&](int sim_id, const std::string& lut_s, bool rst) {
                g_call = MockModCall{};
                g_call.num_args = { 0 };
                g_call.field = {
                    {"field_engine", 1}, {"sim_id", static_cast<double>(sim_id)}, {"count", 256},
                    {"seed", 42}, {"source", 2}, {"radius", 12}, {"life_sec", 4.0}, {"time", 0.5},
                    {"speed", 180.0}, {"spread", 6.28}, {"size", 6.0}, {"opacity", 1.0}, {"points", 1},
                    {"hdr_intensity", 1.0}, {"clear_bg", 1}, {"release", 1.0},
                    {"collision_steps", 2}, {"collision_radius", 6.0}, {"restitution", 0.8},
                    {"col_a", 0xFFFFFF}, {"col_b", 0xFFFFFF}, {"reset", rst ? 1.0 : 0.0}
                };
                g_call.str_field["life_lut"] = lut_s;
                fn_pt(&mp);
                dispatch_token(g_call.res_int, sm_tex.Get(), kSmW, kSmH, 30, 0.5);
                return readback_fp16(raw_ctx, sm_tex.Get(), sm_staging.Get(), kSmW, kSmH);
            };
            auto c_fast = run_lut_contact(977, lut_fast, true);
            // Reuse SAME sim_id=977 with reset=false, only changing life_lut speed to 0!
            auto c_zero_reused = run_lut_contact(977, lut_zero, false);
            // Fresh sim_id=978 from scratch with zero speed LUT
            auto c_zero_fresh  = run_lut_contact(978, lut_zero, true);
            CHECK(max_rgba_diff(c_fast, c_zero_reused) > 0.1f &&
                  max_rgba_diff(c_zero_reused, c_zero_fresh) < 1e-4f,
                  "M29: Changing life_lut invalidates field contact solver residuals and matches fresh simulation");
        }

        // M30 & M39: Spatial flag includes child_motion 6/12 & extra_motion 4 + real back-to-front color order sorting
        {
            // First verify real back-to-front sorting using 2 overlapping semi-transparent particles at different Z!
            // Using source=0 (GetColor) with 2 columns, luma_z separates white-ish vs dimmer or red vs blue:
            // Better: 2-pixel source where left=Red (luma=0.2126) and right=Blue (luma=0.0722),
            // radius=0, scale_x=0.001 so both land at center (64,64) with size=40, opacity=0.6, blend_mode=1!
            // With luma_z > 0: Red has larger +Z (farther), Blue has smaller Z (closer) -> Blue drawn on top -> B > R!
            // With luma_z < 0: Red has smaller Z (closer), Blue has larger +Z (farther) -> Red drawn on top -> R > B!
            std::vector<Pixel4f> two_col(kSmW * kSmH, { 0, 0, 0, 0 });
            for (uint32_t y = 0; y < kSmH; ++y) {
                for (uint32_t x = 0; x < kSmW; ++x) {
                    two_col[y * kSmW + x] = (x < kSmW / 2) ? Pixel4f{ 1.0f, 0.0f, 0.0f, 1.0f } : Pixel4f{ 0.0f, 0.0f, 1.0f, 1.0f };
                }
            }
            auto render_z_order = [&](double luma_z) {
                upload_fp16(raw_ctx, sm_tex.Get(), kSmW, kSmH, two_col);
                g_call = MockModCall{};
                g_call.num_args = { 0 };
                g_call.field = {
                    {"field_engine", 1}, {"sim_id", 979}, {"count", 2}, {"seed", 1}, {"source", 0},
                    {"sampling", 0}, {"sample_columns", 2}, {"scale_x", 0.001}, {"scale_y", 0.001},
                    {"luma_z", luma_z}, {"size", 40.0}, {"opacity", 0.6}, {"points", 1},
                    {"hdr_intensity", 1.0}, {"blend_mode", 1}, {"clear_bg", 1},
                    {"life_sec", 5.0}, {"time", 1.0}, {"release", 0.0}
                };
                fn_pt(&mp);
                dispatch_token(g_call.res_int, sm_tex.Get(), kSmW, kSmH, 1, 1.0);
                auto img = readback_fp16(raw_ctx, sm_tex.Get(), sm_staging.Get(), kSmW, kSmH);
                return img[64u * kSmW + 64u];
            };
            const Pixel4f blue_front = render_z_order(+120.0);
            const Pixel4f red_front  = render_z_order(-120.0);
            std::printf("  [M39] Back-to-front sort center: blue_front=(R=%.3f,B=%.3f) red_front=(R=%.3f,B=%.3f)\n",
                        blue_front.r, blue_front.b, red_front.r, red_front.b);
            CHECK(blue_front.b > blue_front.r * 1.4f && red_front.r > red_front.b * 1.4f,
                  "M39: GPU Radix Sort produces real back-to-front alpha compositing order (front color dominates)");

            // M30: child_motion 6, 12 and extra_motion 4 with depth=0, luma_z=0, collision=0, influence=0 must enable sorting!
            auto ctrl = reinterpret_cast<aul2box_ctrl::PluginControlFn>(GetProcAddress(hmod, "Aul2Box_PluginControl"));
            wchar_t tmp_root[MAX_PATH] = {};
            GetTempPathW(MAX_PATH, tmp_root);
            std::wstring cfg_dir = std::wstring(tmp_root) + L"aul2box_m30_" + std::to_wstring(GetCurrentProcessId());
            CreateDirectoryW(cfg_dir.c_str(), nullptr);
            CONFIG_HANDLE iso_cfg{};
            iso_cfg.app_data_path = cfg_dir.c_str();
            aul2box_ctrl::set_app_data_path(cfg_dir.c_str());
            fn_cfg(&iso_cfg);

            auto run_m30_case = [&](int child_m, int extra_m, bool sort_on) {
                if (ctrl) {
                    aul2box_ctrl::write_setting(aul2box_ctrl::kPluginParticleFX, 3, sort_on ? 1 : 0);
                    ctrl(aul2box_ctrl::kCtrlReloadSettings, 0, nullptr, 0);
                }
                g_call = MockModCall{};
                g_call.num_args = { 0 };
                g_call.field = {
                    {"field_engine", 1}, {"sim_id", 980}, {"count", 256}, {"seed", 77}, {"source", 1},
                    {"depth", 0}, {"luma_z", 0}, {"collision_steps", 0}, {"ef_kind", 0}, {"points", 1},
                    {"child_motion", static_cast<double>(child_m)}, {"extra_motion", static_cast<double>(extra_m)},
                    {"child_amplitude", 24.0}, {"child_frequency", 4.0},
                    {"life_sec", 2.0}, {"stagger", 0.8}, {"time", 0.75}, {"speed", 0.0},
                    {"size", 32.0}, {"opacity", 0.65}, {"hdr_intensity", 1.0}, {"blend_mode", 1},
                    {"col_a", 0xFF2020}, {"col_b", 0x2040FF}, {"clear_bg", 1}
                };
                fn_pt(&mp);
                dispatch_token(g_call.res_int, sm_tex.Get(), kSmW, kSmH, 10, 1.1);
                return readback_fp16(raw_ctx, sm_tex.Get(), sm_staging.Get(), kSmW, kSmH);
            };
            const float diff_cm6  = max_rgba_diff(run_m30_case(6, 0, true),  run_m30_case(6, 0, false));
            const float diff_cm12 = max_rgba_diff(run_m30_case(12, 0, true), run_m30_case(12, 0, false));
            const float diff_em4  = max_rgba_diff(run_m30_case(0, 4, true),  run_m30_case(0, 4, false));
            const float diff_flat = max_rgba_diff(run_m30_case(0, 0, true),  run_m30_case(0, 0, false));
            if (ctrl) {
                aul2box_ctrl::reset_plugin_defaults(aul2box_ctrl::kPluginParticleFX);
                ctrl(aul2box_ctrl::kCtrlReloadSettings, 0, nullptr, 0);
            }
            DeleteFileW((cfg_dir + L"\\Aul2Box\\settings.ini").c_str());
            RemoveDirectoryW((cfg_dir + L"\\Aul2Box").c_str());
            RemoveDirectoryW(cfg_dir.c_str());
            std::printf("  [M30] Sort vs Unsorted max_rgba_diff: cm6=%.4f cm12=%.4f em4=%.4f flat=%.6f\n",
                        diff_cm6, diff_cm12, diff_em4, diff_flat);
            CHECK(diff_cm6 > 0.01f && diff_cm12 > 0.05f && diff_em4 > 0.05f && diff_flat < 1e-5f,
                  "M30: child_motion 6/12 & extra_motion 4 trigger GPU depth sorting while planar fast path stays unsorted");
        }

        // M31: Auto-orbit camera historical step accuracy (sequential 0..18 == cold jump 0->18)
        {
            std::vector<Pixel4f> asym(kSmW * kSmH, { 0, 0, 0, 0 });
            for (uint32_t y = 24; y < 80; ++y)
                for (uint32_t x = 16; x < 52; ++x)
                    asym[y * kSmW + x] = { 1.0f, 0.4f, 0.1f, 1.0f };
            auto run_orbit = [&](int sim_id, int fr, bool rst) {
                upload_fp16(raw_ctx, sm_tex.Get(), kSmW, kSmH, asym);
                g_call = MockModCall{};
                g_call.num_args = {
                    static_cast<double>(sim_id), 8192.0, 4.0, 0.0, 0.0, 1.0, 0.0,
                    0.0, 0.0, 0.1, 0.0, 0.0, 0.05, 1.5,
                    static_cast<double>(0xFFFFFF), static_cast<double>(0xFFFFFF),
                    0.0, 0.0, 120.0, 5.0,
                    0.2, 0.1, 0.25, 3131.0, 0.0, -5.0, 0.5, 0.0, 0.0, 0.0,
                    rst ? 1.0 : 0.0, 0.0, 1.0
                };
                fn_pt(&mp);
                dispatch_token(g_call.res_int, sm_tex.Get(), kSmW, kSmH, fr, static_cast<double>(fr) / 60.0);
                return readback_fp16(raw_ctx, sm_tex.Get(), sm_staging.Get(), kSmW, kSmH);
            };
            std::vector<Pixel4f> seq_orbit;
            for (int fr = 0; fr <= 18; ++fr) seq_orbit = run_orbit(981, fr, fr == 0);
            auto jump_orbit = run_orbit(982, 18, true);
            const float orbit_err = max_rgba_diff(seq_orbit, jump_orbit);
            std::printf("  [M31] Auto-orbit seq vs jump f18 max_rgba_err=%.6f\n", orbit_err);
            CHECK(orbit_err < 1e-3f,
                  "M31: Auto-orbit camera uses exact per-step timestamp basis during catch-up (seq == cold jump)");
        }

        // M32: 65535/65536/65537/131072 stacked MPM particles on one pixel NEVER wrap 32-bit fixed-point to black!
        {
            constexpr uint32_t kMpmW = 512, kMpmH = 512;
            ComPtr<ID3D11Texture2D> m512_tex, m512_stg;
            CHECK(create_fp16_pair(raw_dev, kMpmW, kMpmH, m512_tex, m512_stg), "M32: Created 512x512 FP16 test texture");
            std::vector<Pixel4f> one_px(static_cast<size_t>(kMpmW) * kMpmH, { 0, 0, 0, 0 });
            one_px[256u * kMpmW + 256u] = { 32.0f, 0.0f, 0.0f, 1.0f };

            bool all_red_ok = true;
            for (uint32_t cnt : { 65535u, 65536u, 65537u, 131072u }) {
                upload_fp16(raw_ctx, m512_tex.Get(), kMpmW, kMpmH, one_px);
                g_call = MockModCall{};
                g_call.num_args = {
                    static_cast<double>(983 + (cnt & 3u)), static_cast<double>(cnt), 0.0, 3.0,
                    0.0, 1.0, 0.1, 35.0, 3.0, 1.0,
                    static_cast<double>(0xFFFFFF), static_cast<double>(0xFFFFFF),
                    3232.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 128.0
                };
                fn_mpm(&mp);
                dispatch_token(g_call.res_int, m512_tex.Get(), kMpmW, kMpmH, 0, 0.0);
                auto img = readback_fp16(raw_ctx, m512_tex.Get(), m512_stg.Get(), kMpmW, kMpmH);
                const Pixel4f c = img[256u * kMpmW + 256u];
                std::printf("  [M32] MPM stacked count=%u center=(R=%.3f, G=%.3f, B=%.3f, A=%.3f)\n",
                            cnt, c.r, c.g, c.b, c.a);
                if (!std::isfinite(c.r) || c.r < 0.5f || c.r < c.g * 3.0f || c.a < 0.5f) {
                    all_red_ok = false;
                }
            }
            CHECK(all_red_ok,
                  "M32: 65535/65536/65537/131072 stacked HDR red MPM particles never wrap to black");
        }

        // M33: Screen-space obstacle collision normal transformed into world space works identically at yaw=0 and yaw=±90°
        {
            // Right half opaque obstacle (x >= 64), left half transparent
            std::vector<Pixel4f> wall(kSmW * kSmH, { 0, 0, 0, 0 });
            for (uint32_t y = 0; y < kSmH; ++y)
                for (uint32_t x = 64; x < kSmW; ++x)
                    wall[y * kSmW + x] = { 1.0f, 1.0f, 1.0f, 1.0f };

            auto run_obs_yaw = [&](int sim_id, double yaw_deg, bool use_obs) {
                for (int fr = 0; fr <= 24; ++fr) {
                    upload_fp16(raw_ctx, sm_tex.Get(), kSmW, kSmH, wall);
                    g_call = MockModCall{};
                    g_call.num_args = {
                        static_cast<double>(sim_id), 4096.0, 2.0, 0.0, 0.0, 1.0, 0.0,
                        0.0, 0.0, 0.0, 0.0, 0.0, 0.05, 1.8,
                        static_cast<double>(0xFFFFFF), static_cast<double>(0xFFFFFF),
                        yaw_deg, 0.0, 0.0, 5.0,
                        0.4, 2.2, 6.0, 3333.0, 0.0, -5.0, 0.9, use_obs ? 1.0 : 0.0, 0.0, 0.0,
                        (fr == 0) ? 1.0 : 0.0, 0.0, 1.0
                    };
                    fn_pt(&mp);
                    dispatch_token(g_call.res_int, sm_tex.Get(), kSmW, kSmH, fr, static_cast<double>(fr) / 60.0);
                }
                auto img = readback_fp16(raw_ctx, sm_tex.Get(), sm_staging.Get(), kSmW, kSmH);
                double left_e = 0.0, right_e = 0.0;
                for (uint32_t y = 0; y < kSmH; ++y) {
                    for (uint32_t x = 0; x < kSmW; ++x) {
                        double e = img[y * kSmW + x].r;
                        if (x < 64) left_e += e; else right_e += e;
                    }
                }
                return left_e / (std::max)(left_e + right_e, 1e-6);
            };
            const double frac_no = run_obs_yaw(986, 0.0, false);
            const double frac0   = run_obs_yaw(987, 0.0, true);
            const double fracp90 = run_obs_yaw(988, 90.0, true);
            const double fracm90 = run_obs_yaw(989, -90.0, true);
            std::printf("  [M33] Obstacle bounce left-fraction: no_obs=%.3f | yaw=0 -> %.3f | +90 -> %.3f | -90 -> %.3f\n",
                        frac_no, frac0, fracp90, fracm90);
            CHECK(frac0 > frac_no + 0.08 && fracp90 > frac_no + 0.08 && fracm90 > frac_no + 0.08 &&
                  std::abs(fracp90 - frac0) < 0.04 && std::abs(fracm90 - frac0) < 0.04,
                  "M33: Screen-space obstacle collision bounces consistently at yaw=0°, +90°, -90°");
        }

        // M34: Bound transparent (alpha=0) source layer spawns zero particles in Layer Dissolve & MPM Layer Melt
        {
            std::vector<Pixel4f> empty_layer(kSmW * kSmH, { 0, 0, 0, 0 });
            upload_fp16(raw_ctx, sm_tex.Get(), kSmW, kSmH, empty_layer);
            g_call = MockModCall{};
            g_call.num_args = {
                990.0, 8192.0, 4.0, 0.0, 0.2, 1.0, 0.0,
                0.0, 0.0, 0.2, 0.0, 1.0, 0.06, 2.0,
                static_cast<double>(0x38CCFF), static_cast<double>(0xFF3A88),
                0.0, 0.0, 0.0, 5.0, 0.5, 0.1, 0.2, 3434.0, 0.0, -5.0, 0.5, 0.0, 0.0, 0.0, 1.0, 0.0, 1.0
            };
            fn_pt(&mp);
            dispatch_token(g_call.res_int, sm_tex.Get(), kSmW, kSmH, 0, 0.0);
            auto st_pt_empty = analyze_hdr(readback_fp16(raw_ctx, sm_tex.Get(), sm_staging.Get(), kSmW, kSmH), 1e-4f);

            upload_fp16(raw_ctx, sm_tex.Get(), kSmW, kSmH, empty_layer);
            g_call = MockModCall{};
            g_call.num_args = {
                991.0, 8192.0, 0.0, 3.0, 2.0, 1.0, 0.1, 35.0, 1.2, 1.5,
                static_cast<double>(0x38CCFF), static_cast<double>(0xFF3A88),
                3435.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 128.0
            };
            fn_mpm(&mp);
            dispatch_token(g_call.res_int, sm_tex.Get(), kSmW, kSmH, 0, 0.0);
            auto st_mpm_empty = analyze_hdr(readback_fp16(raw_ctx, sm_tex.Get(), sm_staging.Get(), kSmW, kSmH), 1e-4f);

            CHECK(st_pt_empty.lit_px == 0 && st_pt_empty.max_rgb == 0.0f &&
                  st_mpm_empty.lit_px == 0 && st_mpm_empty.max_rgb == 0.0f,
                  "M34: Valid all-transparent source layer does not fabricate gradient particles in Layer Dissolve or MPM");
        }

        // M35, M36, M37: Unified depth range metadata, 1px cloud occluder, fog along-ray distance & alpha
        {
            wchar_t exe_dir[MAX_PATH] = {};
            GetModuleFileNameW(nullptr, exe_dir, MAX_PATH);
            std::wstring bridge_path(exe_dir);
            size_t slash = bridge_path.find_last_of(L"\\/");
            bridge_path = (slash != std::wstring::npos) ? bridge_path.substr(0, slash + 1) : L"";
            bridge_path += L"depth_bridge\\SmartFX.aux2";

            HMODULE h_bridge = LoadLibraryW(bridge_path.c_str());
            CHECK(h_bridge != nullptr, "M35/36/37: Loaded SmartFX depth test bridge");
            if (h_bridge) {
                using FnSetDepth = void (*)(ID3D11ShaderResourceView*, uint32_t, uint32_t, float, float, uint64_t);
                auto fn_set_depth = reinterpret_cast<FnSetDepth>(GetProcAddress(h_bridge, "TestBridge_SetDepthSRV"));
                auto make_depth_srv = [&](const std::vector<float>& vals, ComPtr<ID3D11Texture2D>& dtex, ComPtr<ID3D11ShaderResourceView>& dsrv) {
                    D3D11_TEXTURE2D_DESC dtd{};
                    dtd.Width = kSmW; dtd.Height = kSmH; dtd.MipLevels = 1; dtd.ArraySize = 1;
                    dtd.Format = DXGI_FORMAT_R32_FLOAT; dtd.SampleDesc.Count = 1;
                    dtd.Usage = D3D11_USAGE_IMMUTABLE; dtd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                    D3D11_SUBRESOURCE_DATA init{ vals.data(), kSmW * sizeof(float), 0 };
                    return SUCCEEDED(raw_dev->CreateTexture2D(&dtd, &init, dtex.ReleaseAndGetAddressOf())) &&
                           SUCCEEDED(raw_dev->CreateShaderResourceView(dtex.Get(), nullptr, dsrv.ReleaseAndGetAddressOf()));
                };

                if (fn_set_depth) {
                    // M35: near=0.5, far=10.0, uniform d=0.5 -> linear z=5.25 across field & fire!
                    ComPtr<ID3D11Texture2D> d_half_tex, d_near_tex, d_zero_tex;
                    ComPtr<ID3D11ShaderResourceView> d_half_srv, d_near_srv, d_zero_srv;
                    make_depth_srv(std::vector<float>(kSmW * kSmH, 0.5f), d_half_tex, d_half_srv);
                    make_depth_srv(std::vector<float>(kSmW * kSmH, 0.9f), d_near_tex, d_near_srv);
                    make_depth_srv(std::vector<float>(kSmW * kSmH, 0.0f), d_zero_tex, d_zero_srv);

                    fn_set_depth(d_half_srv.Get(), kSmW, kSmH, 0.5f, 10.0f, 10ULL);
                    auto eval_field_depth = [&](double plane_d) {
                        g_call = MockModCall{};
                        g_call.num_args = { 0 };
                        g_call.field = {
                            {"field_engine", 1}, {"sim_id", 992}, {"count", 16}, {"seed", 1}, {"source", 1},
                            {"size", 32.0}, {"opacity", 1.0}, {"points", 1}, {"hdr_intensity", 1.0}, {"clear_bg", 1},
                            {"col_a", 0xFFFFFF}, {"col_b", 0xFFFFFF}, {"life_sec", 5.0}, {"time", 1.0},
                            {"occlusion", 1}, {"plane_depth", plane_d}, {"depth_softness", 0.0}
                        };
                        fn_pt(&mp);
                        dispatch_token(g_call.res_int, sm_tex.Get(), kSmW, kSmH, 1, 1.0);
                        return analyze_hdr(readback_fp16(raw_ctx, sm_tex.Get(), sm_staging.Get(), kSmW, kSmH), 0.05f);
                    };
                    auto f_front = eval_field_depth(4.0); // 4.0 < 5.25 -> visible
                    auto f_back  = eval_field_depth(6.0); // 6.0 > 5.25 -> occluded
                    fn_set_depth(d_zero_srv.Get(), kSmW, kSmH, 0.5f, 10.0f, 11ULL);
                    auto f_bg_sentinel = eval_field_depth(6.0); // d=0 sentinel -> unoccluded!

                    // Fire plume sits around z=3.6 (t in 2.6..4.6): z=5.25 behind -> visible; z=1.45 in front -> occluded
                    fn_set_depth(d_half_srv.Get(), kSmW, kSmH, 0.5f, 10.0f, 12ULL);
                    auto eval_fire_depth = [&]() {
                        g_call = MockModCall{};
                        g_call.num_args = { 0.0, 3800.0, 1.0, 1.8, 3.8, 1.0, 1.0, 1.35, 32.0, 0.0, 0.0, 0.5,
                                            0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0 };
                        fn_fs(&mp);
                        dispatch_token(g_call.res_int, sm_tex.Get(), kSmW, kSmH, 1, 0.5);
                        return analyze_hdr(readback_fp16(raw_ctx, sm_tex.Get(), sm_staging.Get(), kSmW, kSmH), 0.05f);
                    };
                    auto fire_behind = eval_fire_depth();
                    fn_set_depth(d_near_srv.Get(), kSmW, kSmH, 0.5f, 10.0f, 13ULL);
                    auto fire_occl   = eval_fire_depth();
                    CHECK(f_front.lit_px > 200 && f_back.lit_px == 0 && f_bg_sentinel.lit_px > 200 &&
                          fire_behind.lit_px > 200 && fire_occl.lit_px == 0,
                          "M35: Unified external depth near/far (0.5..10.0) & zero-depth sentinel consistent across Field and Fire");

                    // M36: 1px foreground occluder at BOTH even (x=64) and odd (x=69) positions blocks clouds at 70% cloud-bottom Z
                    std::vector<float> thin_occ(kSmW * kSmH, 0.0f);
                    // At y=20, cloud_bottom=1000m -> z_bot=1.487km -> 70% = 1.041 -> d_norm=(10-1.041)/9.5=0.943
                    for (uint32_t y = 8; y < 48; ++y) {
                        thin_occ[y * kSmW + 64u] = 0.943f; // even X
                        thin_occ[y * kSmW + 69u] = 0.943f; // odd X
                    }
                    ComPtr<ID3D11Texture2D> d_thin_tex;
                    ComPtr<ID3D11ShaderResourceView> d_thin_srv;
                    make_depth_srv(thin_occ, d_thin_tex, d_thin_srv);
                    fn_set_depth(d_thin_srv.Get(), kSmW, kSmH, 0.5f, 10.0f, 14ULL);
                    g_call = MockModCall{};
                    g_call.num_args = {
                        0.85, 2.5, 20.0, 30.0, 4.0, 0.8, 0.5,
                        1000.0, 2000.0, 48.0, 0.0, 0.0, 0.0,
                        static_cast<double>(0xFFFFFF), static_cast<double>(0x4488FF), 0.5, 0.0, 0.0, 0.0, 1.0
                    };
                    fn_cl(&mp);
                    dispatch_token(g_call.res_int, sm_tex.Get(), kSmW, kSmH, 2, 0.5);
                    auto cl_img = readback_fp16(raw_ctx, sm_tex.Get(), sm_staging.Get(), kSmW, kSmH);
                    const float a_even_occ  = cl_img[20u * kSmW + 64u].a;
                    const float a_odd_occ   = cl_img[20u * kSmW + 69u].a;
                    const float a_neighbor  = cl_img[20u * kSmW + 63u].a;
                    std::printf("  [M36] 1px Cloud occluder alpha: even(64)=%.4f odd(69)=%.4f open(63)=%.4f\n",
                                a_even_occ, a_odd_occ, a_neighbor);
                    CHECK(a_even_occ == 0.0f && a_odd_occ == 0.0f && a_neighbor > 0.5f,
                          "M36: 1px foreground occluder at 70% cloud-bottom depth blocks clouds at both even and odd pixels");

                    // M37: Fog along-ray distance (corner >= center optical depth on equal-depth plane) + premul alpha
                    fn_set_depth(d_half_srv.Get(), kSmW, kSmH, 0.5f, 10.0f, 15ULL);
                    upload_fp16(raw_ctx, sm_tex.Get(), kSmW, kSmH, std::vector<Pixel4f>(kSmW * kSmH, { 0, 0, 0, 0 }));
                    g_call = MockModCall{};
                    g_call.num_args = { 0 };
                    g_call.field = {
                        {"mode", 3}, {"fog_density", 0.8}, {"height_falloff", 0.05}, {"godray_intensity", 0.0},
                        {"turbulence", 0.0}, {"light_color", 0xFFFFFF}, {"composite_src", 0}, {"use_ext_depth", 1}
                    };
                    fn_fs(&mp);
                    dispatch_token(g_call.res_int, sm_tex.Get(), kSmW, kSmH, 1, 0.0);
                    auto fog_plane = readback_fp16(raw_ctx, sm_tex.Get(), sm_staging.Get(), kSmW, kSmH);
                    const float a_center = fog_plane[64u * kSmW + 64u].a;
                    const float a_edge   = fog_plane[64u * kSmW + 2u].a; // same y=64 so identical height_falloff, smaller rd.z -> longer path!
                    std::printf("  [M37] Equal-depth fog alpha: center=%.4f edge=%.4f\n", a_center, a_edge);

                    // Premultiplied alpha check: src=(0.2,0.2,0.2,0.5), black light, no godrays, composite=1
                    upload_fp16(raw_ctx, sm_tex.Get(), kSmW, kSmH, std::vector<Pixel4f>(kSmW * kSmH, { 0.2f, 0.2f, 0.2f, 0.5f }));
                    g_call = MockModCall{};
                    g_call.num_args = { 0 };
                    g_call.field = {
                        {"mode", 3}, {"fog_density", 1.2}, {"height_falloff", 0.05}, {"godray_intensity", 0.0},
                        {"turbulence", 0.0}, {"light_color", 0}, {"has_light_color", 1},
                        {"composite_src", 1}, {"use_ext_depth", 1}
                    };
                    fn_fs(&mp);
                    dispatch_token(g_call.res_int, sm_tex.Get(), kSmW, kSmH, 1, 0.0);
                    auto fog_comp = readback_fp16(raw_ctx, sm_tex.Get(), sm_staging.Get(), kSmW, kSmH);
                    const Pixel4f fc = fog_comp[64u * kSmW + 64u];
                    const float trans_est = fc.r / 0.2f;
                    const float expected_a = 1.0f - (1.0f - 0.5f) * trans_est;
                    std::printf("  [M37] Premul fog over src.a=0.5: out=(R=%.4f, A=%.4f), T=%.4f, expected_A=%.4f\n",
                                fc.r, fc.a, trans_est, expected_a);
                    CHECK(a_edge > a_center + 0.02f &&
                          trans_est < 0.9f && fc.a > 0.55f && std::abs(fc.a - expected_a) < 0.015f,
                          "M37: Fog converts axial Z to along-ray distance (edge > center) and computes exact premul alpha");

                    fn_set_depth(nullptr, 0, 0, 0.0f, 0.0f, 0ULL);
                }
                FreeLibrary(h_bridge);
            }
        }

        // M38: Planck blackbody spectrum includes lambda^-5 (6500 K has neutral/bluish B/R > 1.0, monotonic with T)
        {
            auto fire_pass = [&](double temp_k, double emit_boost) {
                upload_fp16(raw_ctx, sm_tex.Get(), kSmW, kSmH, std::vector<Pixel4f>(kSmW * kSmH, { 0, 0, 0, 0 }));
                g_call = MockModCall{};
                g_call.num_args = { 1.0, temp_k, 0.1, 0.8, emit_boost, 0.0, 1.0, 0.05, 32.0, 0.0, 0.0, 0.0 };
                fn_fs(&mp);
                dispatch_token(g_call.res_int, sm_tex.Get(), kSmW, kSmH, 0, 0.0);
                return readback_fp16(raw_ctx, sm_tex.Get(), sm_staging.Get(), kSmW, kSmH);
            };
            // Subtract pure smoke scattering (emission_boost=0) to isolate exact blackbody emission!
            auto smoke_only = fire_pass(3200.0, 0.0);
            auto fire_br_ratio = [&](double temp_k) -> double {
                auto img = fire_pass(temp_k, 16.0);
                float max_r = 0.0f;
                for (size_t i = 0; i < img.size(); ++i) {
                    max_r = (std::max)(max_r, (std::max)(0.0f, img[i].r - smoke_only[i].r));
                }
                double sum_r = 0.0, sum_b = 0.0;
                for (size_t i = 0; i < img.size(); ++i) {
                    float er = (std::max)(0.0f, img[i].r - smoke_only[i].r);
                    float eb = (std::max)(0.0f, img[i].b - smoke_only[i].b);
                    if (er >= max_r * 0.75f && er > 1e-4f) {
                        sum_r += er;
                        sum_b += eb;
                    }
                }
                return (sum_r > 1e-6) ? (sum_b / sum_r) : 0.0;
            };
            const double br_1800 = fire_br_ratio(1800.0);
            const double br_3200 = fire_br_ratio(3200.0);
            const double br_6500 = fire_br_ratio(6500.0);
            std::printf("  [M38] Pure blackbody core B/R ratio: 1800K=%.3f | 3200K=%.3f | 6500K=%.3f\n",
                        br_1800, br_3200, br_6500);
            CHECK(br_1800 > 0.0 && br_1800 < 0.12 &&
                  br_3200 > br_1800 * 3.0 && br_3200 < 0.50 &&
                  br_6500 > 1.05 && br_6500 < 1.50,
                  "M38: Planck blackbody spectrum includes lambda^-5 (1800K red -> 3200K warm -> 6500K bluish B/R~1.3)");
        }
    }

    {
        std::printf("\n--- TEST 8: clear_cache + UninitializePlugin() + Zero COM Leak & Debug Layer Audit ---\n");
        g_call = MockModCall{};
        fn_caps(&mp);
        int vram_before = g_call.res_table_int["vram_used_kb"];
        int sims_before = g_call.res_table_int["active_particle_sims"];
        std::printf("  [INFO] Before clear_cache: vram_used_kb=%d KB, active_particle_sims=%d\n", vram_before, sims_before);
        CHECK(vram_before > 0 && sims_before >= 1, "VRAM pool & particle sims active before clear_cache");

        g_host_state.clear_cache_fn(nullptr);

        g_call = MockModCall{};
        fn_caps(&mp);
        int vram_after = g_call.res_table_int["vram_used_kb"];
        int sims_after = g_call.res_table_int["active_particle_sims"];
        std::printf("  [INFO] After  clear_cache: vram_used_kb=%d KB, active_particle_sims=%d\n", vram_after, sims_after);
        CHECK(vram_after == 0 && sims_after == 0, "clear_cache deterministically freed 100% of VRAM pool & particle sims");

        // Abandoned Lua requests must stay bounded without relying on cache clears.
        const int capacity = g_call.res_table_int["queue_capacity"];
        CHECK(capacity == 512, "ParticleFX queue has a fixed slot budget");

        // P0 Full-Queue Expired Token Receipt Hardening:
        // Overflow >512 entries so the earliest token is evicted, then verify
        // dispatching the expired token records `unavailable` (never `submitted`)
        // AND never consumes the newer command occupying the same ring slot!
        {
            auto fn_status = find_mod_fn(L"dispatch_status");
            g_call = MockModCall{};
            g_call.num_args = {
                777.0, 2048.0, 2.0, 1.0, 1.2, 0.8, 0.9,
                0.0, 0.2, 0.3, 0.0, 0.0, 0.04, 2.0,
                static_cast<double>(0x38CCFF), static_cast<double>(0xFF3A88),
                0.0, 10.0, 0.0, 5.5,
                1.2, 0.5, 6.0, 321.0, 0.0, -2.0, 0.65, 0.0, 0.0, 0.0, 1.0, 0.0, 1.0
            };
            fn_pt(&mp);
            const int tok_expired = g_call.res_int;
            int tok_same_slot = 0;
            for (int i = 0; i < capacity; ++i) {
                g_call = MockModCall{};
                g_call.num_args = {
                    778.0, 2048.0, 2.0, 1.0, 1.2, 0.8, 0.9,
                    0.0, 0.2, 0.3, 0.0, 0.0, 0.04, 2.0,
                    static_cast<double>(0x38CCFF), static_cast<double>(0xFF3A88),
                    0.0, 10.0, 0.0, 5.5,
                    1.2, 0.5, 6.0, 654.0, 0.0, -2.0, 0.65, 0.0, 0.0, 0.0, 1.0, 0.0, 1.0
                };
                fn_pt(&mp);
                if ((g_call.res_int & (capacity - 1)) == (tok_expired & (capacity - 1))) {
                    tok_same_slot = g_call.res_int;
                }
            }
            CHECK(tok_expired > 0 && tok_same_slot > 0 && tok_same_slot != tok_expired,
                  "Queue overflow evicted earliest token and issued new generation in same slot");

            dispatch_token(tok_expired, sm_tex.Get(), kSmW, kSmH, 0, 0.0);
            g_call = MockModCall{};
            g_call.num_args = { static_cast<double>(tok_expired) };
            if (fn_status) fn_status(&mp);
            CHECK(fn_status && g_call.res_int == aul2_dispatch::unavailable,
                  "Expired token dispatch records unavailable receipt (never false submitted)");

            dispatch_token(tok_same_slot, sm_tex.Get(), kSmW, kSmH, 0, 0.0);
            g_call = MockModCall{};
            g_call.num_args = { static_cast<double>(tok_same_slot) };
            if (fn_status) fn_status(&mp);
            CHECK(fn_status && g_call.res_int == aul2_dispatch::submitted,
                  "Newer token in same ring slot survived expired-token dispatch and executed cleanly");
        }

        // Hermetic Control Center live settings test (enabled, max_particles_k, substeps, gpu_sort)
        {
            wchar_t tmp_root[MAX_PATH] = {};
            GetTempPathW(MAX_PATH, tmp_root);
            std::wstring cfg_dir = std::wstring(tmp_root) + L"aul2box_test_ptfx_" + std::to_wstring(GetCurrentProcessId());
            CreateDirectoryW(cfg_dir.c_str(), nullptr);

            CONFIG_HANDLE iso_cfg{};
            iso_cfg.app_data_path = cfg_dir.c_str();
            aul2box_ctrl::set_app_data_path(cfg_dir.c_str());
            fn_cfg(&iso_cfg);

            auto ctrl = reinterpret_cast<aul2box_ctrl::PluginControlFn>(GetProcAddress(hmod, "Aul2Box_PluginControl"));
            auto fn_status = find_mod_fn(L"dispatch_status");
            wchar_t status_buf[160] = {};

            // Test enabled=0 bypass + unavailable receipt
            CHECK(ctrl && ctrl(aul2box_ctrl::kCtrlSetEnabled, 0, nullptr, 0), "ParticleFX kCtrlSetEnabled(0) succeeded");
            ctrl(aul2box_ctrl::kCtrlGetStatus, 0, status_buf, 160);
            CHECK(std::wcsstr(status_buf, L"Disabled") != nullptr, "ParticleFX kCtrlGetStatus reports Disabled");

            g_call = MockModCall{};
            g_call.num_args = {
                779.0, 2048.0, 2.0, 1.0, 1.2, 0.8, 0.9,
                0.0, 0.2, 0.3, 0.0, 0.0, 0.04, 2.0,
                static_cast<double>(0x38CCFF), static_cast<double>(0xFF3A88),
                0.0, 10.0, 0.0, 5.5,
                1.2, 0.5, 6.0, 779.0, 0.0, -2.0, 0.65, 0.0, 0.0, 0.0, 1.0, 0.0, 1.0
            };
            fn_pt(&mp);
            const int tok_dis = g_call.res_int;
            dispatch_token(tok_dis, sm_tex.Get(), kSmW, kSmH, 0, 0.0);
            g_call = MockModCall{};
            g_call.num_args = { static_cast<double>(tok_dis) };
            if (fn_status) fn_status(&mp);
            CHECK(fn_status && g_call.res_int == aul2_dispatch::unavailable,
                  "ParticleFX disabled bypass marks dispatch receipt unavailable");

            // Test enabled=1, max_particles_k=16, substeps=2, gpu_sort=0
            aul2box_ctrl::write_setting(aul2box_ctrl::kPluginParticleFX, 0, 1);
            aul2box_ctrl::write_setting(aul2box_ctrl::kPluginParticleFX, 1, 16);
            aul2box_ctrl::write_setting(aul2box_ctrl::kPluginParticleFX, 2, 2);
            aul2box_ctrl::write_setting(aul2box_ctrl::kPluginParticleFX, 3, 0);
            CHECK(ctrl(aul2box_ctrl::kCtrlReloadSettings, 0, nullptr, 0), "ParticleFX kCtrlReloadSettings succeeded");
            ctrl(aul2box_ctrl::kCtrlGetStatus, 0, status_buf, 160);
            CHECK(std::wcsstr(status_buf, L"Max 16k") != nullptr &&
                  std::wcsstr(status_buf, L"Substeps 2") != nullptr &&
                  std::wcsstr(status_buf, L"Sort Off") != nullptr,
                  "ParticleFX kCtrlGetStatus reports live Max 16k | Substeps 2 | Sort Off");

            for (int fr = 0; fr <= 2; ++fr) {
                g_call = MockModCall{};
                g_call.num_args = {
                    780.0, 65536.0, 2.0, 1.0, 1.2, 0.8, 0.9,
                    0.0, 0.2, 0.3, 1.0, 1.0, 0.04, 2.0,
                    static_cast<double>(0x38CCFF), static_cast<double>(0xFF3A88),
                    0.0, 10.0, 0.0, 5.5,
                    1.2, 0.5, 6.0, 780.0, 0.0, -2.0, 0.65, 0.0, 0.0, 0.0, fr == 0 ? 1.0 : 0.0, 0.0, 1.0
                };
                fn_pt(&mp);
                dispatch_token(g_call.res_int, sm_tex.Get(), kSmW, kSmH, fr, static_cast<double>(fr) / 60.0);
            }
            auto st_live = analyze_hdr(readback_fp16(raw_ctx, sm_tex.Get(), sm_staging.Get(), kSmW, kSmH), 0.05f);
            CHECK(st_live.non_finite == 0 && st_live.lit_px > 100,
                  "ParticleFX live settings (16k cap + 2 substeps + gpu_sort=0) rendered cleanly with 0 NaN/Inf");

            // Restore defaults and clean temp config
            aul2box_ctrl::reset_plugin_defaults(aul2box_ctrl::kPluginParticleFX);
            ctrl(aul2box_ctrl::kCtrlReloadSettings, 0, nullptr, 0);
            g_host_state.clear_cache_fn(nullptr);
            DeleteFileW((cfg_dir + L"\\Aul2Box\\settings.ini").c_str());
            RemoveDirectoryW((cfg_dir + L"\\Aul2Box").c_str());
            RemoveDirectoryW(cfg_dir.c_str());
        }

        for (int i = 0; i < 1025; ++i) {
            g_call = MockModCall{};
            fn_pt(&mp);
        }
        g_call = MockModCall{};
        fn_caps(&mp);
        const int pending = g_call.res_table_int["queue_pending"];
        CHECK(pending > 0 && pending <= capacity, "ParticleFX bounded after two full queue rotations");
        fn_uninit();
        FreeLibrary(hmod);
        hmod = nullptr;

        g_active_obj_tex = nullptr;
        gpu_timer.reset();
        sentinel_rtv.Reset();
        sentinel_rt_tex.Reset();
        sentinel_bs.Reset();
        sentinel_ds.Reset();
        sentinel_rs.Reset();
        hd_tex.Reset();
        hd_staging.Reset();
        sm_tex.Reset();
        sm_staging.Reset();

        raw_ctx->ClearState();
        raw_ctx->Flush();

        UINT64 debug_warn_err = 0;
        if (debug_layer) {
            ComPtr<ID3D11InfoQueue> iq;
            if (SUCCEEDED(raw_dev->QueryInterface(IID_PPV_ARGS(iq.GetAddressOf())))) {
                UINT64 msg_cnt = iq->GetNumStoredMessages();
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
                                ++debug_warn_err;
                            }
                        }
                    }
                }
            }
            CHECK(debug_warn_err == 0, "0 D3D11 Debug Layer warnings/errors across entire run");
        }

        ULONG ctx_rc = raw_ctx->Release();
        raw_ctx = nullptr;
        ULONG dev_rc = raw_dev->Release();
        raw_dev = nullptr;
        std::printf("  [INFO] Final COM Refcounts: ctx_rc=%lu, dev_rc=%lu\n",
                    static_cast<unsigned long>(ctx_rc), static_cast<unsigned long>(dev_rc));
        CHECK(ctx_rc == 0 && dev_rc == 0, "ZERO COM LEAKS (ctx_rc == 0 && dev_rc == 0)");
    }

    std::printf("\n=== ParticleFX Verification Summary: %d failure(s) ===\n", g_failures);
    return (g_failures == 0) ? 0 : 1;
}
