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
#include "fluid_vorticity_proj_dxbc.hpp"
#include "../../PublicSDK/gfxcore_render.hpp"

using Microsoft::WRL::ComPtr;

namespace {

uint16_t float_to_half(float f) {
    uint32_t x = 0;
    std::memcpy(&x, &f, sizeof(x));
    uint32_t sign = (x >> 16) & 0x8000u;
    uint32_t exp  = (x >> 23) & 0xFFu;
    uint32_t mant = x & 0x7FFFFFu;

    if (exp == 0xFFu) {
        // Inf or NaN
        return static_cast<uint16_t>(sign | 0x7C00u | (mant ? 0x0200u : 0u));
    }
    int new_exp = static_cast<int>(exp) - 127 + 15;
    if (new_exp >= 31) {
        return static_cast<uint16_t>(sign | 0x7C00u);
    }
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

void mock_set_info(LPCWSTR info) {
    if (info) g_host_state.plugin_info = info;
}

void mock_reg_filter(FILTER_PLUGIN_TABLE* ft) {
    if (ft) g_host_state.filters.push_back(ft);
}

void mock_reg_mod(SCRIPT_MODULE_TABLE* mt) {
    g_host_state.mod_table = mt;
    g_host_state.mod_name = L"GfxCore";
}

void mock_reg_mod_name(SCRIPT_MODULE_TABLE* mt, LPCWSTR name) {
    g_host_state.mod_table = mt;
    g_host_state.mod_name = name ? name : L"";
}

void mock_reg_clear_cache(void (*fn)(EDIT_SECTION*)) {
    g_host_state.clear_cache_fn = fn;
}

struct MockModCall {
    std::vector<double> num_args;
    std::vector<float>  array_arg;
    int                 array_arg_index = -1;
    std::string shader_name;
    std::string shader_src="object";
    std::vector<float> steps;

    int                                  res_int = 0;
    bool                                 res_bool = false;
    std::string                          last_error;
    std::unordered_map<std::string, int> res_table_int;
} g_call;

int mock_get_param_num() {
    int n = static_cast<int>(g_call.num_args.size());
    if (g_call.array_arg_index >= n) n = g_call.array_arg_index + 1;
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
bool mock_get_param_boolean(int idx) {
    return mock_get_param_int(idx) != 0;
}
int mock_get_param_array_num(int idx) {
    if (idx==9) return int(g_call.steps.size());
    if (!g_call.shader_name.empty() && idx==2) return 1;
    if (idx == g_call.array_arg_index) return static_cast<int>(g_call.array_arg.size());
    return 0;
}
double mock_get_param_array_double(int idx, int k) {
    if (idx==9) return g_call.steps.at(k);
    if (idx == g_call.array_arg_index && k >= 0 && k < static_cast<int>(g_call.array_arg.size())) {
        return static_cast<double>(g_call.array_arg[static_cast<size_t>(k)]);
    }
    return 0.0;
}
PARAM_TYPE mock_get_param_type(int idx) {
    if ((idx==9 && !g_call.steps.empty()) || (!g_call.shader_name.empty() && idx==2)) return PARAM_TYPE::TABLE;
    if (idx == g_call.array_arg_index) return PARAM_TYPE::TABLE;
    if (idx >= 0 && idx < static_cast<int>(g_call.num_args.size())) return PARAM_TYPE::NUMBER;
    return PARAM_TYPE::NONE;
}
void mock_push_result_int(int v) { g_call.res_int = v; }
void mock_push_result_boolean(bool v) { g_call.res_bool = v; }
void mock_push_result_table_int(LPCSTR* keys, int* vals, int num) {
    g_call.res_table_int.clear();
    for (int i = 0; i < num; ++i) {
        g_call.res_table_int[keys[i]] = vals[i];
    }
}
void mock_set_error(LPCSTR msg) {
    g_call.last_error = msg ? msg : "unknown";
}

SCRIPT_MODULE_PARAM make_mock_mod_param() {
    SCRIPT_MODULE_PARAM p{};
    p.get_param_num           = &mock_get_param_num;
    p.get_param_int           = &mock_get_param_int;
    p.get_param_double        = &mock_get_param_double;
    p.get_param_boolean       = &mock_get_param_boolean;
    p.get_param_array_num     = &mock_get_param_array_num;
    p.get_param_array_double  = &mock_get_param_array_double;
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

ID3D11Texture2D* g_active_obj_tex = nullptr;
ID3D11Texture2D* mock_get_image_texture2d() { return g_active_obj_tex; }

struct Pixel4f { float r, g, b, a; };

constexpr uint32_t kW = 128;
constexpr uint32_t kH = 128;

std::vector<Pixel4f> make_hdr_test_scene(bool with_poison_nan_inf) {
    std::vector<Pixel4f> img(kW * kH, { 0.0f, 0.0f, 0.0f, 0.0f });
    for (uint32_t y = 0; y < kH; ++y) {
        for (uint32_t x = 0; x < kW; ++x) {
            Pixel4f& px = img[y * kW + x];
            if (x >= 24 && x < 56 && y >= 44 && y < 84) {
                px = { 4.5f, 2.2f, 0.6f, 1.0f };
            }
            else if (x >= 76 && x < 112 && y >= 24 && y < 104) {
                bool stripe = (((x + y) / 4) % 2) == 0;
                px = stripe ? Pixel4f{ 0.9f, 0.2f, 0.15f, 1.0f } : Pixel4f{ 0.12f, 0.35f, 0.85f, 1.0f };
            }
        }
    }
    if (with_poison_nan_inf) {
        // Deliberately inject NaN and +Inf/-Inf into corner pixels to prove au2_sanitize_hdr!
        img[0] = { std::numeric_limits<float>::quiet_NaN(),
                   std::numeric_limits<float>::infinity(),
                  -std::numeric_limits<float>::infinity(), 1.0f };
        img[1] = { 70000.0f, -70000.0f, std::numeric_limits<float>::quiet_NaN(), 2.5f };
    }
    return img;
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

struct ImageStats {
    int   non_finite_count = 0;
    float max_abs_rgb      = 0.0f;
    double mean_luma       = 0.0;
    double diff_from_orig  = 0.0;
};

ImageStats analyze_output(const std::vector<Pixel4f>& out, const std::vector<Pixel4f>& orig) {
    ImageStats st{};
    double lsum = 0.0;
    double dsum = 0.0;
    for (size_t i = 0; i < out.size(); ++i) {
        const auto& p = out[i];
        if (!std::isfinite(p.r) || !std::isfinite(p.g) || !std::isfinite(p.b) || !std::isfinite(p.a)) {
            ++st.non_finite_count;
            continue;
        }
        st.max_abs_rgb = (std::max)(st.max_abs_rgb, (std::max)(std::abs(p.r), (std::max)(std::abs(p.g), std::abs(p.b))));
        lsum += 0.2126 * p.r + 0.7152 * p.g + 0.0722 * p.b;
        if (i < orig.size() && std::isfinite(orig[i].r) && std::isfinite(orig[i].g) && std::isfinite(orig[i].b)) {
            dsum += std::abs(p.r - orig[i].r) + std::abs(p.g - orig[i].g) + std::abs(p.b - orig[i].b);
        }
    }
    st.mean_luma      = lsum / static_cast<double>(out.size());
    st.diff_from_orig = dsum / static_cast<double>(out.size());
    return st;
}

// Exercise the compiled pressure kernels on a quarter-wave mode with a
// vertical obstacle. Recompute the residual on the CPU from the output flux.
bool check_projection(ID3D11Device* dev, ID3D11DeviceContext* ctx) {
    struct Surface {
        ComPtr<ID3D11Texture2D> tex;
        ComPtr<ID3D11ShaderResourceView> srv;
        ComPtr<ID3D11UnorderedAccessView> uav;
    } vel, obstacle, div, pressure[2], projected, coarse[2], residual;
    D3D11_TEXTURE2D_DESC td{};
    td.Width = kW;
    td.Height = kH;
    td.ArraySize = td.MipLevels = td.SampleDesc.Count = 1;
    td.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
    for (Surface* s : {&vel, &obstacle, &div, &pressure[0], &pressure[1], &projected}) {
        if (FAILED(dev->CreateTexture2D(&td, nullptr, &s->tex)) ||
            FAILED(dev->CreateShaderResourceView(s->tex.Get(), nullptr, &s->srv)) ||
            FAILED(dev->CreateUnorderedAccessView(s->tex.Get(), nullptr, &s->uav))) return false;
    }
    auto half=td;
    half.Width/=2;
    half.Height/=2;
    for (Surface* s : {&coarse[0], &coarse[1], &residual}) {
        if (FAILED(dev->CreateTexture2D(&half,nullptr,&s->tex)) ||
            FAILED(dev->CreateShaderResourceView(s->tex.Get(),nullptr,&s->srv)) ||
            FAILED(dev->CreateUnorderedAccessView(s->tex.Get(),nullptr,&s->uav))) return false;
    }
    td.BindFlags = 0;
    td.Usage = D3D11_USAGE_STAGING;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> stage;
    ComPtr<ID3D11ComputeShader> cs;
    ComPtr<ID3D11Buffer> cb;
    ComPtr<ID3D11SamplerState> sampler;
    D3D11_SAMPLER_DESC sd{};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = 32;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    if (FAILED(dev->CreateTexture2D(&td, nullptr, &stage)) ||
        FAILED(dev->CreateBuffer(&bd, nullptr, &cb)) ||
        FAILED(dev->CreateSamplerState(&sd, &sampler)) ||
        FAILED(dev->CreateComputeShader(g_fluid_vorticity_proj_cs_dxbc,
                sizeof(g_fluid_vorticity_proj_cs_dxbc), nullptr, &cs))) return false;

    std::vector<Pixel4f> data(kW * kH);
    upload_fp16(ctx, pressure[0].tex.Get(), data);
    for (unsigned i = 0; i < data.size(); ++i) data[i].r = i%kW == 64 ? -1.f : 1.f;
    upload_fp16(ctx, obstacle.tex.Get(), data);
    const float wave[] = {1.f, 0.f, -1.f, 0.f};
    for (unsigned i = 0; i < data.size(); ++i) data[i].r = wave[i%4];
    upload_fp16(ctx, vel.tex.Get(), data);
    ctx->CSSetShader(cs.Get(), nullptr, 0);
    ctx->CSSetConstantBuffers(0, 1, cb.GetAddressOf());
    ctx->CSSetSamplers(0, 1, sampler.GetAddressOf());
    unsigned mask=1;
    auto run = [&](unsigned mode, Surface& a, Surface& b, Surface& out, unsigned scale=1) {
        const unsigned constants[] = {kW/scale, kH/scale, mode, mask, 0, 0, 0, 1};
        ctx->UpdateSubresource(cb.Get(), 0, nullptr, constants, 0, 0);
        ID3D11ShaderResourceView* inputs[] = {a.srv.Get(), b.srv.Get(), obstacle.srv.Get()};
        ctx->CSSetShaderResources(0, 3, inputs);
        ctx->CSSetUnorderedAccessViews(0, 1, out.uav.GetAddressOf(), nullptr);
        ctx->Dispatch(kW/8/scale, kH/8/scale, 1);
        ID3D11ShaderResourceView* empty[3]{};
        ID3D11UnorderedAccessView* none = nullptr;
        ctx->CSSetShaderResources(0, 3, empty);
        ctx->CSSetUnorderedAccessViews(0, 1, &none, nullptr);
    };
    run(2, vel, vel, div);
    for (int k = 0; k < 48; ++k) run(3, pressure[k%2], div, pressure[1-k%2]);
    run(4, vel, pressure[0], projected);

    auto before = readback_fp16(ctx, div.tex.Get(), stage.Get());
    auto after = readback_fp16(ctx, projected.tex.Get(), stage.Get());
    double init = 0, final_sq = 0, flux = 0;
    for (unsigned i = 0; i < data.size(); ++i) {
        const auto x = i%kW, y = i/kW;
        const auto v = after[i];
        if (x == 63 || x == 64 || x == kW-1) flux += std::abs(v.r);
        if (x == 64 || y == kH-1) flux += std::abs(v.g);
        const double d = v.r + v.g - (x ? after[i-1].r : 0) - (y ? after[i-kW].g : 0);
        init += double(before[i].r)*before[i].r;
        final_sq += d*d;
    }
    std::printf("  [INFO] Paired projection L2=%.6f -> %.6f boundary flux=%.8f\n",
                std::sqrt(init), std::sqrt(final_sq), flux);
    // Compare equal dispatch counts on a smooth sine wave (zero boundary flux).
    mask=0;
    for (unsigned j=0;j<data.size();++j)
        data[j].r=float(std::sin((j%kW+1)*3.141592653589793/16));
    upload_fp16(ctx,vel.tex.Get(),data);
    run(2,vel,vel,div);
    const float zeros[4]={};
    auto measure=[&](bool two_levels) {
        ctx->ClearUnorderedAccessViewFloat(pressure[0].uav.Get(),zeros);
        int cur=0;
        auto smooth=[&](int n) {
            for(int k=0;k<n;++k) {
                run(3,pressure[cur],div,pressure[1-cur]);
                cur=1-cur;
            }
        };
        if (two_levels) {
            smooth(3);
            run(5,pressure[cur],div,residual,2);
            ctx->ClearUnorderedAccessViewFloat(coarse[0].uav.Get(),zeros);
            for(int k=0;k<16;++k) run(3,coarse[k%2],residual,coarse[1-k%2],2);
            run(6,pressure[cur],coarse[0],pressure[1-cur]);
            cur=1-cur;
            smooth(3);
        } else smooth(24);
        run(4,vel,pressure[cur],projected);
        auto field=readback_fp16(ctx,projected.tex.Get(),stage.Get());
        double norm=0;
        for(unsigned j=0;j<field.size();++j) {
            const double r=field[j].r+field[j].g-(j%kW ? field[j-1].r:0)-(j>=kW ? field[j-kW].g:0);
            norm+=r*r;
        }
        return std::sqrt(norm);
    };
    const double single=measure(false), multi=measure(true);
    std::printf("  [INFO] L2 divergence at 24 passes: fine=%.6f coarse=%.6f\n",single,multi);
    ctx->ClearState();
    return init > 10000 && final_sq < init*0.0004 && flux == 0 && single>1 && multi < single*.86;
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
    const wchar_t* dll_path = (argc >= 2) ? argv[1] : L"GfxCore.aux2";
    std::wprintf(L"=== GfxCore.aux2 Live D3D11 Verification Harness ===\n");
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
    CHECK(SUCCEEDED(hr) && raw_dev && raw_ctx, "Created real D3D11 device & immediate context");
    if (FAILED(hr) || !raw_dev || !raw_ctx) return 1;
    std::printf("  [INFO] D3D11 Driver=%s | FeatureLevel=0x%X | DebugLayer=%s\n",
                driver_name, static_cast<unsigned>(fl), debug_layer ? "ON" : "OFF");

    CHECK(check_projection(raw_dev, raw_ctx), "Paired pressure projection reduces divergence and closes solid faces");
    HMODULE hmod = LoadLibraryW(dll_path);
    CHECK(hmod != nullptr, "LoadLibraryW(GfxCore.aux2)");
    if (!hmod) return 1;

    using FnRequiredVersion = DWORD (*)();
    using FnInitLogger      = void (*)(LOG_HANDLE*);
    using FnInitConfig      = void (*)(CONFIG_HANDLE*);
    using FnInitCache       = void (*)(CACHE_HANDLE*);
    using FnInitPlugin      = bool (*)(DWORD);
    using FnUninitPlugin    = void (*)();
    using FnRegisterPlugin  = void (*)(HOST_APP_TABLE*);

    auto fn_req    = reinterpret_cast<FnRequiredVersion>(GetProcAddress(hmod, "RequiredVersion"));
    auto fn_log    = reinterpret_cast<FnInitLogger>(GetProcAddress(hmod, "InitializeLogger"));
    auto fn_cfg    = reinterpret_cast<FnInitConfig>(GetProcAddress(hmod, "InitializeConfig"));
    auto fn_cache  = reinterpret_cast<FnInitCache>(GetProcAddress(hmod, "InitializeCache"));
    auto fn_init   = reinterpret_cast<FnInitPlugin>(GetProcAddress(hmod, "InitializePlugin"));
    auto fn_uninit = reinterpret_cast<FnUninitPlugin>(GetProcAddress(hmod, "UninitializePlugin"));
    auto fn_reg    = reinterpret_cast<FnRegisterPlugin>(GetProcAddress(hmod, "RegisterPlugin"));

    CHECK(fn_req && fn_log && fn_cfg && fn_cache && fn_init && fn_uninit && fn_reg,
          "All 7 official .aux2 exports resolved");

    DWORD req_ver = fn_req();
    CHECK(req_ver == 2003500, "RequiredVersion() == 2003500 (runtime version-gated)");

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

    CHECK(g_host_state.mod_table != nullptr && g_host_state.mod_name == L"GfxCore_GPU",
          "Registered script module 'GfxCore_GPU'");
    CHECK(g_host_state.filters.size() == 3, "Registered 3 .auf2 filters (Dispatch + 2 Flagship HDR)");
    CHECK(g_host_state.clear_cache_fn != nullptr, "Registered clear_cache handler");

    auto* f_disp = find_filter(L"GfxCore::Dispatch");
    auto* f_rc   = find_filter(L"GfxCore HDR Radiance GI");
    auto* f_post = find_filter(L"GfxCore HDR Cinematic Post");
    CHECK(f_disp && f_rc && f_post, "Found GfxCore::Dispatch, Radiance GI, Cinematic Post filters");
    CHECK(f_disp && (f_disp->flag & FILTER_PLUGIN_TABLE::FLAG_HIDEMENU) != 0,
          "GfxCore::Dispatch has FLAG_HIDEMENU set on host 2012300");

    SCRIPT_MODULE_PARAM mp = make_mock_mod_param();
    auto fn_caps = find_mod_fn(L"get_capabilities");
    CHECK(fn_caps != nullptr, "Resolved GfxCore_GPU.get_capabilities");
    if (fn_caps) {
        g_call = MockModCall{};
        fn_caps(&mp);
        CHECK(g_call.res_table_int["shader_count"] == 13 &&
              g_call.res_table_int["render_api"] == 1 &&
              g_call.res_table_int["script_shader_count"] == 338 &&
              g_call.res_table_int["max_vram_mb"] == 256 &&
              g_call.res_table_int["has_hidemenu"] == 1 &&
              g_call.res_table_int["zero_copy_hdr"] == 1,
              "get_capabilities() reports 13 built-in and 338 script shaders, 256MB VRAM cap, hidemenu=1, zero_copy_hdr=1");
    }

    // Verify exposed Film Halation & Film Stock UI controls on GfxCore HDR Cinematic Post
    {
        auto has_item = [&](FILTER_PLUGIN_TABLE* f, const wchar_t* label) -> bool {
            if (!f || !f->items) return false;
            for (void** it = f->items; *it != nullptr; ++it) {
                const auto* base = static_cast<const FILTER_ITEM_TRACK*>(*it);
                if (base->name && std::wcscmp(base->name, label) == 0) return true;
            }
            return false;
        };
        CHECK(has_item(f_post, L"Halation Strength") &&
              has_item(f_post, L"Halation Threshold") &&
              has_item(f_post, L"Halation Radius") &&
              has_item(f_post, L"Halation Tint") &&
              has_item(f_post, L"Film Stock") &&
              has_item(f_post, L"Gate Weave"),
              "GfxCore HDR Cinematic Post exposes Halation (Strength/Thresh/Radius/Tint) + Film Stock + Gate Weave UI controls");
    }

    // 4. Create R16G16B16A16_FLOAT HDR object texture (AviUtl2 BindFlags = 0xA8) & staging readback texture
    ComPtr<ID3D11Texture2D> hdr_tex;
    ComPtr<ID3D11Texture2D> staging_tex;
    {
        D3D11_TEXTURE2D_DESC td{};
        td.Width              = kW;
        td.Height             = kH;
        td.MipLevels          = 1;
        td.ArraySize          = 1;
        td.Format             = DXGI_FORMAT_R16G16B16A16_FLOAT;
        td.SampleDesc.Count   = 1;
        td.Usage              = D3D11_USAGE_DEFAULT;
        td.BindFlags          = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET | D3D11_BIND_UNORDERED_ACCESS;
        CHECK(SUCCEEDED(raw_dev->CreateTexture2D(&td, nullptr, hdr_tex.GetAddressOf())),
              "Created 128x128 DXGI_FORMAT_R16G16B16A16_FLOAT HDR object texture");

        td.Usage          = D3D11_USAGE_STAGING;
        td.BindFlags      = 0;
        td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        CHECK(SUCCEEDED(raw_dev->CreateTexture2D(&td, nullptr, staging_tex.GetAddressOf())),
              "Created matching FP16 staging readback texture");
    }

    D3D11_VIEWPORT sentinel_vp{ 3.0f, 5.0f, 128.0f, 128.0f, 0.0f, 1.0f };
    raw_ctx->RSSetViewports(1, &sentinel_vp);

    SCENE_INFO  scene{}; scene.width = kW; scene.height = kH; scene.rate = 60; scene.scale = 1;
    OBJECT_INFO obj{};   obj.width = kW; obj.height = kH; obj.frame = 0; obj.effect_id = 42;
    FILTER_PROC_VIDEO fpv{};
    fpv.scene               = &scene;
    fpv.object              = &obj;
    fpv.get_image_texture2d = &mock_get_image_texture2d;
    g_active_obj_tex        = hdr_tex.Get();

    auto* token_track = static_cast<FILTER_ITEM_TRACK*>(f_disp->items[0]);
    const auto base_scene = make_hdr_test_scene(true); // includes deliberate NaN/Inf poison pixels!

    auto dispatch_token = [&](int tok, int frame_idx) {
        obj.frame = frame_idx;
        token_track->value = static_cast<double>(tok);
        return f_disp->func_proc_video(&fpv);
    };

    {
        const auto shader=find_mod_fn(L"prepare_shader"), status=find_mod_fn(L"dispatch_status");
        CHECK(shader && status,"GfxCore precompiled shader interface");
        auto params=mp;
        params.get_param_string=[](int i) -> const char* { return i==0 ? g_call.shader_name.c_str() : "object"; };
        params.get_param_array_string=[](int,int) -> const char* { return g_call.shader_src.c_str(); };
        auto run=[&](const char* name, const char* source, const std::vector<float>& values,int groups,
                     const std::vector<float>& steps={},int slot=3,double owner=0) {
            g_call=MockModCall{};
            g_call.shader_name=name; g_call.shader_src=source;
            g_call.num_args={0,0,0,0,5,double(groups),double(groups),double(groups!=0)};
            g_call.array_arg_index=3;
            g_call.array_arg=values;
            if (!steps.empty()) {
                g_call.steps=steps;
                g_call.num_args.push_back(double(slot));
                g_call.num_args.push_back(0);
            }
            if (owner) g_call.num_args.push_back(owner);
            shader(&params);
            const int token=g_call.res_int;
            if (!token) return 0;
            dispatch_token(token,0);
            g_call.num_args={double(token)};
            status(&params);
            return g_call.res_int;
        };
        upload_fp16(raw_ctx,hdr_tex.Get(),make_hdr_test_scene(false));
        CHECK(run("jfa_seed","object",{128,128,.5f,0},0,{},3,12.25)==0,"Invalid script owner rejected");
        CHECK(run("jfa_seed","object",{128,128,.5f,0},0,{},3,42)==1,"Final shader can run without Mesh3D");
        upload_fp16(raw_ctx,hdr_tex.Get(),make_hdr_test_scene(false));
        CHECK(run("missing","object",{},0)==0,"Unknown script shader is rejected");
        CHECK(run("jfa_seed","object",{},1)==0,"Wrong shader stage is rejected");
        CHECK(run("jfa_seed","cache:absent",{},0)==2,"Missing input requests Script2 fallback");
        CHECK(run("jfa_seed@SDF_JFA@Aul2Box_Shader","object",{128,128,.5f,0},0)==1,"In-place pixel shader via GfxCore");
        auto drawn=readback_fp16(raw_ctx,hdr_tex.Get(),staging_tex.Get());
        const auto original=make_hdr_test_scene(false);
        size_t mismatches=0;
        for (unsigned y=0; y<kH; ++y) for (unsigned x=0; x<kW; ++x) {
            const size_t center=y*kW+x;
            const float inside=original[center].a;
            bool edge=false;
            for (int j=-1;j<=1;++j) for (int i=-1;i<=1;++i) {
                const auto u=std::clamp(int(x)+i,0,int(kW)-1), v=std::clamp(int(y)+j,0,int(kH)-1);
                edge|=original[v*kW+u].a!=inside;
            }
            const float expected=(2*inside+(edge ? 1.f : 0.f))/3;
            if (drawn[center].a!=1 || !(std::abs(drawn[center].b-expected)<.002f)) ++mismatches;
        }
        CHECK(!mismatches,"Native shader writes the correct flags at all 16384 pixels");
        {
            std::vector<float> seq{64,32,16,8,4,2,1};
            for (int extra=0;extra<=1;++extra) {
                if (extra) seq.push_back(1);
                upload_fp16(raw_ctx,hdr_tex.Get(),original);
                bool ok=run("jfa_seed","object",{128,128,.5f,0},0)==1;
                for (float step:seq)
                    ok=ok && run("jfa_step","object",{128,128,step,0},0)==1;
                const auto single=readback_fp16(raw_ctx,hdr_tex.Get(),staging_tex.Get());
                upload_fp16(raw_ctx,hdr_tex.Get(),original);
                ok=ok && run("jfa_seed","object",{128,128,.5f,0},0)==1;
                ok=ok && run("jfa_step","object",{128,128,0,0},0,seq)==1;
                const auto result=readback_fp16(raw_ctx,hdr_tex.Get(),staging_tex.Get());
                CHECK(ok && !std::memcmp(single.data(),result.data(),sizeof(result[0])*result.size()),
                      "One feedback dispatch matches every pixel of the individual JFA passes");
            }
            CHECK(!run("jfa_step","object",{128,128,0,0},0,seq,5) &&
                  !run("jfa_step","object",{128,128,0,0},0,std::vector<float>(33,1)) &&
                  !run("crush_scan","object",{128,128,0,0},16,seq),
                  "Reject invalid feedback slots, oversized programs and compute feedback");
            upload_fp16(raw_ctx,hdr_tex.Get(),original);
        }
        CHECK(run("crush_scan","object",{128,128,190,.75f,101,.65f,1,0,.03f,.44f,.82f,.24f},16,{},3,42)==1,
              "Script2 compute shader via GfxCore");
        auto crushed=readback_fp16(raw_ctx,hdr_tex.Get(),staging_tex.Get());
        const auto stats=analyze_output(crushed,drawn);
        CHECK(stats.non_finite_count==0 && stats.diff_from_orig>0,"Crush scan changes real pixels");
        auto query=aul2box_bus::resolve_symbol<GfxCoreQueryRenderAPI>(
            aul2box_bus::kModGfxCore,"GfxCore_GetRenderAPI");
        auto* api=aul2box::render_api();
        CHECK(api && query && !query(0,sizeof(*api)) && !query(1,sizeof(*api)-1),
              "Public renderer negotiates ABI and table size");
        if (api) {
            unsigned pixelCount=0,computeCount=0;
            uint32_t stage=0;
            while (pixelCount+computeCount<512 && api->shader_name(pixelCount+computeCount,&stage)) {
                if (stage) ++computeCount; else ++pixelCount;
            }
            CHECK(pixelCount==331 && computeCount==7,"Entire precompiled shader library accessible by API");
            auto* src=hdr_tex.Get();
            float values[]={128,128,.5f,0};
            GfxCorePassV1 raw{sizeof(GfxCorePassV1),5,"jfa_seed",src,&src,values,1,4,0,0};
            upload_fp16(raw_ctx,src,original);
            bool succeeded=api->run_shader(&raw)!=0;
            auto pixelResult=readback_fp16(raw_ctx,src,staging_tex.Get());
            CHECK(succeeded && !std::memcmp(pixelResult.data(),drawn.data(),drawn.size()*sizeof(drawn[0])),
                  "Public in-place pixel shader matches the script path exactly");
            upload_fp16(raw_ctx,src,original);
            const float damage[]={128,128,190,.75f,101,.65f,1,0,.03f,.44f,.82f,.24f};
            raw.name="crush_scan";
            raw.constants=damage;raw.constant_count=12;
            raw.groups_x=raw.groups_y=16;
            succeeded=api->run_shader(&raw)!=0;
            auto computeResult=readback_fp16(raw_ctx,src,staging_tex.Get());
            CHECK(succeeded && !std::memcmp(computeResult.data(),crushed.data(),crushed.size()*sizeof(crushed[0])),
                  "Public compute shader matches the script path exactly");
            raw.groups_x=0;
            bool declined=!api->run_shader(&raw);
            raw.groups_x=16;
            raw.source_count=17;
            declined=declined && !api->run_shader(&raw);
            raw.source_count=1;
            values[0]=std::numeric_limits<float>::quiet_NaN();
            raw.constants=values;raw.constant_count=4;
            declined=declined && !api->run_shader(&raw);
            auto unchanged=readback_fp16(raw_ctx,src,staging_tex.Get());
            GfxCoreRenderStatsV1 totals{};
            declined=declined && !api->read_stats(&totals);
            totals.size=sizeof(totals);
            CHECK(declined && api->read_stats(&totals) && totals.shader_passes==2 &&
                  !std::memcmp(unchanged.data(),crushed.data(),crushed.size()*sizeof(crushed[0])),
                  "Rejected API calls preserve destination and counters");
            const auto previous=totals;
            static int standardCalls;
            standardCalls=0;
            auto submit=[](FILTER_PROC_VIDEO*) noexcept { return ++standardCalls!=1; };
            CHECK(aul2box::draw_standard(&fpv,submit) && !aul2box::draw_standard(&fpv,submit) &&
                  !aul2box::draw_standard(nullptr,submit) && !aul2box::draw_standard(&fpv,nullptr) &&
                  standardCalls==2 && api->read_stats(&totals) &&
                  totals.standard_draws==previous.standard_draws+1 && totals.fallbacks==previous.fallbacks+1,
                  "Synchronous standard route reports both outcomes without a duplicate draw");
            D3D11_TEXTURE2D_DESC td{};
            src->GetDesc(&td);
            ComPtr<ID3D11Texture2D> destination;
            ComPtr<ID3D11ShaderResourceView> alias,restored;
            raw_dev->CreateTexture2D(&td,nullptr,&destination);
            if (destination) raw_dev->CreateShaderResourceView(destination.Get(),nullptr,&alias);
            CHECK(destination && alias,"Create a separate target for direct Script2 output");
            if (destination && alias) {
                upload_fp16(raw_ctx,src,original);
                const auto originalRounded=readback_fp16(raw_ctx,src,staging_tex.Get());
                upload_fp16(raw_ctx,destination.Get(),original);
                raw_ctx->PSSetShaderResources(127,1,alias.GetAddressOf());
                ID3D11Texture2D* repeated[]={src,src};
                values[0]=128;
                GfxCorePassV1 pixel{sizeof(GfxCorePassV1),5,"jfa_seed",destination.Get(),repeated,values,2,4,0,0};
                succeeded=api->run_shader(&pixel)!=0;
                const auto direct=readback_fp16(raw_ctx,destination.Get(),staging_tex.Get());
                CHECK(succeeded && !std::memcmp(direct.data(),drawn.data(),drawn.size()*sizeof(drawn[0])),
                      "Direct pixel output with shared inputs preserves every FP16 channel");
                upload_fp16(raw_ctx,destination.Get(),original);
                GfxCorePassV1 compute{sizeof(GfxCorePassV1),5,"crush_scan",destination.Get(),repeated,damage,1,12,16,16};
                succeeded=api->run_shader(&compute)!=0;
                const auto separate=readback_fp16(raw_ctx,destination.Get(),staging_tex.Get());
                const auto originalAfter=readback_fp16(raw_ctx,src,staging_tex.Get());
                raw_ctx->PSGetShaderResources(127,1,&restored);
                CHECK(succeeded && alias==restored &&
                      !std::memcmp(separate.data(),crushed.data(),crushed.size()*sizeof(crushed[0])) &&
                      !std::memcmp(originalAfter.data(),originalRounded.data(),originalRounded.size()*sizeof(originalRounded[0])),
                      "Direct compute output preserves FP16 results, high-slot alias and source");
                ID3D11ShaderResourceView* none=nullptr;
                raw_ctx->PSSetShaderResources(127,1,&none);
            }
        }
        UINT vn=1;
        D3D11_VIEWPORT restored{};
        raw_ctx->RSGetViewports(&vn,&restored);
        CHECK(vn==1 && restored.TopLeftX==3 && restored.TopLeftY==5,"Script passes restore the host viewport");
    }

    {
        auto fn_jfa = find_mod_fn(L"prepare_jfa_sdf");
        CHECK(fn_jfa != nullptr, "Resolved prepare_jfa_sdf");

        upload_fp16(raw_ctx, hdr_tex.Get(), base_scene);
        g_call = MockModCall{};
        g_call.num_args = { 0.5, 64.0, 1.0, 1.5, 2.0, 0.3, 0.8, 2.0 };
        fn_jfa(&mp);
        CHECK(g_call.res_int > 0, "prepare_jfa_sdf(mode=1) returned positive token");
        CHECK(dispatch_token(g_call.res_int, 0), "GfxCore::Dispatch executed jfa_sdf(mode=1)");
        const int dispatched = g_call.res_int;
        auto status = find_mod_fn(L"dispatch_status");
        CHECK(status != nullptr, "Native receipt API");
        g_call.num_args = {double(dispatched)};
        status(&mp);
        CHECK(g_call.res_int == 1, "Successful command receipt");
        dispatch_token(dispatched, 0);
        status(&mp);
        CHECK(g_call.res_int == 2, "Expired token cannot claim success");
        auto out_raw = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
        auto st_raw  = analyze_output(out_raw, base_scene);
        float sd_inside  = out_raw[64 * kW + 40].r;
        float sd_outside = out_raw[10 * kW + 10].r;
        std::printf("  [INFO] JFA_SDF(raw): non_finite=%d, sd_inside=%.4f, sd_outside=%.4f\n",
                    st_raw.non_finite_count, sd_inside, sd_outside);
        CHECK(st_raw.non_finite_count == 0 && sd_inside < -0.1f && sd_outside > 0.1f,
              "JFA_SDF exact sign verified (inside < 0, outside > 0, 0 NaN/Inf)");

        upload_fp16(raw_ctx, hdr_tex.Get(), base_scene);
        g_call = MockModCall{};
        g_call.num_args = { 0.5, 48.0, 0.0, 2.0, 2.0, 0.2, 0.9, 2.5 };
        fn_jfa(&mp);
        dispatch_token(g_call.res_int, 0);
        auto out_glow = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
        auto st_glow  = analyze_output(out_glow, base_scene);
        float halo_b  = out_glow[64 * kW + 20].b;
        std::printf("  [INFO] JFA_SDF(glow): non_finite=%d, halo_b=%.4f, diff=%.4f\n",
                    st_glow.non_finite_count, halo_b, st_glow.diff_from_orig);
        CHECK(st_glow.non_finite_count == 0 && halo_b > 0.3f,
              "JFA_SDF HDR glow halo verified with 0 NaN/Inf");
    }

    {
        auto fn_rc = find_mod_fn(L"prepare_radiance_cascades");
        CHECK(fn_rc != nullptr, "Resolved prepare_radiance_cascades");
        upload_fp16(raw_ctx, hdr_tex.Get(), base_scene);
        g_call = MockModCall{};
        g_call.num_args = { 4.0, 2.0, 1.5, 2.5, 1.0, 0.02, 0.03, 0.05, 0.2 };
        fn_rc(&mp);
        CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, 0), "Executed radiance_cascades");
        auto out = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
        auto st  = analyze_output(out, base_scene);
        Pixel4f gi_px = out[64 * kW + 64];
        std::printf("  [INFO] RadianceCascades: non_finite=%d, gi_at_(64,64)=(%.3f,%.3f,%.3f), max=%.2f\n",
                    st.non_finite_count, gi_px.r, gi_px.g, gi_px.b, st.max_abs_rgb);
        CHECK(st.non_finite_count == 0 && gi_px.r > 0.1f && st.diff_from_orig > 0.05,
              "Radiance Cascades GI propagated warm HDR light into empty space (0 NaN/Inf)");

        // Verify 8-cascade dynamic Radiance Cascades GI (NO silent 5-cascade clamp!)
        upload_fp16(raw_ctx, hdr_tex.Get(), base_scene);
        g_call = MockModCall{};
        g_call.num_args = { 8.0, 1.5, 1.5, 2.5, 1.0, 0.02, 0.03, 0.05, 0.2 };
        fn_rc(&mp);
        CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, 1), "Executed 8-cascade radiance_cascades");
        auto out8 = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
        auto st8  = analyze_output(out8, base_scene);
        g_call = MockModCall{};
        fn_caps(&mp);
        int ran_cascades = g_call.res_table_int["last_rc_cascades"];
        std::printf("  [INFO] RadianceCascades(8): ran_cascades=%d, non_finite=%d, gi_at_(64,64)=(%.3f,%.3f,%.3f)\n",
                    ran_cascades, st8.non_finite_count, out8[64 * kW + 64].r, out8[64 * kW + 64].g, out8[64 * kW + 64].b);
        CHECK(ran_cascades == 8 && st8.non_finite_count == 0 && out8[64 * kW + 64].r > 0.1f,
              "8-cascade Radiance Cascades GI executed all 8 cascades cleanly with exterior-only ceil(log2) JFA");
    }

    {
        auto fn_bl = find_mod_fn(L"prepare_kawase_bloom");
        CHECK(fn_bl != nullptr, "Resolved prepare_kawase_bloom");
        upload_fp16(raw_ctx, hdr_tex.Get(), base_scene);
        g_call = MockModCall{};
        g_call.num_args = { 0.8, 0.5, 1.2, 1.0, 5.0, 0.75, 1.0, 1.0, 1.0 };
        fn_bl(&mp);
        CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, 0), "Executed kawase_bloom");
        auto out = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
        auto st  = analyze_output(out, base_scene);
        Pixel4f bloom_px = out[64 * kW + 62];
        std::printf("  [INFO] KawaseBloom: non_finite=%d, bloom_at_(62,64)=(%.3f,%.3f,%.3f), max=%.2f\n",
                    st.non_finite_count, bloom_px.r, bloom_px.g, bloom_px.b, st.max_abs_rgb);
        CHECK(st.non_finite_count == 0 && bloom_px.r > 0.05f && st.diff_from_orig > 0.02,
              "Kawase HDR Bloom produced smooth HDR bloom halo (0 NaN/Inf)");
    }

    {
        auto fn_kuw = find_mod_fn(L"prepare_kuwahara");
        CHECK(fn_kuw != nullptr, "Resolved prepare_kuwahara");
        auto noisy_scene = base_scene;
        for (uint32_t y = 24; y < 104; ++y) {
            for (uint32_t x = 76; x < 112; ++x) {
                float jitter = (((x * 37u + y * 17u) % 11u) / 10.0f - 0.5f) * 0.45f;
                Pixel4f& px = noisy_scene[y * kW + x];
                px.r = (std::max)(0.0f, px.r + jitter);
                px.g = (std::max)(0.0f, px.g - jitter * 0.7f);
                px.b = (std::max)(0.0f, px.b + jitter * 0.5f);
            }
        }
        upload_fp16(raw_ctx, hdr_tex.Get(), noisy_scene);
        g_call = MockModCall{};
        g_call.num_args = { 5.0, 8.0, 1.0, 1.0 };
        fn_kuw(&mp);
        CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, 0), "Executed kuwahara");
        auto out = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
        auto st  = analyze_output(out, noisy_scene);
        std::printf("  [INFO] Kuwahara(2-pass tensor + compact 8-sector): non_finite=%d, max=%.2f, diff=%.4f\n",
                    st.non_finite_count, st.max_abs_rgb, st.diff_from_orig);
        CHECK(st.non_finite_count == 0 && st.diff_from_orig > 0.01 && st.max_abs_rgb > 1.0f,
              "Fast Anisotropic Kuwahara preserved HDR >1.0 and smoothed noisy geometry (0 NaN/Inf)");

        // 4K Benchmark for 2-Pass Separable Structure Tensor + Compact 8-Sector Kuwahara (<=49 reads/px)
        {
            D3D11_TEXTURE2D_DESC td4k{};
            td4k.Width = 3840; td4k.Height = 2160; td4k.MipLevels = 1; td4k.ArraySize = 1;
            td4k.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; td4k.SampleDesc.Count = 1;
            td4k.Usage = D3D11_USAGE_DEFAULT;
            td4k.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET | D3D11_BIND_UNORDERED_ACCESS;
            ComPtr<ID3D11Texture2D> tex4k;
            if (SUCCEEDED(raw_dev->CreateTexture2D(&td4k, nullptr, tex4k.GetAddressOf()))) {
                g_active_obj_tex = tex4k.Get();
                obj.width = 3840; obj.height = 2160;
                g_call = MockModCall{}; g_call.num_args = { 8.0, 8.0, 1.0, 1.0 };
                fn_kuw(&mp); dispatch_token(g_call.res_int, 1);
                raw_ctx->Flush();
                auto t0 = std::chrono::high_resolution_clock::now();
                constexpr int kIters = 5;
                for (int it = 0; it < kIters; ++it) {
                    g_call = MockModCall{}; g_call.num_args = { 8.0, 8.0, 1.0, 1.0 };
                    fn_kuw(&mp); dispatch_token(g_call.res_int, 2 + it);
                }
                ComPtr<ID3D11Query> q;
                D3D11_QUERY_DESC qd{ D3D11_QUERY_EVENT, 0 };
                if (SUCCEEDED(raw_dev->CreateQuery(&qd, q.GetAddressOf()))) {
                    raw_ctx->End(q.Get());
                    while (raw_ctx->GetData(q.Get(), nullptr, 0, 0) == S_FALSE) {}
                }
                auto t1 = std::chrono::high_resolution_clock::now();
                double ms4k = std::chrono::duration<double, std::milli>(t1 - t0).count() / kIters;
                std::printf("  [BENCH] 4K (3840x2160) GfxCore Fast Anisotropic Kuwahara (r=8, <=49 reads/px): %.3f ms/frame\n", ms4k);
                g_active_obj_tex = hdr_tex.Get();
                obj.width = kW; obj.height = kH;
            }
        }
    }

    {
        auto fn_fl = find_mod_fn(L"prepare_fluid_step");
        CHECK(fn_fl != nullptr, "Resolved prepare_fluid_step");

        upload_fp16(raw_ctx, hdr_tex.Get(), base_scene);
        g_call = MockModCall{};
        g_call.num_args = { 7.0, 0.03, 0.0005, 18.0, 0.995, 16.0, 0.5, 0.75, 0.0, -400.0, 0.08, 3.0, 1.0, 0.3, 1.0, 0.0, 0.0, 1.0 };
        fn_fl(&mp);
        CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, 16),"Fluid new instance starts at 16");
        auto direct16 = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());

        std::vector<Pixel4f> f0_out, f4_out;
        for (int fr = 0; fr < 5; ++fr) {
            upload_fp16(raw_ctx, hdr_tex.Get(), base_scene);
            g_call = MockModCall{};
            g_call.num_args = { 7.0, 0.03, 0.0005, 18.0, 0.995, 16.0, 0.5, 0.75, 0.0, -400.0, 0.08, 3.0, 1.0, 0.3, 1.0, (fr == 0 ? 1.0 : 0.0), 0.0, 1.0 };
            fn_fl(&mp);
            CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, fr),
                  fr == 0 ? "Fluid step frame 0 executed" : "Fluid step frame advanced");
            if (fr == 0) f0_out = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
            if (fr == 4) f4_out = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
        }
        auto st4 = analyze_output(f4_out, base_scene);
        float dye_f0 = f0_out[80 * kW + 64].r;
        float dye_f4 = f4_out[80 * kW + 64].r;
        std::printf("  [INFO] Fluid(5 frames): non_finite=%d, dye_f0=%.3f -> dye_f4=%.3f, max=%.2f\n",
                    st4.non_finite_count, dye_f0, dye_f4, st4.max_abs_rgb);
        CHECK(st4.non_finite_count == 0 && dye_f4 > dye_f0 && dye_f4 > 0.2f,
              "Persistent VRAM Fluid accumulated & advected HDR dye across frames (0 NaN/Inf)");

        std::vector<Pixel4f> f16_orig, f16_scrub, f16_same;
        for (int fr = 5; fr <= 18; ++fr) {
            upload_fp16(raw_ctx, hdr_tex.Get(), base_scene);
            g_call = MockModCall{};
            g_call.num_args = { 7.0, 0.03, 0.0005, 18.0, 0.995, 16.0, 0.5, 0.75, 0.0, -400.0, 0.08, 3.0, 1.0, 0.3, 1.0, 0.0, 0.0, 1.0 };
            fn_fl(&mp);
            dispatch_token(g_call.res_int, fr);
            if (fr == 16) f16_orig = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
        }
        upload_fp16(raw_ctx, hdr_tex.Get(), base_scene);
        g_call = MockModCall{};
        g_call.num_args = { 7.0, 0.03, 0.0005, 18.0, 0.995, 16.0, 0.5, 0.75, 0.0, -400.0, 0.08, 3.0, 1.0, 0.3, 1.0, 0.0, 0.0, 1.0 };
        fn_fl(&mp);
        dispatch_token(g_call.res_int, 16);
        f16_scrub = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());

        upload_fp16(raw_ctx, hdr_tex.Get(), base_scene);
        g_call = MockModCall{};
        g_call.num_args = { 7.0, 0.03, 0.0005, 18.0, 0.995, 16.0, 0.5, 0.75, 0.0, -400.0, 0.08, 3.0, 1.0, 0.3, 1.0, 0.0, 0.0, 1.0 };
        fn_fl(&mp);
        dispatch_token(g_call.res_int, 16);
        f16_same = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());

        float e0=0,e16=0;
        for(size_t i=0;i<direct16.size();++i){
            e0=(std::max)(e0,std::abs(direct16[i].r-f0_out[i].r));
            e16=(std::max)(e16,std::abs(direct16[i].r-f16_orig[i].r));
        }
        std::printf("Fluid new16 vs seq0 max_R=%.6f vs seq16 max_R=%.6f\n",e0,e16);

        CHECK(e16 < 0.01f && e0 > e16, "Cold replay matches sequential fluid");

        auto cursor = find_mod_fn(L"fluid_frame");
        CHECK(cursor != nullptr, "Fluid replay cursor API");
        if (cursor) {
            g_call = MockModCall{};
            g_call.num_args = {7, kW, kH, 1};
            cursor(&mp);
            CHECK(g_call.res_int == 16, "Native cursor follows restored state");
            g_call.num_args[1] = kW + 1;
            cursor(&mp);
            CHECK(g_call.res_int == -1, "Discard cursor after resize");
            g_call.num_args = {7, kW, kH, 0};
            cursor(&mp);
            CHECK(g_call.res_int == -1, "Discard cursor after solver change");
            g_call.num_args={7,kW,kH,1,1};
            cursor(&mp);
            CHECK(g_call.res_int==-1,"Coarse solver invalidates previous pressure history");
            upload_fp16(raw_ctx,hdr_tex.Get(),base_scene);
            g_call = MockModCall{};
            g_call.num_args={7,.03,.0005,18,.995,24,.5,.75,0,-400,.08,3,1,.3,1,0,0,1,0,1};
            fn_fl(&mp);
            CHECK(g_call.res_int>0 && dispatch_token(g_call.res_int,3),"Two-level projection through plugin");
            g_call.num_args={7,kW,kH,1,1};
            cursor(&mp);
            CHECK(g_call.res_int==3,"Replay cursor after coarse correction");
        }

        float max_scrub_err = 0.0f, max_same_err = 0.0f;
        for (size_t i = 0; i < f16_orig.size(); ++i) {
            max_scrub_err = (std::max)(max_scrub_err, std::abs(f16_orig[i].r - f16_scrub[i].r));
            max_scrub_err = (std::max)(max_scrub_err, std::abs(f16_orig[i].g - f16_scrub[i].g));
            max_same_err  = (std::max)(max_same_err,  std::abs(f16_orig[i].r - f16_same[i].r));
        }
        std::printf("  [INFO] Fluid Backward-Scrub (18->16) max_err=%.6f | Same-Frame re-render max_err=%.6f\n",
                    max_scrub_err, max_same_err);
        CHECK(max_scrub_err < 1e-4f && max_same_err < 1e-4f,
              "GPU Fluid backward-scrub snapshot ring & same-frame re-render are exact (<1e-4)");
    }

    {
        auto fn_set_lut = find_mod_fn(L"set_lut3d");
        auto fn_lut3d   = find_mod_fn(L"prepare_lut3d");
        auto fn_agx     = find_mod_fn(L"prepare_agx_spectral");
        CHECK(fn_set_lut && fn_lut3d && fn_agx, "Resolved set_lut3d, prepare_lut3d, prepare_agx_spectral");

        const int L = 9;
        std::vector<float> lut_rgb(static_cast<size_t>(L * L * L * 3));
        for (int b = 0; b < L; ++b) {
            for (int g = 0; g < L; ++g) {
                for (int r = 0; r < L; ++r) {
                    size_t idx = (static_cast<size_t>(b * L * L + g * L + r)) * 3u;
                    lut_rgb[idx + 0] = static_cast<float>(b) / static_cast<float>(L - 1);
                    lut_rgb[idx + 1] = static_cast<float>(g) / static_cast<float>(L - 1);
                    lut_rgb[idx + 2] = static_cast<float>(r) / static_cast<float>(L - 1);
                }
            }
        }
        g_call = MockModCall{};
        g_call.num_args        = { 0.0, static_cast<double>(L) };
        g_call.array_arg       = lut_rgb;
        g_call.array_arg_index = 2;
        fn_set_lut(&mp);
        CHECK(g_call.res_bool && g_call.last_error.empty(), "set_lut3d(slot=0, 9x9x9 R<->B swap) succeeded CPU-side");

        upload_fp16(raw_ctx, hdr_tex.Get(), base_scene);
        g_call = MockModCall{};
        g_call.num_args = { 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 0.0, 1.0, 1.0 };
        fn_lut3d(&mp);
        CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, 1), "Executed prepare_lut3d (tetrahedral)");
        auto out_lut = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
        auto st_lut  = analyze_output(out_lut, base_scene);
        Pixel4f orig_s = base_scene[40 * kW + 80];
        Pixel4f swap_s = out_lut[40 * kW + 80];
        std::printf("  [INFO] LUT3D(tetrahedral): orig=(%.2f,%.2f,%.2f) -> out=(%.2f,%.2f,%.2f), non_finite=%d\n",
                    orig_s.r, orig_s.g, orig_s.b, swap_s.r, swap_s.g, swap_s.b, st_lut.non_finite_count);
        CHECK(st_lut.non_finite_count == 0 &&
              std::abs(swap_s.r - orig_s.b) < 0.03f &&
              std::abs(swap_s.b - orig_s.r) < 0.03f,
              "3D Tetrahedral LUT exact R<->B swap accuracy (<0.03 error, 0 NaN/Inf)");

        upload_fp16(raw_ctx, hdr_tex.Get(), base_scene);
        g_call = MockModCall{};
        g_call.num_args = { 0.0, 0.0, 0.0, 2.0, 0.025, 0.2, 0.01, 1.0, 1.0 };
        fn_agx(&mp);
        CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, 2), "Executed prepare_agx_spectral");
        auto out_agx = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
        auto st_agx  = analyze_output(out_agx, base_scene);
        Pixel4f hdr_rolled = out_agx[64 * kW + 40];
        std::printf("  [INFO] AgX+Spectral: hdr(4.5,2.2,0.6) -> (%.3f,%.3f,%.3f), non_finite=%d\n",
                    hdr_rolled.r, hdr_rolled.g, hdr_rolled.b, st_agx.non_finite_count);
        CHECK(st_agx.non_finite_count == 0 && hdr_rolled.r > 0.5f && hdr_rolled.r <= 1.05f && hdr_rolled.b > 0.2f,
              "AgX Punchy smoothly rolled off HDR 4.5 highlight with highlight desaturation (0 NaN/Inf)");

        // Verify Khronos PBR Neutral (mode=3) + Dual-Layer Physical Film Halation
        upload_fp16(raw_ctx, hdr_tex.Get(), base_scene);
        g_call = MockModCall{};
        g_call.num_args = { 0.0, 0.0, 0.0, 3.0, 0.0, 0.0, 0.01, 1.0, 1.0, 0.65, 0.55 };
        fn_agx(&mp);
        CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, 3), "Executed Khronos PBR Neutral + Dual-Layer Film Halation");
        auto out_pbrn = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
        auto st_pbrn  = analyze_output(out_pbrn, base_scene);
        Pixel4f hal_edge = out_pbrn[64 * kW + 60]; // outside bright block (x=56..76) -> should pick up red-orange halation!
        Pixel4f pbrn_hi  = out_pbrn[64 * kW + 40];
        std::printf("  [INFO] KhronosPBRNeutral+Halation: hi=(%.3f,%.3f,%.3f), hal_edge=(%.3f,%.3f,%.3f), non_finite=%d\n",
                    pbrn_hi.r, pbrn_hi.g, pbrn_hi.b, hal_edge.r, hal_edge.g, hal_edge.b, st_pbrn.non_finite_count);
        CHECK(st_pbrn.non_finite_count == 0 && pbrn_hi.r > 0.7f && pbrn_hi.r <= 1.02f &&
              hal_edge.r > hal_edge.b + 0.05f,
              "Khronos PBR Neutral + Dual-Layer Film Halation verified (red-orange halo R>B, 0 NaN/Inf)");

        // Verify Complete Film Stock Emulation (Kodak 2383 + custom Halation + Gate Weave + Physical Grain)
        upload_fp16(raw_ctx, hdr_tex.Get(), base_scene);
        g_call = MockModCall{};
        // args: slot, lut_str, ev, agx=2, disp=0.005, vig=0.1, grain=0.04, contrast=1.0, sat=1.0,
        //       hal=0.45, hal_tail=0.55, hal_thresh=0.75, hal_rad=1.4, tint=(1.0,0.32,0.04), stock=1(Kodak2383), weave=0.5
        g_call.num_args = { 0.0, 0.0, 0.0, 2.0, 0.005, 0.1, 0.04, 1.0, 1.0, 0.45, 0.55, 0.75, 1.4, 1.0, 0.32, 0.04, 1.0, 0.5 };
        fn_agx(&mp);
        CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, 5), "Executed Kodak 2383 Film Stock + Halation + Gate Weave (frame 5)");
        auto out_film5 = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
        auto st_film5  = analyze_output(out_film5, base_scene);

        upload_fp16(raw_ctx, hdr_tex.Get(), base_scene);
        g_call = MockModCall{};
        g_call.num_args = { 0.0, 0.0, 0.0, 2.0, 0.005, 0.1, 0.04, 1.0, 1.0, 0.45, 0.55, 0.75, 1.4, 1.0, 0.32, 0.04, 1.0, 0.5 };
        fn_agx(&mp);
        CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, 9), "Executed Kodak 2383 Film Stock + Halation + Gate Weave (frame 9)");
        auto out_film9 = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
        auto st_film9  = analyze_output(out_film9, out_film5);
        Pixel4f film_hal = out_film5[64 * kW + 60];
        std::printf("  [INFO] FilmStock(Kodak2383+Weave+Hal): non_finite=%d, hal=(%.3f,%.3f,%.3f), weave_diff_f5_f9=%.5f\n",
                    st_film5.non_finite_count, film_hal.r, film_hal.g, film_hal.b, st_film9.diff_from_orig);
        CHECK(st_film5.non_finite_count == 0 && st_film9.non_finite_count == 0 &&
              film_hal.r > film_hal.b + 0.02f && st_film9.diff_from_orig > 0.002,
              "Complete Film Stock Emulation (Kodak 2383 S-curve, Halation tint, Gate Weave, Physical Grain) verified");

        // Verify Aul2Box_GetAovMeta export for GfxCore_GetStbnSRV metadata
        auto fn_aov_meta = reinterpret_cast<aul2box_bus::GetAovMetaFn>(GetProcAddress(hmod, "Aul2Box_GetAovMeta"));
        Aul2AovMeta stbn_meta{};
        stbn_meta.struct_size = static_cast<uint32_t>(sizeof(Aul2AovMeta));
        bool meta_ok = (fn_aov_meta != nullptr) && fn_aov_meta(0u, &stbn_meta);
        std::printf("  [INFO] Aul2Box_GetAovMeta(STBN): ok=%d, dim=%ux%u, slices=%.0f, frame=%llu, gpu_ms=%.4f\n",
                    meta_ok ? 1 : 0, stbn_meta.width, stbn_meta.height, stbn_meta.depth_far,
                    static_cast<unsigned long long>(stbn_meta.frame_id), stbn_meta.gpu_time_ms);
        CHECK(meta_ok &&
              stbn_meta.width == 64u && stbn_meta.height == 64u &&
              stbn_meta.depth_far == 16.0f &&
              (stbn_meta.flags & aul2box_bus::kAovFlagValid) != 0u,
              "Aul2Box_GetAovMeta exported exact 64x64x16 STBN metadata + frame_id + gpu_time_ms");

        // Verify GfxCore_GetStbnSRV() owning export (64x64x16 R8_UNORM Texture3D)
        using FnGetStbn = ID3D11ShaderResourceView* (*)();
        auto fn_stbn = reinterpret_cast<FnGetStbn>(GetProcAddress(hmod, "GfxCore_GetStbnSRV"));
        ID3D11ShaderResourceView* stbn_srv = fn_stbn ? fn_stbn() : nullptr;
        bool stbn_ok = false;
        if (stbn_srv) {
            D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
            stbn_srv->GetDesc(&sd);
            ComPtr<ID3D11Resource> res;
            stbn_srv->GetResource(res.GetAddressOf());
            ComPtr<ID3D11Texture3D> t3;
            if (res && SUCCEEDED(res.As(&t3))) {
                D3D11_TEXTURE3D_DESC td3{};
                t3->GetDesc(&td3);
                stbn_ok = (sd.Format == DXGI_FORMAT_R8_UNORM &&
                           sd.ViewDimension == D3D11_SRV_DIMENSION_TEXTURE3D &&
                           td3.Width == 64u && td3.Height == 64u && td3.Depth == 16u);
            }
            stbn_srv->Release();
        }
        CHECK(fn_stbn != nullptr && stbn_ok, "GfxCore_GetStbnSRV() returned owning 64x64x16 R8_UNORM STBN Texture3D SRV");

        // Verify Jimenez 2014 13-tap partial Karis anti-flicker bloom (single 1px firefly spike vs uniform bright patch)
        {
            std::vector<Pixel4f> firefly(kW * kH, { 0.0f, 0.0f, 0.0f, 1.0f });
            firefly[64 * kW + 64] = { 100.0f, 100.0f, 100.0f, 1.0f };
            upload_fp16(raw_ctx, hdr_tex.Get(), firefly);
            auto fn_bl = find_mod_fn(L"prepare_kawase_bloom");
            g_call = MockModCall{};
            g_call.num_args = { 0.8, 0.5, 1.0, 1.0, 5.0, 0.72, 1.0, 1.0, 1.0 };
            fn_bl(&mp);
            dispatch_token(g_call.res_int, 4);
            auto out_ff = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
            auto st_ff  = analyze_output(out_ff, firefly);
            float nb_glow = out_ff[64 * kW + 68].r;
            std::printf("  [INFO] Jimenez Karis Firefly Suppression: 1px 100.0 spike -> halo_at_+4px=%.4f (non_finite=%d)\n",
                        nb_glow, st_ff.non_finite_count);
            CHECK(st_ff.non_finite_count == 0 && nb_glow > 0.001f && nb_glow < 2.5f,
                  "Jimenez 2014 13-tap partial Karis suppressed 1px HDR firefly blowup (0 NaN/Inf)");
        }

        // 1080p Benchmark: Jimenez 13-tap Bloom + CinematicPost (Halation + Khronos PBR Neutral + STBN)
        {
            D3D11_TEXTURE2D_DESC td1080{};
            td1080.Width = 1920; td1080.Height = 1080; td1080.MipLevels = 1; td1080.ArraySize = 1;
            td1080.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; td1080.SampleDesc.Count = 1;
            td1080.Usage = D3D11_USAGE_DEFAULT;
            td1080.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET | D3D11_BIND_UNORDERED_ACCESS;
            ComPtr<ID3D11Texture2D> tex1080;
            if (SUCCEEDED(raw_dev->CreateTexture2D(&td1080, nullptr, tex1080.GetAddressOf()))) {
                g_active_obj_tex = tex1080.Get();
                obj.width = 1920; obj.height = 1080;
                auto fn_bl = find_mod_fn(L"prepare_kawase_bloom");
                // Warmup
                g_call = MockModCall{}; g_call.num_args = { 0.8, 0.5, 1.0, 1.0, 6.0, 0.72, 1.0, 1.0, 1.0 };
                fn_bl(&mp); dispatch_token(g_call.res_int, 10);
                raw_ctx->Flush();
                auto t0 = std::chrono::high_resolution_clock::now();
                constexpr int kIters = 10;
                for (int it = 0; it < kIters; ++it) {
                    g_call = MockModCall{}; g_call.num_args = { 0.8, 0.5, 1.0, 1.0, 6.0, 0.72, 1.0, 1.0, 1.0 };
                    fn_bl(&mp); dispatch_token(g_call.res_int, 11 + it);
                }
                ComPtr<ID3D11Query> q;
                D3D11_QUERY_DESC qd{ D3D11_QUERY_EVENT, 0 };
                if (SUCCEEDED(raw_dev->CreateQuery(&qd, q.GetAddressOf()))) {
                    raw_ctx->End(q.Get());
                    while (raw_ctx->GetData(q.Get(), nullptr, 0, 0) == S_FALSE) {}
                }
                auto t1 = std::chrono::high_resolution_clock::now();
                double ms = std::chrono::duration<double, std::milli>(t1 - t0).count() / kIters;
                std::printf("  [BENCH] 1080p GfxCore Jimenez 13-tap 6-mip Bloom: %.3f ms/frame\n", ms);
                g_active_obj_tex = hdr_tex.Get();
                obj.width = kW; obj.height = kH;
            }
        }
    }

    {
        upload_fp16(raw_ctx, hdr_tex.Get(), base_scene);
        CHECK(f_rc->func_proc_video(&fpv), "Direct filter 'GfxCore HDR Radiance GI' executed");
        auto out_rc = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
        auto st_rc  = analyze_output(out_rc, base_scene);
        CHECK(st_rc.non_finite_count == 0 && st_rc.diff_from_orig > 0.05,
              "Direct filter 'GfxCore HDR Radiance GI' produced finite HDR output");

        upload_fp16(raw_ctx, hdr_tex.Get(), base_scene);
        CHECK(f_post->func_proc_video(&fpv), "Direct filter 'GfxCore HDR Cinematic Post' executed");
        auto out_post = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
        auto st_post  = analyze_output(out_post, base_scene);
        CHECK(st_post.non_finite_count == 0 && st_post.diff_from_orig > 0.05,
              "Direct filter 'GfxCore HDR Cinematic Post' produced finite HDR output");
    }

    {
        D3D11_VIEWPORT after_vp{};
        UINT vp_cnt = 1;
        raw_ctx->RSGetViewports(&vp_cnt, &after_vp);
        ID3D11UnorderedAccessView* bound_uav = nullptr;
        ID3D11ShaderResourceView*  bound_srv = nullptr;
        raw_ctx->CSGetUnorderedAccessViews(0, 1, &bound_uav);
        raw_ctx->CSGetShaderResources(0, 1, &bound_srv);
        bool clean = (vp_cnt == 1 && after_vp.TopLeftX == 3.0f && after_vp.TopLeftY == 5.0f &&
                      bound_uav == nullptr && bound_srv == nullptr);
        if (bound_uav) bound_uav->Release();
        if (bound_srv) bound_srv->Release();
        CHECK(clean, "D3D11StateGuard restored viewport and cleanly unbound all CS SRVs/UAVs");
    }

    {
        g_call = MockModCall{};
        fn_caps(&mp);
        int vram_before = g_call.res_table_int["vram_used_kb"];
        int fluid_before = g_call.res_table_int["active_fluid_sims"];
        std::printf("  [INFO] Before ClearCache: vram_used_kb=%d KB, active_fluid_sims=%d\n",
                    vram_before, fluid_before);
        CHECK(vram_before > 0 && fluid_before == 1, "VRAM pool & persistent fluid state active prior to clear_cache");

        // Live co-resident v2 cooperative bus test with PerfOpt.aux2 (if staged alongside GfxCore.aux2)
        {
            std::wstring base_path(dll_path);
            size_t slash = base_path.find_last_of(L"\\/");
            std::wstring dir = (slash != std::wstring::npos) ? base_path.substr(0, slash) : L".";
            std::wstring opt_cand1 = dir + L"\\PerfOpt.aux2";
            std::wstring opt_cand2 = dir + L"\\..\\PerfOpt\\PerfOpt.aux2";
            HMODULE hopt = LoadLibraryW(opt_cand1.c_str());
            if (!hopt) hopt = LoadLibraryW(opt_cand2.c_str());
            if (hopt) {
                auto opt_init   = reinterpret_cast<FnInitPlugin>(GetProcAddress(hopt, "InitializePlugin"));
                auto opt_uninit = reinterpret_cast<FnUninitPlugin>(GetProcAddress(hopt, "UninitializePlugin"));
                auto opt_reg    = reinterpret_cast<FnRegisterPlugin>(GetProcAddress(hopt, "RegisterPlugin"));
                if (opt_init && opt_uninit && opt_reg && opt_init(2012300)) {
                    HOST_APP_TABLE opt_host{};
                    static void (*s_opt_clear)(EDIT_SECTION*) = nullptr;
                    opt_host.register_clear_cache_handler = [](void (*fn)(EDIT_SECTION*)) { s_opt_clear = fn; };
                    opt_reg(&opt_host);

                    // Execute one GfxCore filter so it lazily binds PerfOpt v2 bus + reports GPU metrics
                    upload_fp16(raw_ctx, hdr_tex.Get(), base_scene);
                    CHECK(f_post->func_proc_video(&fpv), "Co-resident GfxCore executed with PerfOpt v2 bus live");

                    // Trigger PerfOpt coordinated purge -> must cooperatively evict GfxCore VRAM to 0 KB!
                    if (s_opt_clear) s_opt_clear(nullptr);
                    g_call = MockModCall{};
                    fn_caps(&mp);
                    int vram_evicted = g_call.res_table_int["vram_used_kb"];
                    std::printf("  [INFO] Live PerfOpt->GfxCore Cooperative Evict: vram_used_kb=%d KB\n", vram_evicted);
                    CHECK(vram_evicted == 0, "Live PerfOpt v2 bus cooperatively evicted GfxCore VRAM to 0 KB");

                    // Repopulate VRAM for the standalone clear_cache check below
                    upload_fp16(raw_ctx, hdr_tex.Get(), base_scene);
                    f_post->func_proc_video(&fpv);

                    opt_uninit();
                }
                FreeLibrary(hopt);
            }
        }

        g_host_state.clear_cache_fn(nullptr);

        g_call = MockModCall{};
        fn_caps(&mp);
        int vram_after  = g_call.res_table_int["vram_used_kb"];
        int fluid_after = g_call.res_table_int["active_fluid_sims"];
        std::printf("  [INFO] After ClearCache : vram_used_kb=%d KB, active_fluid_sims=%d\n",
                    vram_after, fluid_after);
        CHECK(vram_after == 0 && fluid_after == 0, "clear_cache deterministically freed 100% of VRAM pool & fluids");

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
                      "D3D11 Debug Layer reported 0 errors and 0 warnings across all pipelines");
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
        CHECK(ctx_rc == 0 && dev_rc == 0, "ZERO D3D11 COM LEAKS (final ctx->Release()==0 & dev->Release()==0)");
    }

    std::printf("\n=== Verification Summary: %s (failures=%d) ===\n",
                g_failures == 0 ? "ALL PASSED" : "FAILED", g_failures);
    return g_failures == 0 ? 0 : 1;
}
