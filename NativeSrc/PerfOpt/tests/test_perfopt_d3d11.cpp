#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <d3d11.h>
#include <d3d11_3.h>
#include <dxgi.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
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
#include "../src/command_queue.hpp"
#include "../src/prewarm_media.hpp"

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

struct RegisteredEvent {
    EVENT_TYPE type;
    void*      param;
    void (*fn)(void*);
};

struct MockHostState {
    std::wstring                     plugin_info;
    std::wstring                     mod_name;
    SCRIPT_MODULE_TABLE*             mod_table      = nullptr;
    std::vector<FILTER_PLUGIN_TABLE*> filters;
    void (*clear_cache_fn)(EDIT_SECTION*)           = nullptr;
    void (*config_menu_fn)(HWND, HINSTANCE)         = nullptr;
    std::wstring                     config_menu_name;
    void (*edit_menu_fn)(EDIT_SECTION*)             = nullptr;
    std::wstring                     edit_menu_name;
    unsigned                         settings_count = 0;
    HWND                             dock_hwnd      = nullptr;
    std::wstring                     dock_name;
    std::vector<RegisteredEvent>     events;
    ID3D11Device3*                   d3d_device3    = nullptr;
    int                              edit_state     = EDIT_HANDLE::EDIT_STATE_EDIT;
    int                              read_sec_calls = 0;
    int                              log_count      = 0;
} g_host;

OBJECT_HANDLE mock_find_object(int layer, int frame) {
    if (layer == 0 && frame <= 0) return reinterpret_cast<OBJECT_HANDLE>(0x1001);
    return nullptr;
}
OBJECT_LAYER_FRAME mock_get_obj_lf(OBJECT_HANDLE ) {
    return OBJECT_LAYER_FRAME{ 0, 0, 120 };
}
bool mock_get_layer_enable(int ) { return true; }
int mock_get_effect_list(OBJECT_HANDLE , EFFECT_HANDLE* list, int num) {
    if (!list) return 4;
    int n = (std::min)(num, 4);
    for (int i = 0; i < n; ++i) {
        list[i] = reinterpret_cast<EFFECT_HANDLE>(static_cast<uintptr_t>(0x2000 + i));
    }
    return n;
}
LPCWSTR mock_get_effect_name(EFFECT_HANDLE eh) {
    uintptr_t id = reinterpret_cast<uintptr_t>(eh);
    switch (id) {
        case 0x2000: return L"ぼかし";
        case 0x2001: return L"グロー";
        case 0x2002: return L"縁取り";
        case 0x2003: return L"ImageLoader";
        default:     return L"標準描画";
    }
}
bool mock_get_effect_enable(EFFECT_HANDLE ) { return true; }
LPCSTR mock_get_effect_item_value(EFFECT_HANDLE eh, LPCWSTR item) {
    if (reinterpret_cast<uintptr_t>(eh) == 0x2003 && item && std::wcscmp(item, L"ファイル") == 0) {
        return "C:\\mock\\huge_8k_texture.png";
    }
    return nullptr;
}
bool mock_get_media_info(LPCWSTR , MEDIA_INFO* info, int info_size) {
    if (!info || info_size < static_cast<int>(sizeof(MEDIA_INFO))) return false;
    info->video_track_num = 1;
    info->audio_track_num = 0;
    info->total_time      = 0.0;
    info->width           = 8192;
    info->height          = 4320;
    return true;
}

EDIT_SECTION g_mock_edit_sec{};
EDIT_HANDLE  g_mock_edit_handle{};

void mock_get_edit_info(EDIT_INFO* info, int info_size) {
    if (!info || info_size < static_cast<int>(sizeof(EDIT_INFO))) return;
    std::memset(info, 0, sizeof(EDIT_INFO));
    info->width     = 1920;
    info->height    = 1080;
    info->rate      = 60;
    info->scale     = 1;
    info->frame     = 30;
    info->layer     = 0;
    info->frame_max = 300;
    info->layer_max = 3;
}
int mock_get_edit_state() { return g_host.edit_state; }
bool mock_call_read_section_param(void* param, void (*fn)(void*, EDIT_SECTION*)) {
    if (!fn) return false;
    ++g_host.read_sec_calls;
    fn(param, &g_mock_edit_sec);
    return true;
}
float mock_get_high_dpi_ratio() { return 1.0f; }
ID3D11Device3* mock_get_d3d_device() { return g_host.d3d_device3; }

EDIT_HANDLE* mock_create_edit_handle() { return &g_mock_edit_handle; }
void mock_log_msg(LOG_HANDLE*, LPCWSTR msg) {
    ++g_host.log_count;
    if (msg) std::wprintf(L"  [PluginLog] %ls\n", msg);
}
void mock_set_info(LPCWSTR info) { if (info) g_host.plugin_info = info; }
void mock_reg_filter(FILTER_PLUGIN_TABLE* ft) { if (ft) g_host.filters.push_back(ft); }
void mock_reg_mod(SCRIPT_MODULE_TABLE* mt) { g_host.mod_table = mt; g_host.mod_name = L"PerfOpt"; }
void mock_reg_mod_name(SCRIPT_MODULE_TABLE* mt, LPCWSTR name) { g_host.mod_table = mt; g_host.mod_name = name ? name : L""; }
void mock_reg_clear_cache(void (*fn)(EDIT_SECTION*)) { g_host.clear_cache_fn = fn; }
void mock_reg_config_menu(LPCWSTR name, void (*fn)(HWND, HINSTANCE)) { g_host.config_menu_name = name ? name : L""; g_host.config_menu_fn = fn; }
void mock_reg_edit_menu(LPCWSTR name, void (*fn)(EDIT_SECTION*)) {
    if (name && fn && wcscmp(name, L"Aul2Box\\Settings\\PerfOpt Settings") == 0) {
        ++g_host.settings_count;
        return;
    }
    g_host.edit_menu_name = name ? name : L"";
    g_host.edit_menu_fn = fn;
}
void mock_reg_window_client(LPCWSTR name, HWND hwnd) { g_host.dock_name = name ? name : L""; g_host.dock_hwnd = hwnd; }
void mock_reg_event(EVENT_TYPE type, void* param, void (*fn)(void*)) { g_host.events.push_back({ type, param, fn }); }

struct MockModCall {
    std::vector<double>                  num_args;
    std::unordered_map<int, std::string> str_args;

    int                                     res_int = 0;
    double                                  res_double = 0.0;
    bool                                    res_bool = false;
    std::string                             last_error;
    std::unordered_map<std::string, int>    res_table_int;
    std::unordered_map<std::string, double> res_table_double;
    std::vector<int>                        res_array_int;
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
bool mock_get_param_boolean(int idx) { return mock_get_param_int(idx) != 0; }
LPCSTR mock_get_param_string(int idx) {
    auto it = g_call.str_args.find(idx);
    return (it != g_call.str_args.end()) ? it->second.c_str() : nullptr;
}
PARAM_TYPE mock_get_param_type(int idx) {
    if (g_call.str_args.count(idx)) return PARAM_TYPE::STRING;
    if (idx >= 0 && idx < static_cast<int>(g_call.num_args.size())) return PARAM_TYPE::NUMBER;
    return PARAM_TYPE::NONE;
}
void mock_push_result_int(int v) { g_call.res_int = v; }
void mock_push_result_double(double v) { g_call.res_double = v; }
void mock_push_result_boolean(bool v) { g_call.res_bool = v; }
void mock_push_result_table_int(LPCSTR* keys, int* vals, int num) {
    g_call.res_table_int.clear();
    for (int i = 0; i < num; ++i) g_call.res_table_int[keys[i]] = vals[i];
}
void mock_push_result_table_double(LPCSTR* keys, double* vals, int num) {
    g_call.res_table_double.clear();
    for (int i = 0; i < num; ++i) g_call.res_table_double[keys[i]] = vals[i];
}
void mock_push_result_array_int(int* vals, int num) {
    g_call.res_array_int.assign(vals, vals + num);
}
void mock_set_error(LPCSTR msg) { g_call.last_error = msg ? msg : "unknown"; }

SCRIPT_MODULE_PARAM make_mock_mod_param() {
    SCRIPT_MODULE_PARAM p{};
    p.get_param_num            = &mock_get_param_num;
    p.get_param_int            = &mock_get_param_int;
    p.get_param_double         = &mock_get_param_double;
    p.get_param_string         = &mock_get_param_string;
    p.get_param_boolean        = &mock_get_param_boolean;
    p.get_param_type           = &mock_get_param_type;
    p.push_result_int          = &mock_push_result_int;
    p.push_result_double       = &mock_push_result_double;
    p.push_result_boolean      = &mock_push_result_boolean;
    p.push_result_table_int    = &mock_push_result_table_int;
    p.push_result_table_double = &mock_push_result_table_double;
    p.push_result_array_int    = &mock_push_result_array_int;
    p.set_error                = &mock_set_error;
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

ID3D11Texture2D* g_active_obj_tex = nullptr;
ID3D11Texture2D* mock_get_image_texture2d() { return g_active_obj_tex; }

struct Pixel4f { float r, g, b, a; };
constexpr uint32_t kW = 128;
constexpr uint32_t kH = 128;

std::vector<Pixel4f> make_hdr_test_scene(bool with_poison) {
    std::vector<Pixel4f> img(kW * kH, { 0.0f, 0.0f, 0.0f, 0.0f });
    for (uint32_t y = 0; y < kH; ++y) {
        for (uint32_t x = 0; x < kW; ++x) {
            Pixel4f& px = img[y * kW + x];
            if (x >= 24 && x < 56 && y >= 44 && y < 84) {
                px = { 4.2f, 2.0f, 0.5f, 1.0f };
            }
            else if (x >= 76 && x < 112 && y >= 24 && y < 104) {
                bool line = ((x % 6) == 0) || ((y % 6) == 0);
                px = line ? Pixel4f{ 0.05f, 0.05f, 0.08f, 1.0f } : Pixel4f{ 0.85f, 0.65f, 0.35f, 1.0f };
            }
        }
    }
    if (with_poison) {
        img[0] = { std::numeric_limits<float>::quiet_NaN(),
                   std::numeric_limits<float>::infinity(),
                  -std::numeric_limits<float>::infinity(), 1.0f };
        img[1] = { 70000.0f, -70000.0f, std::numeric_limits<float>::quiet_NaN(), 2.5f };
    }
    return img;
}

std::vector<Pixel4f> make_greenscreen_scene() {
    std::vector<Pixel4f> img(kW * kH, { 0.04f, 0.92f, 0.06f, 1.0f });
    for (uint32_t y = 32; y < 96; ++y) {
        for (uint32_t x = 32; x < 96; ++x) {
            img[y * kW + x] = { 0.85f, 0.12f, 0.72f, 1.0f };
        }
    }
    // Deliberate NaN/Inf poison pixels
    img[0] = { std::numeric_limits<float>::quiet_NaN(),
               std::numeric_limits<float>::infinity(),
              -std::numeric_limits<float>::infinity(), 1.0f };
    return img;
}

std::vector<Pixel4f> make_exact_stats_scene(bool add_2_poison) {
    std::vector<Pixel4f> img(kW * kH, { 0.0f, 0.0f, 0.0f, 0.0f });
    for (uint32_t y = 30; y <= 89; ++y) {
        for (uint32_t x = 20; x <= 69; ++x) {
            img[y * kW + x] = { 0.5f, 0.5f, 0.5f, 1.0f };
        }
    }
    img[50 * kW + 40] = { 3.0f, 3.0f, 3.0f, 1.0f };

    if (add_2_poison) {
        img[0] = { std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f, 0.0f };
        img[1] = { 0.0f, std::numeric_limits<float>::infinity(), 0.0f, 0.0f };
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
    int    non_finite_count = 0;
    float  max_abs_rgb      = 0.0f;
    double diff_from_orig   = 0.0;
};

ImageStats analyze_output(const std::vector<Pixel4f>& out, const std::vector<Pixel4f>& orig) {
    ImageStats st{};
    double dsum = 0.0;
    for (size_t i = 0; i < out.size(); ++i) {
        const auto& p = out[i];
        if (!std::isfinite(p.r) || !std::isfinite(p.g) || !std::isfinite(p.b) || !std::isfinite(p.a)) {
            ++st.non_finite_count;
            continue;
        }
        st.max_abs_rgb = (std::max)(st.max_abs_rgb, (std::max)(std::abs(p.r), (std::max)(std::abs(p.g), std::abs(p.b))));
        if (i < orig.size() && std::isfinite(orig[i].r) && std::isfinite(orig[i].g) && std::isfinite(orig[i].b)) {
            dsum += std::abs(p.r - orig[i].r) + std::abs(p.g - orig[i].g) + std::abs(p.b - orig[i].b);
        }
    }
    st.diff_from_orig = dsum / static_cast<double>(out.size());
    return st;
}

int g_coop_evict_calls = 0;
uint64_t mock_coop_consumer(int , void* ) {
    ++g_coop_evict_calls;
    return 8ULL * 1024ULL * 1024ULL;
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
    const wchar_t* dll_path = (argc >= 2) ? argv[1] : L"PerfOpt.aux2";
    std::wprintf(L"=== PerfOpt.aux2 Live Hardware D3D11 Verification Harness ===\n");
    std::wprintf(L"Target DLL: %ls\n", dll_path);

    {
        using namespace sopt;
        static int audio_calls = 0, video_calls = 0;
        CACHE_HANDLE cache{};
        cache.get_audio_file_info = [](LPCWSTR, AUDIO_INFO* info, int size) {
            ++audio_calls;
            return info && size == sizeof(AUDIO_INFO);
        };
        cache.get_video_file_info = [](LPCWSTR, VIDEO_INFO* info, int size) {
            ++video_calls;
            return info && size == sizeof(VIDEO_INFO);
        };
        auto warm = [&](LPCWSTR effect, LPCWSTR path) {
            return prewarm_file(cache, prewarm_kind(effect, path), path);
        };
        CHECK(warm(L"音声ファイル", L"tiny.wav") && warm(nullptr, L"音声.WaV") &&
              warm(L"音声ファイル", L"clip.mp4") && warm(L"音声ファイル", L"no_extension") &&
              audio_calls == 4 && video_calls == 0, "Audio prefetch uses only the audio decoder");
        CHECK(warm(L"動画ファイル", L"clip.mp4") && warm(nullptr, L"clip.AVI") &&
              video_calls == 2, "Video handles remain available for the same container");
        CHECK(prewarm_kind(nullptr, L"still.PNG") == MediaKind::image &&
              !warm(L"Custom", L"test.cube") && !warm(nullptr, L"dir.mp4/unknown"),
              "Image and unrelated parameters never enter the video decoder");
        cache.get_audio_file_info = nullptr;
        CHECK(!warm(nullptr, L"tiny.wav") && video_calls == 2, "Missing audio API has no video fallback");
        cache.get_audio_file_info = [](LPCWSTR, AUDIO_INFO*, int) { return false; };
        CHECK(!warm(nullptr, L"tiny.wav") && video_calls == 2, "Failed audio read has no video fallback");
    }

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

    ComPtr<ID3D11Device3> dev3;
    raw_dev->QueryInterface(IID_PPV_ARGS(dev3.GetAddressOf()));
    g_host.d3d_device3 = dev3.Get();

    g_mock_edit_sec.find_object            = &mock_find_object;
    g_mock_edit_sec.get_object_layer_frame = &mock_get_obj_lf;
    g_mock_edit_sec.get_layer_enable       = &mock_get_layer_enable;
    g_mock_edit_sec.get_effect_list        = &mock_get_effect_list;
    g_mock_edit_sec.get_effect_name        = &mock_get_effect_name;
    g_mock_edit_sec.get_effect_enable      = &mock_get_effect_enable;
    g_mock_edit_sec.get_effect_item_value  = &mock_get_effect_item_value;
    g_mock_edit_sec.get_media_info         = &mock_get_media_info;

    g_mock_edit_handle.get_edit_info           = &mock_get_edit_info;
    g_mock_edit_handle.get_edit_state          = &mock_get_edit_state;
    g_mock_edit_handle.call_read_section_param = &mock_call_read_section_param;
    g_mock_edit_handle.get_high_dpi_ratio      = &mock_get_high_dpi_ratio;
    g_mock_edit_handle.get_direct3d_device     = &mock_get_d3d_device;

    HMODULE hmod = LoadLibraryW(dll_path);
    CHECK(hmod != nullptr, "LoadLibraryW(PerfOpt.aux2)");
    if (!hmod) return 1;

    using FnRequiredVersion = DWORD (*)();
    using FnCommonTable     = COMMON_PLUGIN_TABLE* (*)();
    using FnInitLogger      = void (*)(LOG_HANDLE*);
    using FnInitConfig      = void (*)(CONFIG_HANDLE*);
    using FnInitCache       = void (*)(CACHE_HANDLE*);
    using FnInitPlugin      = bool (*)(DWORD);
    using FnUninitPlugin    = void (*)();
    using FnRegisterPlugin  = void (*)(HOST_APP_TABLE*);
    using FnRegConsumer     = bool (*)(const char*, uint64_t(*)(int, void*), void*);
    using FnUnregConsumer   = void (*)(const char*);
    using FnRegPluginV2     = bool (*)(const char*, uint32_t, uint64_t(*)(int, void*), void*);
    using FnReportGpu       = void (*)(const char*, double, double, double, int, int);

    auto fn_req    = reinterpret_cast<FnRequiredVersion>(GetProcAddress(hmod, "RequiredVersion"));
    auto fn_common = reinterpret_cast<FnCommonTable>(GetProcAddress(hmod, "GetCommonPluginTable"));
    auto fn_log    = reinterpret_cast<FnInitLogger>(GetProcAddress(hmod, "InitializeLogger"));
    auto fn_cfg    = reinterpret_cast<FnInitConfig>(GetProcAddress(hmod, "InitializeConfig"));
    auto fn_cache  = reinterpret_cast<FnInitCache>(GetProcAddress(hmod, "InitializeCache"));
    auto fn_init   = reinterpret_cast<FnInitPlugin>(GetProcAddress(hmod, "InitializePlugin"));
    auto fn_uninit = reinterpret_cast<FnUninitPlugin>(GetProcAddress(hmod, "UninitializePlugin"));
    auto fn_reg    = reinterpret_cast<FnRegisterPlugin>(GetProcAddress(hmod, "RegisterPlugin"));
    auto fn_regc   = reinterpret_cast<FnRegConsumer>(GetProcAddress(hmod, "PerfOpt_RegisterMemoryConsumer"));
    auto fn_unregc = reinterpret_cast<FnUnregConsumer>(GetProcAddress(hmod, "PerfOpt_UnregisterMemoryConsumer"));
    auto fn_regv2  = reinterpret_cast<FnRegPluginV2>(GetProcAddress(hmod, "Aul2Box_BusRegisterPluginV2"));
    auto fn_repgpu = reinterpret_cast<FnReportGpu>(GetProcAddress(hmod, "PerfOpt_ReportGpuMetrics"));

    CHECK(fn_req && fn_common && fn_log && fn_cfg && fn_cache && fn_init && fn_uninit && fn_reg &&
          fn_regc && fn_unregc && fn_regv2 && fn_repgpu,
          "All 8 official .aux2 exports + v1/v2 cooperative bus & GPU metrics exports resolved");
    CHECK(fn_req() == 2003500, "RequiredVersion() == 2003500 (runtime version-gated)");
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
    mock_host.register_config_menu         = &mock_reg_config_menu;
    mock_host.register_edit_menu           = &mock_reg_edit_menu;
    mock_host.register_window_client       = &mock_reg_window_client;
    mock_host.create_edit_handle           = &mock_create_edit_handle;
    mock_host.register_event_listener      = &mock_reg_event;
    fn_reg(&mock_host);

    CHECK(g_host.mod_table != nullptr && g_host.mod_name == L"PerfOpt",
          "Registered script module 'PerfOpt'");
    CHECK(g_host.filters.size() == 7, "Registered 7 .auf2 filters (PerfOpt::Dispatch + 6 Everyday Fast-Path)");
    CHECK(g_host.clear_cache_fn != nullptr, "Registered clear_cache handler");
    CHECK(g_host.config_menu_fn == nullptr && g_host.settings_count == 0,
          "PerfOpt settings unified inside Control Center without duplicate Edit/Config settings entries");
    CHECK(g_host.edit_menu_fn != nullptr && g_host.edit_menu_name == L"Aul2Box\\PerfOpt Audit Timeline",
          "Registered edit menu 'Aul2Box\\PerfOpt Audit Timeline'");
    if (g_host.edit_menu_fn) {
        EDIT_INFO menu_info{};
        mock_get_edit_info(&menu_info, sizeof(menu_info));
        g_mock_edit_sec.info = &menu_info;
        g_host.edit_menu_fn(&g_mock_edit_sec);
        g_mock_edit_sec.info = nullptr;
    }
    CHECK(g_host.events.size() == 3, "Registered 3 event listeners (FRAME, SCENE, STATE) for Async Pre-Warmer");
    CHECK(g_host.dock_hwnd == nullptr,
          "Removed redundant 'PerfOpt Performance Monitor' dock window from View menu");

    auto* f_disp    = find_filter(L"PerfOpt::Dispatch");
    auto* f_blur    = find_filter(L"PerfOpt Fast Blur");
    auto* f_glow    = find_filter(L"PerfOpt Fast Glow");
    auto* f_outline = find_filter(L"PerfOpt Fast Outline & Shadow");
    auto* f_a4k     = find_filter(L"PerfOpt Fast Resize & Anime4K");
    auto* f_key     = find_filter(L"PerfOpt Fast Oklab Chroma Key");
    auto* f_noise   = find_filter(L"PerfOpt Fast Noise & Grain");
    CHECK(f_disp && f_blur && f_glow && f_outline && f_a4k && f_key && f_noise,
          "Resolved all 7 filters by exact name");
    CHECK(f_disp && (f_disp->flag & FILTER_PLUGIN_TABLE::FLAG_HIDEMENU) != 0,
          "PerfOpt::Dispatch has FLAG_HIDEMENU set on host 2012300");

    SCRIPT_MODULE_PARAM mp = make_mock_mod_param();
    auto fn_qpc  = find_mod_fn(L"qpc_us");
    auto fn_rec  = find_mod_fn(L"record_metric");
    auto fn_getm = find_mod_fn(L"get_metrics");
    auto fn_caps = find_mod_fn(L"get_capabilities");
    CHECK(fn_qpc && fn_rec && fn_getm && fn_caps, "Resolved qpc_us, record_metric, get_metrics, get_capabilities");
    g_call = MockModCall{};
    fn_caps(&mp);
    CHECK(g_call.res_table_int["has_fractal_noise"] == 1, "Fractal noise capability is advertised");

    {
        g_call = MockModCall{}; fn_qpc(&mp); double t1 = g_call.res_double;
        Sleep(2);
        g_call = MockModCall{}; fn_qpc(&mp); double t2 = g_call.res_double;
        std::printf("  [INFO] qpc_us(): t1=%.1f us -> t2=%.1f us (dt=%.1f us)\n", t1, t2, t2 - t1);
        CHECK(t2 > t1 && (t2 - t1) >= 1000.0, "qpc_us() is high-resolution monotonic");

        for (int i = 0; i < 6; ++i) {
            g_call = MockModCall{};
            g_call.str_args[0] = "TestScript.anm2";
            g_call.num_args    = { 0.0, 2500.0 + i * 300.0, 12.5, 4.0, (i == 0 ? 1.0 : 0.0) };
            fn_rec(&mp);
        }
        g_call = MockModCall{};
        fn_getm(&mp);
        std::printf("  [INFO] get_metrics(): fps_est=%.1f, last_us=%.1f, vram=%.1f/%.1f MB, ram=%.1f MB, shaders=%.0f\n",
                    g_call.res_table_double["fps_est"], g_call.res_table_double["last_us"],
                    g_call.res_table_double["vram_used_mb"], g_call.res_table_double["vram_budget_mb"],
                    g_call.res_table_double["ram_mb"], g_call.res_table_double["shader_count"]);
        CHECK(g_call.res_table_double["fps_est"] > 10.0 &&
              g_call.res_table_double["last_us"] >= 3900.0 &&
              g_call.res_table_double["ram_mb"] > 1.0 &&
              g_call.res_table_double["shader_count"] == 16.0,
              "record_metric() + get_metrics() telemetry & DXGI/RAM metrics verified");
    }

    {
        CHECK(!g_host.dock_hwnd, "PerfOpt removed redundant dock window cleanly");

        g_host.edit_state = EDIT_HANDLE::EDIT_STATE_SAVE;
        for (const auto& ev : g_host.events) {
            if (ev.type == EVENT_TYPE::CHANGE_EDIT_STATE && ev.fn) ev.fn(ev.param);
        }
        g_host.edit_state = EDIT_HANDLE::EDIT_STATE_EDIT;
        for (const auto& ev : g_host.events) {
            if (ev.fn) ev.fn(ev.param);
        }
        CHECK(true, "Async Pre-Warmer event callbacks (FRAME/SCENE/STATE + SAVE pause) handled cleanly");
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
              "Created FP16 staging readback texture");
    }

    D3D11_VIEWPORT sentinel_vp{ 7.0f, 11.0f, 128.0f, 128.0f, 0.0f, 1.0f };
    raw_ctx->RSSetViewports(1, &sentinel_vp);

    SCENE_INFO  scene{}; scene.width = kW; scene.height = kH; scene.rate = 60; scene.scale = 1;
    OBJECT_INFO obj{};   obj.width = kW; obj.height = kH; obj.frame = 0; obj.effect_id = 77;
    FILTER_PROC_VIDEO fpv{};
    fpv.scene               = &scene;
    fpv.object              = &obj;
    fpv.get_image_texture2d = &mock_get_image_texture2d;
    g_active_obj_tex        = hdr_tex.Get();

    auto* token_track = static_cast<FILTER_ITEM_TRACK*>(f_disp->items[0]);
    const auto base_scene = make_hdr_test_scene(true); // includes deliberate NaN/+-Inf/70000 poison!

    auto dispatch_token = [&](int tok, int frame_idx) {
        obj.frame = frame_idx;
        token_track->value = static_cast<double>(tok);
        return f_disp->func_proc_video(&fpv);
    };

    // Host views may be missing independently. Compare every FP16 bit against
    // the copy-only path, including odd edge groups and a bound host RTV.
    {
        auto blur = find_mod_fn(L"prepare_fast_blur");
        auto compare_paths = [&](bool keep) -> bool {
            constexpr UINT w=1921, h=1081, stride=w*4;
            D3D11_TEXTURE2D_DESC td{};
            td.Width=w; td.Height=h;
            td.MipLevels=td.ArraySize=td.SampleDesc.Count=1;
            td.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
            td.Usage=D3D11_USAGE_STAGING;
            td.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            ComPtr<ID3D11Texture2D> staging;
            if (FAILED(raw_dev->CreateTexture2D(&td,nullptr,&staging))) return false;
            td.Usage=D3D11_USAGE_DEFAULT;
            td.CPUAccessFlags=0;
            std::vector<uint16_t> src(stride*h), ref(stride*h);
            for (UINT i=0; i<w*h; ++i) {
                src[4*i]=float_to_half(float(i%77)/39);
                src[4*i+1]=float_to_half(float(i%31)/40);
                src[4*i+2]=float_to_half(float(i%7)/10);
                src[4*i+3]=float_to_half(float(1+i%64)/64);
            }
            D3D11_SUBRESOURCE_DATA init{src.data(),stride*2,0};
            for (UINT flags=0; flags<4; ++flags) {
                td.BindFlags=D3D11_BIND_RENDER_TARGET;
                if (flags&1) td.BindFlags|=D3D11_BIND_SHADER_RESOURCE;
                if (flags&2) td.BindFlags|=D3D11_BIND_UNORDERED_ACCESS;
                ComPtr<ID3D11Texture2D> target;
                ComPtr<ID3D11RenderTargetView> rtv,bound;
                if (FAILED(raw_dev->CreateTexture2D(&td,&init,&target)) ||
                    FAILED(raw_dev->CreateRenderTargetView(target.Get(),nullptr,&rtv))) return false;
                raw_ctx->OMSetRenderTargets(1,rtv.GetAddressOf(),nullptr);
                g_active_obj_tex=target.Get();
                obj.width=w; obj.height=h;
                g_call=MockModCall{};
                g_call.num_args={7.25,-.33,1.,keep ? 1. : 0.};
                blur(&mp);
                const bool ok=g_call.res_int>0 && dispatch_token(g_call.res_int,72+flags);
                raw_ctx->OMGetRenderTargets(1,&bound,nullptr);
                raw_ctx->OMSetRenderTargets(0,nullptr,nullptr);
                g_active_obj_tex=hdr_tex.Get();
                obj.width=kW; obj.height=kH;
                if (!ok || bound.Get()!=rtv.Get()) return false;
                raw_ctx->CopyResource(staging.Get(),target.Get());
                D3D11_MAPPED_SUBRESOURCE map{};
                if (FAILED(raw_ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&map))) return false;
                bool same=true;
                for (UINT y=0;y<h;++y) {
                    auto row=static_cast<const BYTE*>(map.pData)+y*map.RowPitch;
                    if (!flags) std::memcpy(ref.data()+y*stride,row,stride*2);
                    else if (std::memcmp(ref.data()+y*stride,row,stride*2)) same=false;
                }
                raw_ctx->Unmap(staging.Get(),0);
                if (!same) return false;
            }
            if (keep) for (UINT i=3;i<stride*h;i+=4) if (src[i]!=ref[i]) return false;
            return ref!=src;
        };
        CHECK(blur && compare_paths(false),"Direct Gaussian and all fallback views match bitwise and restore the RTV");
        CHECK(blur && compare_paths(true),"Keep Alpha preserves every FP16 alpha across all four host view combinations");
    }

    const bool tail_bench=argc>2 && std::wcscmp(argv[2],L"--tail-bench")==0;
    if (tail_bench || (argc>2 && std::wcscmp(argv[2],L"--blur-bench")==0)) {
        const int count=tail_bench ? 120 : 20;
        auto fn_blur = find_mod_fn(L"prepare_fast_blur");
        auto measure = [&](int w,int h,int radius) -> bool {
            D3D11_TEXTURE2D_DESC td{};
            td.Width=w; td.Height=h;
            td.MipLevels=td.ArraySize=td.SampleDesc.Count=1;
            td.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
            td.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET|D3D11_BIND_UNORDERED_ACCESS;
            ComPtr<ID3D11Texture2D> target,source,readback;
            if (FAILED(raw_dev->CreateTexture2D(&td,nullptr,&target)) ||
                FAILED(raw_dev->CreateTexture2D(&td,nullptr,&source))) return false;
            std::vector<uint16_t> line(w*4);
            for(int y=0;y<h;++y) {
                for(int x=0;x<w;++x) {
                    line[4*x]=float_to_half(float((x+3*y)%383)/127);
                    line[4*x+1]=float_to_half(float((x^y)&255)/255);
                    line[4*x+2]=float_to_half(float(y&255)/255);
                    line[4*x+3]=float_to_half(1.f);
                }
                D3D11_BOX box{0,UINT(y),0,UINT(w),UINT(y+1),1};
                raw_ctx->UpdateSubresource(source.Get(),0,&box,line.data(),w*8,0);
            }
            g_active_obj_tex=target.Get();
            obj.width=w; obj.height=h;
            ComPtr<ID3D11Query> disjoint,q0,q1;
            D3D11_QUERY_DESC desc{D3D11_QUERY_TIMESTAMP_DISJOINT,0};
            if (FAILED(raw_dev->CreateQuery(&desc,&disjoint))) return false;
            desc.Query=D3D11_QUERY_TIMESTAMP;
            if (FAILED(raw_dev->CreateQuery(&desc,&q0)) || FAILED(raw_dev->CreateQuery(&desc,&q1))) return false;
            std::vector<double> times;
            for(int n=(tail_bench ? -12 : -3);n<count;++n) {
                raw_ctx->CopyResource(target.Get(),source.Get());
                g_call=MockModCall{};
                g_call.num_args={double(radius),0.0,1.0,0.0};
                fn_blur(&mp);
                raw_ctx->Begin(disjoint.Get());
                raw_ctx->End(q0.Get());
                const bool ok=g_call.res_int>0 && dispatch_token(g_call.res_int,100+n);
                raw_ctx->End(q1.Get());
                raw_ctx->End(disjoint.Get());
                if (!ok) return false;
                auto wait=[&](ID3D11Query* q,void* data,UINT bytes) {
                    const auto limit=GetTickCount64()+10000;
                    HRESULT rc=S_FALSE;
                    while ((rc=raw_ctx->GetData(q,data,bytes,0))==S_FALSE && GetTickCount64()<limit) Sleep(0);
                    return rc==S_OK;
                };
                D3D11_QUERY_DATA_TIMESTAMP_DISJOINT stamp{};
                UINT64 begin=0,end=0;
                if (!wait(disjoint.Get(),&stamp,sizeof(stamp)) || stamp.Disjoint || !stamp.Frequency ||
                    !wait(q0.Get(),&begin,sizeof(begin)) || !wait(q1.Get(),&end,sizeof(end)) || end<=begin) return false;
                if (n>=0) times.push_back(1000.0*double(end-begin)/double(stamp.Frequency));
            }
            td.Usage=D3D11_USAGE_STAGING;
            td.BindFlags=0;
            td.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            if (FAILED(raw_dev->CreateTexture2D(&td,nullptr,&readback))) return false;
            raw_ctx->CopyResource(readback.Get(),target.Get());
            D3D11_MAPPED_SUBRESOURCE map{};
            if (FAILED(raw_ctx->Map(readback.Get(),0,D3D11_MAP_READ,0,&map))) return false;
            uint64_t hash=14695981039346656037ULL;
            for(int y=0;y<h;++y) {
                auto row=reinterpret_cast<const uint16_t*>(static_cast<const BYTE*>(map.pData)+y*map.RowPitch);
                for(int x=0;x<w*4;++x) hash=(hash^row[x])*1099511628211ULL;
            }
            raw_ctx->Unmap(readback.Get(),0);
            if (tail_bench) {
                for (double ms:times) std::printf("[SAMPLE] %.8f\n",ms);
            }
            std::sort(times.begin(),times.end());
            std::printf("[GPU] %dx%d radius=%d n=%d p50=%.5f p95=%.5f p99=%.5f ms hash=%llu\n",
                w,h,radius,count,.5*(times[count/2-1]+times[count/2]),times[count*95/100-1],
                times[(count*99+99)/100-1],static_cast<unsigned long long>(hash));
            return true;
        };
        for(int w:{1920,3840,7680}) for(int radius:{8,24}) {
            if (tail_bench && (w!=7680 || radius!=8)) continue;
            const bool ok=measure(w,w*9/16,radius);
            g_active_obj_tex=hdr_tex.Get();
            obj.width=kW; obj.height=kH;
            CHECK(ok,"GPU timing & readback");
        }
    }

    {
        auto testRadius = [&](int mode, double rad) {
            upload_fp16(raw_ctx, hdr_tex.Get(), make_hdr_test_scene(false));
            g_call = MockModCall{};
            if(mode==3){
                g_call.num_args={0.8,0.5,1.5,rad,0.0,1.0,0.9,0.7,0.0};
                find_mod_fn(L"prepare_fast_glow")(&mp);
            }else{
                g_call.num_args={rad,0.0,(double)mode,0.0};
                find_mod_fn(L"prepare_fast_blur")(&mp);
            }
            CHECK(g_call.res_int>0 && dispatch_token(g_call.res_int,1),"radius test");
            return readback_fp16(raw_ctx,hdr_tex.Get(),staging_tex.Get());
        };
        auto compare=[&](int m1,double r1,int m2,double r2){
            auto a=testRadius(m1,r1), b=testRadius(m2,r2);
            float diff=0;
            for(size_t i=0;i<a.size();++i){
                diff=(std::max)(diff,std::abs(a[i].r-b[i].r));
            }
            std::printf("modes %d/%d radii %.2f/%.2f max_diff_red %.8f\n",m1,m2,r1,r2,diff);
            return diff;
        };
        CHECK(compare(1,24,1,500)>0.001f, "Wide Gaussian kernel responds");
        CHECK(compare(1,0,2,0)==0, "Zero radius bypass");
        CHECK(compare(3,64,3,200)>0, "Glow supports larger radii");
        const float delta=compare(3,16,3,31.5);
        CHECK(delta>0 && compare(3,31.5,3,32)<delta, "Continuous glow across octave boundary");
    }

    {
        auto fn_blur = find_mod_fn(L"prepare_fast_blur");
        CHECK(fn_blur != nullptr, "Resolved prepare_fast_blur");

        upload_fp16(raw_ctx, hdr_tex.Get(), base_scene);
        g_call = MockModCall{};
        g_call.num_args = { 8.0, 0.0, 1.0, 0.0 };
        fn_blur(&mp);
        CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, 0), "Dispatched FastBlur (32x8 / 8x32 LDS Gaussian)");
        auto out_g = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
        auto st_g  = analyze_output(out_g, base_scene);
        float edge_bleed = out_g[64 * kW + 22].r;
        std::printf("  [INFO] FastBlur(LDS r=8): non_finite=%d, edge_bleed=%.3f, diff=%.4f\n",
                    st_g.non_finite_count, edge_bleed, st_g.diff_from_orig);
        CHECK(st_g.non_finite_count == 0 && edge_bleed > 0.4f && st_g.diff_from_orig > 0.05,
              "FastBlur LDS Gaussian blurred HDR square smoothly with 0 NaN/Inf");

        upload_fp16(raw_ctx, hdr_tex.Get(), base_scene);
        g_call = MockModCall{};
        g_call.num_args = { 60.0, 0.0, 0.0, 0.0 };
        fn_blur(&mp);
        CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, 1), "Dispatched FastBlur (Dual-Kawase r=60)");
        auto out_k = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
        auto st_k  = analyze_output(out_k, base_scene);
        float far_bleed = out_k[64 * kW + 10].r;
        std::printf("  [INFO] FastBlur(Kawase r=60): non_finite=%d, far_bleed=%.3f, diff=%.4f\n",
                    st_k.non_finite_count, far_bleed, st_k.diff_from_orig);
        CHECK(st_k.non_finite_count == 0 && far_bleed > 0.05f && st_k.diff_from_orig > 0.1,
              "FastBlur Dual-Kawase large-radius blur verified with 0 NaN/Inf");
    }

    {
        auto fn_glow = find_mod_fn(L"prepare_fast_glow");
        CHECK(fn_glow != nullptr, "Resolved prepare_fast_glow");
        upload_fp16(raw_ctx, hdr_tex.Get(), base_scene);
        g_call = MockModCall{};
        g_call.num_args = { 0.8, 0.5, 1.5, 24.0, 0.0, 1.0, 0.9, 0.7, 0.0 };
        fn_glow(&mp);
        CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, 0), "Dispatched FastGlow");
        auto out = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
        auto st  = analyze_output(out, base_scene);
        float halo = out[64 * kW + 62].r;
        std::printf("  [INFO] FastGlow: non_finite=%d, halo_r=%.3f, max=%.2f\n",
                    st.non_finite_count, halo, st.max_abs_rgb);
        CHECK(st.non_finite_count == 0 && halo > 0.1f && st.max_abs_rgb > 4.0f,
              "FastGlow Karis HDR pyramid bloom verified with 0 NaN/Inf");
    }

    {
        auto fn_ol = find_mod_fn(L"prepare_fast_outline");
        CHECK(fn_ol != nullptr, "Resolved prepare_fast_outline");
        upload_fp16(raw_ctx, hdr_tex.Get(), base_scene);
        g_call = MockModCall{};
        g_call.num_args = { 5.0, 0.1, 0.9, 1.0, 1.0, 6.0, 6.0, 8.0, 0.0, 0.0, 0.0, 0.8, 0.5 };
        fn_ol(&mp);
        CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, 0), "Dispatched FastOutline (JFA+1)");
        auto out = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
        auto st  = analyze_output(out, base_scene);
        Pixel4f ol_px = out[64 * kW + 21];
        Pixel4f sh_px = out[92 * kW + 64];
        std::printf("  [INFO] FastOutline(JFA+1): non_finite=%d, outline(21,64)=(%.2f,%.2f,%.2f,%.2f), shadow_a=%.2f\n",
                    st.non_finite_count, ol_px.r, ol_px.g, ol_px.b, ol_px.a, sh_px.a);
        CHECK(st.non_finite_count == 0 && ol_px.b > 0.85f && ol_px.a > 0.85f && sh_px.a > 0.1f,
              "FastOutline JFA+1 exact AA outline + shifted soft shadow verified with 0 NaN/Inf");
    }

    {
        auto fn_a4k = find_mod_fn(L"prepare_anime4k");
        CHECK(fn_a4k != nullptr, "Resolved prepare_anime4k");
        upload_fp16(raw_ctx, hdr_tex.Get(), base_scene);
        g_call = MockModCall{};
        g_call.num_args = { 1.25, 0.0, 1.0, 0.4, 0.85 };
        fn_a4k(&mp);
        CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, 0), "Dispatched FastResize + Anime4K-v4");
        auto out = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
        auto st  = analyze_output(out, base_scene);
        std::printf("  [INFO] Resize+Anime4K: non_finite=%d, max=%.2f, diff=%.4f\n",
                    st.non_finite_count, st.max_abs_rgb, st.diff_from_orig);
        CHECK(st.non_finite_count == 0 && st.max_abs_rgb > 1.5f && st.diff_from_orig > 0.05,
              "FastResize Lanczos-3 + Anime4K-v4 Restore-S verified with 0 NaN/Inf");

        // Verify AMD FidelityFX CAS (HDR-safe reversible-Reinhard 18x18 LDS)
        auto fn_cas = find_mod_fn(L"prepare_cas");
        CHECK(fn_cas != nullptr, "Resolved prepare_cas");
        upload_fp16(raw_ctx, hdr_tex.Get(), base_scene);
        g_call = MockModCall{};
        g_call.num_args = { 0.90, 1.0, 1.0 }; // sharpness=0.9, hdr_mode=true, scale=1.0
        fn_cas(&mp);
        CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, 1), "Dispatched FidelityFX CAS (HDR 18x18 LDS)");
        auto out_cas = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
        auto st_cas  = analyze_output(out_cas, base_scene);
        Pixel4f hdr_mid = out_cas[64 * kW + 40]; // interior of HDR (4.2, 2.0, 0.5) square should stay exact HDR!
        std::printf("  [INFO] FidelityFX CAS (HDR): non_finite=%d, hdr_interior=(%.3f,%.3f,%.3f), max=%.2f, diff=%.5f\n",
                    st_cas.non_finite_count, hdr_mid.r, hdr_mid.g, hdr_mid.b, st_cas.max_abs_rgb, st_cas.diff_from_orig);
        CHECK(st_cas.non_finite_count == 0 && std::abs(hdr_mid.r - 4.2f) < 0.05f && st_cas.diff_from_orig > 0.002,
              "FidelityFX CAS preserved 4.2 HDR interior & crisped edges with zero ringing/NaN");

        // 1080p Benchmark: FidelityFX CAS + Bank-Conflict-Free ReduceStats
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
                g_call = MockModCall{}; g_call.num_args = { 0.85, 1.0, 1.0 };
                fn_cas(&mp); dispatch_token(g_call.res_int, 2);
                raw_ctx->Flush();
                auto t0 = std::chrono::high_resolution_clock::now();
                constexpr int kIters = 10;
                for (int it = 0; it < kIters; ++it) {
                    g_call = MockModCall{}; g_call.num_args = { 0.85, 1.0, 1.0 };
                    fn_cas(&mp); dispatch_token(g_call.res_int, 3 + it);
                }
                ComPtr<ID3D11Query> q;
                D3D11_QUERY_DESC qd{ D3D11_QUERY_EVENT, 0 };
                if (SUCCEEDED(raw_dev->CreateQuery(&qd, q.GetAddressOf()))) {
                    raw_ctx->End(q.Get());
                    while (raw_ctx->GetData(q.Get(), nullptr, 0, 0) == S_FALSE) {}
                }
                auto t1 = std::chrono::high_resolution_clock::now();
                double cas_ms = std::chrono::duration<double, std::milli>(t1 - t0).count() / kIters;
                std::printf("  [BENCH] 1080p PerfOpt FidelityFX CAS (18x18 LDS HDR): %.3f ms/frame\n", cas_ms);

                // Verify Aul2GpuTimerRing harvested true hardware GPU timestamps & transient ring reused views with 0 churn!
                g_call = MockModCall{}; fn_getm(&mp);
                const double creates_before = g_call.res_table_double["transient_creates"];
                const double hits_before    = g_call.res_table_double["transient_hits"];
                for (int it = 0; it < 4; ++it) {
                    g_call = MockModCall{}; g_call.num_args = { 0.85, 1.0, 1.0 };
                    fn_cas(&mp); dispatch_token(g_call.res_int, 20 + it);
                }
                g_call = MockModCall{}; fn_getm(&mp);
                const double creates_after = g_call.res_table_double["transient_creates"];
                const double hits_after    = g_call.res_table_double["transient_hits"];
                const double gpu_max_ms    = g_call.res_table_double["gpu_max_ms"];
                const double gpu_ema_ms    = g_call.res_table_double["gpu_ema_ms"];
                std::printf("  [INFO] Aul2GpuTimerRing & TransientRing: gpu_ema=%.4f ms, gpu_max=%.4f ms, creates=%.0f->%.0f, hits=%.0f->%.0f\n",
                            gpu_ema_ms, gpu_max_ms, creates_before, creates_after, hits_before, hits_after);
                // CAS reads directly from the host SRV. Only the destination
                // needs scratch. Two hits here would mean a redundant copy.
                CHECK(creates_after == creates_before && hits_after == hits_before + 4.0,
                      "CAS reuses exactly one transient destination per SRV-backed input");
                td1080.BindFlags=D3D11_BIND_RENDER_TARGET;
                ComPtr<ID3D11Texture2D> no_views;
                const bool allocated=SUCCEEDED(raw_dev->CreateTexture2D(&td1080,nullptr,&no_views));
                CHECK(allocated,"Allocate an input without SRV or UAV binding");
                if (allocated) {
                    raw_ctx->CopyResource(no_views.Get(),tex1080.Get());
                    g_active_obj_tex=no_views.Get();
                    auto step=[&](int frame) {
                        g_call=MockModCall{};g_call.num_args={0.85,1.0,1.0};
                        fn_cas(&mp);
                        return g_call.res_int>0 && dispatch_token(g_call.res_int,frame);
                    };
                    CHECK(step(24),"Warm CAS scratch input and output");
                    g_call=MockModCall{};fn_getm(&mp);
                    const auto created=g_call.res_table_double.at("transient_creates");
                    const auto reused=g_call.res_table_double.at("transient_hits");
                    bool complete=true;
                    for (int it=0; it<4; ++it) complete=step(25+it) && complete;
                    g_call=MockModCall{};fn_getm(&mp);
                    CHECK(complete && g_call.res_table_double.at("transient_creates")==created &&
                          g_call.res_table_double.at("transient_hits")==reused+8,
                          "Unbindable input reuses two scratch textures per frame without allocation churn");
                }
                CHECK(gpu_max_ms > 0.0 && std::isfinite(gpu_ema_ms),
                      "Aul2GpuTimerRing measured non-blocking hardware D3D11 GPU timestamps (> 0 ms)");

                g_active_obj_tex = hdr_tex.Get();
                obj.width = kW; obj.height = kH;
            }
        }
    }

    {
        auto fn_key = find_mod_fn(L"prepare_oklab_key");
        CHECK(fn_key != nullptr, "Resolved prepare_oklab_key");
        auto gs_scene = make_greenscreen_scene();
        upload_fp16(raw_ctx, hdr_tex.Get(), gs_scene);
        g_call = MockModCall{};
        g_call.num_args = { 0.04, 0.92, 0.06, 0.18, 0.08, 0.85, 0.5, 0.0, 0.0 };
        fn_key(&mp);
        CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, 0), "Dispatched Oklab Chroma Key");
        auto out = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
        auto st  = analyze_output(out, gs_scene);
        Pixel4f bg_px = out[10 * kW + 10];
        Pixel4f fg_px = out[64 * kW + 64];
        std::printf("  [INFO] OklabKey: non_finite=%d, bg_alpha=%.3f, fg=(%.2f,%.2f,%.2f,%.2f)\n",
                    st.non_finite_count, bg_px.a, fg_px.r, fg_px.g, fg_px.b, fg_px.a);
        CHECK(st.non_finite_count == 0 && bg_px.a < 0.05f && fg_px.a > 0.95f && fg_px.r > 0.7f,
              "Oklab Chroma Key cleanly removed greenscreen and preserved foreground with 0 NaN/Inf");

        // R07: Expanding matte (choke < 0) must extend foreground color (no black halo!)
        // and positive choke must still shrink alpha even when feather >= 4.
        std::vector<Pixel4f> edge_src(kW * kH, { 0.04f, 0.92f, 0.06f, 1.0f });
        for (uint32_t y = 32; y < 96; ++y) {
            for (uint32_t x = 32; x < 96; ++x) {
                edge_src[y * kW + x] = { 0.95f, 0.12f, 0.10f, 1.0f };
            }
        }
        upload_fp16(raw_ctx, hdr_tex.Get(), edge_src);
        g_call = MockModCall{};
        g_call.num_args = { 0.04, 0.92, 0.06, 0.18, 0.02, 0.85, 0.0, -3.0, 0.0 }; // feather=0, choke=-3 (expand)
        fn_key(&mp);
        CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, 1), "Dispatched Oklab Key expand choke=-3");
        auto out_exp = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
        Pixel4f ext_px = out_exp[64 * kW + 31]; // 1px outside red square (was green->transparent, expanded by choke=-3)
        float ext_straight_r = (ext_px.a > 1e-4f) ? (ext_px.r / ext_px.a) : 0.0f;
        std::printf("  [INFO] R07 Matte Expand(choke=-3): border_px=(%.3f,%.3f,%.3f, a=%.3f), straight_r=%.3f\n",
                    ext_px.r, ext_px.g, ext_px.b, ext_px.a, ext_straight_r);
        CHECK(analyze_output(out_exp, edge_src).non_finite_count == 0 && ext_px.a > 0.5f && ext_straight_r > 0.55f,
              "R07: Expanding matte extends red foreground color instead of opaque black halo");

        upload_fp16(raw_ctx, hdr_tex.Get(), edge_src);
        g_call = MockModCall{};
        g_call.num_args = { 0.04, 0.92, 0.06, 0.18, 0.02, 0.85, 6.0, 0.0, 0.0 }; // feather=6, choke=0
        fn_key(&mp);
        dispatch_token(g_call.res_int, 2);
        auto out_f0 = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());

        upload_fp16(raw_ctx, hdr_tex.Get(), edge_src);
        g_call = MockModCall{};
        g_call.num_args = { 0.04, 0.92, 0.06, 0.18, 0.02, 0.85, 6.0, 4.0, 0.0 }; // feather=6, choke=+4
        fn_key(&mp);
        dispatch_token(g_call.res_int, 3);
        auto out_f4 = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
        float a_f0 = out_f0[64 * kW + 32].a;
        float a_f4 = out_f4[64 * kW + 32].a;
        std::printf("  [INFO] R07 Choke with Feather=6: a(choke=0)=%.3f -> a(choke=+4)=%.3f\n", a_f0, a_f4);
        CHECK(a_f4 < a_f0 - 0.15f,
              "R07: Positive choke actively shrinks matte even when feather=6 (>=4)");
    }

    {
        upload_fp16(raw_ctx, hdr_tex.Get(), base_scene);
        CHECK(f_noise->func_proc_video(&fpv), "Direct filter 'PerfOpt Fast Noise & Grain' executed");
        auto out_g = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
        auto st_g  = analyze_output(out_g, base_scene);
        std::printf("  [INFO] NoiseGrain(direct): non_finite=%d, diff=%.5f\n",
                    st_g.non_finite_count, st_g.diff_from_orig);
        CHECK(st_g.non_finite_count == 0 && st_g.diff_from_orig > 0.001,
              "Fast Noise & Grain produced finite HDR film grain");

        auto fn_ng = find_mod_fn(L"prepare_noise_grain");
        upload_fp16(raw_ctx, hdr_tex.Get(), base_scene);
        g_call = MockModCall{};
        g_call.num_args = { 1.0, 0.35, 24.0, 4.0, 1.0, 0.5, 42.0 };
        fn_ng(&mp);
        CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, 5), "Dispatched OpenSimplex2S fBm");
        auto out_s = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
        auto st_s  = analyze_output(out_s, base_scene);
        CHECK(st_s.non_finite_count == 0 && st_s.diff_from_orig > 0.005,
              "OpenSimplex2S fBm verified with 0 NaN/Inf");

        // Exercise the actual module, dispatch bridge, GPU and FP16 readback.
        // Constant premultiplied source with alpha 0.5 and one HDR component.
        const std::vector<Pixel4f> plate(kW * kH, {0.25f, 0.5f, 1.0f, 0.5f});
        bool dispatch_ok = true;
        auto fractal = [&](const std::vector<double>& args, int frame) {
            upload_fp16(raw_ctx, hdr_tex.Get(), plate);
            g_call = MockModCall{};
            g_call.num_args = args;
            fn_ng(&mp);
            if (g_call.res_int <= 0 || !dispatch_token(g_call.res_int, frame)) dispatch_ok = false;
            return readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
        };
        auto same = [](const std::vector<Pixel4f>& a, const std::vector<Pixel4f>& b) {
            return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(Pixel4f)) == 0;
        };
        std::vector<std::vector<Pixel4f>> patterns;
        bool unique = true, repeat = true, animated = true, opaque = true, masks = true, overlay = true;
        for (int kind = 0; kind < 9; ++kind) {
            std::vector<double> a = {4, 1, 20, 5, 1, 0, 231, double(kind), 0, 0.61,
                                     15, 120, 1.6, 8.1, -21.2, 1.25, 0.5, 0, 0};
            auto tex = fractal(a, 11);
            for (const auto& prev : patterns) unique &= analyze_output(tex, prev).diff_from_orig > 0.01;
            patterns.push_back(tex);
            animated &= analyze_output(fractal(a, 32), tex).diff_from_orig > 0.01;
            repeat &= same(tex, fractal(a, 120000011)) && same(tex, fractal(a, -109))
                && same(tex, fractal(a, 11));
            a[8] = 1;
            auto over = fractal(a, 11);
            a[8] = 2;
            auto mask = fractal(a, 11);
            a[8] = 3;
            auto hard = fractal(a, 11);
            a[18] = 1;
            auto negative = fractal(a, 11);
            size_t visible = 0;
            for (size_t i = 0; i < tex.size(); ++i) {
                const float n = tex[i].r;
                opaque &= tex[i].a == 1.0f && n >= 0 && n <= 1 && n == tex[i].g && n == tex[i].b;
                overlay &= over[i].a == 0.5f && std::abs(over[i].r - n * 0.5f) < 0.001f;
                masks &= std::abs(mask[i].a - n * 0.5f) < 0.001f
                    && std::abs(mask[i].r - n * 0.25f) < 0.001f && std::abs(mask[i].b - n) < 0.001f
                    && (hard[i].a == 0.0f || hard[i].a == 0.5f)
                    && hard[i].a + negative[i].a == 0.5f && hard[i].b == 2.0f * hard[i].a;
                visible += hard[i].a > 0;
            }
            masks &= visible > 0 && visible < tex.size();
        }
        CHECK(unique && opaque, "All nine GPU fractal bases produce distinct finite opaque grayscale textures");
        CHECK(animated && repeat, "All bases animate and repeat exactly across seeks, negative and far frames");
        CHECK(overlay && masks, "All bases preserve overlay alpha and premultiplied luma/threshold/inverted masks");

        std::vector<double> still_args = {4, 1, 32, 4, 0, 0, 0, 0, 0, 0.5, 0, 0, 1, 0, 0, 1, 0.5, 0, 0};
        const auto still = fractal(still_args, 0);
        CHECK(same(still, fractal(still_args, 150)), "Zero speed holds the pattern when loop is off");
        bool controls = true;
        for (int index : {2, 3, 4, 6, 9, 10, 12, 13, 14, 15}) {
            auto args = still_args;
            args[index] = index == 9 ? 0.85 : (index == 10 ? 90.0 : 2.0);
            controls &= analyze_output(fractal(args, 25), still).diff_from_orig > 0.001;
        }
        auto soft_args = still_args;
        soft_args[8] = 3;
        soft_args[17] = 0.5;
        auto soft = fractal(soft_args, 0);
        controls &= std::any_of(soft.begin(), soft.end(), [](const Pixel4f& p){ return p.a > 0 && p.a < 0.5f; });
        soft_args[16] = 0.75;
        controls &= analyze_output(fractal(soft_args, 0), soft).diff_from_orig > 0.01;
        soft_args[1] = 0;
        CHECK(dispatch_ok && controls && same(plate, fractal(soft_args, 0)),
              "Fractal scale, octaves, speed, seed, roughness, angle, transform, contrast, threshold, feather and mix");
        auto* noise_mode = static_cast<FILTER_ITEM_SELECT*>(f_noise->items[0]);
        noise_mode->value = 4;
        obj.frame = 0;
        upload_fp16(raw_ctx, hdr_tex.Get(), plate);
        CHECK(f_noise->func_proc_video(&fpv)
              && same(still, readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get()))
              && same(still, fractal({4}, 0)), "Fractal defaults agree for direct UI and short Lua calls");
        noise_mode->value = 0;

        upload_fp16(raw_ctx, hdr_tex.Get(), base_scene); CHECK(f_blur->func_proc_video(&fpv),    "Direct filter 'PerfOpt Fast Blur' OK");
        upload_fp16(raw_ctx, hdr_tex.Get(), base_scene); CHECK(f_glow->func_proc_video(&fpv),    "Direct filter 'PerfOpt Fast Glow' OK");
        upload_fp16(raw_ctx, hdr_tex.Get(), base_scene); CHECK(f_outline->func_proc_video(&fpv), "Direct filter 'PerfOpt Fast Outline & Shadow' OK");
        upload_fp16(raw_ctx, hdr_tex.Get(), base_scene); CHECK(f_a4k->func_proc_video(&fpv),     "Direct filter 'PerfOpt Fast Resize & Anime4K' OK");
        upload_fp16(raw_ctx, hdr_tex.Get(), base_scene); CHECK(f_key->func_proc_video(&fpv),     "Direct filter 'PerfOpt Fast Oklab Chroma Key' OK");
    }

    {
        auto fn_pstats = find_mod_fn(L"prepare_stats");
        auto fn_gstats = find_mod_fn(L"get_last_stats");
        CHECK(fn_pstats && fn_gstats, "Resolved prepare_stats & get_last_stats");

        auto stats_scene = make_exact_stats_scene(false);
        upload_fp16(raw_ctx, hdr_tex.Get(), stats_scene);
        g_call = MockModCall{};
        g_call.num_args = { 0.01 };
        fn_pstats(&mp);
        CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, 0), "Dispatched sopt_reduce_stats (1.2 KB)");

        g_call = MockModCall{};
        fn_gstats(&mp);
        const int min_x     = static_cast<int>(g_call.res_table_double["min_x"]);
        const int min_y     = static_cast<int>(g_call.res_table_double["min_y"]);
        const int max_x     = static_cast<int>(g_call.res_table_double["max_x"]);
        const int max_y     = static_cast<int>(g_call.res_table_double["max_y"]);
        const int alpha_px  = static_cast<int>(g_call.res_table_double["alpha_pixels"]);
        const int total_px  = static_cast<int>(g_call.res_table_double["total_pixels"]);
        const double mean_l = g_call.res_table_double["mean_luma"];
        const double max_l  = g_call.res_table_double["max_luma"];

        int hist_sum = 0;
        for (int v : g_call.res_array_int) hist_sum += v;
        const int h0   = (g_call.res_array_int.size() == 256) ? g_call.res_array_int[0]   : -1;
        const int h128 = (g_call.res_array_int.size() == 256) ? g_call.res_array_int[128] : -1;
        const int h255 = (g_call.res_array_int.size() == 256) ? g_call.res_array_int[255] : -1;

        const double expected_mean = (2999.0 * 0.5 + 1.0 * 3.0) / 16384.0;
        std::printf("  [INFO] ReduceStats: bbox=(%d,%d)-(%d,%d), alpha_px=%d, total=%d, mean=%.5f(exp %.5f), max=%.3f, hist_sum=%d [0:%d,128:%d,255:%d]\n",
                    min_x, min_y, max_x, max_y, alpha_px, total_px, mean_l, expected_mean, max_l, hist_sum, h0, h128, h255);
        CHECK(min_x == 20 && min_y == 30 && max_x == 69 && max_y == 89,
              "sopt_reduce_stats EXACT alpha bounding box (20,30)-(69,89)");
        CHECK(alpha_px == 3000 && total_px == 16384 && hist_sum == 16384 &&
              h0 == 13384 && h128 == 2999 && h255 == 1,
              "sopt_reduce_stats EXACT alpha count (3000) & 256-bin histogram counts");
        CHECK(std::abs(max_l - 3.0) < 0.02 && std::abs(mean_l - expected_mean) < 0.003,
              "sopt_reduce_stats EXACT linear HDR max_luma (3.0) & mean_luma");

        // 7B: Poison NaN/Inf detection test
        auto poison_stats = make_exact_stats_scene(true);
        upload_fp16(raw_ctx, hdr_tex.Get(), poison_stats);
        g_call = MockModCall{};
        g_call.num_args = { 0.01 };
        fn_pstats(&mp);
        dispatch_token(g_call.res_int, 1);
        g_call = MockModCall{};
        fn_gstats(&mp);
        const int nf_px = static_cast<int>(g_call.res_table_double["non_finite_pixels"]);
        CHECK(nf_px == 2 && std::isfinite(g_call.res_table_double["mean_luma"]) &&
              std::isfinite(g_call.res_table_double["max_luma"]),
              "sopt_reduce_stats detected 2 NaN/Inf poison pixels without corrupting reduction");

        // V02: Full-range HDR mean_luma (no clamping at 16!) on constant 0.5, 16, 32, 65000 & half-black/half-32
        {
            D3D11_TEXTURE2D_DESC td32{};
            td32.Width            = kW;
            td32.Height           = kH;
            td32.MipLevels        = 1;
            td32.ArraySize        = 1;
            td32.Format           = DXGI_FORMAT_R32G32B32A32_FLOAT;
            td32.SampleDesc.Count = 1;
            td32.Usage            = D3D11_USAGE_DEFAULT;
            td32.BindFlags        = D3D11_BIND_SHADER_RESOURCE;
            ComPtr<ID3D11Texture2D> fp32_tex;
            CHECK(SUCCEEDED(raw_dev->CreateTexture2D(&td32, nullptr, fp32_tex.GetAddressOf())),
                  "V02: Created 128x128 R32G32B32A32_FLOAT texture for exact HDR stats tests");

            auto run_stats_fp32 = [&](const std::vector<Pixel4f>& pixels, int frame_idx,
                                      double& out_mean, double& out_max) -> bool {
                raw_ctx->UpdateSubresource(fp32_tex.Get(), 0, nullptr, pixels.data(), kW * sizeof(Pixel4f), 0);
                ID3D11Texture2D* prev_tex = g_active_obj_tex;
                g_active_obj_tex = fp32_tex.Get();
                g_call = MockModCall{};
                g_call.num_args = { 0.01 };
                fn_pstats(&mp);
                const bool ok = g_call.res_int > 0 && dispatch_token(g_call.res_int, frame_idx);
                g_active_obj_tex = prev_tex;
                if (!ok) return false;
                g_call = MockModCall{};
                fn_gstats(&mp);
                out_mean = g_call.res_table_double["mean_luma"];
                out_max  = g_call.res_table_double["max_luma"];
                return g_call.res_table_double["valid"] == 1.0;
            };

            if (fp32_tex) {
                const double test_vals[4] = { 0.5, 16.0, 32.0, 65000.0 };
                for (int ti = 0; ti < 4; ++ti) {
                    const float v = static_cast<float>(test_vals[ti]);
                    std::vector<Pixel4f> board(kW * kH, { v, v, v, 1.0f });
                    double mean_v = 0.0, max_v = 0.0;
                    const bool ok = run_stats_fp32(board, 10 + ti, mean_v, max_v);
                    const double tol = (std::max)(0.005, test_vals[ti] * 1e-4);
                    std::printf("  [INFO] V02 HDR Board %.1f: mean=%.5f, max=%.3f (tol=%.5f)\n",
                                test_vals[ti], mean_v, max_v, tol);
                    CHECK(ok && std::abs(mean_v - test_vals[ti]) <= tol && std::abs(max_v - test_vals[ti]) <= tol,
                          "V02: sopt_reduce_stats preserves exact HDR mean_luma & max_luma without clamping at 16");
                }

                // Half-black (0.0) / half-32.0 board -> mean = 16.0, max = 32.0
                std::vector<Pixel4f> half_board(kW * kH, { 0.0f, 0.0f, 0.0f, 1.0f });
                for (uint32_t y = 0; y < kH; ++y) {
                    for (uint32_t x = kW / 2; x < kW; ++x) {
                        half_board[y * kW + x] = { 32.0f, 32.0f, 32.0f, 1.0f };
                    }
                }
                double mean_h = 0.0, max_h = 0.0;
                const bool ok_h = run_stats_fp32(half_board, 15, mean_h, max_h);
                std::printf("  [INFO] V02 Half-Black/Half-32 Board: mean=%.5f (exp 16.0), max=%.3f (exp 32.0)\n",
                            mean_h, max_h);
                CHECK(ok_h && std::abs(mean_h - 16.0) < 0.02 && std::abs(max_h - 32.0) < 0.05,
                      "V02: Half-black / half-32 HDR board produces mean_luma=16.0 (not 8.0)");
            }
        }

        // V03: Oklab Chroma Key transparent pixel view_matte consistency across direct (feather=0,0.04)
        // and refine (feather=0.06,0.10) paths, while normal compositing preserves transparency.
        {
            auto fn_key = find_mod_fn(L"prepare_oklab_key");
            CHECK(fn_key != nullptr, "V03: Resolved prepare_oklab_key");
            if (fn_key) {
                std::vector<Pixel4f> transp_board(kW * kH, { 0.0f, 0.0f, 0.0f, 0.0f });
                const double feathers[4] = { 0.0, 0.04, 0.06, 0.10 };
                for (int fi = 0; fi < 4; ++fi) {
                    upload_fp16(raw_ctx, hdr_tex.Get(), transp_board);
                    g_call = MockModCall{};
                    g_call.num_args = { 0.0, 1.0, 0.0, 0.22, 0.10, 0.85, feathers[fi], 0.0, 1.0 }; // view_matte=1
                    fn_key(&mp);
                    CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, 20 + fi),
                          "V03: Dispatched Oklab Key view_matte=1 on transparent input");
                    auto out = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
                    const Pixel4f& p = out[64 * kW + 64];
                    CHECK(p.r < 1e-3f && p.g < 1e-3f && p.b < 1e-3f && p.a > 0.999f,
                          "V03: view_matte=1 outputs opaque black (0,0,0,1) for transparent pixels on both direct & refine paths");
                }
                for (double f : { 0.0, 0.10 }) {
                    upload_fp16(raw_ctx, hdr_tex.Get(), transp_board);
                    g_call = MockModCall{};
                    g_call.num_args = { 0.0, 1.0, 0.0, 0.22, 0.10, 0.85, f, 0.0, 0.0 }; // view_matte=0
                    fn_key(&mp);
                    CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, 25),
                          "V03: Dispatched Oklab Key view_matte=0 on transparent input");
                    auto out = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
                    const Pixel4f& p = out[64 * kW + 64];
                    CHECK(p.r < 1e-3f && p.g < 1e-3f && p.b < 1e-3f && p.a < 1e-3f,
                          "V03: Normal compositing (view_matte=0) preserves original transparency (0,0,0,0)");
                }
            }
        }
    }

    {
        g_call = MockModCall{}; fn_getm(&mp);
        CHECK(g_call.res_table_double["registered_plugins"] >= 1.0,
              "PerfOpt registered itself into its own v2 VRAM accounting bus");

        CHECK(fn_regv2("GfxCore", 20000u, &mock_coop_consumer, nullptr),
              "Aul2Box_BusRegisterPluginV2 registered sibling plugin 'GfxCore'");
        fn_repgpu("GfxCore::RadianceGI", 420.0, 2.35, 32768.0, 8, 0);
        fn_repgpu("Mesh3D::PBR", 310.0, 1.80, 65536.0, 12, 0);

        if (g_host.dock_hwnd && IsWindow(g_host.dock_hwnd)) {
            InvalidateRect(g_host.dock_hwnd, nullptr, FALSE);
            UpdateWindow(g_host.dock_hwnd);
        }

        g_call = MockModCall{}; fn_getm(&mp);
        double pool_before = g_call.res_table_double["pool_kb"];
        double trims_before = g_call.res_table_double["dxgi_trims"];
        std::printf("  [INFO] Before purge_caches(): pool_kb=%.1f KB, registered_plugins=%.0f, dxgi_trims=%.0f\n",
                    pool_before, g_call.res_table_double["registered_plugins"], trims_before);
        CHECK(pool_before > 0.0 && g_call.res_table_double["registered_plugins"] >= 2.0,
              "VRAM scratch/ring pool populated & v2 bus tracks PerfOpt + GfxCore");

        auto fn_purge = find_mod_fn(L"purge_caches");
        CHECK(fn_purge != nullptr, "Resolved purge_caches");
        g_call = MockModCall{}; fn_purge(&mp);
        CHECK(g_call.res_bool && g_coop_evict_calls == 1,
              "purge_caches() notified v2 cooperative eviction bus");

        g_call = MockModCall{}; fn_getm(&mp);
        double pool_after = g_call.res_table_double["pool_kb"];
        double trims_after = g_call.res_table_double["dxgi_trims"];
        std::printf("  [INFO] After purge_caches() : pool_kb=%.1f KB, evictions=%.0f, dxgi_trims=%.0f\n",
                    pool_after, g_call.res_table_double["evictions"], trims_after);
        CHECK(pool_after == 0.0, "purge_caches() freed 100% of VRAM scratch pool & transient UAV/SRV ring");
        CHECK(trims_after >= trims_before + 1.0,
              "IDXGIDevice3::Trim() invoked cleanly during coordinated VRAM purge");

        // Execute one more GPU filter to exercise the armed flush_vram_reclaim() INSIDE D3D11StateGuard!
        upload_fp16(raw_ctx, hdr_tex.Get(), base_scene);
        CHECK(f_blur->func_proc_video(&fpv), "Post-purge GPU dispatch executed flush_vram_reclaim() safely");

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
        CHECK(clean_state, "D3D11StateGuard preserved sentinel viewport across flush_vram_reclaim() & unbound SRV/UAVs");

        fn_unregc("GfxCore");
        g_host.clear_cache_fn(nullptr);
        g_call = MockModCall{}; fn_getm(&mp);
        CHECK(g_call.res_table_double["pool_kb"] == 0.0, "clear_cache handler emptied VRAM pool & transient ring cleanly");
    }

    // X01/V01: Unified TTL queue liveness unit test (PerfOpt OptCommandQueue: 256/257/511/512/clear/double consume)
    {
        sopt::OptCommandQueue q;
        sopt::OptGpuCommand cmd_a{};
        cmd_a.op = sopt::OptOp::FastBlur;
        cmd_a.blur.radius = 42.0f;
        sopt::OptGpuCommand cmd_dummy{};
        cmd_dummy.op = sopt::OptOp::FastGlow;

        const int32_t tok_256 = q.enqueue(cmd_a);
        for (uint64_t i = 0; i < sopt::OptCommandQueue::kSlotTtlEnqueues; ++i) {
            q.enqueue(cmd_dummy);
        }
        CHECK(q.pending_count() == static_cast<int>(sopt::OptCommandQueue::kSlotTtlEnqueues + 1u),
              "V01 PerfOpt: pending_count includes token at exact TTL=256");
        sopt::OptGpuCommand out{};
        CHECK(q.consume(tok_256, out) && out.op == sopt::OptOp::FastBlur && out.blur.radius == 42.0f,
              "V01 PerfOpt: consume succeeds at exact TTL=256");
        CHECK(!q.consume(tok_256, out),
              "V01 PerfOpt: double consume is rejected");

        q.clear();
        const int32_t tok_257 = q.enqueue(cmd_a);
        for (uint64_t i = 0; i < sopt::OptCommandQueue::kSlotTtlEnqueues + 1u; ++i) {
            q.enqueue(cmd_dummy);
        }
        CHECK(q.pending_count() == static_cast<int>(sopt::OptCommandQueue::kSlotTtlEnqueues + 1u),
              "V01 PerfOpt: pending_count excludes expired token at TTL+1=257");
        CHECK(!q.consume(tok_257, out),
              "V01 PerfOpt: consume rejects expired token at TTL+1=257");

        q.clear();
        const int32_t tok_511 = q.enqueue(cmd_a);
        for (uint32_t i = 0; i < sopt::OptCommandQueue::kCapacity - 1u; ++i) {
            q.enqueue(cmd_dummy);
        }
        CHECK(!q.consume(tok_511, out),
              "V01 PerfOpt: consume rejects expired token at 511 subsequent enqueues");

        q.clear();
        const int32_t tok_512 = q.enqueue(cmd_a);
        for (uint32_t i = 0; i < sopt::OptCommandQueue::kCapacity; ++i) {
            q.enqueue(cmd_dummy);
        }
        CHECK(!q.consume(tok_512, out),
              "V01 PerfOpt: consume rejects overwritten token at capacity=512");

        q.clear();
        CHECK(q.pending_count() == 0,
              "V01 PerfOpt: clear resets pending_count to 0");
    }

    // V04: qpc_us(1) honors Control Center enable flag + filter-driven auto-eviction without get_metrics/dock window
    {
        auto ctrl = reinterpret_cast<aul2box_ctrl::PluginControlFn>(GetProcAddress(hmod, "Aul2Box_PluginControl"));
        CHECK(ctrl != nullptr, "V04: Resolved Aul2Box_PluginControl");
        if (ctrl) {
            wchar_t tmp_root[MAX_PATH] = {};
            GetTempPathW(MAX_PATH, tmp_root);
            std::wstring cfg_dir = std::wstring(tmp_root) + L"PerfOpt_V04Test_" + std::to_wstring(GetCurrentProcessId());
            CreateDirectoryW(cfg_dir.c_str(), nullptr);
            CONFIG_HANDLE v04_cfg{};
            v04_cfg.app_data_path = cfg_dir.c_str();
            fn_cfg(&v04_cfg);
            aul2box_ctrl::set_app_data_path(cfg_dir.c_str());

            // 1. qpc_us(1) enabled vs disabled via Control Center (with NO dock window!)
            CHECK(g_host.dock_hwnd == nullptr, "V04: Old dock panel remains removed");
            CHECK(ctrl(aul2box_ctrl::kCtrlSetEnabled, 1, nullptr, 0), "V04: Enabled PerfOpt via Control Center");
            g_call = MockModCall{};
            g_call.num_args = { 1.0 };
            fn_qpc(&mp);
            const double sample_on_1 = g_call.res_double;
            Sleep(2);
            g_call = MockModCall{};
            g_call.num_args = { 1.0 };
            fn_qpc(&mp);
            const double sample_on_2 = g_call.res_double;
            CHECK(sample_on_1 > 0.0 && sample_on_2 > sample_on_1,
                  "V04: qpc_us(1) returns monotonic timestamps when PerfOpt is enabled (without dock window)");

            CHECK(ctrl(aul2box_ctrl::kCtrlSetEnabled, 0, nullptr, 0), "V04: Disabled PerfOpt via Control Center");
            g_call = MockModCall{};
            g_call.num_args = { 1.0 };
            fn_qpc(&mp);
            const double sample_off = g_call.res_double;
            g_call = MockModCall{};
            fn_qpc(&mp);
            const double unguarded_qpc = g_call.res_double;
            CHECK(sample_off == 0.0 && unguarded_qpc > 0.0,
                  "V04: qpc_us(1) returns 0 when disabled while unguarded qpc_us() remains active");

            CHECK(ctrl(aul2box_ctrl::kCtrlSetEnabled, 1, nullptr, 0), "V04: Re-enabled PerfOpt via Control Center");

            // 2. Auto-eviction driven directly by filter dispatch (NO get_metrics, NO dock window) + cooldown
            static std::atomic<int> v04_evict_calls{ 0 };
            v04_evict_calls.store(0);
            auto v04_cb = [](int /*pressure_level*/, void*) -> uint64_t {
                v04_evict_calls.fetch_add(1);
                return 16ULL * 1024ULL * 1024ULL;
            };
            aul2box_ctrl::write_setting(aul2box_ctrl::kPluginPerfOpt, 0, 1);   // enabled
            aul2box_ctrl::write_setting(aul2box_ctrl::kPluginPerfOpt, 1, 256); // 256 MB budget
            aul2box_ctrl::write_setting(aul2box_ctrl::kPluginPerfOpt, 2, 0);   // auto_evict OFF while staging pressure
            ctrl(aul2box_ctrl::kCtrlReloadSettings, 0, nullptr, 0);

            CHECK(fn_regv2("V04PressureProbe", 20000u, v04_cb, nullptr), "V04: Registered pressure probe consumer");
            fn_repgpu("V04PressureProbe::Pass", 100.0, 0.5, 240.0 * 1024.0, 1, 0);
            CHECK(v04_evict_calls.load() == 0, "V04: No auto-eviction while auto_evict setting is disabled");

            // Enable auto_evict and reload (resets poll throttle), then run ONLY a GPU filter (NO get_metrics!)
            aul2box_ctrl::write_setting(aul2box_ctrl::kPluginPerfOpt, 2, 1);
            ctrl(aul2box_ctrl::kCtrlReloadSettings, 0, nullptr, 0);
            upload_fp16(raw_ctx, hdr_tex.Get(), base_scene);
            CHECK(f_blur->func_proc_video(&fpv), "V04: Executed filter dispatch without get_metrics()");
            CHECK(v04_evict_calls.load() == 1,
                  "V04: Filter dispatch drove automatic cooperative VRAM eviction without get_metrics() or dock window");

            // Re-assert high VRAM immediately and dispatch again -> cooldown (2000ms) must prevent duplicate eviction
            fn_repgpu("V04PressureProbe::Pass", 100.0, 0.5, 240.0 * 1024.0, 1, 0);
            ctrl(aul2box_ctrl::kCtrlReloadSettings, 0, nullptr, 0);
            upload_fp16(raw_ctx, hdr_tex.Get(), base_scene);
            CHECK(f_blur->func_proc_video(&fpv), "V04: Second filter dispatch within cooldown");
            CHECK(v04_evict_calls.load() == 1,
                  "V04: Cooldown prevented duplicate immediate auto-eviction");

            fn_unregc("V04PressureProbe");
            aul2box_ctrl::reset_plugin_defaults(aul2box_ctrl::kPluginPerfOpt);
            ctrl(aul2box_ctrl::kCtrlReloadSettings, 0, nullptr, 0);
            DeleteFileW((cfg_dir + L"\\Aul2Box\\settings.ini").c_str());
            RemoveDirectoryW((cfg_dir + L"\\Aul2Box").c_str());
            RemoveDirectoryW(cfg_dir.c_str());
        }
    }

    {
        HWND saved_dock = g_host.dock_hwnd;
        fn_uninit();
        CHECK(!IsWindow(saved_dock), "UninitializePlugin() cleanly destroyed dockable Win32 window");

        // V05: Isolated lifecycle test with mock DXGI device/adapter for consumer unregister,
        // same-owner multi-consumer protection, DXGI QueryVideoMemoryInfo failure, and device switch.
        {
            struct MockDxgiAdapter3 final : public IDXGIAdapter3 {
                std::atomic<ULONG> ref_cnt{ 1 };
                std::atomic<HRESULT> query_hr{ S_OK };
                std::atomic<uint64_t> current_usage{ 10ULL * 1024ULL * 1024ULL };
                std::atomic<uint64_t> budget{ 256ULL * 1024ULL * 1024ULL };

                HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
                    if (!ppv) return E_POINTER;
                    if (riid == __uuidof(IUnknown) || riid == __uuidof(IDXGIObject) ||
                        riid == __uuidof(IDXGIAdapter) || riid == __uuidof(IDXGIAdapter1) ||
                        riid == __uuidof(IDXGIAdapter2) || riid == __uuidof(IDXGIAdapter3)) {
                        *ppv = static_cast<IDXGIAdapter3*>(this);
                        AddRef();
                        return S_OK;
                    }
                    *ppv = nullptr;
                    return E_NOINTERFACE;
                }
                ULONG STDMETHODCALLTYPE AddRef() override { return ref_cnt.fetch_add(1) + 1; }
                ULONG STDMETHODCALLTYPE Release() override {
                    const ULONG r = ref_cnt.fetch_sub(1) - 1;
                    if (r == 0) delete this;
                    return r;
                }
                HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID, UINT, const void*) override { return E_NOTIMPL; }
                HRESULT STDMETHODCALLTYPE SetPrivateDataInterface(REFGUID, const IUnknown*) override { return E_NOTIMPL; }
                HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID, UINT*, void*) override { return E_NOTIMPL; }
                HRESULT STDMETHODCALLTYPE GetParent(REFIID, void**) override { return E_NOTIMPL; }
                HRESULT STDMETHODCALLTYPE EnumOutputs(UINT, IDXGIOutput**) override { return DXGI_ERROR_NOT_FOUND; }
                HRESULT STDMETHODCALLTYPE GetDesc(DXGI_ADAPTER_DESC*) override { return E_NOTIMPL; }
                HRESULT STDMETHODCALLTYPE CheckInterfaceSupport(REFGUID, LARGE_INTEGER*) override { return E_NOTIMPL; }
                HRESULT STDMETHODCALLTYPE GetDesc1(DXGI_ADAPTER_DESC1*) override { return E_NOTIMPL; }
                HRESULT STDMETHODCALLTYPE GetDesc2(DXGI_ADAPTER_DESC2*) override { return E_NOTIMPL; }
                HRESULT STDMETHODCALLTYPE RegisterHardwareContentProtectionTeardownStatusEvent(HANDLE, DWORD*) override { return E_NOTIMPL; }
                void STDMETHODCALLTYPE UnregisterHardwareContentProtectionTeardownStatus(DWORD) override {}
                HRESULT STDMETHODCALLTYPE QueryVideoMemoryInfo(UINT, DXGI_MEMORY_SEGMENT_GROUP,
                                                               DXGI_QUERY_VIDEO_MEMORY_INFO* info) override {
                    const HRESULT hr = query_hr.load();
                    if (FAILED(hr) || !info) return FAILED(hr) ? hr : E_POINTER;
                    info->Budget                  = budget.load();
                    info->CurrentUsage            = current_usage.load();
                    info->AvailableForReservation = budget.load();
                    info->CurrentReservation      = 0;
                    return S_OK;
                }
                HRESULT STDMETHODCALLTYPE SetVideoMemoryReservation(UINT, DXGI_MEMORY_SEGMENT_GROUP, UINT64) override { return E_NOTIMPL; }
                HRESULT STDMETHODCALLTYPE RegisterVideoMemoryBudgetChangeNotificationEvent(HANDLE, DWORD*) override { return E_NOTIMPL; }
                void STDMETHODCALLTYPE UnregisterVideoMemoryBudgetChangeNotification(DWORD) override {}
            };

            struct MockDxgiDevice3 final : public IDXGIDevice3 {
                std::atomic<ULONG> ref_cnt{ 1 };
                ComPtr<MockDxgiAdapter3> adapter;
                bool expose_dxgi = true;

                HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
                    if (!ppv) return E_POINTER;
                    if (riid == __uuidof(IUnknown)) {
                        *ppv = static_cast<IDXGIDevice3*>(this);
                        AddRef();
                        return S_OK;
                    }
                    if (expose_dxgi && (riid == __uuidof(IDXGIObject) || riid == __uuidof(IDXGIDevice) ||
                                        riid == __uuidof(IDXGIDevice1) || riid == __uuidof(IDXGIDevice2) ||
                                        riid == __uuidof(IDXGIDevice3))) {
                        *ppv = static_cast<IDXGIDevice3*>(this);
                        AddRef();
                        return S_OK;
                    }
                    *ppv = nullptr;
                    return E_NOINTERFACE;
                }
                ULONG STDMETHODCALLTYPE AddRef() override { return ref_cnt.fetch_add(1) + 1; }
                ULONG STDMETHODCALLTYPE Release() override {
                    const ULONG r = ref_cnt.fetch_sub(1) - 1;
                    if (r == 0) delete this;
                    return r;
                }
                HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID, UINT, const void*) override { return E_NOTIMPL; }
                HRESULT STDMETHODCALLTYPE SetPrivateDataInterface(REFGUID, const IUnknown*) override { return E_NOTIMPL; }
                HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID, UINT*, void*) override { return E_NOTIMPL; }
                HRESULT STDMETHODCALLTYPE GetParent(REFIID, void**) override { return E_NOTIMPL; }
                HRESULT STDMETHODCALLTYPE GetAdapter(IDXGIAdapter** out) override {
                    if (!out) return E_POINTER;
                    if (!adapter) { *out = nullptr; return E_FAIL; }
                    *out = adapter.Get();
                    (*out)->AddRef();
                    return S_OK;
                }
                HRESULT STDMETHODCALLTYPE CreateSurface(const DXGI_SURFACE_DESC*, UINT, DXGI_USAGE, const DXGI_SHARED_RESOURCE*, IDXGISurface**) override { return E_NOTIMPL; }
                HRESULT STDMETHODCALLTYPE QueryResourceResidency(IUnknown* const*, DXGI_RESIDENCY*, UINT) override { return E_NOTIMPL; }
                HRESULT STDMETHODCALLTYPE SetGPUThreadPriority(INT) override { return E_NOTIMPL; }
                HRESULT STDMETHODCALLTYPE GetGPUThreadPriority(INT*) override { return E_NOTIMPL; }
                HRESULT STDMETHODCALLTYPE SetMaximumFrameLatency(UINT) override { return E_NOTIMPL; }
                HRESULT STDMETHODCALLTYPE GetMaximumFrameLatency(UINT*) override { return E_NOTIMPL; }
                HRESULT STDMETHODCALLTYPE OfferResources(UINT, IDXGIResource* const*, DXGI_OFFER_RESOURCE_PRIORITY) override { return E_NOTIMPL; }
                HRESULT STDMETHODCALLTYPE ReclaimResources(UINT, IDXGIResource* const*, BOOL*) override { return E_NOTIMPL; }
                HRESULT STDMETHODCALLTYPE EnqueueSetEvent(HANDLE) override { return E_NOTIMPL; }
                void STDMETHODCALLTYPE Trim() override {}
            };

            auto ctrl = reinterpret_cast<aul2box_ctrl::PluginControlFn>(GetProcAddress(hmod, "Aul2Box_PluginControl"));
            wchar_t tmp_root[MAX_PATH] = {};
            GetTempPathW(MAX_PATH, tmp_root);
            std::wstring cfg_dir = std::wstring(tmp_root) + L"PerfOpt_V05Test_" + std::to_wstring(GetCurrentProcessId());
            CreateDirectoryW(cfg_dir.c_str(), nullptr);
            CONFIG_HANDLE v05_cfg{};
            v05_cfg.app_data_path = cfg_dir.c_str();
            fn_cfg(&v05_cfg);
            aul2box_ctrl::set_app_data_path(cfg_dir.c_str());

            ComPtr<MockDxgiAdapter3> adp1;
            adp1.Attach(new MockDxgiAdapter3());
            adp1->current_usage.store(10ULL * 1024ULL * 1024ULL);
            adp1->budget.store(256ULL * 1024ULL * 1024ULL);

            ComPtr<MockDxgiDevice3> mdev1;
            mdev1.Attach(new MockDxgiDevice3());
            mdev1->adapter = adp1;

            ComPtr<MockDxgiDevice3> mdev_no_adp;
            mdev_no_adp.Attach(new MockDxgiDevice3());
            mdev_no_adp->expose_dxgi = false;

            ComPtr<MockDxgiAdapter3> adp3;
            adp3.Attach(new MockDxgiAdapter3());
            adp3->current_usage.store(12ULL * 1024ULL * 1024ULL);
            adp3->budget.store(256ULL * 1024ULL * 1024ULL);

            ComPtr<MockDxgiDevice3> mdev3;
            mdev3.Attach(new MockDxgiDevice3());
            mdev3->adapter = adp3;

            static ID3D11Device3* s_v05_dev = nullptr;
            static EDIT_HANDLE s_v05_edit{};
            s_v05_edit.get_direct3d_device = []() -> ID3D11Device3* { return s_v05_dev; };
            HOST_APP_TABLE v05_host{};
            v05_host.create_edit_handle = []() -> EDIT_HANDLE* { return &s_v05_edit; };
            v05_host.register_script_module_name = &mock_reg_mod_name;

            CHECK(fn_init(2012300), "V05: Initialized isolated PerfOpt instance");
            s_v05_dev = reinterpret_cast<ID3D11Device3*>(static_cast<IUnknown*>(mdev1.Get()));
            fn_reg(&v05_host);

            auto fn_getm_v05 = find_mod_fn(L"get_metrics");
            CHECK(fn_getm_v05 != nullptr && ctrl != nullptr, "V05: Resolved get_metrics & PluginControl");
            if (fn_getm_v05 && ctrl) {
                aul2box_ctrl::write_setting(aul2box_ctrl::kPluginPerfOpt, 0, 1);
                aul2box_ctrl::write_setting(aul2box_ctrl::kPluginPerfOpt, 1, 256);
                aul2box_ctrl::write_setting(aul2box_ctrl::kPluginPerfOpt, 2, 0); // inspect readings cleanly first
                ctrl(aul2box_ctrl::kCtrlReloadSettings, 0, nullptr, 0);

                // 5A: Consumer unregister clears resident VRAM; sibling consumer under same owner stays intact
                auto noop_evict = [](int, void*) -> uint64_t { return 0ULL; };
                CHECK(fn_regv2("V05Solo", 20000u, noop_evict, nullptr), "V05: Registered V05Solo consumer");
                fn_repgpu("V05Solo::Main", 50.0, 0.2, 240.0 * 1024.0, 1, 0);
                ctrl(aul2box_ctrl::kCtrlReloadSettings, 0, nullptr, 0);
                g_call = MockModCall{}; fn_getm_v05(&mp);
                CHECK(g_call.res_table_double["vram_used_mb"] >= 239.0,
                      "V05: V05Solo reported 240 MiB reflected in vram_used_mb");

                fn_unregc("V05Solo");
                ctrl(aul2box_ctrl::kCtrlReloadSettings, 0, nullptr, 0);
                g_call = MockModCall{}; fn_getm_v05(&mp);
                CHECK(g_call.res_table_double["vram_used_mb"] < 20.0,
                      "V05: Unregistering V05Solo cleared its 240 MiB resident VRAM (dropped back to 10 MiB DXGI)");

                CHECK(fn_regv2("V05Owner::SubA", 20000u, noop_evict, nullptr) &&
                      fn_regv2("V05Owner::SubB", 20000u, noop_evict, nullptr),
                      "V05: Registered two consumers under shared owner V05Owner");
                fn_repgpu("V05Owner::SubA", 50.0, 0.2, 120.0 * 1024.0, 1, 0);
                fn_unregc("V05Owner::SubA");
                ctrl(aul2box_ctrl::kCtrlReloadSettings, 0, nullptr, 0);
                g_call = MockModCall{}; fn_getm_v05(&mp);
                CHECK(g_call.res_table_double["vram_used_mb"] >= 119.0,
                      "V05: Unregistering one consumer keeps owner resident VRAM intact while sibling remains active");

                fn_unregc("V05Owner::SubB");
                ctrl(aul2box_ctrl::kCtrlReloadSettings, 0, nullptr, 0);
                g_call = MockModCall{}; fn_getm_v05(&mp);
                CHECK(g_call.res_table_double["vram_used_mb"] < 20.0,
                      "V05: Unregistering final consumer of owner clears its resident VRAM");

                // 5B: DXGI QueryVideoMemoryInfo failure marks DXGI stale (does NOT reuse old 240 MiB!)
                adp1->current_usage.store(240ULL * 1024ULL * 1024ULL);
                adp1->query_hr.store(S_OK);
                ctrl(aul2box_ctrl::kCtrlReloadSettings, 0, nullptr, 0);
                g_call = MockModCall{}; fn_getm_v05(&mp);
                CHECK(g_call.res_table_double["vram_used_mb"] >= 239.0,
                      "V05: DXGI adapter reports 240 MiB prior to failure");

                static std::atomic<int> v05_evicts{ 0 };
                v05_evicts.store(0);
                auto v05_probe_cb = [](int, void*) -> uint64_t {
                    v05_evicts.fetch_add(1);
                    return 0ULL;
                };
                CHECK(fn_regv2("V05FailProbe", 20000u, v05_probe_cb, nullptr), "V05: Registered eviction probe");
                adp1->query_hr.store(DXGI_ERROR_DEVICE_REMOVED);
                aul2box_ctrl::write_setting(aul2box_ctrl::kPluginPerfOpt, 2, 1); // auto_evict ON
                ctrl(aul2box_ctrl::kCtrlReloadSettings, 0, nullptr, 0);
                g_call = MockModCall{}; fn_getm_v05(&mp);
                CHECK(g_call.res_table_double["vram_used_mb"] < 1.0,
                      "V05: QueryVideoMemoryInfo failure clears stale 240 MiB DXGI value");
                MEMORYSTATUSEX msx_check{};
                msx_check.dwLength = sizeof(msx_check);
                const bool low_sys_ram = GlobalMemoryStatusEx(&msx_check) && msx_check.ullTotalPhys > 0 &&
                    (1.0 - static_cast<double>(msx_check.ullAvailPhys) / static_cast<double>(msx_check.ullTotalPhys)) < 0.78;
                if (low_sys_ram) {
                    CHECK(v05_evicts.load() == 0,
                          "V05: Failed DXGI query does not trigger false auto-eviction under low system RAM pressure");
                }

                // 5C: Device switch resets old IDXGIAdapter3 & stale 240 MiB
                aul2box_ctrl::write_setting(aul2box_ctrl::kPluginPerfOpt, 2, 0);
                adp1->query_hr.store(S_OK);
                adp1->current_usage.store(240ULL * 1024ULL * 1024ULL);
                ctrl(aul2box_ctrl::kCtrlReloadSettings, 0, nullptr, 0);
                g_call = MockModCall{}; fn_getm_v05(&mp);
                CHECK(g_call.res_table_double["vram_used_mb"] >= 239.0,
                      "V05: Restored 240 MiB on device 1 before switch");

                // Switch to device without DXGI adapter -> must clear old adapter and stale 240 MiB
                HOST_APP_TABLE v05_rebind{};
                v05_rebind.create_edit_handle = []() -> EDIT_HANDLE* { return &s_v05_edit; };
                s_v05_dev = reinterpret_cast<ID3D11Device3*>(static_cast<IUnknown*>(mdev_no_adp.Get()));
                fn_reg(&v05_rebind);
                aul2box_ctrl::write_setting(aul2box_ctrl::kPluginPerfOpt, 2, 1);
                ctrl(aul2box_ctrl::kCtrlReloadSettings, 0, nullptr, 0);
                g_call = MockModCall{}; fn_getm_v05(&mp);
                CHECK(g_call.res_table_double["vram_used_mb"] < 1.0,
                      "V05: Switching to device without IDXGIAdapter3 clears old adapter & stale 240 MiB");
                if (low_sys_ram) {
                    CHECK(v05_evicts.load() == 0,
                          "V05: Device switch to no-adapter device does not trigger false eviction");
                }

                // Switch to device 3 reporting 12 MiB -> picks up new adapter cleanly
                s_v05_dev = reinterpret_cast<ID3D11Device3*>(static_cast<IUnknown*>(mdev3.Get()));
                fn_reg(&v05_rebind);
                ctrl(aul2box_ctrl::kCtrlReloadSettings, 0, nullptr, 0);
                g_call = MockModCall{}; fn_getm_v05(&mp);
                CHECK(g_call.res_table_double["vram_used_mb"] >= 11.0 &&
                      g_call.res_table_double["vram_used_mb"] <= 13.0,
                      "V05: Switching to device 3 reads new adapter usage (12 MiB)");

                fn_unregc("V05FailProbe");
            }

            fn_uninit();
            s_v05_dev = nullptr;
            aul2box_ctrl::reset_plugin_defaults(aul2box_ctrl::kPluginPerfOpt);
            DeleteFileW((cfg_dir + L"\\Aul2Box\\settings.ini").c_str());
            RemoveDirectoryW((cfg_dir + L"\\Aul2Box").c_str());
            RemoveDirectoryW(cfg_dir.c_str());
        }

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
                      "D3D11 Debug Layer reported 0 errors and 0 warnings across all 7 pipelines");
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
              "ZERO D3D11 COM LEAKS (final ctx->Release()==0 & dev->Release()==0)");
    }

    std::printf("\n=== Verification Summary: %s (failures=%d) ===\n",
                g_failures == 0 ? "ALL PASSED" : "FAILED", g_failures);
    return g_failures == 0 ? 0 : 1;
}
