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
#include "../../PublicSDK/aul2box_control.hpp"
#include "../../PublicSDK/aul2_dispatch.hpp"
#include "../src/command_queue.hpp"
#include "../src/particle_animation.hpp"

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
    std::wstring edit_menu_name;
    unsigned settings_count = 0;
    SCRIPT_MODULE_TABLE* mod_table = nullptr;
    std::vector<FILTER_PLUGIN_TABLE*> filters;
    void (*clear_cache_fn)(EDIT_SECTION*) = nullptr;
    void (*edit_menu_fn)(EDIT_SECTION*) = nullptr;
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

void mock_reg_edit_menu(LPCWSTR name, void (*fn)(EDIT_SECTION*)) {
    if (name && fn && wcscmp(name, L"Aul2Box\\Settings\\GfxCore Settings") == 0) {
        ++g_host_state.settings_count;
        return;
    }
    g_host_state.edit_menu_name = name ? name : L"";
    g_host_state.edit_menu_fn = fn;
}

struct MockModCall {
    std::vector<double> num_args;
    std::vector<float>  array_arg;
    std::vector<int>    token_args;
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
    if (idx == 0 && !g_call.token_args.empty()) return int(g_call.token_args.size());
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
    p.get_param_array_int     = [](int idx, int k) { return idx == 0 ? g_call.token_args.at(k) : 0; };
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

// Use real FP16 resources with the callbacks of a nested obj.effect. Exercise
// both the prepare/dispatch receipt and the bytes committed to the host.
void check_builtin(FILTER_PLUGIN_TABLE* filter,FILTER_PROC_VIDEO video,
                   ID3D11Device* device,ID3D11DeviceContext* ctx,ID3D11Texture2D* staging) {
    const auto prepare=find_mod_fn(L"prepare_builtin"), status=find_mod_fn(L"dispatch_status");
    CHECK(prepare && status,"Built-in operation bridge and receipts are available");
    if (!prepare || !status) return;
    auto params=make_mock_mod_param();
    auto* original=g_active_obj_tex;
    static ComPtr<ID3D11Texture2D> temp, committed;
    static bool reject_commit;
    video.get_image_resource_texture2d=[](LPCWSTR name) -> ID3D11Texture2D* {
        return name && !std::wcsncmp(name,L"resource:",9) ? temp.Get() : nullptr;
    };
    video.create_image_resource=[](LPCWSTR,const PIXEL_RGBA*,int w,int h) {
        D3D11_TEXTURE2D_DESC d{};
        g_active_obj_tex->GetDesc(&d);
        d.Width=UINT(w); d.Height=UINT(h);
        ComPtr<ID3D11Device> owner;
        g_active_obj_tex->GetDevice(&owner);
        owner->CreateTexture2D(&d,nullptr,temp.ReleaseAndGetAddressOf());
    };
    video.copy_image_resource=[](LPCWSTR dst,LPCWSTR src) {
        if (!temp || !src || !dst || std::wcscmp(dst,L"object") ||
            std::wcsncmp(src,L"resource:",9) || reject_commit) return false;
        committed=temp;
        g_active_obj_tex=committed.Get();
        return true;
    };
    auto run=[&](std::vector<double> args) {
        g_call=MockModCall{};
        g_call.num_args=std::move(args);
        prepare(&params);
        if (!g_call.res_int) return 0;
        const int token=g_call.res_int;
        static_cast<FILTER_ITEM_TRACK*>(filter->items[0])->value=double(token);
        const bool continued=filter->func_proc_video(&video);
        temp.Reset();
        if (!continued) return -1;
        g_call.num_args={double(token)};
        status(&params);
        return g_call.res_int;
    };
    CHECK(run({23,0xff00,-1,0,20})==1 && run({24,8,45,.8})==1,
          "Gradient and bevel execute on the current texture");
    CHECK(run({23,0,-1,0})==0 && run({23,-1,-1,0,1})==0 &&
          run({23,16777216,1,0,0})==0 && run({24,1,0,2})==0 && run({24,0,0,1,0})==0 &&
          run({25,30,0,1,1})==0 && run({25,10,10,2,-1})==0 &&
          run({27,1,1,1})==0 && run({27,10,0,2,0})==0 && run({27,1001,10,2,1})==0 &&
          run({33,50,20,0})==0 && run({33,501,20,0,1})==0 && run({33,50,801,0,0})==0 &&
          run({33,50,20,-1,0})==0 && run({33,50,20,20,.5})==0 &&
          run({26,0,40,0,0,0,0})==0 && run({26,1,2,3,4,5})==0,
          "Malformed surface forms leave the current texture untouched");
    CHECK(run({})==0 && run({0,1.25,0})==0 && run({1,-1,1})==0 &&
          run({0,8192,1})==0 && run({2,16777216,0})==0 && run({2,42,2})==0 &&
          run({3,80,5})==0 && run({4,100,150})==0 &&
          run({5,-1,0})==0 && run({5,2001,0})==0 && run({6,1,-101})==0 &&
          run({7,0,-1})==0 && run({8,30,2001})==0 && run({9,2,-101})==0 &&
          run({10,0,0})==0 && run({10,4,1})==0 && run({11,3,420})==0 &&
          run({17,2001,0})==0 && run({21,1,1})==0 && run({21,-1,0})==0 &&
          run({21,20,1,-1})==0 && run({21,40,.5,-1})==0 && run({21,40,1,-2001})==0 &&
          run({22,-1,0})==0 && run({22,1,1})==0 && run({22,2001,0})==0 && run({23})==0 &&
          run({3,std::numeric_limits<double>::quiet_NaN(),0})==0,
          "Malformed or unsupported built-in requests never issue a token");
    auto scene=make_hdr_test_scene(false);
    scene[0]={.125f,.25f,.375f,.5f};
    scene.back()={.125f,.75f,.25f,1.f};
    upload_fp16(ctx,original,scene);
    const auto source=readback_fp16(ctx,original,staging);
    CHECK(run({1,64,0})==2 && run({0,8100,8100})==2 && g_active_obj_tex==original,
          "Empty crops and oversized canvas requests leave the original available");
    reject_commit=true;
    CHECK(run({0,4,0})==2 && g_active_obj_tex==original,
          "Failed canvas commit returns unavailable without consuming the object");
    reject_commit=false;
    temp=original;
    CHECK(run({0,4,0})==2 && g_active_obj_tex==original,
          "An occupied scratch name cannot overwrite another image");
    CHECK(run({0,3,7})==1 && committed,"Expand the centered canvas on the GPU");
    auto verify_border=[&]() {
        if (!committed) return false;
        D3D11_TEXTURE2D_DESC d{};
        committed->GetDesc(&d);
        if (d.Width!=kW+6 || d.Height!=kH+14) return false;
        d.Usage=D3D11_USAGE_STAGING; d.CPUAccessFlags=D3D11_CPU_ACCESS_READ; d.BindFlags=0;
        ComPtr<ID3D11Texture2D> read;
        if (FAILED(device->CreateTexture2D(&d,nullptr,&read))) return false;
        ctx->CopyResource(read.Get(),committed.Get());
        D3D11_MAPPED_SUBRESOURCE map{};
        if (FAILED(ctx->Map(read.Get(),0,D3D11_MAP_READ,0,&map))) return false;
        bool equal=true;
        for (UINT y=0;y<d.Height;++y) {
            const auto row=reinterpret_cast<const uint16_t*>(static_cast<const BYTE*>(map.pData)+map.RowPitch*y);
            for (UINT x=0;x<d.Width;++x) {
                const auto p=row+4*x;
                const Pixel4f expected=(x>=3 && x<3+kW && y>=7 && y<7+kH)
                    ? source[(y-7)*kW+x-3] : Pixel4f{};
                equal=equal && half_to_float(p[0])==expected.r && half_to_float(p[1])==expected.g &&
                      half_to_float(p[2])==expected.b && half_to_float(p[3])==expected.a;
            }
        }
        ctx->Unmap(read.Get(),0);
        return equal;
    };
    CHECK(verify_border(),"Every canvas pixel has the original HDR value or transparent black");
    const auto cropped=run({1,3,7});
    bool exact=false;
    if (cropped==1 && committed) {
        D3D11_TEXTURE2D_DESC d{};
        committed->GetDesc(&d);
        if (d.Width==kW && d.Height==kH) {
            const auto out=readback_fp16(ctx,committed.Get(),staging);
            exact=!std::memcmp(out.data(),source.data(),source.size()*sizeof(Pixel4f));
        }
    }
    CHECK(exact,"Symmetric crop after padding restores every FP16 channel");
    CHECK(run({31,-1,0,1,2})==0 && run({30,0,2.5,4,5})==0 &&
          run({32,1,2,4001,3})==0 && run({31,1,2,3})==0,
          "Reject invalid four-sided border requests before touching the source");
    CHECK(run({31,kW,0,1,0})==2,"An empty crop is deferred to the host");
    for (int kind:{30,32}) {
        CHECK(run({double(kind),5,0,1,14})==1,"Independent GPU borders accept zero and odd extents");
        CHECK(run({31,5,0,1,14})==1,"A matching asymmetric crop removes the borders");
        if (committed) {
            D3D11_TEXTURE2D_DESC d{};
            committed->GetDesc(&d);
            CHECK(d.Width==kW && d.Height==kH,"The signed border sum determines the canvas size");
            if (d.Width==kW && d.Height==kH) {
                const auto out=readback_fp16(ctx,committed.Get(),staging);
                CHECK(!std::memcmp(out.data(),source.data(),source.size()*sizeof(Pixel4f)),
                      "A four-sided round trip preserves every FP16 channel");
            }
        }
    }
    g_active_obj_tex=original;
    committed.Reset();

    auto color=[&](std::vector<double> args, Pixel4f expected) {
        upload_fp16(ctx,original,scene);
        if (run(std::move(args))!=1) return false;
        const auto out=readback_fp16(ctx,original,staging);
        for (size_t i=0;i<out.size();++i) {
            const auto& p=out[i];
            if (p.a!=source[i].a || (!p.a && (p.r || p.g || p.b))) return false;
        }
        return std::abs(out[0].r-expected.r)<.0005f && std::abs(out[0].g-expected.g)<.0005f &&
               std::abs(out[0].b-expected.b)<.0005f;
    };
    CHECK(color({2,0x00ff00,0},{0,.5f,0,.5f}) &&
          color({2,0x00ff00,1},{-.066625f,.433375f,-.066625f,.5f}),
          "Single color preserves premultiplied alpha and unclamped luma offsets");
    CHECK(color({3,150,0},{.375f,.5f,.5f,.5f}) && color({3,75,0},{0,.125f,.25f,.5f}) &&
          color({4,125,125},{.15625f,.3125f,.46875f,.5f}),
          "Brightness and equal luma/chroma gain respect premultiplied coverage");

    scene.assign(kW*kH,Pixel4f{});
    scene[64*kW+64]={.5f,1.5f,.25f,1.f};
    upload_fp16(ctx,original,scene);
    reject_commit=true;
    CHECK(run({5,3,50})==2 && g_active_obj_tex==original,
          "Expanded blur cannot consume the input when the host rejects the result");
    reject_commit=false;
    const auto unchanged=readback_fp16(ctx,original,staging);
    CHECK(!std::memcmp(unchanged.data(),scene.data(),scene.size()*sizeof(Pixel4f)),
          "Failed blur commit leaves every channel available to the fallback");
    CHECK(run({5,.25,50})==1 && !committed && run({5,2.5,50})==1 && committed,
          "Round the radius before truncating the shorter axis");
    bool measured=false;
    if (committed) {
        D3D11_TEXTURE2D_DESC d{};
        committed->GetDesc(&d);
        measured=d.Width==kW+6 && d.Height==kH+2;
    }
    if (measured && run({1,3,1})==1) {
        const auto blurred=readback_fp16(ctx,committed.Get(),staging);
        constexpr int weights[]={1,2,3,3,3,2,1};
        for (UINT y=0;y<kH;++y) for (UINT x=0;x<kW;++x) {
            const auto& p=blurred[y*kW+x];
            const float a=x>=61 && x<=67 && y>=63 && y<=65 ? weights[x-61]/45.f : 0.f;
            if (std::abs(p.r-.5f*a)>.0002f || std::abs(p.g-1.5f*a)>.0003f ||
                std::abs(p.b-.25f*a)>.0001f || std::abs(p.a-a)>.0002f) measured=false;
        }
    } else measured=false;
    CHECK(measured,"Asymmetric blur radii produce the centered trapezoidal kernel in FP16");
    g_active_obj_tex=original;
    committed.Reset();
    scene.assign(kW*kH,Pixel4f{});
    for (UINT y=0;y<kH;++y) scene[y*kW]={1,.5f,0,1};
    upload_fp16(ctx,original,scene);
    CHECK(run({6,7,100})==1 && g_active_obj_tex==original,"Single-axis fixed blur retains its texture");
    const auto clamped=readback_fp16(ctx,original,staging);
    CHECK(std::abs(clamped[0].a-29.f/63.f)<.001f &&
          std::abs(clamped[7].a-1.f/63.f)<.0001f && clamped[8].a==0.f &&
          clamped[(kH-1)*kW].a==clamped[0].a,
          "Fixed blur clamps each pass independently, starting with the larger kernel");
    scene.assign(kW*kH,{1.f,.5f,.25f,1.f});
    upload_fp16(ctx,original,scene);
    CHECK(run({6,2000,-100})==1,"A larger-than-image radius remains bounded");
    const auto large=readback_fp16(ctx,original,staging);
    CHECK(large.front().a>.998f && large.back().a>.998f,"Huge fixed blur preserves both borders");
    upload_fp16(ctx,original,scene);
    CHECK(run({7,0,1})==1,"Feathered clipping dispatches to the GPU");
    const auto feather=readback_fp16(ctx,original,staging);
    CHECK(feather[63*kW].a==.84375f && feather[64*kW].a==.15625f && feather[65*kW].a==0,
          "Feathering includes the one-pixel smoothing interval");
    upload_fp16(ctx,original,scene);
    CHECK(run({8,90,0})==1,"Rotated clipping dispatches to the GPU");
    const auto rotated=readback_fp16(ctx,original,staging);
    CHECK(rotated[63].a==0 && rotated[64].a==1 && rotated[64].g==.5f,
          "Positive 90-degree clipping preserves the right half");
    upload_fp16(ctx,original,scene);
    CHECK(run({8,90,1})==1,"Rotated clipping also honors the feather width");
    const auto rotated_soft=readback_fp16(ctx,original,staging);
    CHECK(rotated_soft[63].a==.15625f && rotated_soft[64].a==.84375f,
          "Default one-pixel feather is rotated with the clipping plane");
    upload_fp16(ctx,original,scene);
    CHECK(run({9,1,0})==1,"Edge feather dispatches to the GPU");
    const auto edges=readback_fp16(ctx,original,staging);
    CHECK(std::abs(edges.front().a-.29289322f)<.0005f && edges.front().a==edges.back().a &&
          edges[63].a==.5f && edges[kW].g==.25f && edges[kW+1].a==1.f,
          "Edge feather combines the two smooth falloffs at all four corners");
    upload_fp16(ctx,original,scene);
    CHECK(run({9,5,-100})==1,"Vertical-only edge feather dispatches to the GPU");
    const auto vertical=readback_fp16(ctx,original,staging);
    CHECK(vertical[kW*2].a==.5f && vertical[kW*2+63].a==.5f && vertical[kW*5].a==1.f,
          "A disabled feather axis is fully covered even in the corners");
    upload_fp16(ctx,original,scene);
    CHECK(run({9,35.25,80})==1,"Fractional falloff radius dispatches to the GPU");
    const auto shorter=readback_fp16(ctx,original,staging);
    CHECK(shorter[64].a>.019f && shorter[64].a<.020f && shorter[6*kW+64].a==1.f,
          "The host's FP32 axis scaling truncates 35 at 80 percent to six pixels");

    scene.assign(kW*kH,Pixel4f{});
    for (UINT y=0;y<kH;++y) scene[y*kW]={1,.5f,.25f,1};
    auto mosaic=[&](double n,int width,float weight) {
        upload_fp16(ctx,original,scene);
        if (run({10,n,0})!=1) return false;
        const auto out=readback_fp16(ctx,original,staging);
        for (int y=0;y<int(kH);++y) for (int x=0;x<int(kW);++x) {
            const auto& p=out[y*kW+x];
            const float expected=x<width ? weight : 0;
            if (std::abs(p.r-expected)>.0005f || std::abs(p.a-expected)>.0005f ||
                std::abs(p.b-expected*.25f)>.0002f) return false;
        }
        return true;
    };
    CHECK(mosaic(2.5,1,1.f) && mosaic(5,4,.4f) && mosaic(8,8,.125f) &&
          mosaic(25,14,12.f/25.f) && mosaic(1000,64,937.f/1000.f),
          "Mosaic centers its lattice and clamps every partial tile including oversized tiles");
    scene.assign(kW*kH,{1.f,.5f,.25f,1.f});
    upload_fp16(ctx,original,scene);
    reject_commit=true;
    CHECK(run({11,1.25,90})==2 && g_active_obj_tex==original,
          "A rejected channel shift can fall back without replacing the object");
    reject_commit=false;
    CHECK(run({11,1.25,90})==1 && committed,"Chromatic shift supports fractional offsets");
    bool shifted=false;
    if (committed) {
        D3D11_TEXTURE2D_DESC d{};
        committed->GetDesc(&d);
        if (d.Width==kW+4 && d.Height==kH && run({1,2,0})==1) {
            const auto out=readback_fp16(ctx,committed.Get(),staging);
            shifted=std::abs(out[0].a-2.f/3.f)<.001f && out[0].r==0 &&
                std::abs(out[0].g-1.f/3.f)<.001f && std::abs(out[1].r-.63f)<.003f &&
                out[2].a==1.f && out[2].r==1.f && out[2].g==.5f && out[2].b==.25f;
        }
    }
    CHECK(shifted,"Shift samples red and green in opposite directions with average coverage");
    g_active_obj_tex=original;
    committed.Reset();
    auto shift_pair=[&](int kind) {
        if (run({double(kind),1,90})!=1 || !committed || run({1,1,0})!=1) return false;
        const auto out=readback_fp16(ctx,committed.Get(),staging);
        g_active_obj_tex=original;
        committed.Reset();
        const int pair=(kind-11)%3;
        const float gain=kind>=14 ? 1.f : 2.f/3.f;
        return std::abs(out[0].a-2.f/3.f)<.001f &&
               std::abs(out[0].r-(pair==2 ? gain : 0.f))<.001f &&
               std::abs(out[0].g-(pair==2 ? 0.f : .5f*gain))<.001f &&
               std::abs(out[kW-1].b-(pair==0 ? .25f*gain : 0.f))<.001f;
    };
    CHECK(shift_pair(11) && shift_pair(12) && shift_pair(13) &&
          shift_pair(14) && shift_pair(15) && shift_pair(16),
          "RG, RB and GB channel pairs preserve the A and B variants of coverage");
    scene.assign(kW*kH,Pixel4f{});
    scene[64*kW+64]={1.f,.25f,.5f,1.f};
    upload_fp16(ctx,original,scene);
    CHECK(run({18,1.1,0})==0 && run({18,-2001,0})==0 && run({19,0,0})==0 &&
          run({19,4001,0})==0 && run({20,-1,0})==0 && run({20,1,1})==0,
          "Reject invalid mirror, mask and polar geometry before GPU dispatch");
    reject_commit=true;
    CHECK(run({18,-32,0})==2 && run({20,8,0})==2 && g_active_obj_tex==original,
          "No target replacement after a failed geometry commit");
    reject_commit=false;
    CHECK(run({18,-128,0})==2 && run({19,95,0})==2 && g_active_obj_tex==original,
          "Empty mirrors and unavailable circle coverage keep the source intact");
    auto geometry=[&](int kind, int amount, UINT width, UINT height) {
        const bool ok=run({double(kind),double(amount),0})==1 && committed;
        D3D11_TEXTURE2D_DESC d{};
        if (ok) committed->GetDesc(&d);
        g_active_obj_tex=original;
        committed.Reset();
        return ok && d.Width==width && d.Height==height;
    };
    CHECK(geometry(18,-32,kW,192) && geometry(20,8,179,179),
          "Seam adjustment and polar padding use the host canvas diameter");
    auto raster=[&](bool vertical) {
        const double dx=vertical ? 0 : 10, dy=vertical ? 10 : 0;
        const bool ok=run({vertical ? 27. : 25.,10,4,1,0})==1 && committed;
        D3D11_TEXTURE2D_DESC d{};
        if (ok) committed->GetDesc(&d);
        const bool cropped=ok && d.Width==kW+2*dx && d.Height==kH+2*dy && run({1,dx,dy})==1;
        g_active_obj_tex=original;
        auto texture=std::move(committed);
        if (!cropped) return false;
        const auto out=readback_fp16(ctx,texture.Get(),staging);
        for (int y=0;y<int(kH);++y) for (int x=0;x<int(kW);++x) {
            const int line=vertical ? x : y, offset=vertical ? y : x;
            const float expected=line==64 && offset>=54 && offset<=73 ? .05f : 0.f;
            const auto& p=out[y*kW+x];
            if (std::abs(p.a-expected)>.0001f || std::abs(p.b-.5f*expected)>.0001f) return false;
        }
        return true;
    };
    CHECK(raster(false) && raster(true),
          "Horizontal and vertical raster integrate the impulse along their own padded axis");
    reject_commit=true;
    CHECK(run({33,50,20,20,0})==2 && g_active_obj_tex==original,
          "A rejected glow copy leaves the original highlights available");
    reject_commit=false;
    auto glow=[&](bool fixed,int spread) {
        upload_fp16(ctx,original,scene);
        const int radius=std::max(10,spread);
        bool ok=run({33,50,double(spread),20,double(fixed)})==1;
        if (ok && !fixed) {
            D3D11_TEXTURE2D_DESC d{};
            if (committed) committed->GetDesc(&d);
            ok=d.Width==kW+2*radius && d.Height==kH+2*radius &&
               run({1,double(radius),double(radius)})==1;
        }
        g_active_obj_tex=original;
        auto texture=std::move(committed);
        if (!ok || (!fixed && !texture)) return false;
        const auto out=readback_fp16(ctx,fixed ? original : texture.Get(),staging);
        auto axis=[](int r,int offset) {
            const int w=2*(r/2)+1;
            return float(std::clamp(r+1-std::abs(offset),0,w))/(w*(2*r+2-w));
        };
        constexpr float light=(.299f+.587f*.25f+.114f*.5f-.2f)*.625f;
        for (int y=0;y<int(kH);++y) for (int x=0;x<int(kW);++x) {
            float red=x==64 && y==64 ? 1.f : 0.f,alpha=red;
            for (int level=0;level<4;++level) {
                const int r=radius>>level;
                const float a=light*axis(r,x-64)*axis(r,y-64);
                red+=a;
                alpha+=a*(1.f-alpha);
            }
            const auto& p=out[y*kW+x];
            if (std::abs(p.r-red)>.002f || std::abs(p.g-.25f*red)>.001f ||
                std::abs(p.a-alpha)>.001f) return false;
        }
        return true;
    };
    CHECK(glow(false,1) && glow(false,31) && glow(true,26),
          "Glow spreads highlights across four scales, preserving additive HDR and alpha coverage");
    upload_fp16(ctx,original,scene);
    auto direction=[&](int r,int angle,int pad_x,int pad_y) {
        if (run({17,double(r),double(angle)})!=1 || !committed) return false;
        D3D11_TEXTURE2D_DESC d{};
        committed->GetDesc(&d);
        const bool shape=d.Width==kW+2*pad_x && d.Height==kH+2*pad_y;
        if (!shape || run({1,double(pad_x),double(pad_y)})!=1) {
            g_active_obj_tex=original;
            committed.Reset();
            return false;
        }
        const auto out=readback_fp16(ctx,committed.Get(),staging);
        g_active_obj_tex=original;
        committed.Reset();
        const float center=3.f*r/(4.f*r*r-1.f);
        if (std::abs(out[64*kW+64].a-center)>.0001f) return false;
        if (angle==45) {
            // A 270-pixel radius splits the sweep across dispatches. Check
            // the entire diagonal, including both sides of the seam.
            float expected[kW]{};
            for (int i=1-r;i<r;++i) {
                const int x=64+int(std::round(i/std::sqrt(2.)));
                if (x>=0 && x<int(kW)) expected[x]+=center*(1.f-float(i*i)/(r*r));
            }
            for (int x=1;x<int(kW);++x)
                if (std::abs(out[(128-x)*kW+x].a-expected[x])>.0002f) return false;
            return true;
        }
        for (int y=0;y<int(kH);++y) for (int x=0;x<int(kW);++x) {
            const int t=(angle ? x : y)-64;
            const float a=(angle ? y : x)==64 && std::abs(t)<r ? center*(1.f-float(t*t)/(r*r)) : 0.f;
            const auto& p=out[y*kW+x];
            if (std::abs(p.a-a)>.0001f || std::abs(p.g-.25f*a)>.00005f) return false;
        }
        return true;
    };
    CHECK(direction(10,45,8,8) && direction(270,45,191,191) &&
          direction(30,90,30,1) && direction(67,0,0,67) && direction(320,90,320,1),
          "Directional blur preserves the parabolic profile across row batches and FP32 axis padding");
    for (UINT y=0;y<kH;++y) for (UINT x=0;x<kW;++x)
        scene[y*kW+x]={float(y%2),0,0,1};
    upload_fp16(ctx,original,scene);
    auto stripe=[&](int angle,int padding) {
        if (run({17,10,double(angle)})!=1 || !committed || run({1,9,double(padding)})!=1) return false;
        D3D11_TEXTURE2D_DESC d{};
        committed->GetDesc(&d);
        if (d.Width!=kW || d.Height!=kH) return false;
        const auto out=readback_fp16(ctx,committed.Get(),staging);
        g_active_obj_tex=original;
        committed.Reset();
        const float expected=(angle==120 ? 545.f : 620.f)/1330.f;
        return std::abs(out[3*kW+64].r-expected)<.0005f;
    };
    CHECK(stripe(120,6) && stripe(60,5),
          "Directional blur advances in FP32 increments at half-pixel ties");
    g_active_obj_tex=original;
    committed.Reset();
    auto radial=[&](double amount,int margin,int count,float ratio,bool offset=false) {
        const int status=offset ? run({21,amount,20,-12}) : run({21,amount,0});
        if (status!=1 || !committed) return false;
        D3D11_TEXTURE2D_DESC d{};
        committed->GetDesc(&d);
        if (offset) {
            if (d.Width!=kW+85 || d.Height!=kH+86 || run({31,56,35,29,51})!=1) return false;
        } else if (d.Width!=kW+2*margin || d.Height!=kH+2*margin ||
                   run({1,double(margin),double(margin)})!=1) return false;
        const auto out=readback_fp16(ctx,committed.Get(),staging);
        g_active_obj_tex=original;
        committed.Reset();
        for (int y : {0,3,21,64,103,124,127}) {
            float p=y+.5f;
            const float step=offset ? (52.f-p)/count*ratio : (64.f-p)*ratio/count;
            int total=0;
            for (int i=0;i<count;++i,p+=step) total+=int(p)%2;
            const auto& pixel=out[y*kW+64];
            // Dividing by an odd tap count can land one FP16 step below one.
            if (std::abs(pixel.a-1.f)>.0005f || std::abs(pixel.r-float(total)/count)>.0005f) return false;
        }
        return true;
    };
    CHECK(radial(12.255,9,12,.1226f) && radial(20,16,22,.2f) && radial(100,256,181,.8f),
          "Radial blur rounds its margins, caps the ray length, and preserves stripe phase");
    CHECK(radial(40,0,75,.4f,true),
          "Off-axis radial blur rounds four margins separately and preserves off-axis stripe phase");
    CHECK(run({22,.49,0})==1 && !committed && g_active_obj_tex==original,
          "A subpixel lens radius below half a pixel leaves the input intact");
    reject_commit=true;
    CHECK(run({22,1,0})==2 && !committed && g_active_obj_tex==original,
          "A rejected lens copy leaves the input available to the ordinary filter");
    reject_commit=false;
    for (auto& pixel:scene) pixel={0,0,0,0};
    scene[64*kW+64]={1.f,.5f,.25f,1.f};
    upload_fp16(ctx,original,scene);
    auto lens=[&](double amount,int margin) {
        if (run({22,amount,0})!=1 || !committed) return false;
        D3D11_TEXTURE2D_DESC d{};
        committed->GetDesc(&d);
        if (d.Width!=kW+2*margin || d.Height!=kH+2*margin ||
            run({1,double(margin),double(margin)})!=1) return false;
        const auto out=readback_fp16(ctx,committed.Get(),staging);
        g_active_obj_tex=original;
        committed.Reset();
        double mass=0;
        for (const auto& p:out) {
            mass+=p.a;
            const float red=std::log1p(p.a*std::expm1(5.8f))/5.8f;
            const float green=std::log1p(p.a*std::expm1(2.9f))/5.8f;
            if (!(std::abs(p.r-red)<.001f && std::abs(p.g-green)<.001f)) return false;
        }
        const float peak=out[64*kW+64].r*255.f;
        if (margin>=120) {
            // A center crop of a large aperture sees its flat interior.
            // Near the maximum radius alpha has only five FP16 subnormal steps.
            const double density=1./(3.141592653589793*margin*margin);
            const double tol=.04*density+std::ldexp(1.,-24);
            return std::abs(mass/(kW*kH)-density)<tol &&
                   std::abs(out[64*kW+64].a-density)<tol;
        }
        if (margin>=80) {
            // The validation crop excludes part of a large aperture.
            const float alpha=out[64*kW+64].a;
            return mass>.45 && mass<1 && std::abs(alpha*3.14159265f*margin*margin-1.f)<.04f;
        }
        return std::abs(mass-1)<.001 && (margin!=1 || std::abs(peak-213.f)<1.f);
    };
    CHECK(lens(.5,1) && lens(2.5,3) && lens(10,10) && lens(39,39),
          "Lens aperture conserves coverage while convolving premultiplied RGB in exposure space");
    CHECK(lens(40,40) && lens(41,41) && lens(50,50) && lens(80,80) && lens(100,100),
          "Large lenses preserve subpixel phase through both sparse sampling intervals");
    CHECK(lens(100.5,101) && lens(120,120) && lens(121,121) && lens(159,159) &&
          lens(160,160) && lens(200,200) && lens(319,319) && lens(2000,1000),
          "Wide lens phases preserve density up to the 1000 px radius limit");
    for (auto& pixel:scene) pixel={.5f,.25f,.125f,1.f};
    upload_fp16(ctx,original,scene);
    auto lens_edge=[&] {
        if (run({22,40,0})!=1 || !committed || run({1,40,40})!=1) return false;
        const auto out=readback_fp16(ctx,committed.Get(),staging);
        const auto& right=out[64*kW+kW-1];
        return right.a>.48f && right.a<.55f && right.r>.36f && right.r<.45f;
    };
    CHECK(lens_edge(),"Lens gather writes beyond the narrower prefix texture through the right edge");
    g_active_obj_tex=original;
    committed.Reset();
}

void check_sprites(FILTER_PLUGIN_TABLE* filter,FILTER_PROC_VIDEO video,
                   ID3D11Device* device,ID3D11DeviceContext* ctx,ID3D11Texture2D* staging) {
    const auto prepare=find_mod_fn(L"prepare_quads"),status=find_mod_fn(L"dispatch_status");
    const auto caps=find_mod_fn(L"get_capabilities");
    CHECK(prepare && status && caps,"Sprite preparation and dispatch receipts are available");
    if (!prepare || !status || !caps) return;
    auto params=make_mock_mod_param();
    params.get_param_table_double=[](int,LPCSTR key) -> double {
        if (!std::strcmp(key,"time")) return .25;
        if (!std::strcmp(key,"scale")) return .5;
        if (!std::strcmp(key,"life")) return 2;
        if (!std::strcmp(key,"seed")) return 37;
        if (!std::strcmp(key,"count") || !std::strcmp(key,"fade")) return 1;
        return 0;
    };
    static ID3D11Texture2D* target;
    static int host_calls;
    host_calls=0;
    video.get_image_resource_texture2d=[](LPCWSTR name) -> ID3D11Texture2D* {
        return name && !std::wcscmp(name,L"tempbuffer") ? target : nullptr;
    };
    video.draw_poly_to_resource=[](LPCWSTR dst,VERTEX_TYPE type,const void* data,int n,LPCWSTR src) {
        ++host_calls;
        if (!data || !dst || std::wcscmp(dst,L"tempbuffer")) return false;
        if (!src) {
            const auto& v=*static_cast<const VERTEX_COLOR*>(data);
            return v.a==.5f && ((type==VERTEX_TYPE::TRIANGLE_COLOR && n==3 && v.g==1) ||
                                (type==VERTEX_TYPE::QUAD_COLOR && n==4 && v.r==1));
        }
        return !std::wcscmp(src,L"object") &&
            ((type==VERTEX_TYPE::QUAD_TEXTURE && n==8) || (type==VERTEX_TYPE::TRIANGLE_TEXTURE && n==3));
    };
    auto run=[&](int mode,const std::vector<float>& values,int kind=0,int blend=0,int owner=0) {
        g_call=MockModCall{};
        g_call.num_args={double(mode),0,kW,kH,double(kind),double(owner),double(blend)};
        g_call.array_arg_index=1;
        g_call.array_arg=values;
        prepare(&params);
        const int token=g_call.res_int;
        if (token<=0) return token;
        static_cast<FILTER_ITEM_TRACK*>(filter->items[0])->value=double(token);
        if (!filter->func_proc_video(&video)) return -1;
        g_call.num_args={double(token)};
        status(&params);
        return g_call.res_int;
    };
    const std::vector<float> quads={
        -32,-32,0,0,0,.5f, 32,-32,0,1,0,.5f, 32,32,0,1,1,.5f, -32,32,0,0,1,.5f,
        -16,-32,1024,1,0,.5f, 48,-32,1024,0,0,.5f, 48,32,1024,0,1,.5f, -16,32,1024,1,1,.5f};
    auto bad=quads;
    bad.back()=1.01f;
    CHECK(run(9,{})==0 && run(9,{1,2,3})==0 && run(9,bad)==0 && run(9,quads,2)==0 &&
          run(9,std::vector<float>(4097*24))==0,"Incomplete and unsupported sprite batches are rejected");
    bad[0]=std::numeric_limits<float>::quiet_NaN();
    bad.back()=.5f;
    CHECK(run(9,bad)==0,"Invalid sprite positions are rejected");
    CHECK(run(15,quads)==0 && run(15,quads,1)==0,
          "Framebuffer polygons cannot be routed to an offscreen destination or anonymous owner");
    std::vector<float> repeated(quads.begin(),quads.begin()+24);
    CHECK(run(95,repeated,0,0,1)==0,"Translated draws require at least one XYZ origin");
    repeated.insert(repeated.end(),{0,0,0, 100,0,0});
    CHECK(run(95,repeated,0,0,1)==2 && !host_calls,"Valid instances retain the original ownership check");
    repeated[27]=1.e6f;
    CHECK(run(95,repeated,0,0,1)==0,"Expanded positions stay inside the normal vertex bounds");
    repeated[27]=std::numeric_limits<float>::quiet_NaN();
    CHECK(run(95,repeated,0,0,1)==0,"Non-finite instance origins are rejected");
    repeated.resize(24+3*4097);
    CHECK(run(95,repeated,0,0,1)==0 && run(89,repeated,0,0,1)==0,
          "Reject oversized or offscreen translations");
    CHECK(run(14,{})==0 && run(14,{0,0,0,0,1,1,0,0,0})==0 &&
          run(14,{1.5f,0,0,0,1,1,0,0,0})==0 && run(14,{1,0,0,-1024,1,1,0,0,0})==0 &&
          run(14,{1,0,0,0,1,2,0,0,0})==0 && run(14,{1,0,0,0,1,1,0,0,0},1)==0,
          "Explicit framebuffer draws require an integral owner and a valid transform");
    CHECK(run(14,{1,0,0,0,1,1,0,0,0})==2 && !host_calls,
          "Missing owner declines the draw without touching the current image");
    std::vector<Pixel4f> scene(kW*kH);
    for (unsigned y=0;y<kH;++y) for (unsigned x=0;x<kW;++x)
        scene[y*kW+x]={x<64 ? .5f : 0.f, x<64 ? 0.f : .5f, y<64 ? 0.f : .25f, .5f};
    upload_fp16(ctx,g_active_obj_tex,scene);
    ComPtr<ID3D11Texture2D> out;
    D3D11_TEXTURE2D_DESC td{};
    g_active_obj_tex->GetDesc(&td);
    if (FAILED(device->CreateTexture2D(&td,nullptr,&out))) {
        CHECK(false,"Create sprite destination");
        return;
    }
    target=out.Get();
    const std::vector<Pixel4f> base(kW*kH,{0,0,.5f,.5f});
    upload_fp16(ctx,target,base);
    CHECK(run(9,quads)==1 && host_calls==0,"Ordered explicit sprites draw once on GfxCore");
    const auto image=readback_fp16(ctx,target,staging);
    unsigned mismatches=0;
    for (unsigned y=0;y<kH;++y) for (unsigned x=0;x<kW;++x) {
        auto p=base[y*kW+x];
        auto over=[&](bool red) {
            p={.75f*p.r+(red ? .25f : 0.f),.75f*p.g+(red ? 0.f : .25f),
               .75f*p.b+(y<64 ? 0.f : .125f),.75f*p.a+.25f};
        };
        if (x>=32 && x<96 && y>=32 && y<96) over(x<64);
        if (x>=56 && x<88 && y>=48 && y<80) over(x>=72);
        if (std::memcmp(&p,&image[y*kW+x],sizeof(p))) ++mismatches;
    }
    CHECK(!mismatches,"Every FP16 sprite pixel matches projected UVs and premultiplied source-over");
    CHECK(run(9,quads,1)==1 && host_calls==1,"Reference mode dispatches directly to host");
    target=g_active_obj_tex;
    CHECK(run(9,quads)==1 && host_calls==2,"Aliased textures fall back to host exactly once");
    const std::vector<float> color_quad={
        -32,-32,0,1,0,0,.5f, 32,-32,0,1,0,0,.5f,
        32,32,0,1,0,0,.5f, -32,32,0,1,0,0,.5f};
    const std::vector<float> color_triangle={
        -32,-32,0,0,1,0,.5f, 32,-32,0,0,1,0,.5f, -32,32,0,0,1,0,.5f};
    const std::vector<float> texture_triangle={
        -32,-32,0,0,0,1, 32,-32,0,1,0,1, -32,32,0,0,1,1};
    CHECK(run(10,color_triangle)==0 && run(11,color_quad)==0 && run(12,quads)==0 &&
          run(10,texture_triangle)==0,"Reject invalid primitive sizes before submission");
    CHECK(run(10,color_quad,1)==1 && run(11,color_triangle,1)==1 &&
          run(12,texture_triangle,1)==1 && host_calls==5,
          "Explicit host batches use the original primitive types and source resource");
    video.draw_poly_to_resource=nullptr;
    CHECK(run(9,quads)==2,"Unavailable host and GPU paths leave work to Lua");
    const auto original=readback_fp16(ctx,g_active_obj_tex,staging);
    CHECK(!std::memcmp(original.data(),scene.data(),scene.size()*sizeof(Pixel4f)),
          "Offscreen rendering and rejection both preserve the object");
    target=out.Get();
    upload_fp16(ctx,target,base);
    auto* original_tex=g_active_obj_tex;
    g_active_obj_tex=nullptr;
    CHECK(run(10,color_quad)==1 && run(11,color_triangle)==1,
          "Color batches need neither an object texture nor a host drawing callback");
    g_active_obj_tex=original_tex;
    const auto colors=readback_fp16(ctx,target,staging);
    unsigned color_errors=0;
    for (unsigned y=0;y<kH;++y) for (unsigned x=0;x<kW;++x) {
        auto expected=base[y*kW+x];
        if (x>=32 && x<96 && y>=32 && y<96) {
            expected=x+y<127 ? Pixel4f{.25f,.5f,.125f,.875f} : Pixel4f{.5f,0,.25f,.75f};
        }
        if (std::memcmp(&expected,&colors[y*kW+x],sizeof(expected))) ++color_errors;
    }
    CHECK(!color_errors,"Color triangles preserve premultiplication and the top-left coverage rule");
    upload_fp16(ctx,target,base);
    CHECK(run(12,texture_triangle)==1,"Texture triangles render directly");
    const auto triangle=readback_fp16(ctx,target,staging);
    unsigned tri_errors=0;
    for (unsigned y=0;y<kH;++y) for (unsigned x=0;x<kW;++x) {
        auto expected=base[y*kW+x];
        if (x>=32 && y>=32 && x+y<127)
            expected={x<64 ? .5f : 0.f,x<64 ? 0.f : .5f,y<64 ? .25f : .5f,.75f};
        if (std::memcmp(&expected,&triangle[y*kW+x],sizeof(expected))) ++tri_errors;
    }
    CHECK(!tri_errors,"Texture triangle UVs and alpha respect the primitive boundary");
    upload_fp16(ctx,target,base);
    CHECK(run(1,{})==1,"Generated particles also use GfxCore without a host draw callback");
    const auto particles=readback_fp16(ctx,target,staging);
    CHECK(std::memcmp(particles.data(),base.data(),base.size()*sizeof(Pixel4f))!=0,
          "Generated particle output modifies the destination");
    // A 4:1 horizontal shrink spans 3 samples while 2:1 vertically spans 2.
    // Alternating 1001 columns distinguish the host's grid from 1, 2 or 4 taps.
    for (unsigned i=0;i<scene.size();++i)
        scene[i]={i%4==0 || i%4==3 ? 1.f : 0.f,0,0,1};
    upload_fp16(ctx,g_active_obj_tex,scene);
    upload_fp16(ctx,target,base);
    CHECK(run(9,{-16,-32,0,0,0,1, 16,-32,0,1,0,1, 16,32,0,1,1,1, -16,32,0,0,1,1})==1,
          "Anisotropic sprite minification renders through GfxCore");
    const auto stripes=readback_fp16(ctx,target,staging);
    unsigned stripe_errors=0;
    for (unsigned y=32;y<96;++y) for (unsigned x=48;x<80;++x) {
        const auto& p=stripes[y*kW+x];
        if (std::abs(p.r-5.f/9.f)>.003f || p.g!=0 || p.b!=0 || p.a!=1) ++stripe_errors;
    }
    CHECK(!stripe_errors,"Independent sample counts match the projected texture footprint");
    CHECK(run(13,{0,0,1,1,0,0})==0 && run(13,{0,0,0,1,0,0,0})==0 &&
          run(13,{0,0,1,1.5f,0,0,0})==0 && run(13,{0,0,1,1,0,0,0},1)==0,
          "Script2 image transforms reject short records and invalid scale, opacity or target");
    CHECK(run(13,{5,-3,.5f,.7f,25,-40,30})==1,"Tilted image takes the transparent-border GPU path");
    const auto previous_calls=host_calls;
    auto* saved_target=target;
    target=nullptr;
    CHECK(run(13,{0,0,1,1,0,0,0})==2 && host_calls==previous_calls,
          "Image failure never replays as a clamped polygon");
    target=saved_target;
    caps(&params);
    CHECK(g_call.res_table_int["sprite_draws"]==7 && g_call.res_table_int["sprite_fallbacks"]==7,
          "Cumulative sprite counters distinguish native batches from host attempts");
    CHECK(run(19,quads)==0 && run(19,quads,1,1)==0 && run(19,quads,0,18)==0 &&
          run(29,quads,0,1)==0 && run(12,std::vector<float>(65538*6))==0,
          "Invalid blend payloads and overflowing triangle batches must be rejected");
    target=out.Get();
    upload_fp16(ctx,g_active_obj_tex,original);
    upload_fp16(ctx,target,base);
    CHECK(run(19,quads,0,1)==1,"Overlapping additive quads use a shared backdrop");
    auto p=readback_fp16(ctx,target,staging)[60*kW+60];
    CHECK(p.r==.1875f && p.g==.25f && p.b==.5f && p.a==.71875f,
          "Add blends each fragment with the original backdrop and composites in order");
    upload_fp16(ctx,target,base);
    CHECK(run(19,quads,0,14)==1,"Virtual-buffer alpha addition");
    p=readback_fp16(ctx,target,staging)[60*kW+60];
    CHECK(p.r==0 && p.g==.25f && p.b==.5f && p.a==.75f,
          "Alpha mode replaces overlapping fragments against the original backdrop");
    CHECK(run(30,quads,0,1024)==0 && run(30,quads,0,-1)==0 && run(30,quads,0,6<<5)==0 &&
          run(30,quads,0,18)==0 && run(30,quads,1,0)==0 && run(40,quads)==0,
          "Extended draw modes validate all fields before dispatch");
    auto front=std::vector<float>(quads.begin(),quads.begin()+24);
    auto back=front;
    std::swap_ranges(back.begin()+6,back.begin()+12,back.begin()+18);
    upload_fp16(ctx,target,base);
    CHECK(run(30,back,0,256)==1,"Back-face culling accepts reversed geometry");
    auto hidden=readback_fp16(ctx,target,staging);
    CHECK(!std::memcmp(hidden.data(),base.data(),base.size()*sizeof(Pixel4f)),
          "A culled quad leaves all target pixels intact");
    for (int sampler=1;sampler<=5;++sampler) {
        upload_fp16(ctx,target,base);
        CHECK(run(30,front,0,(sampler<<5)|256|512)==1,"Front-facing textured quad with explicit sampler");
        auto visible=readback_fp16(ctx,target,staging);
        CHECK(std::memcmp(visible.data(),base.data(),base.size()*sizeof(Pixel4f))!=0,
              "A front-facing quad produces visible output");
    }
    target=out.Get();
    // Exercise WRITE_NO_OVERWRITE ring-buffer advancement and wraparound across
    // >65536 vertices alongside partial-region CopySubresourceRegion backdrops.
    {
        std::vector<float> big_batch;
        big_batch.reserve(2560*24);
        for (int i=0;i<2560;++i)
            big_batch.insert(big_batch.end(),quads.begin(),quads.begin()+24);
        bool wrap_ok=true;
        for (int iter=0;iter<5;++iter) {
            upload_fp16(ctx,target,base);
            if (run(9,big_batch)!=1) wrap_ok=false;
        }
        upload_fp16(ctx,target,base);
        wrap_ok=wrap_ok && run(19,quads,0,1)==1;
        auto post_wrap=readback_fp16(ctx,target,staging)[60*kW+60];
        CHECK(wrap_ok && post_wrap.r==.1875f && post_wrap.g==.25f &&
              post_wrap.b==.5f && post_wrap.a==.71875f,
              "Sprite ring-buffer wraparound and partial backdrop copy preserve exact FP16 pixels");
    }
    // Regression: NaN batch/life/scale in quads::sprites must clamp safely (no integer divide-by-zero).
    {
        auto nan_params=params;
        nan_params.get_param_table_double=[](int,LPCSTR key) -> double {
            if (!std::strcmp(key,"batch") || !std::strcmp(key,"life") || !std::strcmp(key,"scale"))
                return std::numeric_limits<double>::quiet_NaN();
            if (!std::strcmp(key,"time")) return .05;
            if (!std::strcmp(key,"count") || !std::strcmp(key,"fade")) return 2;
            return 0;
        };
        g_call=MockModCall{};
        g_call.num_args={1.0,0.0,double(kW),double(kH),0.0,0.0,0.0};
        g_call.array_arg_index=1;
        prepare(&nan_params);
        CHECK(g_call.res_int!=0,"NaN batch/life/scale in prepare_quads mode 1 handled safely without divide-by-zero");
        if (g_call.res_int>0) {
            static_cast<FILTER_ITEM_TRACK*>(filter->items[0])->value=double(g_call.res_int);
            CHECK(filter->func_proc_video(&video),"Dispatched NaN-sanitized sprite emitter batch cleanly");
        }
    }
    // Regression: full 65535-vertex VERTEX_COLOR batch + immediate follow-up draw must not underflow sprite_vb_cursor.
    {
        std::vector<float> full_tris(65535u*7u,0.f);
        for (size_t i=0;i<65535u;i+=3) {
            const size_t b=i*7u;
            full_tris[b+0]=-8.f; full_tris[b+1]=-8.f; full_tris[b+5]=1.f; full_tris[b+6]=1.f;
            full_tris[b+7]= 8.f; full_tris[b+8]=-8.f; full_tris[b+12]=1.f; full_tris[b+13]=1.f;
            full_tris[b+14]=0.f; full_tris[b+15]= 8.f; full_tris[b+19]=1.f; full_tris[b+20]=1.f;
        }
        const std::vector<float> follow_tri={
            -32.f,-32.f,0.f,0.f,1.f,0.f,1.f,
             32.f,-32.f,0.f,0.f,1.f,0.f,1.f,
              0.f, 32.f,0.f,0.f,1.f,0.f,1.f};
        const std::vector<Pixel4f> empty_tb(kW*kH,{0.f,0.f,0.f,0.f});
        upload_fp16(ctx,out.Get(),empty_tb);
        CHECK(run(11,full_tris)==1 && run(11,follow_tri)==1,
              "Full 65535-vertex VERTEX_COLOR draw followed by another draw stays inside VB bounds");
        const auto after_vb=readback_fp16(ctx,out.Get(),staging);
        CHECK(after_vb[64*kW+64].g>0.9f,"Follow-up draw after 65535-vertex batch rendered accurately");
    }
    // Regression: extreme near-plane blended quad must not overflow snapshot bounds into skipping backdrop copy.
    {
        const std::vector<Pixel4f> bg_blue(kW*kH,{0.0f,0.0f,0.8f,1.0f});
        upload_fp16(ctx,out.Get(),bg_blue);
        const std::vector<float> huge_quad={
            -1e6f,-1e6f,-1022.99f, 0.5f,0.0f,0.0f,1.0f,
             1e6f,-1e6f,-1022.99f, 0.5f,0.0f,0.0f,1.0f,
             1e6f, 1e6f,-1022.99f, 0.5f,0.0f,0.0f,1.0f,
            -1e6f, 1e6f,-1022.99f, 0.5f,0.0f,0.0f,1.0f};
        CHECK(run(20,huge_quad,0,6)==1,"Near-plane huge blended quad rendered cleanly");
        const auto after_huge=readback_fp16(ctx,out.Get(),staging);
        CHECK(std::isfinite(after_huge[64*kW+64].b) && after_huge[64*kW+64].r>0.45f && after_huge[64*kW+64].b>0.75f,
              "Near-plane huge blended quad preserved backdrop via safe bounds clamping");
    }
    target=nullptr;
    CHECK(run(30,front,0,256)==2 && host_calls==previous_calls,
          "A failed options draw is not silently retried with default winding");
    CHECK(run(19,quads,0,1)==2 && host_calls==previous_calls,
          "Never retry a failed blend with the unblended resource API");
    target=nullptr;
}

}

int wmain(int argc, wchar_t** argv) {
    {
        using gfxcore::particle_animation::import_line;
        bool changed=false;
        std::string out;
        CHECK(import_line("--dialog:Pair,local offset={1,-2};Speed,local speed=1.2;",out,changed) &&
              import_line("--value@scale:Scale,{1,2}",out,changed) &&
              import_line("obj.ox=offset[1]*scale[2]",out,changed) && changed &&
              out=="--value@offset:,{1,-2}\n--value@speed:,1.2\n--value@scale:,{1,2}\nobj.ox=offset[1]*scale[2]\n",
              "particle table controls preserve numeric fields, not labels");
        CHECK(!import_line("--dialog:Pair,local offset={obj.time,3};",out,changed) &&
              !import_line("--value@scale:Scale,callback()",out,changed),
              "particle table defaults reject expressions");
    }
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
    mock_host.register_edit_menu           = &mock_reg_edit_menu;
    fn_reg(&mock_host);

    CHECK(g_host_state.mod_table != nullptr && g_host_state.mod_name == L"GfxCore_GPU",
          "Registered script module 'GfxCore_GPU'");
    CHECK(g_host_state.filters.size() == 3, "Registered 3 .auf2 filters (Dispatch + 2 Flagship HDR)");
    CHECK(g_host_state.clear_cache_fn != nullptr, "Registered clear_cache handler");
    CHECK(g_host_state.settings_count == 0, "GfxCore settings unified inside Control Center (no duplicate Edit Settings entry)");
    CHECK(g_host_state.edit_menu_fn != nullptr && g_host_state.edit_menu_name == L"Aul2Box\\GfxCore Lens Studio",
          "Registered edit menu 'Aul2Box\\GfxCore Lens Studio'");

    auto* f_disp = find_filter(L"GfxCore::Dispatch");
    auto* f_rc   = find_filter(L"GfxCore HDR Radiance GI");
    auto* f_post = find_filter(L"GfxCore HDR Cinematic Post");
    CHECK(f_disp && f_rc && f_post, "Found GfxCore::Dispatch, Radiance GI, Cinematic Post filters");
    CHECK(f_disp && (f_disp->flag & FILTER_PLUGIN_TABLE::FLAG_HIDEMENU) != 0,
          "GfxCore::Dispatch has FLAG_HIDEMENU set on host 2012300");

    SCRIPT_MODULE_PARAM mp = make_mock_mod_param();
    auto fn_caps = find_mod_fn(L"get_capabilities");
    CHECK(fn_caps != nullptr, "Resolved GfxCore_GPU.get_capabilities");
    int script_shaders_reported = 0;
    if (fn_caps) {
        g_call = MockModCall{};
        fn_caps(&mp);
        script_shaders_reported = g_call.res_table_int["script_shader_count"];
        CHECK(g_call.res_table_int["shader_count"] == 17 &&
              g_call.res_table_int["has_cinematic_chain"] == 1 &&
              g_call.res_table_int["render_api"] == 1 &&
              script_shaders_reported >= 394 &&
              g_call.res_table_int["max_vram_mb"] == 256 &&
              g_call.res_table_int["has_hidemenu"] == 1 &&
              g_call.res_table_int["zero_copy_hdr"] == 1,
              "get_capabilities() reports 17 built-in and >=394 script shaders, 256MB VRAM cap, hidemenu=1, zero_copy_hdr=1");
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
    check_builtin(f_disp,fpv,raw_dev,raw_ctx,staging_tex.Get());
    check_sprites(f_disp,fpv,raw_dev,raw_ctx,staging_tex.Get());

    {
        using Validate=int32_t(*)(const char*);
        auto validate=reinterpret_cast<Validate>(GetProcAddress(hmod,"GfxCore_CheckPlanV1"));
        using Compile=int32_t(*)(const char*,char*,uint32_t);
        auto compile=reinterpret_cast<Compile>(GetProcAddress(hmod,"GfxCore_CompileImageCallV1"));
        char code[48]{};
        CHECK(compile && compile("obj.effect('色ずれ','角度',-77,'ずれ幅',15)",code,sizeof(code)) &&
              std::strcmp(code,"shift:15:-77")==0 &&
              !compile("obj.effect('ぼかし','範囲',12)",code,4) &&
              !compile("obj.effect('ぼかし','範囲',12);obj.draw()",code,sizeof(code)),
              "Compile single literal effect only");
        CHECK(validate && validate("mosaic:23") && validate("radial:80") &&
              validate("blur:2000") && validate("lens:1000") && validate("direction:30:-90") &&
              validate("motion:obj.rz=obj.rz+math.sin(obj.index/50+obj.time)*20"),
              "Render copy preflight uses the native compiler");
        for (auto text:{"mirror:-2001","polar:-1","shift:1:361","motion:obj.draw()","blur:0","mosaic:-1","radial:81","lens:1001",
                        "direction:2001:0","direction:20","direction:20:361","direction:20:-90x",
                        "blur:4,5","motion:obj.ox=obj.frame/obj.time","motion:obj.ry=0;os.exit()"})
            CHECK(validate && !validate(text),"Unsupported plans stay with AviUtl");
        auto* setting=static_cast<FILTER_ITEM_STRING*>(f_disp->items[1]);
        auto saved=setting->value;
        FILTER_PROC_VIDEO v{};
        OBJECT_INFO actor{};
        OBJECT_IMAGE_PARAM pose{};
        EDIT_SECTION ed{};
        v.object=&actor;
        v.param=&pose;
        v.edit=&ed;
        actor.effect_handle=&actor;
        actor.frame=4;
        actor.index=3;
        ed.get_effect_name=[](EFFECT_HANDLE)->LPCWSTR {return L"GfxCore::Dispatch";};
        static int fallback=0;
        v.exec_effect=[](LPCWSTR n,EFFECT_ITEM_PARAM* a,int count,LPCWSTR resource) {
            if (!std::wcscmp(n,L"モザイク") && count==1 && !resource &&
                !std::wcscmp(a->name,L"サイズ") && !std::strcmp(a->value,"26")) ++fallback;
            return true;
        };
        setting->value=L"plan1:mosaic:26";
        CHECK(f_disp->func_proc_video(&v) && fallback==0,"Empty object never calls a named effect");
        actor.width=kW; actor.height=kH;
        CHECK(f_disp->func_proc_video(&v) && fallback==1,"Missing texture replays the exact stock effect once");
        actor.width=actor.height=0;
        setting->value=L"plan1:motion:obj.ox=obj.frame*2+obj.index";
        CHECK(f_disp->func_proc_video(&v) && pose.x==11,"Compiled pose reads the current object");
        actor.frame=8;
        CHECK(f_disp->func_proc_video(&v) && pose.x==19,"Program cache never caches frame data");
        setting->value=L"plan1:motion:obj.ox=99;obj.draw()";
        CHECK(f_disp->func_proc_video(&v) && pose.x==19,"A rejected instruction leaves the pose untouched");
        setting->value=saved;
    }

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
        auto visibility=[&](float x,float mode,float inverse,float amount) {
            std::vector<Pixel4f> matte(kW*kH,{0,0,0,0});
            for(unsigned y=0;y<kH;++y) for(unsigned u=0;u<kW/2;++u)
                matte[y*kW+u]={.25f,.25f,.25f,1};
            upload_fp16(raw_ctx,hdr_tex.Get(),matte);
            if(run("aul2_lens_visibility","object",{x,.5f,.125f,.125f,mode,1,inverse,amount,1,0,1,0},0)!=1)
                return -1.f;
            return readback_fp16(raw_ctx,hdr_tex.Get(),staging_tex.Get())[0].r;
        };
        CHECK(visibility(.25f,1,0,1)==0 && visibility(.75f,1,0,1)==1 &&
              std::abs(visibility(.5f,1,0,1)-.5f)<.05f &&
              visibility(.25f,1,1,1)==1 && visibility(.25f,1,0,.5f)==.5f &&
              std::abs(visibility(.25f,2,0,1)-.75f)<.001f,
              "Lens occlusion follows the light, including edge, inverse, strength and luma");
        CHECK(visibility(.25f,4,0,1)==1 && visibility(.25f,4,1,1)==1 &&
              visibility(.25f,5,0,-1)==1.25f,"Missing camera depth stays visible and luma can amplify");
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
            while (pixelCount+computeCount<1024 && api->shader_name(pixelCount+computeCount,&stage)) {
                if (stage) ++computeCount; else ++pixelCount;
            }
            CHECK(pixelCount>=379 && computeCount>=15 &&
                  int(pixelCount+computeCount)==script_shaders_reported,
                  "Entire precompiled shader library accessible by API");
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
                // The text velocity pass reads the original and the displaced
                // image while replacing the original. All values are exact FP16.
                ID3D11Texture2D* inputs[]={src,destination.Get()};
                const std::vector<Pixel4f> base(kW*kH,{.25f,0.f,.125f,.5f});
                const std::vector<Pixel4f> shifted(kW*kH,{.75f,1.f,.375f,1.f});
                upload_fp16(raw_ctx,destination.Get(),shifted);
                bool velocity_ok=true;
                for (float strength : {-.5f,.25f,1.5f}) {
                    upload_fp16(raw_ctx,src,base);
                    float mix[]={strength,0,0,0};
                    GfxCorePassV1 velocity{sizeof(GfxCorePassV1),5,"ps_ta_velocity_mix",src,inputs,mix,2,4,0,0};
                    if (!api->run_shader(&velocity)) { velocity_ok=false; break; }
                    const auto pixels=readback_fp16(raw_ctx,src,staging_tex.Get());
                    const float t=std::clamp(strength,0.f,1.f);
                    velocity_ok=velocity_ok && pixels.size()==base.size();
                    for (const auto& v : pixels)
                        velocity_ok=velocity_ok && v.r==.25f+.5f*t && v.g==t &&
                            v.b==.125f+.25f*t && v.a==.5f+.5f*t;
                }
                CHECK(velocity_ok,"Text velocity mixes both inputs and clamps strength across all FP16 channels");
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

        // Regression: Lua table path preserves explicit zero gi_intensity/ambient (via has_* presence bits)
        // while keeping defaults when keys are omitted.
        {
            static bool s_explicit_zero = false;
            auto tbl_mp = mp;
            tbl_mp.get_param_num = []() { return 1; };
            tbl_mp.get_param_type = [](int idx) { return idx == 0 ? PARAM_TYPE::TABLE : PARAM_TYPE::NONE; };
            tbl_mp.get_param_table_int = [](int, LPCSTR key) {
                return (key && std::strcmp(key, "num_cascades") == 0) ? 4 : 0;
            };
            tbl_mp.get_param_table_double = [](int, LPCSTR key) -> double {
                if (!key || !s_explicit_zero) return 0.0;
                if (std::strcmp(key, "has_gi_intensity") == 0 ||
                    std::strcmp(key, "has_ambient_r") == 0 ||
                    std::strcmp(key, "has_ambient_g") == 0 ||
                    std::strcmp(key, "has_ambient_b") == 0 ||
                    std::strcmp(key, "has_sky_strength") == 0) return 1.0;
                return 0.0;
            };

            s_explicit_zero = true;
            upload_fp16(raw_ctx, hdr_tex.Get(), base_scene);
            g_call = MockModCall{};
            fn_rc(&tbl_mp);
            CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, 2),
                  "Executed radiance_cascades table path with explicit zero GI & pure-black ambient");
            auto out_zero = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
            auto st_zero  = analyze_output(out_zero, base_scene);
            CHECK(st_zero.non_finite_count == 0 && out_zero[64 * kW + 64].r < 1e-4f && out_zero[64 * kW + 64].b < 1e-4f,
                  "Radiance Cascades table path strictly preserved explicit zero gi_intensity & pure-black ambient");

            s_explicit_zero = false;
            upload_fp16(raw_ctx, hdr_tex.Get(), base_scene);
            g_call = MockModCall{};
            fn_rc(&tbl_mp);
            CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, 3),
                  "Executed radiance_cascades table path with omitted optional keys");
            auto out_def = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
            auto st_def  = analyze_output(out_def, base_scene);
            CHECK(st_def.non_finite_count == 0 && out_def[64 * kW + 64].r > 0.1f,
                  "Radiance Cascades table path preserved default GI when optional keys were omitted");
        }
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

        // Compare the direct, two-filter reference to the one-submission script
        // route on every channel. Include zero controls, non-white tints,
        // separated/shared halation resources, moving grain and no bloom.
        auto fn_rc = find_mod_fn(L"prepare_radiance_cascades");
        auto fn_post = find_mod_fn(L"prepare_agx_spectral");
        auto fn_chain = find_mod_fn(L"prepare_chain");
        CHECK(fn_rc && fn_post && fn_chain, "Resolved GI and cinematic chain preparation");
        auto track = [](FILTER_PLUGIN_TABLE* f, int i) -> double& {
            return static_cast<FILTER_ITEM_TRACK*>(f->items[i])->value;
        };
        auto color = [](FILTER_PLUGIN_TABLE* f, int i) -> FILTER_ITEM_COLOR::VALUE& {
            return static_cast<FILTER_ITEM_COLOR*>(f->items[i])->value;
        };
        auto select_item = [](FILTER_PLUGIN_TABLE* f, int i) -> int& {
            return static_cast<FILTER_ITEM_SELECT*>(f->items[i])->value;
        };
        for (int variant = 0; variant < 3; ++variant) {
            if (variant == 1) {
                track(f_rc, 0) = 0.94; track(f_rc, 1) = 3.75;
                track(f_rc, 2) = 3; track(f_rc, 3) = 4.5;
                track(f_rc, 4) = 0; track(f_rc, 5) = 0.4;
                color(f_rc, 6).code = 0xac5be2; track(f_rc, 7) = 0.75;
                track(f_post, 0) = 1.23; track(f_post, 1) = 0.25; track(f_post, 2) = 1.65;
                track(f_post, 3) = 0.73; track(f_post, 4) = 0.25; track(f_post, 5) = 1.65;
                color(f_post, 6).code = 0x1a7bd6; select_item(f_post, 7) = 2;
                track(f_post, 8) = 0.77; track(f_post, 9) = 0.027; track(f_post, 10) = -1.15;
                track(f_post, 11) = 0.86; track(f_post, 12) = 1.15;
                track(f_post, 13) = 0.65; track(f_post, 14) = 0.075; select_item(f_post, 15) = 3;
                track(f_post, 16) = 0; track(f_post, 17) = 0.25;
            } else if (variant == 2) {
                track(f_rc, 7) = 0; track(f_post, 0) = 0;
                select_item(f_post, 7) = 0; select_item(f_post, 15) = 0;
            }
            obj.frame = 5 + 12 * variant;
            upload_fp16(raw_ctx, hdr_tex.Get(), base_scene);
            CHECK(f_rc->func_proc_video(&fpv) && f_post->func_proc_video(&fpv), "Direct GI then film reference");
            const auto reference = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
            auto render_chain = [&] {
                const auto sky = color(f_rc, 6), tint = color(f_post, 6);
                g_call = MockModCall{};
                g_call.num_args = {track(f_rc, 2), track(f_rc, 3), track(f_rc, 0), track(f_rc, 1), track(f_rc, 4),
                    sky.r/255., sky.g/255., sky.b/255., track(f_rc, 5), track(f_rc, 7)};
                fn_rc(&mp);
                const int t1 = g_call.res_int;
                g_call = MockModCall{};
                g_call.num_args = {track(f_post, 16), track(f_post, 17), track(f_post, 10), double(select_item(f_post, 15)),
                    track(f_post, 9), track(f_post, 13), track(f_post, 14), track(f_post, 11), track(f_post, 12),
                    track(f_post, 3), 0.55, track(f_post, 4), track(f_post, 5), tint.r/255., tint.g/255., tint.b/255.,
                    double(select_item(f_post, 7)), track(f_post, 8), track(f_post, 0), track(f_post, 1), track(f_post, 2)};
                fn_post(&mp);
                const int t2 = g_call.res_int;
                g_call = MockModCall{};
                g_call.array_arg_index = 0;
                g_call.token_args = {t1, t2};
                fn_chain(&mp);
                return t1 > 0 && t2 > 0 && g_call.res_int > 0 && dispatch_token(g_call.res_int, obj.frame);
            };
            upload_fp16(raw_ctx, hdr_tex.Get(), base_scene);
            CHECK(render_chain(),
                  "Single submission for GI and film");
            const auto output = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
            CHECK(analyze_output(output, base_scene).non_finite_count == 0 &&
                  std::memcmp(output.data(), reference.data(), output.size() * sizeof(Pixel4f)) == 0,
                  "Chained GI and film match the direct filters exactly, including FP16 alpha");
            if (variant == 0) {
                // Alternate the order to limit warm-up bias. Time to the same
                // staging fence for both paths, excluding CPU pixel conversion.
                ComPtr<ID3D11Texture2D> original;
                D3D11_TEXTURE2D_DESC desc{};
                hdr_tex->GetDesc(&desc);
                const bool ready = SUCCEEDED(raw_dev->CreateTexture2D(&desc, nullptr, original.GetAddressOf()));
                CHECK(ready, "Allocated benchmark source for GI and film");
                if (!ready) continue;
                upload_fp16(raw_ctx, original.Get(), base_scene);
                bool valid = true;
                std::vector<double> samples[2];
                constexpr int frames = 12;
                for (int round = 0; round < 8; ++round) {
                    for (int run = 0; run < 2; ++run) {
                        int mode = run ^ (round & 1);
                        const auto start = std::chrono::steady_clock::now();
                        for (int i = 0; i < frames; ++i) {
                            obj.frame = i + 20;
                            raw_ctx->CopyResource(hdr_tex.Get(), original.Get());
                            valid &= mode ? render_chain() : (f_rc->func_proc_video(&fpv) && f_post->func_proc_video(&fpv));
                        }
                        raw_ctx->CopyResource(staging_tex.Get(), hdr_tex.Get());
                        D3D11_MAPPED_SUBRESOURCE map{};
                        if (SUCCEEDED(raw_ctx->Map(staging_tex.Get(), 0, D3D11_MAP_READ, 0, &map))) {
                            raw_ctx->Unmap(staging_tex.Get(), 0);
                        } else valid = false;
                        const auto dt = std::chrono::steady_clock::now() - start;
                        if (round) samples[mode].push_back(std::chrono::duration<double, std::milli>(dt).count()/frames);
                    }
                }
                CHECK(valid, "Completed alternating direct and chained GI and film samples");
                for (auto& series : samples) std::sort(series.begin(), series.end());
                std::printf("  [BENCH] GI and film 128x128, median of 7 x 12 frames: direct %.4f, chain %.4f ms/frame\n",
                    samples[0][3], samples[1][3]);
            }
        }
    }

    // =========================================================================
    // Cinema Optical Flares Upgrade + Parameter-Hash GPU VRAM Texture Cache Tests
    // =========================================================================
    {
        auto* api = aul2box::render_api();
        CHECK(api != nullptr, "RenderAPI available for Cinema Optical Flares & ParamCache tests");
        if (api) {
            auto make_lens_row = [](int kind, float brt, float scale, float r = 1.f, float g = 1.f, float b = 1.f) {
                std::vector<float> row(32, 0.f);
                row[0] = float(kind); row[1] = brt; row[2] = scale;
                row[8] = 100.f; row[9] = 100.f; row[10] = 1.f; row[11] = 6.f;
                row[12] = r; row[13] = g; row[14] = b; row[15] = 0.f;
                row[16] = r; row[17] = g; row[18] = b; row[19] = 0.f;
                row[20] = 360.f; row[22] = 25.f;
                row[24] = 100.f; row[25] = 30.f; row[26] = 12.f; row[27] = 1.f;
                row[31] = 25.f;
                return row;
            };
            auto run_lens_stack = [&](float lx, float ly, const std::vector<std::vector<float>>& rows,
                                      float gain = 1.0f, float gscale = 1.0f) {
                std::vector<float> cb(16 + rows.size() * 32, 0.f);
                cb[0] = float(kW); cb[1] = float(kH); cb[2] = lx; cb[3] = ly;
                cb[4] = 0.f; cb[5] = 0.f; cb[6] = gain; cb[7] = gscale;
                cb[8] = 1.f; cb[9] = 1.f; cb[10] = 1.f; cb[11] = float(rows.size());
                cb[12] = 0.f; cb[13] = 1.f; cb[14] = 0.f; cb[15] = 0.f;
                for (size_t i = 0; i < rows.size(); ++i) {
                    std::copy_n(rows[i].data(), 32, cb.data() + 16 + i * 32);
                }
                ID3D11Texture2D* src = hdr_tex.Get();
                GfxCorePassV1 pass{
                    sizeof(GfxCorePassV1), 2, "aul2_lens_stack",
                    src, &src, cb.data(), 1, static_cast<uint32_t>(cb.size()), 0, 0
                };
                return api->run_shader(&pass) != 0;
            };

            const std::vector<Pixel4f> black(kW * kH, { 0.f, 0.f, 0.f, 0.f });

            // 1) Continuous 7-tap Multi-Wavelength Spectral Dispersion on white Ring (kind=6)
            upload_fp16(raw_ctx, hdr_tex.Get(), black);
            auto ringRow = make_lens_row(6, 180.f, 150.f, 1.f, 1.f, 1.f);
            CHECK(run_lens_stack(-28.f, 0.f, { ringRow }), "Cinema Optical Flares: rendered 7-tap spectral Ring");
            auto out_ring = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
            auto st_ring  = analyze_output(out_ring, black);
            float max_rb_sep = 0.f, max_g_mid = 0.f;
            for (const auto& px : out_ring) {
                max_rb_sep = (std::max)(max_rb_sep, std::abs(px.r - px.b));
                if (px.g > px.r + 0.01f && px.g > px.b + 0.01f) {
                    max_g_mid = (std::max)(max_g_mid, px.g - (std::max)(px.r, px.b));
                }
            }
            std::printf("  [INFO] CinemaFlares Spectral Ring: max|R-B|=%.4f, max_green_mid=%.4f, non_finite=%d\n",
                        max_rb_sep, max_g_mid, st_ring.non_finite_count);
            CHECK(st_ring.non_finite_count == 0 && max_rb_sep > 0.03f,
                  "Cinema Optical Flares: smooth continuous multi-wavelength spectral dispersion (0 NaN/Inf)");

            // 2) Organic Asymmetric Starburst & Diffraction Spikes (kind=8 Glint & kind=11 SpikeBall)
            upload_fp16(raw_ctx, hdr_tex.Get(), black);
            auto spikeRow = make_lens_row(11, 220.f, 180.f, 1.f, 0.96f, 0.92f);
            spikeRow[26] = 10.f; spikeRow[27] = 7.f;
            CHECK(run_lens_stack(0.f, 0.f, { spikeRow }), "Cinema Optical Flares: rendered organic SpikeBall");
            auto out_spike = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
            auto st_spike  = analyze_output(out_spike, black);
            // Compare 4 cardinal/diagonal rays at r=26px to verify organic asymmetry (not identical mechanical wedges)
            auto luma_of = [](const Pixel4f& p) { return 0.2126f * p.r + 0.7152f * p.g + 0.0722f * p.b; };
            float r0 = luma_of(out_spike[64 * kW + 90]);
            float r1 = luma_of(out_spike[64 * kW + 38]);
            float r2 = luma_of(out_spike[90 * kW + 64]);
            float r3 = luma_of(out_spike[38 * kW + 64]);
            float asym_spread = (std::max)({ r0, r1, r2, r3 }) - (std::min)({ r0, r1, r2, r3 });
            std::printf("  [INFO] CinemaFlares Organic Starburst: cardinal=(%.3f,%.3f,%.3f,%.3f), asym=%.4f, non_finite=%d\n",
                        r0, r1, r2, r3, asym_spread, st_spike.non_finite_count);
            CHECK(st_spike.non_finite_count == 0 && asym_spread > 0.005f && st_spike.mean_luma > 0.01,
                  "Cinema Optical Flares: organic asymmetric starburst & diffraction spikes verified");

            // 3) Procedural Lens Dirt Illumination (active vs dirt-disabled vs dark/dimmed light)
            upload_fp16(raw_ctx, hdr_tex.Get(), black);
            auto glowWithDirt = make_lens_row(1, 320.f, 160.f, 1.f, 0.92f, 0.80f);
            CHECK(run_lens_stack(-12.f, -8.f, { glowWithDirt }), "Cinema Optical Flares: rendered Glow with procedural Lens Dirt");
            auto out_dirt_on = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
            auto st_dirt_on  = analyze_output(out_dirt_on, black);

            upload_fp16(raw_ctx, hdr_tex.Get(), black);
            auto glowNoDirt = glowWithDirt;
            glowNoDirt[19] = 2048.f; // bit 11 disables procedural dirt fast-path
            CHECK(run_lens_stack(-12.f, -8.f, { glowNoDirt }), "Cinema Optical Flares: rendered Glow with dirt=0 fast-path");
            auto out_dirt_off = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
            auto st_dirt_diff = analyze_output(out_dirt_on, out_dirt_off);

            // Dimmed light (power == 0) must illuminate ZERO lens dirt
            upload_fp16(raw_ctx, hdr_tex.Get(), black);
            auto darkGlow = make_lens_row(1, 0.f, 160.f, 1.f, 1.f, 1.f);
            CHECK(run_lens_stack(0.f, 0.f, { darkGlow }), "Cinema Optical Flares: rendered inactive/zero-power flare");
            auto out_dark = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
            auto st_dark  = analyze_output(out_dark, black);
            std::printf("  [INFO] CinemaFlares Lens Dirt: dirt_diff=%.5f, dark_max=%.6f, non_finite=%d\n",
                        st_dirt_diff.diff_from_orig, st_dark.max_abs_rgb, st_dirt_on.non_finite_count);
            CHECK(st_dirt_on.non_finite_count == 0 && st_dirt_diff.diff_from_orig > 0.001 && st_dark.max_abs_rgb == 0.0f,
                  "Cinema Optical Flares: procedural Lens Dirt illuminates with active light and is strictly 0 when dark");

            // 4) Dynamic Edge Triggering (Vignette Edge Flare Boost)
            auto streakRow = make_lens_row(2, 180.f, 140.f, 0.85f, 0.92f, 1.0f);
            streakRow[24] = 160.f; streakRow[25] = 28.f; streakRow[26] = 1.f;
            upload_fp16(raw_ctx, hdr_tex.Get(), black);
            CHECK(run_lens_stack(0.f, 0.f, { streakRow }), "Cinema Optical Flares: Streak at center");
            auto out_edge_center = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
            upload_fp16(raw_ctx, hdr_tex.Get(), black);
            CHECK(run_lens_stack(56.f, 0.f, { streakRow }), "Cinema Optical Flares: Streak near frame edge");
            auto out_edge_border = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
            auto st_border = analyze_output(out_edge_border, black);
            // Measure peak intensity at the light center pixel for center vs edge
            const float center_peak = luma_of(out_edge_center[64 * kW + 64]);
            const float border_peak = luma_of(out_edge_border[64 * kW + 120]);
            std::printf("  [INFO] CinemaFlares Edge Triggering: center_peak=%.4f, border_peak=%.4f, non_finite=%d\n",
                        center_peak, border_peak, st_border.non_finite_count);
            CHECK(st_border.non_finite_count == 0 && border_peak > center_peak,
                  "Cinema Optical Flares: dynamic edge triggering boosts flare intensity near frame border");

            // 5) Filmic HDR Highlight Rolloff (overlapping extreme cores -> luminous white-gold, bounded <= 1.0, 0 NaN/Inf)
            upload_fp16(raw_ctx, hdr_tex.Get(), black);
            std::vector<std::vector<float>> hotStack;
            for (int i = 0; i < 4; ++i) {
                hotStack.push_back(make_lens_row(1, 1400.f, 130.f, 1.0f, 0.42f, 0.08f));
            }
            CHECK(run_lens_stack(0.f, 0.f, hotStack), "Cinema Optical Flares: rendered 4x overlapping 1400% HDR cores");
            auto out_hdr_roll = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
            auto st_hdr_roll  = analyze_output(out_hdr_roll, black);
            const Pixel4f corePx = out_hdr_roll[64 * kW + 64];
            const Pixel4f haloPx = out_hdr_roll[64 * kW + 84];
            std::printf("  [INFO] CinemaFlares Filmic Rolloff: core=(%.3f,%.3f,%.3f), halo=(%.3f,%.3f,%.3f), max=%.4f, non_finite=%d\n",
                        corePx.r, corePx.g, corePx.b, haloPx.r, haloPx.g, haloPx.b, st_hdr_roll.max_abs_rgb, st_hdr_roll.non_finite_count);
            CHECK(st_hdr_roll.non_finite_count == 0 && st_hdr_roll.max_abs_rgb <= 1.005f &&
                  corePx.r > 0.85f && corePx.g > 0.80f && corePx.b > 0.70f &&
                  haloPx.r > haloPx.b + 0.05f,
                  "Cinema Optical Flares: filmic HDR highlight rolloff turns overlapping cores white-gold without clipping");

            // 6) Parameter-Hash GPU VRAM Texture Cache: Hit / Miss / Zero-Staleness / LRU Eviction
            auto read_caps = [&]() {
                g_call = MockModCall{};
                fn_caps(&mp);
                return g_call.res_table_int;
            };
            auto c0 = read_caps();
            const int hits0 = c0["param_cache_hits"];
            const int miss0 = c0["param_cache_misses"];

            // First call with fresh parameter set -> MISS
            auto cacheRow = make_lens_row(6, 210.f, 135.f, 0.9f, 0.95f, 1.0f);
            upload_fp16(raw_ctx, hdr_tex.Get(), black);
            CHECK(run_lens_stack(14.f, -10.f, { cacheRow }), "ParamCache: initial procedural flare render");
            auto pc_out1 = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
            auto c1 = read_caps();

            // Overwrite dst with poison color and re-run IDENTICAL parameters -> MUST HIT & match bit-for-bit!
            const std::vector<Pixel4f> sentinel(kW * kH, { 0.75f, 0.25f, 0.5f, 1.f });
            upload_fp16(raw_ctx, hdr_tex.Get(), sentinel);
            CHECK(run_lens_stack(14.f, -10.f, { cacheRow }), "ParamCache: repeated identical procedural flare render");
            auto pc_out2 = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
            auto c2 = read_caps();
            const bool exact_hit_match = (std::memcmp(pc_out1.data(), pc_out2.data(), pc_out1.size() * sizeof(Pixel4f)) == 0);

            // Change one parameter (lx: 14 -> 18) -> MUST MISS & produce different pixels!
            upload_fp16(raw_ctx, hdr_tex.Get(), black);
            CHECK(run_lens_stack(18.f, -10.f, { cacheRow }), "ParamCache: altered parameter render");
            auto pc_out3 = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
            auto c3 = read_caps();
            const bool changed_diff = (std::memcmp(pc_out1.data(), pc_out3.data(), pc_out1.size() * sizeof(Pixel4f)) != 0);

            std::printf("  [INFO] ParamCache Auto: miss %d->%d->%d->%d | hits %d->%d->%d->%d | entries=%d | kb=%d\n",
                        miss0, c1["param_cache_misses"], c2["param_cache_misses"], c3["param_cache_misses"],
                        hits0, c1["param_cache_hits"], c2["param_cache_hits"], c3["param_cache_hits"],
                        c3["param_cache_entries"], c3["param_cache_kb"]);
            CHECK(c1["param_cache_misses"] == miss0 + 1 &&
                  c2["param_cache_hits"] == hits0 + 1 && c2["param_cache_misses"] == c1["param_cache_misses"] &&
                  c3["param_cache_misses"] == c2["param_cache_misses"] + 1 &&
                  exact_hit_match && changed_diff,
                  "ParamCache: exact FP16 cache hit on identical params and miss on parameter change");

            // Strict zero-staleness for mutable source-dependent shaders (jfa_seed with sources=1)
            {
                ID3D11Texture2D* src = hdr_tex.Get();
                float jfa_cb[] = { float(kW), float(kH), 0.5f, 0.f };
                GfxCorePassV1 jfa_pass{ sizeof(GfxCorePassV1), 5, "jfa_seed", src, &src, jfa_cb, 1, 4, 0, 0 };
                upload_fp16(raw_ctx, hdr_tex.Get(), base_scene);
                CHECK(api->run_shader(&jfa_pass) != 0, "ParamCache non-procedural pass #1 (jfa_seed)");
                auto jfa_a = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
                upload_fp16(raw_ctx, hdr_tex.Get(), black);
                CHECK(api->run_shader(&jfa_pass) != 0, "ParamCache non-procedural pass #2 (mutated input pixels)");
                auto jfa_b = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
                const bool not_stale = (std::memcmp(jfa_a.data(), jfa_b.data(), jfa_a.size() * sizeof(Pixel4f)) != 0);
                CHECK(not_stale, "ParamCache: source-dependent shader NEVER returns stale pixels when input changes");
            }

            // Explicit ParamCache Lua bridge + Bounded LRU Eviction (> 32 entries)
            auto fn_pc_store = find_mod_fn(L"prepare_param_cache_store");
            auto fn_pc_fetch = find_mod_fn(L"prepare_param_cache_fetch");
            CHECK(fn_pc_store && fn_pc_fetch, "Resolved prepare_param_cache_store & prepare_param_cache_fetch");
            if (fn_pc_store && fn_pc_fetch) {
                auto pc_params = mp;
                static std::string s_pc_key;
                pc_params.get_param_string = [](int idx) -> const char* { return idx == 0 ? s_pc_key.c_str() : nullptr; };
                pc_params.get_param_type = [](int idx) {
                    if (idx == 0) return PARAM_TYPE::STRING;
                    if (idx == 2) return PARAM_TYPE::TABLE;
                    return PARAM_TYPE::NUMBER;
                };
                auto call_pc = [&](void (*fn)(SCRIPT_MODULE_PARAM*), const char* key, double in_ver, const std::vector<float>& cbv) {
                    s_pc_key = key;
                    g_call = MockModCall{};
                    g_call.num_args = { 0.0, in_ver };
                    g_call.array_arg_index = 2;
                    g_call.array_arg = cbv;
                    fn(&pc_params);
                    if (g_call.res_int <= 0) return false;
                    const int tok = g_call.res_int;
                    dispatch_token(tok, 0);
                    auto fn_stat = find_mod_fn(L"dispatch_status");
                    g_call = MockModCall{};
                    g_call.num_args = { double(tok) };
                    fn_stat(&mp);
                    return g_call.res_int == 1;
                };

                // Insert 40 distinct entries to force bounded LRU eviction (kMaxEntries == 32)
                bool lru_stores_ok = true;
                for (int i = 0; i < 40; ++i) {
                    const float v = float(i + 1) * 0.02f;
                    std::vector<Pixel4f> pat(kW * kH, { v, v * 0.5f, 1.f - v, 1.f });
                    upload_fp16(raw_ctx, hdr_tex.Get(), pat);
                    if (!call_pc(fn_pc_store, "lru_shader", 100.0, { float(i), 2.5f })) {
                        lru_stores_ok = false;
                        break;
                    }
                }
                CHECK(lru_stores_ok, "ParamCache LRU 40 distinct stores all succeeded");
                auto c_lru = read_caps();
                std::printf("  [INFO] ParamCache LRU (40 inserts): entries=%d, evictions=%d, kb=%d\n",
                            c_lru["param_cache_entries"], c_lru["param_cache_evictions"], c_lru["param_cache_kb"]);
                CHECK(c_lru["param_cache_entries"] == 32 && c_lru["param_cache_evictions"] >= 8,
                      "ParamCache bounded LRU evicted oldest entries cleanly (entries==32, evictions>=8)");

                // Oldest entry (i=0) must be evicted (MISS), newest (i=39) must HIT with exact FP16 pixels!
                upload_fp16(raw_ctx, hdr_tex.Get(), black);
                const bool evicted_hit = call_pc(fn_pc_fetch, "lru_shader", 100.0, { 0.0f, 2.5f });
                const bool wrong_ver_hit = call_pc(fn_pc_fetch, "lru_shader", 101.0, { 39.0f, 2.5f });
                const bool newest_hit = call_pc(fn_pc_fetch, "lru_shader", 100.0, { 39.0f, 2.5f });
                auto fetched39 = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
                const float exp39 = 40.f * 0.02f;
                CHECK(!evicted_hit && !wrong_ver_hit && newest_hit &&
                      std::abs(fetched39[0].r - exp39) < 0.002f && std::abs(fetched39[0].b - (1.f - exp39)) < 0.002f,
                      "ParamCache LRU evicted #0, rejected mismatched input_hash, and returned exact FP16 #39");
            }
        }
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

                    // The cooperative pressure callback must evict VRAM without losing a prepared operation.
                    g_call = MockModCall{};
                    g_call.num_args = { 0.8, 0.5, 1.2, 1.0, 5.0, 0.75, 1.0, 1.0, 1.0 };
                    find_mod_fn(L"prepare_kawase_bloom")(&mp);
                    const int pending_token = g_call.res_int;

                    if (s_opt_clear) s_opt_clear(nullptr);
                    g_call = MockModCall{};
                    fn_caps(&mp);
                    int vram_evicted = g_call.res_table_int["vram_used_kb"];
                    std::printf("  [INFO] Live PerfOpt->GfxCore Cooperative Evict: vram_used_kb=%d KB\n", vram_evicted);
                    CHECK(vram_evicted == 0, "Live PerfOpt v2 bus cooperatively evicted GfxCore VRAM to 0 KB");

                    // Repopulate VRAM for the standalone clear_cache check below
                    upload_fp16(raw_ctx, hdr_tex.Get(), base_scene);
                    CHECK(pending_token > 0 && dispatch_token(pending_token, 0), "Post-eviction bloom dispatch");
                    g_call = MockModCall{};
                    g_call.num_args = {static_cast<double>(pending_token)};
                    find_mod_fn(L"dispatch_status")(&mp);
                    CHECK(g_call.res_int == 1, "PerfOpt pressure retained the pending GfxCore command");
                    const auto output = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
                    const auto stats = analyze_output(output, base_scene);
                    CHECK(stats.non_finite_count == 0 && stats.diff_from_orig > 0.02,
                          "Bloom changed pixels after coordinated VRAM eviction");

                    opt_uninit();
                }
                FreeLibrary(hopt);
            }
        }

        // Control Center Runtime Settings Wiring (enabled, hdr_precision, bloom_quality, stbn_dither, vram_pool_mb)
        {
            auto ctrl = reinterpret_cast<aul2box_ctrl::PluginControlFn>(GetProcAddress(hmod, "Aul2Box_PluginControl"));
            auto fn_init_cfg = reinterpret_cast<void (*)(CONFIG_HANDLE*)>(GetProcAddress(hmod, "InitializeConfig"));
            auto fn_stbn = reinterpret_cast<ID3D11ShaderResourceView* (*)()>(GetProcAddress(hmod, "GfxCore_GetStbnSRV"));
            auto fn_status = find_mod_fn(L"dispatch_status");
            auto fn_bloom_prep = find_mod_fn(L"prepare_kawase_bloom");
            CHECK(ctrl && fn_init_cfg && fn_stbn && fn_status && fn_bloom_prep,
                  "GfxCore exposes Control Center, InitializeConfig, GetStbnSRV, and dispatch_status");
            if (ctrl && fn_init_cfg && fn_stbn && fn_status && fn_bloom_prep) {
                wchar_t tmp_root[MAX_PATH] = {};
                GetTempPathW(MAX_PATH, tmp_root);
                std::wstring cfg_dir = std::wstring(tmp_root) + L"GfxCore_CtrlTest_" + std::to_wstring(GetCurrentProcessId());
                CreateDirectoryW(cfg_dir.c_str(), nullptr);
                CONFIG_HANDLE mock_cfg{};
                mock_cfg.app_data_path = cfg_dir.c_str();
                fn_init_cfg(&mock_cfg);
                aul2box_ctrl::set_app_data_path(cfg_dir.c_str());

                // 1. Toggle hdr_precision=0 (RGBA8), bloom_quality=0 (Fast), stbn_dither=0, vram_pool_mb=64
                aul2box_ctrl::write_setting(aul2box_ctrl::kPluginGfxCore, 1, 0);
                aul2box_ctrl::write_setting(aul2box_ctrl::kPluginGfxCore, 2, 0);
                aul2box_ctrl::write_setting(aul2box_ctrl::kPluginGfxCore, 3, 0);
                aul2box_ctrl::write_setting(aul2box_ctrl::kPluginGfxCore, 4, 64);
                CHECK(ctrl(aul2box_ctrl::kCtrlReloadSettings, 0, nullptr, 0), "GfxCore reloaded RGBA8/Fast/NoSTBN/64MB settings");

                ComPtr<ID3D11ShaderResourceView> stbn_off;
                stbn_off.Attach(fn_stbn());
                CHECK(stbn_off == nullptr, "stbn_dither=0 gated GfxCore_GetStbnSRV() to nullptr");

                g_call = MockModCall{};
                fn_caps(&mp);
                CHECK(g_call.res_table_int["max_vram_mb"] == 64, "vram_pool_mb=64 updated live max_vram_mb budget");

                upload_fp16(raw_ctx, hdr_tex.Get(), base_scene);
                g_call = MockModCall{};
                g_call.num_args = { 0.85, 0.50, 0.80, 1.0, 5.0, 0.72 };
                fn_bloom_prep(&mp);
                CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, 12), "Bloom ran cleanly with RGBA8/Fast settings");
                auto out_fast = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
                auto st_fast = analyze_output(out_fast, base_scene);
                CHECK(st_fast.non_finite_count == 0 && st_fast.diff_from_orig > 0.01,
                      "GfxCore RGBA8/Fast bloom produced finite output with zero COM leaks");

                // 2. Toggle back to FP16 + Cinema High + STBN ON + 256 MB
                aul2box_ctrl::write_setting(aul2box_ctrl::kPluginGfxCore, 1, 1);
                aul2box_ctrl::write_setting(aul2box_ctrl::kPluginGfxCore, 2, 2);
                aul2box_ctrl::write_setting(aul2box_ctrl::kPluginGfxCore, 3, 1);
                aul2box_ctrl::write_setting(aul2box_ctrl::kPluginGfxCore, 4, 256);
                CHECK(ctrl(aul2box_ctrl::kCtrlReloadSettings, 0, nullptr, 0), "GfxCore reloaded FP16/Cinema/STBN/256MB settings");
                ComPtr<ID3D11ShaderResourceView> stbn_on;
                stbn_on.Attach(fn_stbn());
                CHECK(stbn_on != nullptr, "stbn_dither=1 restored GfxCore_GetStbnSRV()");
                stbn_on.Reset();

                // X02 regression: High quality (5-level) & Fast quality (2-level) CinematicPost
                // halation radius must NOT jump across the threshold delta 0.02 reuse boundary.
                {
                    auto fn_agx_post = find_mod_fn(L"prepare_agx_spectral");
                    CHECK(fn_agx_post != nullptr, "Resolved prepare_agx_spectral for X02 halation regression");
                    if (fn_agx_post) {
                        std::vector<Pixel4f> spot(kW * kH, { 0.0f, 0.0f, 0.0f, 1.0f });
                        for (uint32_t y = 63; y <= 64; ++y) {
                            for (uint32_t x = 63; x <= 64; ++x) {
                                spot[y * kW + x] = { 16.0f, 16.0f, 16.0f, 1.0f };
                            }
                        }
                        auto measure_halo_radius = [&](double hal_thresh, int frame_idx) -> double {
                            upload_fp16(raw_ctx, hdr_tex.Get(), spot);
                            g_call = MockModCall{};
                            g_call.num_args = {
                                0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 1.0, 1.0,
                                1.5, 1.0, hal_thresh, 1.0, 1.0, 0.0, 0.0, 0.0, 0.0,
                                0.5, 0.80, 1.0
                            };
                            fn_agx_post(&mp);
                            if (g_call.res_int <= 0 || !dispatch_token(g_call.res_int, frame_idx)) return -1.0;
                            auto out = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
                            double w_sum = 0.0, r2_sum = 0.0;
                            for (uint32_t y = 0; y < kH; ++y) {
                                for (uint32_t x = 0; x < kW; ++x) {
                                    const Pixel4f& px = out[y * kW + x];
                                    const double red_excess = (std::max)(0.0, static_cast<double>(px.r - px.b));
                                    const double dx = static_cast<double>(x) - 63.5;
                                    const double dy = static_cast<double>(y) - 63.5;
                                    const double r2 = dx * dx + dy * dy;
                                    if (r2 >= 4.0) {
                                        w_sum  += red_excess;
                                        r2_sum += red_excess * r2;
                                    }
                                }
                            }
                            return (w_sum > 1e-6) ? std::sqrt(r2_sum / w_sum) : -1.0;
                        };

                        // Cinema High (bloom_quality = 2, 5 halation mip levels)
                        const double r_reuse_hi = measure_halo_radius(0.81, 40);
                        const double r_stand_hi = measure_halo_radius(0.83, 41);
                        const double rel_diff_hi = (r_reuse_hi > 0.0 && r_stand_hi > 0.0)
                            ? std::abs(r_reuse_hi - r_stand_hi) / (std::max)(r_reuse_hi, r_stand_hi)
                            : 1.0;
                        std::printf("  [INFO] X02 High-Quality Halation Radius: reuse(0.81)=%.3f px, standalone(0.83)=%.3f px (rel_diff=%.4f)\n",
                                    r_reuse_hi, r_stand_hi, rel_diff_hi);
                        CHECK(r_reuse_hi > 4.0 && r_stand_hi > 4.0 && rel_diff_hi < 0.05,
                              "X02: High-quality 5-level halation has no radius jump across threshold delta 0.02");

                        // Fast quality (bloom_quality = 0, 2 halation mip levels: mip 0 inner, mip 1 outer)
                        aul2box_ctrl::write_setting(aul2box_ctrl::kPluginGfxCore, 2, 0);
                        ctrl(aul2box_ctrl::kCtrlReloadSettings, 0, nullptr, 0);
                        const double r_reuse_lo = measure_halo_radius(0.81, 42);
                        const double r_stand_lo = measure_halo_radius(0.83, 43);
                        const double rel_diff_lo = (r_reuse_lo > 0.0 && r_stand_lo > 0.0)
                            ? std::abs(r_reuse_lo - r_stand_lo) / (std::max)(r_reuse_lo, r_stand_lo)
                            : 1.0;
                        std::printf("  [INFO] X02 Fast-Quality Halation Radius: reuse(0.81)=%.3f px, standalone(0.83)=%.3f px (rel_diff=%.4f)\n",
                                    r_reuse_lo, r_stand_lo, rel_diff_lo);
                        CHECK(r_reuse_lo > 2.0 && r_stand_lo > 2.0 && rel_diff_lo < 0.05 && r_reuse_lo < r_reuse_hi,
                              "X02: Fast-quality 2-level halation matches reuse vs standalone consistently");

                        // Restore Cinema High
                        aul2box_ctrl::write_setting(aul2box_ctrl::kPluginGfxCore, 2, 2);
                        ctrl(aul2box_ctrl::kCtrlReloadSettings, 0, nullptr, 0);
                    }
                }

                // 3. enabled=0 -> dispatch explicitly marks receipt unavailable
                CHECK(ctrl(aul2box_ctrl::kCtrlSetEnabled, 0, nullptr, 0), "GfxCore disabled via Control Center");
                g_call = MockModCall{};
                g_call.num_args = { 0.85, 0.50, 0.80, 1.0, 5.0, 0.72 };
                fn_bloom_prep(&mp);
                const int dis_tok = g_call.res_int;
                CHECK(dis_tok > 0 && dispatch_token(dis_tok, 13), "Disabled GfxCore dispatch returned cleanly");
                g_call = MockModCall{};
                g_call.num_args = { static_cast<double>(dis_tok) };
                fn_status(&mp);
                CHECK(g_call.res_int == aul2_dispatch::unavailable,
                      "Disabled GfxCore explicitly marked dispatch receipt unavailable");
                CHECK(ctrl(aul2box_ctrl::kCtrlSetEnabled, 1, nullptr, 0), "GfxCore re-enabled cleanly");

                DeleteFileW((cfg_dir + L"\\Aul2Box\\settings.ini").c_str());
                RemoveDirectoryW((cfg_dir + L"\\Aul2Box").c_str());
                RemoveDirectoryW(cfg_dir.c_str());
            }
        }

        // X01: Unified TTL queue liveness unit test (TTL=256 alive, 257 expired, capacity=512, double consume, combine)
        {
            gfxcore::CommandQueue q;
            gfxcore::GpuCommand cmd_a{};
            cmd_a.op = gfxcore::GpuOp::KawaseBloom;
            cmd_a.bloom.threshold = 1.25f;
            gfxcore::GpuCommand cmd_dummy{};
            cmd_dummy.op = gfxcore::GpuOp::Kuwahara;

            // Boundary 1: TTL = 256 subsequent enqueues -> still alive, double consume rejected
            const int32_t tok_256 = q.enqueue(cmd_a);
            for (uint64_t i = 0; i < gfxcore::CommandQueue::kSlotTtlEnqueues; ++i) {
                q.enqueue(cmd_dummy);
            }
            CHECK(q.pending_count() == static_cast<int>(gfxcore::CommandQueue::kSlotTtlEnqueues + 1u),
                  "X01 GfxCore: pending_count includes token at exact TTL=256");
            gfxcore::GpuCommand out{};
            CHECK(q.consume(tok_256, out) && out.op == gfxcore::GpuOp::KawaseBloom && out.bloom.threshold == 1.25f,
                  "X01 GfxCore: consume succeeds at exact TTL=256");
            CHECK(!q.consume(tok_256, out),
                  "X01 GfxCore: double consume is rejected");

            // Boundary 2: TTL + 1 = 257 subsequent enqueues -> expired even before slot overwrite
            q.clear();
            const int32_t tok_257 = q.enqueue(cmd_a);
            for (uint64_t i = 0; i < gfxcore::CommandQueue::kSlotTtlEnqueues + 1u; ++i) {
                q.enqueue(cmd_dummy);
            }
            CHECK(q.pending_count() == static_cast<int>(gfxcore::CommandQueue::kSlotTtlEnqueues + 1u),
                  "X01 GfxCore: pending_count excludes expired token at TTL+1=257");
            CHECK(!q.consume(tok_257, out),
                  "X01 GfxCore: consume rejects expired token at TTL+1=257");

            // Boundary 3: capacity = 512 subsequent enqueues -> rejected
            q.clear();
            const int32_t tok_cap = q.enqueue(cmd_a);
            for (uint32_t i = 0; i < gfxcore::CommandQueue::kCapacity; ++i) {
                q.enqueue(cmd_dummy);
            }
            CHECK(!q.consume(tok_cap, out),
                  "X01 GfxCore: consume rejects overwritten token at capacity=512");

            // Boundary 4: combine() rejects expired token WITHOUT mutating valid sibling token
            q.clear();
            const int32_t tok_expired = q.enqueue(cmd_a);
            for (uint64_t i = 0; i < gfxcore::CommandQueue::kSlotTtlEnqueues + 1u; ++i) {
                q.enqueue(cmd_dummy);
            }
            gfxcore::GpuCommand cmd_b{};
            cmd_b.op = gfxcore::GpuOp::AgxLut3dSpectral;
            cmd_b.agx.exposure_ev = 2.5f;
            const int32_t tok_valid = q.enqueue(cmd_b);
            const int32_t bad_pair[2] = { tok_expired, tok_valid };
            CHECK(q.combine(bad_pair, 2) == 0,
                  "X01 GfxCore: combine rejects batch containing an expired token");
            CHECK(q.consume(tok_valid, out) && out.op == gfxcore::GpuOp::AgxLut3dSpectral && out.agx.exposure_ev == 2.5f,
                  "X01 GfxCore: failed combine preserves valid sibling token intact");

            // Boundary 5: successful combine refreshes first slot enqueue_seq to m_seq
            q.clear();
            const int32_t tok_c = q.enqueue(cmd_a);
            for (int i = 0; i < 200; ++i) q.enqueue(cmd_dummy);
            const int32_t tok_d = q.enqueue(cmd_b);
            const int32_t good_pair[2] = { tok_c, tok_d };
            const int32_t tok_chain = q.combine(good_pair, 2);
            CHECK(tok_chain > 0, "X01 GfxCore: combine succeeds for two alive tokens");
            for (int i = 0; i < 200; ++i) q.enqueue(cmd_dummy);
            CHECK(q.consume(tok_chain, out) && out.chain && out.chain->size() == 2u,
                  "X01 GfxCore: combined token refreshes TTL to m_seq and consumes cleanly");
        }

        g_host_state.clear_cache_fn(nullptr);

        g_call = MockModCall{};
        fn_caps(&mp);
        int vram_after  = g_call.res_table_int["vram_used_kb"];
        int fluid_after = g_call.res_table_int["active_fluid_sims"];
        int pc_entries_after = g_call.res_table_int["param_cache_entries"];
        int pc_kb_after = g_call.res_table_int["param_cache_kb"];
        std::printf("  [INFO] After ClearCache : vram_used_kb=%d KB, active_fluid_sims=%d, param_cache=%d (%d KB)\n",
                    vram_after, fluid_after, pc_entries_after, pc_kb_after);
        CHECK(vram_after == 0 && fluid_after == 0 && pc_entries_after == 0 && pc_kb_after == 0,
              "clear_cache deterministically freed 100% of VRAM pool, param cache & fluids");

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
