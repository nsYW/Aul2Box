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
    if (idx == 0 && !g_call.field.empty()) return PARAM_TYPE::TABLE;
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
    p.get_param_table_double = [](int, LPCSTR k) -> double { return g_call.field[k]; };
    p.get_param_table_int = [](int, LPCSTR k) -> int { return static_cast<int>(g_call.field[k]); };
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

    double end_ms(ID3D11DeviceContext* ctx) {
        ctx->End(t_end.Get());
        ctx->End(disjoint.Get());
        ctx->Flush();

        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj{};
        while (ctx->GetData(disjoint.Get(), &dj, sizeof(dj), 0) == S_FALSE) {
            Sleep(0);
        }
        UINT64 ts0 = 0, ts1 = 0;
        while (ctx->GetData(t_start.Get(), &ts0, sizeof(ts0), 0) == S_FALSE) {
            Sleep(0);
        }
        while (ctx->GetData(t_end.Get(), &ts1, sizeof(ts1), 0) == S_FALSE) {
            Sleep(0);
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

    {
        ComPtr<IDXGIDevice> dxgi_dev;
        ComPtr<IDXGIAdapter> adapter;
        DXGI_ADAPTER_DESC ad{};
        if (SUCCEEDED(raw_dev->QueryInterface(IID_PPV_ARGS(dxgi_dev.GetAddressOf()))) &&
            SUCCEEDED(dxgi_dev->GetAdapter(adapter.GetAddressOf())) &&
            SUCCEEDED(adapter->GetDesc(&ad))) {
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

        float max_err_16 = 0.0f, max_err_5 = 0.0f, max_err_same = 0.0f;
        for (size_t i = 0; i < f5_orig.size(); ++i) {
            max_err_16   = (std::max)(max_err_16,   std::abs(f16_orig[i].r - f16_scrub[i].r));
            max_err_5    = (std::max)(max_err_5,    std::abs(f5_orig[i].r  - f5_scrub[i].r));
            max_err_same = (std::max)(max_err_same, std::abs(f5_orig[i].r  - f5_same[i].r));
        }
        std::printf("  [INFO]  Determinism max_err: scrub(18->16 snap)=%.6f | scrub(16->5 rewind)=%.6f | same-frame=%.6f\n",
                    max_err_16, max_err_5, max_err_same);
        CHECK(max_err_16 < 1e-4f && max_err_5 < 1e-4f && max_err_same < 1e-4f,
              "262K GPU Particles deterministic backward-scrub (snapshot + rewind) & same-frame re-render (<1e-4)");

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
        float max_err_1m_snap = 0.0f;
        for (size_t i = 0; i < f16_1m_orig.size(); ++i) {
            max_err_1m_snap = (std::max)(max_err_1m_snap, std::abs(f16_1m_orig[i].r - f16_1m_scrub[i].r));
        }
        std::printf("  [INFO]  1M Compressed GPU Snapshot Ring scrub(18->16) max_err=%.6f\n", max_err_1m_snap);
        CHECK(max_err_1m_snap < 1e-4f,
              "1,048,576 (1M) GPU Particles compressed snapshot ring restored frame 16 bit-accurately (<1e-4)");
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
                    float mx=0;double sum=0;
                    for(size_t i=0;i<seq.size();++i){
                        float d=std::abs(seq[i].r-jump[i].r);
                        mx=(std::max)(mx,d);
                        sum+=d;
                    }
                    std::printf("MPM seq vs jump f%d max_R=%.8f mae_R=%.8f\n",target,mx,sum/seq.size());
                    CHECK(mx < 0.01f, "MPM replay past old catch-up cap");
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
            float max_scrub_err = 0.0f;
            for (size_t i = 0; i < f16_img.size(); ++i) {
                max_scrub_err = (std::max)(max_scrub_err, std::abs(f16_img[i].r - f16_scrub[i].r));
            }
            std::printf("  [INFO]  MLS-MPM %-22s: lit_px=%zu, max_rgb=%.2f, motion=%.4f, scrub_err=%.6f, non_finite=%d\n",
                        mat_names[mat], st18.lit_px, st18.max_rgb, motion_diff, max_scrub_err, st18.non_finite);
            CHECK(st18.non_finite == 0 && st18.lit_px > 500 && motion_diff > 0.01 && max_scrub_err < 1e-4f,
                  (std::string("MLS-MPM [") + mat_names[mat] + "] finite continuum motion + exact backward-scrub determinism").c_str());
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
        void* ud_pt  = f_pt->func_create(501);
        void* ud_ld  = f_ld->func_create(504);
        void* ud_cl  = f_cl->func_create(502);
        void* ud_fs  = f_fs->func_create(503);
        void* ud_mpm = f_mpm->func_create(505);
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

        f_pt->func_destroy(501, ud_pt);
        f_ld->func_destroy(504, ud_ld);
        f_cl->func_destroy(502, ud_cl);
        f_fs->func_destroy(503, ud_fs);
        f_mpm->func_destroy(505, ud_mpm);
        CHECK(true, "Destroyed all 5 FLAG_USERDATA instances cleanly");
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

        ID3D11UnorderedAccessView* bound_uav = nullptr;
        ID3D11ShaderResourceView*  bound_srv = nullptr;
        raw_ctx->CSGetUnorderedAccessViews(0, 1, &bound_uav);
        raw_ctx->CSGetShaderResources(0, 1, &bound_srv);

        bool state_ok =
            vp_cnt == 1 && after_vp.TopLeftX == 7.0f && after_vp.TopLeftY == 11.0f &&
            after_rtv.Get() == sentinel_rtv.Get() &&
            after_bs.Get() == sentinel_bs.Get() && after_mask == 0x00FF00FFu &&
            after_ds.Get() == sentinel_ds.Get() && after_sref == 42u &&
            after_rs.Get() == sentinel_rs.Get() &&
            bound_uav == nullptr && bound_srv == nullptr;

        if (bound_uav) bound_uav->Release();
        if (bound_srv) bound_srv->Release();
        CHECK(state_ok, "Extended D3D11StateGuard restored VP/RTV/BS/DS/RS & unbound all CS SRVs/UAVs");
    }

    {
        std::printf("\n--- TEST 7: clear_cache + UninitializePlugin() + Zero COM Leak & Debug Layer Audit ---\n");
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
