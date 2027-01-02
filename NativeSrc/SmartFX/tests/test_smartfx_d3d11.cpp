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
#include <fstream>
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
#include "aul2box_bus.hpp"
#include "../../PublicSDK/aul2box_control.hpp"
#include "../../PublicSDK/aul2_dispatch.hpp"
#include "../src/command_queue.hpp"
#include "../src/tensor_simd.hpp"

using Microsoft::WRL::ComPtr;

namespace {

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

// Minimal Standard ONNX Protobuf Builder (IR v7, Opset 13) for Live DML Tests!
namespace onnx_pb {

using Bytes = std::vector<uint8_t>;

void write_varint(Bytes& b, uint64_t v) {
    while (v >= 0x80u) {
        b.push_back(static_cast<uint8_t>((v & 0x7Fu) | 0x80u));
        v >>= 7;
    }
    b.push_back(static_cast<uint8_t>(v));
}

void write_tag(Bytes& b, uint32_t field, uint32_t wire_type) {
    write_varint(b, (static_cast<uint64_t>(field) << 3) | wire_type);
}

void write_int64_field(Bytes& b, uint32_t field, int64_t val) {
    write_tag(b, field, 0);
    write_varint(b, static_cast<uint64_t>(val));
}

void write_bytes_field(Bytes& b, uint32_t field, const void* ptr, size_t len) {
    write_tag(b, field, 2);
    write_varint(b, len);
    const auto* p = static_cast<const uint8_t*>(ptr);
    b.insert(b.end(), p, p + len);
}

void write_string_field(Bytes& b, uint32_t field, const std::string& s) {
    write_bytes_field(b, field, s.data(), s.size());
}

void write_msg_field(Bytes& b, uint32_t field, const Bytes& msg) {
    write_bytes_field(b, field, msg.data(), msg.size());
}

// TensorShapeProto.Dimension: field 1 = dim_value (int64), field 2 = dim_param (string)
Bytes make_value_info(const std::string& name, int elem_type, const std::vector<int64_t>& dims) {
    Bytes shape;
    for (size_t i = 0; i < dims.size(); ++i) {
        Bytes dim;
        if (dims[i] > 0) {
            write_int64_field(dim, 1, dims[i]);
        } else {
            write_string_field(dim, 2, "d" + std::to_string(i));
        }
        write_msg_field(shape, 1, dim);
    }
    Bytes tensor_type;
    write_int64_field(tensor_type, 1, elem_type); // elem_type (1=FP32, 10=FP16)
    write_msg_field(tensor_type, 2, shape);       // shape

    Bytes type_proto;
    write_msg_field(type_proto, 1, tensor_type);  // tensor_type

    Bytes vi;
    write_string_field(vi, 1, name);
    write_msg_field(vi, 2, type_proto);
    return vi;
}

Bytes make_float_initializer(const std::string& name, const std::vector<int64_t>& dims, const std::vector<float>& vals) {
    Bytes tp;
    for (int64_t d : dims) write_int64_field(tp, 1, d);
    write_int64_field(tp, 2, 1); // FLOAT
    write_string_field(tp, 8, name);
    write_bytes_field(tp, 9, vals.data(), vals.size() * sizeof(float)); // raw_data
    return tp;
}

Bytes make_fp16_initializer(const std::string& name, const std::vector<int64_t>& dims, const std::vector<uint16_t>& vals) {
    Bytes tp;
    for (int64_t d : dims) write_int64_field(tp, 1, d);
    write_int64_field(tp, 2, 10); // FLOAT16
    write_string_field(tp, 8, name);
    write_bytes_field(tp, 9, vals.data(), vals.size() * sizeof(uint16_t)); // raw_data
    return tp;
}

Bytes make_node(const std::string& op_type,
                const std::vector<std::string>& inputs,
                const std::vector<std::string>& outputs) {
    Bytes n;
    for (const auto& s : inputs)  write_string_field(n, 1, s);
    for (const auto& s : outputs) write_string_field(n, 2, s);
    write_string_field(n, 4, op_type);
    return n;
}

Bytes make_model(const std::string& graph_name,
                 const std::vector<Bytes>& nodes,
                 const std::vector<Bytes>& initializers,
                 const std::vector<Bytes>& inputs,
                 const std::vector<Bytes>& outputs) {
    Bytes g;
    for (const auto& n : nodes)        write_msg_field(g, 1, n);
    write_string_field(g, 2, graph_name);
    for (const auto& init : initializers) write_msg_field(g, 5, init);
    for (const auto& in : inputs)      write_msg_field(g, 11, in);
    for (const auto& out : outputs)    write_msg_field(g, 12, out);

    Bytes opset;
    write_string_field(opset, 1, ""); // default ai.onnx domain
    write_int64_field(opset, 2, 13);

    Bytes m;
    write_int64_field(m, 1, 7);       // ir_version = 7
    write_msg_field(m, 8, opset);     // opset_import
    write_string_field(m, 2, "SmartFXTest");
    write_msg_field(m, 7, g);         // graph
    return m;
}

bool save_file(const std::string& path, const Bytes& data) {
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs) return false;
    ofs.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    return ofs.good();
}

// 1. Dynamic-HW FP16 Super-Resolution Identity/Scale Model: out = Mul(input, 1.0h)
bool create_sr_fp16_model(const std::string& path, int height=-1, int width=-1, float gain=1.f) {
    auto c1 = make_fp16_initializer("c_one", { 1 }, { float_to_half(gain) });
    auto n0 = make_node("Mul", { "input", "c_one" }, { "output" });
    auto m  = make_model("sr_fp16",
                         { n0 }, { c1 },
                         { make_value_info("input", 10, { 1, 3, height, width }) },
                         { make_value_info("output", 10, { 1, 3, height, width }) });
    return save_file(path, m);
}

// 2. RVM Multi-IO Recurrent Model (6 inputs -> 6 outputs):
//    r1o = Add(r1i, c_step), r2o=r2i, r3o=r3i, r4o=r4i, fgr = src, pha = Add(Mul(src_ch0_zero, 0), r1o)
//    Actually even cleaner: r1o = Add(r1i, downsample_ratio), pha = Mul(Add(r1o, c_zero), c_ones_1x1x64x64)
//    Wait: using [1,1,64,64] fixed spatial dims so r1o broadcasts cleanly into pha [1,1,64,64] on DML!
bool create_rvm_model(const std::string& path) {
    std::vector<float> z_mask(64u * 64u, 0.0f);
    auto c_zero_map = make_float_initializer("c_zero_map", { 1, 1, 64, 64 }, z_mask);
    auto n_r1 = make_node("Add", { "r1i", "downsample_ratio" }, { "r1o" });
    auto n_r2 = make_node("Identity", { "r2i" }, { "r2o" });
    auto n_r3 = make_node("Identity", { "r3i" }, { "r3o" });
    auto n_r4 = make_node("Identity", { "r4i" }, { "r4o" });
    auto n_fg = make_node("Identity", { "src" }, { "fgr" });
    auto n_ph = make_node("Add", { "c_zero_map", "r1o" }, { "pha" });
    auto m = make_model("rvm_test",
                        { n_r1, n_r2, n_r3, n_r4, n_fg, n_ph },
                        { c_zero_map },
                        {
                            make_value_info("src", 1, { 1, 3, 64, 64 }),
                            make_value_info("r1i", 1, { 1, 1, 1, 1 }),
                            make_value_info("r2i", 1, { 1, 1, 1, 1 }),
                            make_value_info("r3i", 1, { 1, 1, 1, 1 }),
                            make_value_info("r4i", 1, { 1, 1, 1, 1 }),
                            make_value_info("downsample_ratio", 1, { 1 })
                        },
                        {
                            make_value_info("fgr", 1, { 1, 3, 64, 64 }),
                            make_value_info("pha", 1, { 1, 1, 64, 64 }),
                            make_value_info("r1o", 1, { 1, 1, 1, 1 }),
                            make_value_info("r2o", 1, { 1, 1, 1, 1 }),
                            make_value_info("r3o", 1, { 1, 1, 1, 1 }),
                            make_value_info("r4o", 1, { 1, 1, 1, 1 })
                        });
    return save_file(path, m);
}

// 3. RIFE Dual-Frame Model (img0, img1, timestep -> out = img0*(1-t) + img1*t)
bool create_rife_model(const std::string& path) {
    auto c1 = make_float_initializer("c_one", { 1 }, { 1.0f });
    auto n0 = make_node("Sub", { "c_one", "timestep" }, { "one_minus_t" });
    auto n1 = make_node("Mul", { "img0", "one_minus_t" }, { "p0" });
    auto n2 = make_node("Mul", { "img1", "timestep" }, { "p1" });
    auto n3 = make_node("Add", { "p0", "p1" }, { "output" });
    auto m = make_model("rife_test",
                        { n0, n1, n2, n3 }, { c1 },
                        {
                            make_value_info("img0", 1, { 1, 3, 64, 64 }),
                            make_value_info("img1", 1, { 1, 3, 64, 64 }),
                            make_value_info("timestep", 1, { 1 })
                        },
                        { make_value_info("output", 1, { 1, 3, 64, 64 }) });
    return save_file(path, m);
}

// 4. SAM2 Interactive Prompt Model (image, point_coords, point_labels -> masks)
//    All 3 inputs cleanly connect to 'masks' [1,1,64,64] using standard opset-13 ReduceMean + Add + Mul!
bool create_sam2_model(const std::string& path) {
    std::vector<float> base(64u * 64u, 0.10f);
    auto c_base  = make_float_initializer("c_base", { 1, 1, 64, 64 }, base);
    auto c_gain  = make_float_initializer("c_gain", { 1 }, { 0.75f });
    auto c_zero  = make_float_initializer("c_zero", { 1 }, { 0.0f });
    auto n_im_m  = make_node("ReduceMean", { "image" }, { "im_m" });
    auto n_pt_m  = make_node("ReduceMean", { "point_coords" }, { "pt_m" });
    auto n_imz   = make_node("Mul", { "im_m", "c_zero" }, { "imz" });
    auto n_ptz   = make_node("Mul", { "pt_m", "c_zero" }, { "ptz" });
    auto n_lbl   = make_node("Mul", { "point_labels", "c_gain" }, { "lbl_g" });
    auto n_s0    = make_node("Add", { "c_base", "lbl_g" }, { "s0" });
    auto n_s1    = make_node("Add", { "s0", "imz" }, { "s1" });
    auto n_out   = make_node("Add", { "s1", "ptz" }, { "masks" });
    auto m = make_model("sam2_test",
                        { n_im_m, n_pt_m, n_imz, n_ptz, n_lbl, n_s0, n_s1, n_out },
                        { c_base, c_gain, c_zero },
                        {
                            make_value_info("image", 1, { 1, 3, 64, 64 }),
                            make_value_info("point_coords", 1, { 1, 1, 2 }),
                            make_value_info("point_labels", 1, { 1, 1 })
                        },
                        { make_value_info("masks", 1, { 1, 1, 64, 64 }) });
    return save_file(path, m);
}

// 5. LaMa Dual Image+Mask Model (image [1,3,64,64], mask [1,1,64,64] -> output = image*(1-mask) + 0.75*mask)
bool create_lama_model(const std::string& path) {
    auto c1   = make_float_initializer("c_one",  { 1 }, { 1.0f });
    auto cval = make_float_initializer("c_fill", { 1 }, { 0.75f });
    auto n0   = make_node("Sub", { "c_one", "mask" }, { "inv_mask" });
    auto n1   = make_node("Mul", { "image", "inv_mask" }, { "keep" });
    auto n2   = make_node("Mul", { "mask", "c_fill" }, { "fill" });
    auto n3   = make_node("Add", { "keep", "fill" }, { "output" });
    auto m = make_model("lama_test",
                        { n0, n1, n2, n3 }, { c1, cval },
                        {
                            make_value_info("image", 1, { 1, 3, 64, 64 }),
                            make_value_info("mask",  1, { 1, 1, 64, 64 })
                        },
                        { make_value_info("output", 1, { 1, 3, 64, 64 }) });
    return save_file(path, m);
}

// 6. 512x512 Single-Channel Depth Identity Model (V15 stripe sampling & V11 Depth EMA redraw test)
bool create_depth512_model(const std::string& path) {
    auto n0 = make_node("Identity", { "input" }, { "output" });
    auto m  = make_model("depth512_test",
                         { n0 }, {},
                         { make_value_info("input",  1, { 1, 1, 512, 512 }) },
                         { make_value_info("output", 1, { 1, 1, 512, 512 }) });
    return save_file(path, m);
}

} // namespace onnx_pb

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
void mock_reg_mod(SCRIPT_MODULE_TABLE* mt) { g_host_state.mod_table = mt; g_host_state.mod_name = L"SmartFX"; }
void mock_reg_mod_name(SCRIPT_MODULE_TABLE* mt, LPCWSTR name) { g_host_state.mod_table = mt; g_host_state.mod_name = name ? name : L""; }
void mock_reg_clear_cache(void (*fn)(EDIT_SECTION*)) { g_host_state.clear_cache_fn = fn; }

struct MockModCall {
    std::vector<double>                  num_args;
    std::unordered_map<int, std::string> str_args;
    int                                  res_int  = 0;
    bool                                 res_bool = false;
    std::string                          last_error;
    std::unordered_map<std::string, int> res_table_int;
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
LPCSTR mock_get_param_string(int idx) {
    auto it = g_call.str_args.find(idx);
    return (it != g_call.str_args.end()) ? it->second.c_str() : nullptr;
}
bool mock_get_param_boolean(int idx) { return mock_get_param_int(idx) != 0; }
PARAM_TYPE mock_get_param_type(int idx) {
    if (g_call.str_args.find(idx) != g_call.str_args.end()) return PARAM_TYPE::STRING;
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
    p.get_param_string      = &mock_get_param_string;
    p.get_param_boolean     = &mock_get_param_boolean;
    p.get_param_type        = &mock_get_param_type;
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

struct Pixel4f { float r, g, b, a; };
constexpr uint32_t kW = 128;
constexpr uint32_t kH = 128;

void inject_poison_pixels(std::vector<Pixel4f>& img) {
    img[0] = {
        std::numeric_limits<float>::quiet_NaN(),
        std::numeric_limits<float>::infinity(),
       -std::numeric_limits<float>::infinity(),
        1.0f
    };
    img[1] = {
        70000.0f,
       -70000.0f,
        std::numeric_limits<float>::quiet_NaN(),
        2.5f
    };
}

void upload_fp16_wh(ID3D11DeviceContext* ctx, ID3D11Texture2D* tex, uint32_t w, uint32_t h, const std::vector<Pixel4f>& src) {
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

std::vector<Pixel4f> readback_fp16_wh(ID3D11DeviceContext* ctx, ID3D11Texture2D* tex, ID3D11Texture2D* staging, uint32_t w, uint32_t h) {
    ctx->CopyResource(staging, tex);
    D3D11_MAPPED_SUBRESOURCE map{};
    std::vector<Pixel4f> out(static_cast<size_t>(w) * h);
    const HRESULT hr = ctx->Map(staging, 0, D3D11_MAP_READ, 0, &map);
    if (FAILED(hr)) {
        std::printf("  [FAIL] readback_fp16_wh: ID3D11DeviceContext::Map failed (hr=0x%08lX)\n",
                    static_cast<unsigned long>(hr));
        ++g_failures;
        return out;
    }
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
    return out;
}

void upload_fp16(ID3D11DeviceContext* ctx, ID3D11Texture2D* tex, const std::vector<Pixel4f>& src) {
    upload_fp16_wh(ctx, tex, kW, kH, src);
}

std::vector<Pixel4f> readback_fp16(ID3D11DeviceContext* ctx, ID3D11Texture2D* tex, ID3D11Texture2D* staging) {
    return readback_fp16_wh(ctx, tex, staging, kW, kH);
}

int count_non_finite(const std::vector<Pixel4f>& img) {
    int bad = 0;
    for (const auto& p : img) {
        if (!std::isfinite(p.r) || !std::isfinite(p.g) || !std::isfinite(p.b) || !std::isfinite(p.a)) {
            ++bad;
        }
    }
    return bad;
}

float luma_px(const Pixel4f& p) {
    return 0.2126f * p.r + 0.7152f * p.g + 0.0722f * p.b;
}

double compute_mean_edge_gradient(const std::vector<Pixel4f>& img, uint32_t x0, uint32_t x1, uint32_t y0, uint32_t y1) {
    double sum = 0.0;
    uint64_t cnt = 0;
    for (uint32_t y = y0; y < y1; ++y) {
        for (uint32_t x = x0; x < x1; ++x) {
            float dx = std::abs(luma_px(img[y * kW + (x + 1)]) - luma_px(img[y * kW + (x - 1)]));
            float dy = std::abs(luma_px(img[(y + 1) * kW + x]) - luma_px(img[(y - 1) * kW + x]));
            sum += std::sqrt(static_cast<double>(dx * dx + dy * dy));
            ++cnt;
        }
    }
    return (cnt > 0) ? (sum / static_cast<double>(cnt)) : 0.0;
}

struct Rng {
    uint32_t state = 0x507AA123u;
    float next_u01() {
        uint32_t x = state;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        state = x;
        return static_cast<float>((x & 0x00FFFFFFu) + 1u) / 16777218.0f;
    }
    float next_gauss(float sigma) {
        float u1 = next_u01();
        float u2 = next_u01();
        return std::sqrt(-2.0f * std::log(u1)) * std::cos(6.2831853f * u2) * sigma;
    }
};

double compute_region_std(const std::vector<Pixel4f>& img, uint32_t x0, uint32_t x1, uint32_t y0, uint32_t y1) {
    double sum = 0.0;
    double sq  = 0.0;
    uint64_t n = 0;
    for (uint32_t y = y0; y < y1; ++y) {
        for (uint32_t x = x0; x < x1; ++x) {
            double v = static_cast<double>(luma_px(img[y * kW + x]));
            sum += v;
            sq  += v * v;
            ++n;
        }
    }
    if (n == 0) return 0.0;
    double mean = sum / static_cast<double>(n);
    double var  = (std::max)(0.0, sq / static_cast<double>(n) - mean * mean);
    return std::sqrt(var);
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    const wchar_t* dll_path = (argc >= 2) ? argv[1] : L"SmartFX.aux2";
    std::wprintf(L"=== SmartFX.aux2 v1.0.0 Live Hardware D3D11 + DirectML Verification Harness ===\n");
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
        else {
            hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr,
                                   D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, 2,
                                   D3D11_SDK_VERSION, &raw_dev, &fl, &raw_ctx);
        }
    }
    CHECK(SUCCEEDED(hr) && raw_dev && raw_ctx, "Created real D3D11 device & immediate context");
    if (FAILED(hr) || !raw_dev || !raw_ctx) return 1;
    std::printf("  [INFO] D3D11 Driver=%s | FeatureLevel=0x%X | DebugLayer=%s\n",
                driver_name, static_cast<unsigned>(fl), debug_layer ? "ON" : "OFF");

    HMODULE hmod = LoadLibraryW(dll_path);
    CHECK(hmod != nullptr, "LoadLibraryW(SmartFX.aux2)");
    if (!hmod) return 1;

    using FnRequiredVersion = DWORD (*)();
    using FnInitLogger      = void (*)(LOG_HANDLE*);
    using FnInitConfig      = void (*)(CONFIG_HANDLE*);
    using FnInitCache       = void (*)(CACHE_HANDLE*);
    using FnInitPlugin      = bool (*)(DWORD);
    using FnUninitPlugin    = void (*)();
    using FnRegisterPlugin  = void (*)(HOST_APP_TABLE*);
    using FnGetSharedSrv    = ID3D11ShaderResourceView* (*)();
    using FnGetAovMeta      = bool (*)(uint32_t, Aul2AovMeta*);

    auto fn_req        = reinterpret_cast<FnRequiredVersion>(GetProcAddress(hmod, "RequiredVersion"));
    auto fn_log        = reinterpret_cast<FnInitLogger>(GetProcAddress(hmod, "InitializeLogger"));
    auto fn_cfg        = reinterpret_cast<FnInitConfig>(GetProcAddress(hmod, "InitializeConfig"));
    auto fn_cache      = reinterpret_cast<FnInitCache>(GetProcAddress(hmod, "InitializeCache"));
    auto fn_init       = reinterpret_cast<FnInitPlugin>(GetProcAddress(hmod, "InitializePlugin"));
    auto fn_uninit     = reinterpret_cast<FnUninitPlugin>(GetProcAddress(hmod, "UninitializePlugin"));
    auto fn_reg        = reinterpret_cast<FnRegisterPlugin>(GetProcAddress(hmod, "RegisterPlugin"));
    auto fn_depth_srv  = reinterpret_cast<FnGetSharedSrv>(GetProcAddress(hmod, "SmartFX_GetLastDepthSRV"));
    auto fn_normal_srv = reinterpret_cast<FnGetSharedSrv>(GetProcAddress(hmod, "SmartFX_GetLastNormalSRV"));
    auto fn_matte_srv  = reinterpret_cast<FnGetSharedSrv>(GetProcAddress(hmod, "SmartFX_GetLastMatteSRV"));
    auto fn_aov_meta   = reinterpret_cast<FnGetAovMeta>(GetProcAddress(hmod, "Aul2Box_GetAovMeta"));

    CHECK(fn_req && fn_log && fn_cfg && fn_cache && fn_init && fn_uninit && fn_reg,
          "All 7 official .aux2 lifecycle exports resolved");
    CHECK(fn_depth_srv && fn_normal_srv && fn_matte_srv && fn_aov_meta,
          "All 3 shared VRAM SRV exports + Aul2Box_GetAovMeta resolved");
    CHECK(fn_req() == 2003500, "RequiredVersion() == 2003500");

    LOG_HANDLE mock_logger{ &mock_log_msg, &mock_log_msg, &mock_log_msg, &mock_log_msg, &mock_log_msg };
    CONFIG_HANDLE mock_config{};
    CACHE_HANDLE mock_cache{};
    fn_log(&mock_logger);
    fn_cfg(&mock_config);
    fn_cache(&mock_cache);
    CHECK(fn_init(2012300), "InitializePlugin(2012300) succeeded");

    HOST_APP_TABLE mock_host{};
    mock_host.set_plugin_information       = &mock_set_info;
    mock_host.register_filter_plugin       = &mock_reg_filter;
    mock_host.register_script_module       = &mock_reg_mod;
    mock_host.register_script_module_name  = &mock_reg_mod_name;
    mock_host.register_clear_cache_handler = &mock_reg_clear_cache;
    fn_reg(&mock_host);

    CHECK(g_host_state.mod_table != nullptr && g_host_state.mod_name == L"SmartFX",
          "Registered script module 'SmartFX'");
    CHECK(g_host_state.filters.size() == 7,
          "Registered 7 .auf2 filters (SmartFX::Dispatch + 6 AI filters)");
    CHECK(g_host_state.clear_cache_fn != nullptr, "Registered clear_cache handler");

    auto* f_disp   = find_filter(L"SmartFX::Dispatch");
    auto* f_a4k    = find_filter(L"SmartFX Anime4K-v4 SuperRes");
    auto* f_depth  = find_filter(L"SmartFX Depth & 3D Relight");
    auto* f_matte  = find_filter(L"SmartFX Smart Matting");
    auto* f_den    = find_filter(L"SmartFX Joint Denoise");
    auto* f_rife   = find_filter(L"SmartFX RIFE Frame Interp");
    auto* f_lama   = find_filter(L"SmartFX LaMa Inpaint");
    CHECK(f_disp && f_a4k && f_depth && f_matte && f_den && f_rife && f_lama,
          "All 7 filters resolved by exact name");
    CHECK(f_disp && (f_disp->flag & FILTER_PLUGIN_TABLE::FLAG_HIDEMENU) != 0,
          "SmartFX::Dispatch has FLAG_HIDEMENU set on host 2012300");

    SCRIPT_MODULE_PARAM mp = make_mock_mod_param();
    auto fn_caps = find_mod_fn(L"get_capabilities");
    CHECK(fn_caps != nullptr, "Resolved SmartFX.get_capabilities");
    bool has_ort_runtime = false;
    bool has_zerocopy_rt = false;
    if (fn_caps) {
        g_call = MockModCall{};
        fn_caps(&mp);
        has_ort_runtime = (g_call.res_table_int["has_ort"] == 1);
        has_zerocopy_rt = (g_call.res_table_int["has_zerocopy_interop"] == 1);
        std::printf("  [INFO] Caps: shaders=%d | dml=%d | d3d12=%d | ort=%d | zc_interop=%d | avx2_f16c=%d | ort_v=%d | bus_v=%d\n",
                    g_call.res_table_int["shader_count"],
                    g_call.res_table_int["has_directml"],
                    g_call.res_table_int["has_d3d12"],
                    g_call.res_table_int["has_ort"],
                    g_call.res_table_int["has_zerocopy_interop"],
                    g_call.res_table_int["has_avx2_f16c"],
                    g_call.res_table_int["ort_api_version"],
                    g_call.res_table_int["bus_sdk_version"]);
        CHECK(g_call.res_table_int["shader_count"] == 21 &&
              g_call.res_table_int["has_hidemenu"] == 1 &&
              g_call.res_table_int["bus_sdk_version"] == 20000 &&
              g_call.res_table_int["zero_copy_hdr"] == 1,
              "get_capabilities() reports 21 embedded DXBC shaders, Bus SDK v2 (20000), hidemenu=1");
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
              "Created matching FP16 staging readback texture");
    }

    D3D11_VIEWPORT sentinel_vp{ 7.0f, 11.0f, 128.0f, 128.0f, 0.0f, 1.0f };
    raw_ctx->RSSetViewports(1, &sentinel_vp);

    SCENE_INFO  scene{}; scene.width = kW; scene.height = kH; scene.rate = 60; scene.scale = 1;
    OBJECT_INFO obj{};   obj.width = kW; obj.height = kH; obj.frame = 0; obj.effect_id = 101;
    FILTER_PROC_VIDEO fpv{};
    fpv.scene               = &scene;
    fpv.object              = &obj;
    fpv.get_image_texture2d = &mock_get_image_texture2d;
    g_active_obj_tex        = hdr_tex.Get();

    auto* token_track = static_cast<FILTER_ITEM_TRACK*>(f_disp->items[0]);
    auto dispatch_token = [&](int tok, int frame_idx) {
        obj.frame = frame_idx;
        token_track->value = static_cast<double>(tok);
        return f_disp->func_proc_video(&fpv);
    };

    // === TEST 0A: V01 / X01 CommandQueue Unified TTL Semantics (256/257/511/512/clear/double consume) ===
    {
        auto test_ttl = [](int extra_enqueues, bool expect_alive) -> bool {
            sai::CommandQueue q;
            sai::AiCommand cmd_a{};
            cmd_a.op = sai::AiOp::Anime4K;
            cmd_a.anime4k.strength = 2.75f;
            const int32_t tok_a = q.enqueue(std::move(cmd_a));
            if (tok_a <= 0) return false;
            for (int i = 0; i < extra_enqueues; ++i) {
                sai::AiCommand dummy{};
                dummy.op = sai::AiOp::JointDenoise;
                if (q.enqueue(std::move(dummy)) <= 0) return false;
            }
            const int expected_pending = expect_alive
                ? (1 + extra_enqueues)
                : (std::min)(extra_enqueues, static_cast<int>(sai::CommandQueue::kSlotTtlEnqueues) + 1);
            if (q.pending_count() != expected_pending) return false;
            sai::AiCommand out{};
            const bool got = q.consume(tok_a, out);
            if (got != expect_alive) return false;
            if (expect_alive) {
                if (out.op != sai::AiOp::Anime4K || std::abs(out.anime4k.strength - 2.75f) > 1e-5f) return false;
                // Double consume MUST fail
                sai::AiCommand out2{};
                if (q.consume(tok_a, out2)) return false;
            }
            return true;
        };
        CHECK(test_ttl(256, true),  "V01: CommandQueue token A still valid after exactly 256 subsequent enqueues + rejects double consume");
        CHECK(test_ttl(257, false), "V01: CommandQueue token A expired after 257 subsequent enqueues (slot unrecycled)");
        CHECK(test_ttl(511, false), "V01: CommandQueue token A rejected after 511 subsequent enqueues");
        CHECK(test_ttl(512, false), "V01: CommandQueue token A rejected after 512 subsequent enqueues");
        {
            sai::CommandQueue q;
            sai::AiCommand c{};
            c.op = sai::AiOp::DepthRelight;
            const int32_t tok = q.enqueue(std::move(c));
            q.clear();
            sai::AiCommand out{};
            CHECK(q.pending_count() == 0 && !q.consume(tok, out),
                  "V01: CommandQueue clear() invalidates all pending tokens");
        }
    }

    // === TEST 0B: V16 AVX2 vs Scalar FP16/FP32 Bit-Exact Conversion & Non-Finite Sanitization ===
    {
        const std::vector<float> test_f32 = {
            0.0f, -0.0f, 1.00075f, 1.00048828125f, 1.00146484375f,
            std::numeric_limits<float>::quiet_NaN(),
            std::numeric_limits<float>::infinity(),
            -std::numeric_limits<float>::infinity(),
            1.00075f, 70000.0f, -70000.0f, 65000.0f, -65000.0f,
            1e-5f, 2.9802322e-8f, 3.0e-8f, 6.1035156e-5f
        };
        const std::vector<uint16_t> test_f16 = {
            0x0000u, 0x8000u, 0x3C00u, 0x3C01u, 0xBC01u,
            0x7E00u, 0x7C00u, 0xFC00u, 0x0001u, 0x8001u,
            0x03FFu, 0x0400u, 0x7BFFu, 0xFBFFu, 0x3800u, 0x4200u, 0xC200u
        };
        bool all_fp32_to_fp16_exact = true;
        bool all_fp16_to_fp32_exact = true;
        bool all_sanitize_exact     = true;
        for (size_t len : { size_t(7), size_t(8), size_t(9), size_t(15), size_t(16), size_t(17) }) {
            std::vector<uint16_t> h_simd(len), h_scal(len);
            sai::convert_fp32_to_fp16_simd(test_f32.data(), h_simd.data(), len);
            sai::convert_fp32_to_fp16_scalar(test_f32.data(), h_scal.data(), len);
            if (std::memcmp(h_simd.data(), h_scal.data(), len * sizeof(uint16_t)) != 0) {
                all_fp32_to_fp16_exact = false;
            }
            // NaN, +Inf, -Inf at indices 5, 6, 7 (when in range) must map to 0x0000
            if (len > 5 && h_simd[5] != 0u) all_fp32_to_fp16_exact = false;
            if (len > 6 && h_simd[6] != 0u) all_fp32_to_fp16_exact = false;
            if (len > 7 && h_simd[7] != 0u) all_fp32_to_fp16_exact = false;
            // 1.00075f at index 2 and index 8 (scalar tail for len=9!) must both round to 0x3C01
            if (h_simd[2] != 0x3C01u) all_fp32_to_fp16_exact = false;
            if (len > 8 && h_simd[8] != 0x3C01u) all_fp32_to_fp16_exact = false;

            std::vector<float> f_simd(len), f_scal(len);
            float mn_s = 0, mx_s = 0, mn_r = 0, mx_r = 0;
            sai::convert_fp16_to_fp32_sanitize_simd(test_f16.data(), f_simd.data(), len, mn_s, mx_s);
            sai::convert_fp16_to_fp32_sanitize_scalar(test_f16.data(), f_scal.data(), len, mn_r, mx_r);
            if (std::memcmp(f_simd.data(), f_scal.data(), len * sizeof(float)) != 0 || mn_s != mn_r || mx_s != mx_r) {
                all_fp16_to_fp32_exact = false;
            }
            if (len > 7 && (f_simd[5] != 0.0f || f_simd[6] != 0.0f || f_simd[7] != 0.0f)) {
                all_fp16_to_fp32_exact = false;
            }

            std::vector<float> s_simd(len), s_scal(len);
            float smn_s = 0, smx_s = 0, smn_r = 0, smx_r = 0;
            sai::sanitize_fp32_minmax_simd(test_f32.data(), s_simd.data(), len, smn_s, smx_s);
            sai::sanitize_fp32_minmax_scalar(test_f32.data(), s_scal.data(), len, smn_r, smx_r);
            if (std::memcmp(s_simd.data(), s_scal.data(), len * sizeof(float)) != 0 || smn_s != smn_r || smx_s != smx_r) {
                all_sanitize_exact = false;
            }
            if (len > 7 && (s_simd[5] != 0.0f || s_simd[6] != 0.0f || s_simd[7] != 0.0f)) {
                all_sanitize_exact = false;
            }
        }
        // Specific V16 regression: 9 copies of 1.00075f must all yield 0x3C01
        const std::array<float, 9> nine_vals = {
            1.00075f, 1.00075f, 1.00075f, 1.00075f, 1.00075f, 1.00075f, 1.00075f, 1.00075f, 1.00075f
        };
        std::array<uint16_t, 9> nine_out{};
        sai::convert_fp32_to_fp16_simd(nine_vals.data(), nine_out.data(), nine_vals.size());
        bool nine_uniform = std::all_of(nine_out.begin(), nine_out.end(), [](uint16_t h) { return h == 0x3C01u; });
        CHECK(all_fp32_to_fp16_exact && nine_uniform,
              "V16: AVX2 vs scalar FP32->FP16 bit-exact across lengths 7..17 (NaN/±Inf->0, RNE rounding)");
        CHECK(all_fp16_to_fp32_exact && all_sanitize_exact,
              "V16: AVX2 vs scalar FP16->FP32 & FP32 sanitize bit-exact across lengths 7..17");
    }

    // === TEST 1: Anime4K-v4 CNN ===
    {
        auto fn_a4k = find_mod_fn(L"prepare_anime4k");
        CHECK(fn_a4k != nullptr, "Resolved SmartFX.prepare_anime4k");

        std::vector<Pixel4f> sharp_ref(kW * kH, { 0.14f, 0.16f, 0.22f, 1.0f });
        for (uint32_t y = 0; y < kH; ++y) {
            for (uint32_t x = 0; x < kW; ++x) {
                if (x >= 32 && x < 96 && y >= 32 && y < 96) {
                    sharp_ref[y * kW + x] = { 0.92f, 0.84f, 0.72f, 1.0f };
                }
                if (x >= 60 && x < 68 && y >= 24 && y < 104) {
                    sharp_ref[y * kW + x] = { 0.08f, 0.08f, 0.10f, 1.0f };
                }
            }
        }
        std::vector<Pixel4f> blurred(kW * kH);
        for (uint32_t y = 0; y < kH; ++y) {
            for (uint32_t x = 0; x < kW; ++x) {
                float r = 0, g = 0, b = 0;
                int cnt = 0;
                for (int dy = -2; dy <= 2; ++dy) {
                    int sy = std::clamp(static_cast<int>(y) + dy, 0, static_cast<int>(kH) - 1);
                    for (int dx = -2; dx <= 2; ++dx) {
                        int sx = std::clamp(static_cast<int>(x) + dx, 0, static_cast<int>(kW) - 1);
                        const auto& p = sharp_ref[static_cast<size_t>(sy) * kW + static_cast<size_t>(sx)];
                        r += p.r; g += p.g; b += p.b; ++cnt;
                    }
                }
                blurred[y * kW + x] = { r / cnt, g / cnt, b / cnt, 1.0f };
            }
        }
        double grad_before = compute_mean_edge_gradient(blurred, 20, 108, 20, 108);
        inject_poison_pixels(blurred);

        upload_fp16(raw_ctx, hdr_tex.Get(), blurred);
        g_call = MockModCall{};
        g_call.num_args = { 1.35, 0.45, 0.95, 0.80, 1.0 };
        fn_a4k(&mp);
        CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, 0), "Dispatched SmartFX Anime4K-v4 CNN");

        auto out = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
        int nf = count_non_finite(out);
        double grad_after = compute_mean_edge_gradient(out, 20, 108, 20, 108);
        CHECK(nf == 0 && grad_after > grad_before * 1.08,
              "Anime4K-v4 CNN sharpened blurred edges cleanly (non_finite=0)");

        // R04 + R05: Non-square tiled Anime4K (640x256, force_tiled=1, passes=2) must preserve HDR (>1.0) and match untiled!
        {
            constexpr uint32_t kTW = 640, kTH = 256;
            ComPtr<ID3D11Texture2D> t_tex, t_stg;
            D3D11_TEXTURE2D_DESC ttd{};
            ttd.Width = kTW; ttd.Height = kTH; ttd.MipLevels = 1; ttd.ArraySize = 1;
            ttd.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; ttd.SampleDesc.Count = 1;
            ttd.Usage = D3D11_USAGE_DEFAULT;
            ttd.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_RENDER_TARGET;
            CHECK(SUCCEEDED(raw_dev->CreateTexture2D(&ttd, nullptr, t_tex.GetAddressOf())), "Created 640x256 HDR tex");
            ttd.Usage = D3D11_USAGE_STAGING; ttd.BindFlags = 0; ttd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            CHECK(SUCCEEDED(raw_dev->CreateTexture2D(&ttd, nullptr, t_stg.GetAddressOf())), "Created 640x256 staging tex");

            std::vector<Pixel4f> hdr_rect(kTW * kTH);
            for (uint32_t y = 0; y < kTH; ++y) {
                for (uint32_t x = 0; x < kTW; ++x) {
                    float band = (y >= 96 && y < 160) ? 2.4f : 0.35f;
                    hdr_rect[y * kTW + x] = { band, 0.5f * band, 0.25f * band, 1.0f };
                }
            }
            auto upload_rect = [&](const std::vector<Pixel4f>& px) {
                std::vector<uint16_t> h(kTW * kTH * 4);
                for (size_t i = 0; i < px.size(); ++i) {
                    h[4 * i + 0] = float_to_half(px[i].r);
                    h[4 * i + 1] = float_to_half(px[i].g);
                    h[4 * i + 2] = float_to_half(px[i].b);
                    h[4 * i + 3] = float_to_half(px[i].a);
                }
                raw_ctx->UpdateSubresource(t_tex.Get(), 0, nullptr, h.data(), kTW * 8, 0);
            };
            auto readback_rect = [&]() {
                return readback_fp16_wh(raw_ctx, t_tex.Get(), t_stg.Get(), kTW, kTH);
            };

            g_active_obj_tex = t_tex.Get();
            scene.width = kTW; scene.height = kTH; obj.width = kTW; obj.height = kTH;

            upload_rect(hdr_rect);
            g_call = MockModCall{};
            g_call.num_args = { 1.2, 0.3, 0.8, 0.8, 2.0, 0.0 }; // untiled, 2 passes
            fn_a4k(&mp);
            CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, 70), "Untiled 2-pass Anime4K dispatched");
            auto out_untiled = readback_rect();

            upload_rect(hdr_rect);
            g_call = MockModCall{};
            g_call.num_args = { 1.2, 0.3, 0.8, 0.8, 2.0, 1.0 }; // force_tiled=1, 2 passes
            fn_a4k(&mp);
            CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, 71), "Tiled 2-pass Anime4K dispatched");
            auto out_tiled = readback_rect();

            float center_hdr = out_tiled[128 * kTW + 320].r;
            double max_interior_diff = 0.0;
            for (uint32_t y = 8; y < kTH - 8; ++y) {
                for (uint32_t x = 8; x < kTW - 8; ++x) {
                    max_interior_diff = (std::max)(max_interior_diff,
                        static_cast<double>(std::abs(out_tiled[y * kTW + x].r - out_untiled[y * kTW + x].r)));
                }
            }
            std::printf("  [INFO] R04/R05 Tiled vs Untiled 640x256 2-pass HDR Anime4K: center_hdr=%.3f, max_diff=%.5f\n",
                        center_hdr, max_interior_diff);
            CHECK(count_non_finite(out_tiled) == 0 && center_hdr > 2.0f && max_interior_diff < 0.05,
                  "R04/R05: Non-square tiled 2-pass Anime4K preserved HDR (>1.0) and matched untiled without sub-rect stretch");

            g_active_obj_tex = hdr_tex.Get();
            scene.width = kW; scene.height = kH; obj.width = kW; obj.height = kH;
        }
    }

    // === TEST 2: Depth, Unit Normals, 3D Relight, Aul2Box_GetAovMeta & Temporal Anti-Flicker ===
    {
        auto fn_dep = find_mod_fn(L"prepare_depth_relight");
        CHECK(fn_dep != nullptr, "Resolved SmartFX.prepare_depth_relight");

        std::vector<Pixel4f> scene3d(kW * kH);
        for (uint32_t y = 0; y < kH; ++y) {
            for (uint32_t x = 0; x < kW; ++x) {
                float fx = (static_cast<float>(x) - 64.0f) / 30.0f;
                float fy = (static_cast<float>(y) - 72.0f) / 30.0f;
                float r2 = fx * fx + fy * fy;
                if (r2 < 1.0f) {
                    float z = std::sqrt(1.0f - r2);
                    float tex_detail = 0.08f * std::sin(static_cast<float>(x) * 0.7f) * std::cos(static_cast<float>(y) * 0.7f);
                    scene3d[y * kW + x] = { 0.85f * z + 0.15f + tex_detail, 0.48f * z + 0.10f, 0.22f * z + 0.08f, 1.0f };
                } else {
                    float gy = static_cast<float>(y) / static_cast<float>(kH);
                    scene3d[y * kW + x] = { 0.10f + 0.05f * gy, 0.14f + 0.06f * gy, 0.24f + 0.08f * gy, 1.0f };
                }
            }
        }
        inject_poison_pixels(scene3d);

        upload_fp16(raw_ctx, hdr_tex.Get(), scene3d);
        g_call = MockModCall{};
        g_call.num_args = { 1.0, 1.2, 3.5, 0.4, -0.35, 1.1, 1.0, 0.95, 0.85, 1.8, 0.5, 0.35, 0.3, 0.4, 0.55, 0.75 };
        fn_dep(&mp);
        CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, 1), "Dispatched Depth Map mode");
        auto out_depth = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
        int nf_d = count_non_finite(out_depth);
        float dmin = 1e9f, dmax = -1e9f;
        bool in_unit = true;
        for (const auto& p : out_depth) {
            dmin = (std::min)(dmin, p.r);
            dmax = (std::max)(dmax, p.r);
            if (p.r < -0.002f || p.r > 1.002f) in_unit = false;
        }
        CHECK(nf_d == 0 && in_unit && (dmax - dmin) > 0.15f,
              "Depth Map normalized in [0,1] with clear fg/bg separation (non_finite=0)");

        // Unit Surface Normals
        upload_fp16(raw_ctx, hdr_tex.Get(), scene3d);
        g_call = MockModCall{};
        g_call.num_args = { 2.0, 1.2, 3.5, 0.4, -0.35, 1.1, 1.0, 0.95, 0.85, 1.8, 0.5, 0.35, 0.3, 0.4, 0.55, 0.75 };
        fn_dep(&mp);
        dispatch_token(g_call.res_int, 2);
        auto out_norm = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
        float max_unit_err = 0.0f;
        bool all_nz_pos = true;
        for (const auto& p : out_norm) {
            float nx = p.r * 2.0f - 1.0f;
            float ny = p.g * 2.0f - 1.0f;
            float nz = p.b * 2.0f - 1.0f;
            max_unit_err = (std::max)(max_unit_err, std::abs(std::sqrt(nx * nx + ny * ny + nz * nz) - 1.0f));
            if (nz <= 0.0f) all_nz_pos = false;
        }
        CHECK(count_non_finite(out_norm) == 0 && max_unit_err < 0.03f && all_nz_pos,
              "Surface Normal Map produces exact unit tangent-space normals");

        // Verify Aul2Box_GetAovMeta for Depth & Normal channels!
        Aul2AovMeta meta_d{}; meta_d.struct_size = sizeof(Aul2AovMeta);
        Aul2AovMeta meta_n{}; meta_n.struct_size = sizeof(Aul2AovMeta);
        bool ok_md = fn_aov_meta(aul2box_bus::kAovChannelDepth,  &meta_d);
        bool ok_mn = fn_aov_meta(aul2box_bus::kAovChannelNormal, &meta_n);
        CHECK(ok_md && ok_mn &&
              meta_d.width == kW && meta_d.height == kH && meta_d.frame_id == 2 &&
              (meta_d.flags & aul2box_bus::kAovFlagHasDepth) != 0 &&
              (meta_n.flags & aul2box_bus::kAovFlagHasNormal) != 0,
              "Aul2Box_GetAovMeta reports valid Depth & Normal metadata (frame_id, WxH, flags)");

        // Verify cs_temporal_stab eliminates frame-to-frame depth flicker!
        auto measure_depth_flicker = [&](double stab_strength, int start_frame) {
            std::vector<Pixel4f> prev_d;
            double rms_acc = 0.0;
            int pairs = 0;
            for (int f = 0; f < 6; ++f) {
                const float jitter = (f % 2 == 0) ? 0.045f : -0.045f;
                std::vector<Pixel4f> fimg = scene3d;
                for (size_t i = 2; i < fimg.size(); ++i) {
                    fimg[i].r = std::clamp(fimg[i].r + jitter, 0.0f, 2.0f);
                    fimg[i].g = std::clamp(fimg[i].g + jitter, 0.0f, 2.0f);
                    fimg[i].b = std::clamp(fimg[i].b + jitter, 0.0f, 2.0f);
                }
                upload_fp16(raw_ctx, hdr_tex.Get(), fimg);
                g_call = MockModCall{};
                g_call.num_args = { 1.0, 1.2, 3.5, 0.4, -0.35, 1.1, 1.0, 0.95, 0.85, 1.8, 0.5, 0.35, 0.3, 0.4, 0.55, 0.75, 0.0, stab_strength };
                fn_dep(&mp);
                dispatch_token(g_call.res_int, start_frame + f);
                auto cur_d = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
                if (f >= 2 && !prev_d.empty()) {
                    double sq = 0.0;
                    for (size_t i = 2; i < cur_d.size(); ++i) {
                        double dd = static_cast<double>(cur_d[i].r) - static_cast<double>(prev_d[i].r);
                        sq += dd * dd;
                    }
                    rms_acc += std::sqrt(sq / static_cast<double>(cur_d.size() - 2));
                    ++pairs;
                }
                prev_d = std::move(cur_d);
            }
            return rms_acc / (std::max)(pairs, 1);
        };
        const double flicker_off = measure_depth_flicker(0.0,  100);
        const double flicker_on  = measure_depth_flicker(0.80, 200);
        std::printf("  [INFO] Temporal Stab Flicker RMS: off=%.5f -> on=%.5f (reduction=%.1f%%)\n",
                    flicker_off, flicker_on, (1.0 - flicker_on / (std::max)(flicker_off, 1e-6)) * 100.0);
        CHECK(flicker_on < flicker_off * 0.65,
              "cs_temporal_stab reduced frame-to-frame depth flicker RMS by >35%");
    }

    // === TEST 3: Smart Matting + Shared Matte SRV + Aul2Box_GetAovMeta ===
    {
        auto fn_mat = find_mod_fn(L"prepare_matting");
        CHECK(fn_mat != nullptr, "Resolved SmartFX.prepare_matting");

        std::vector<Pixel4f> fg_disk(kW * kH);
        for (uint32_t y = 0; y < kH; ++y) {
            for (uint32_t x = 0; x < kW; ++x) {
                float dx = static_cast<float>(x) - 64.0f;
                float dy = static_cast<float>(y) - 64.0f;
                float dist = std::sqrt(dx * dx + dy * dy);
                fg_disk[y * kW + x] = (dist <= 32.0f)
                    ? Pixel4f{ 0.92f, 0.38f, 0.20f, 1.0f }
                    : Pixel4f{ 0.07f, 0.11f, 0.20f, 1.0f };
            }
        }
        inject_poison_pixels(fg_disk);

        upload_fp16(raw_ctx, hdr_tex.Get(), fg_disk);
        g_call = MockModCall{};
        g_call.num_args = { 0.0, 1.0, 0.38, 0.18, 4.0, 0.85, 0.25, 0.65 };
        fn_mat(&mp);
        CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, 4), "Dispatched SmartFX Smart Matting");

        auto out_mat = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
        double fg_sum = 0.0, bg_sum = 0.0;
        int fg_cnt = 0, bg_cnt = 0;
        for (uint32_t y = 4; y < kH - 4; ++y) {
            for (uint32_t x = 4; x < kW - 4; ++x) {
                float dx = static_cast<float>(x) - 64.0f;
                float dy = static_cast<float>(y) - 64.0f;
                float dist = std::sqrt(dx * dx + dy * dy);
                float a = out_mat[y * kW + x].a;
                if (dist < 24.0f) { fg_sum += a; ++fg_cnt; }
                else if (dist > 42.0f) { bg_sum += a; ++bg_cnt; }
            }
        }
        ComPtr<ID3D11ShaderResourceView> shared_matte;
        shared_matte.Attach(fn_matte_srv());
        Aul2AovMeta meta_m{}; meta_m.struct_size = sizeof(Aul2AovMeta);
        bool ok_mm = fn_aov_meta(aul2box_bus::kAovChannelMatte, &meta_m);
        CHECK(count_non_finite(out_mat) == 0 && (fg_sum / fg_cnt) > 0.85 && (bg_sum / bg_cnt) < 0.15 &&
              shared_matte != nullptr && ok_mm && meta_m.frame_id == 4,
              "Smart Matting isolated fg disk cleanly & published Matte SRV + Aul2AovMeta");

        // V08 (Fallback): Positive FG prompt increases matte; Negative BG prompt reduces/suppresses matte;
        // disabled prompt (use_prompt=0) ignores coordinates and label completely!
        {
            std::vector<Pixel4f> uniform_gray(kW * kH, { 0.45f, 0.45f, 0.45f, 1.0f });
            auto run_matte_fb = [&](const std::vector<Pixel4f>& img, double use_pr, double px, double py, double lbl, double sens, int fidx) -> float {
                upload_fp16(raw_ctx, hdr_tex.Get(), img);
                g_call = MockModCall{};
                // output_mode=1 (Alpha Matte), threshold=0.38, softness=0.18, guided_radius=1, edge_refine=0, center_prior=0, decon=0, onnx="", tstab=0
                g_call.num_args = { 1.0, sens, 0.38, 0.18, 1.0, 0.0, 0.0, 0.0, 0.0, 0.0, use_pr, px, py, lbl, 0.0, 0.0, 1.0 };
                g_call.str_args[8] = "";
                fn_mat(&mp);
                dispatch_token(g_call.res_int, fidx);
                auto out = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
                return out[(kH / 2) * kW + (kW / 2)].r;
            };
            const float m_off_pos = run_matte_fb(uniform_gray, 0.0, 0.5, 0.5, 1.0, 1.0, 210);
            const float m_off_neg = run_matte_fb(uniform_gray, 0.0, 0.2, 0.3, 0.0, 1.0, 211);
            const float m_on_pos  = run_matte_fb(uniform_gray, 1.0, 0.5, 0.5, 1.0, 1.0, 212);
            const float m_on_neg  = run_matte_fb(uniform_gray, 1.0, 0.5, 0.5, 0.0, 1.0, 213);
            // Also test negative prompt actively suppresses foreground score on fg_disk
            const float disk_none = run_matte_fb(fg_disk, 0.0, 0.5, 0.5, 1.0, 0.45, 214);
            const float disk_neg  = run_matte_fb(fg_disk, 1.0, 0.5, 0.5, 0.0, 0.45, 215);
            std::printf("  [INFO] V08 Salience Prompt: off(pos=%.3f,neg=%.3f) on(pos=%.3f,neg=%.3f) disk(none=%.3f,neg=%.3f)\n",
                        m_off_pos, m_off_neg, m_on_pos, m_on_neg, disk_none, disk_neg);
            CHECK(std::abs(m_off_pos - m_off_neg) < 1e-4f && m_on_pos > 0.65f && m_on_neg < 0.10f && disk_neg < disk_none - 0.15f,
                  "V08: Fallback salience positive prompt boosts FG, negative prompt suppresses FG, disabled prompt is exact no-op");
        }

        // V09: Salience matting applies src.a ONCE (not twice!) — alpha=0.5 saturated foreground yields ~0.50, not 0.25!
        {
            auto check_semi_alpha = [&](float src_a, int fidx) -> bool {
                std::vector<Pixel4f> semi_disk(kW * kH);
                for (uint32_t y = 0; y < kH; ++y) {
                    for (uint32_t x = 0; x < kW; ++x) {
                        const float dx = static_cast<float>(x) - 64.0f;
                        const float dy = static_cast<float>(y) - 64.0f;
                        const bool is_fg = (dx * dx + dy * dy) <= 32.0f * 32.0f;
                        semi_disk[y * kW + x] = is_fg
                            ? Pixel4f{ 0.92f * src_a, 0.38f * src_a, 0.20f * src_a, src_a }
                            : Pixel4f{ 0.05f * src_a, 0.08f * src_a, 0.14f * src_a, src_a };
                    }
                }
                // Check output_mode=1 (Alpha Matte) and output_mode=0 (Foreground RGBA)
                upload_fp16(raw_ctx, hdr_tex.Get(), semi_disk);
                g_call = MockModCall{};
                g_call.num_args = { 1.0, 3.0, 0.35, 0.15, 1.0, 0.0, 0.4, 0.0, 0.0, 0.0 };
                g_call.str_args[8] = "";
                fn_mat(&mp);
                dispatch_token(g_call.res_int, fidx);
                auto out_m = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
                const float matte_center = out_m[(kH / 2) * kW + (kW / 2)].r;

                upload_fp16(raw_ctx, hdr_tex.Get(), semi_disk);
                g_call = MockModCall{};
                g_call.num_args = { 0.0, 3.0, 0.35, 0.15, 1.0, 0.0, 0.4, 0.0, 0.0, 0.0 };
                g_call.str_args[8] = "";
                fn_mat(&mp);
                dispatch_token(g_call.res_int, fidx + 1);
                auto out_fg = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
                const float fg_a = out_fg[(kH / 2) * kW + (kW / 2)].a;
                std::printf("  [INFO] V09 Salience semi-alpha=%.2f -> matte=%.3f, fg_a=%.3f (expected ~%.2f)\n",
                            src_a, matte_center, fg_a, src_a);
                return std::abs(matte_center - src_a) < 0.04f && std::abs(fg_a - src_a) < 0.04f;
            };
            CHECK(check_semi_alpha(0.50f, 220) && check_semi_alpha(0.75f, 224),
                  "V09: Salience matting multiplies src.a exactly once (alpha=0.50->0.50, 0.75->0.75)");
        }

        // V10 (Matting Mode 2 BG Blur): alpha=0 pixel must keep RGB=0; semi-transparent HDR > 1 stays intact!
        {
            std::vector<Pixel4f> blur_board(kW * kH, { 0.65f, 0.65f, 0.65f, 1.0f });
            // Isolated fully-transparent pixel surrounded by opaque gray
            blur_board[64 * kW + 64] = { 0.0f, 0.0f, 0.0f, 0.0f };
            // Semi-transparent HDR > 1 patch (straight RGB=(3.0, 2.0, 1.0), alpha=0.5)
            for (uint32_t y = 16; y < 48; ++y) {
                for (uint32_t x = 16; x < 48; ++x) {
                    blur_board[y * kW + x] = { 1.5f, 1.0f, 0.5f, 0.5f };
                }
            }
            upload_fp16(raw_ctx, hdr_tex.Get(), blur_board);
            g_call = MockModCall{};
            g_call.num_args = { 2.0, 1.0, 0.38, 0.18, 2.0, 0.0, 0.0, 0.0, 0.0, 0.0 };
            g_call.str_args[8] = "";
            fn_mat(&mp);
            dispatch_token(g_call.res_int, 230);
            auto out_b = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
            const auto& tp  = out_b[64 * kW + 64];
            const auto& hdr = out_b[32 * kW + 32];
            std::printf("  [INFO] V10 Matting BG-Blur: transparent=(%.4f,%.4f,%.4f,%.4f) hdr_semi=(%.3f,%.3f,%.3f,%.3f)\n",
                        tp.r, tp.g, tp.b, tp.a, hdr.r, hdr.g, hdr.b, hdr.a);
            CHECK(count_non_finite(out_b) == 0 &&
                  tp.a == 0.0f && tp.r == 0.0f && tp.g == 0.0f && tp.b == 0.0f &&
                  hdr.r > 1.35f && hdr.g > 0.90f && std::abs(hdr.a - 0.5f) < 0.02f,
                  "V10: Matting BG Blur writes RGB=0 when alpha=0 and preserves semi-transparent HDR > 1");
        }
    }

    {
        auto fn_rife = find_mod_fn(L"prepare_frame_interp");
        auto run = [&](int eid,int fr,float value,bool reset) {
            obj.effect_id=eid;
            std::vector<Pixel4f> img(kW*kH, {value,value,value,1.0f});
            upload_fp16(raw_ctx,hdr_tex.Get(),img);
            g_call=MockModCall{};
            g_call.num_args={0.25,0.0,reset ? 1.0 : 0.0};
            g_call.str_args[1]="";
            fn_rife(&mp);
            CHECK(g_call.res_int>0 && dispatch_token(g_call.res_int,fr),"interp test");
            auto output=readback_fp16(raw_ctx,hdr_tex.Get(),staging_tex.Get());
            return output[(kH/2)*kW+kW/2].r;
        };
        run(101,30,0.2f,true);
        scene.flag = SCENE_INFO::FLAG_REFERENCE_FRAME;
        CHECK(std::abs(run(101,31,0.8f,false)-0.8f)<0.002f, "Reference frames do not sample primary history");
        scene.flag = 0;
        scene.id = 91;
        CHECK(std::abs(run(101,31,0.8f,false)-0.8f)<0.002f, "No cross-scene history");
        scene.id = 0;
        CHECK(std::abs(run(202,31,0.8f,false)-0.8f)<0.002f, "No foreign history");
        CHECK(std::abs(run(101,31,0.8f,false)-0.35f)<0.002f, "Interleaved owner retained");
        CHECK(std::abs(run(101,31,0.8f,false)-0.35f)<0.002f, "Repeat same interpolation");
        obj.effect_id=101;
    }

    // === TEST 4: Joint Denoise ===
    {
        auto fn_den = find_mod_fn(L"prepare_denoise");
        Rng rng{};
        std::vector<Pixel4f> noisy(kW * kH);
        for (uint32_t y = 0; y < kH; ++y) {
            for (uint32_t x = 0; x < kW; ++x) {
                float br = (x < 64) ? 0.22f : 0.78f;
                float bg = (x < 64) ? 0.24f : 0.76f;
                float bb = (x < 64) ? 0.28f : 0.72f;
                noisy[y * kW + x] = {
                    std::clamp(br + rng.next_gauss(0.09f), 0.0f, 1.5f),
                    std::clamp(bg + rng.next_gauss(0.09f), 0.0f, 1.5f),
                    std::clamp(bb + rng.next_gauss(0.09f), 0.0f, 1.5f),
                    1.0f
                };
            }
        }
        double noise_before = 0.5 * (compute_region_std(noisy, 10, 54, 16, 112) + compute_region_std(noisy, 74, 118, 16, 112));
        inject_poison_pixels(noisy);
        upload_fp16(raw_ctx, hdr_tex.Get(), noisy);
        g_call = MockModCall{};
        g_call.num_args = { 1.0, 0.14, 0.22, 3.0, 0.15 };
        fn_den(&mp);
        dispatch_token(g_call.res_int, 5);
        auto out_den = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
        double noise_after = 0.5 * (compute_region_std(out_den, 10, 54, 16, 112) + compute_region_std(out_den, 74, 118, 16, 112));
        CHECK(count_non_finite(out_den) == 0 && noise_after < 0.6 * noise_before,
              "Joint Denoise reduced noise std < 0.6x with 0 NaN/Inf");

        // V10 (Joint Denoise): isolated transparent pixel keeps RGB=0, semi-transparent HDR > 1 preserved!
        {
            std::vector<Pixel4f> den_board(kW * kH, { 0.70f, 0.70f, 0.70f, 1.0f });
            den_board[64 * kW + 64] = { 0.0f, 0.0f, 0.0f, 0.0f };
            for (uint32_t y = 16; y < 48; ++y) {
                for (uint32_t x = 16; x < 48; ++x) {
                    den_board[y * kW + x] = { 1.5f, 1.0f, 0.5f, 0.5f };
                }
            }
            upload_fp16(raw_ctx, hdr_tex.Get(), den_board);
            g_call = MockModCall{};
            g_call.num_args = { 1.0, 1.0, 1.0, 2.0, 0.0 };
            fn_den(&mp);
            dispatch_token(g_call.res_int, 235);
            auto out_d10 = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
            const auto& tp  = out_d10[64 * kW + 64];
            const auto& hdr = out_d10[32 * kW + 32];
            std::printf("  [INFO] V10 Joint Denoise: transparent=(%.4f,%.4f,%.4f,%.4f) hdr_semi=(%.3f,%.3f,%.3f,%.3f)\n",
                        tp.r, tp.g, tp.b, tp.a, hdr.r, hdr.g, hdr.b, hdr.a);
            CHECK(count_non_finite(out_d10) == 0 &&
                  tp.a == 0.0f && tp.r == 0.0f && tp.g == 0.0f && tp.b == 0.0f &&
                  hdr.r > 1.35f && hdr.g > 0.90f && std::abs(hdr.a - 0.5f) < 0.02f,
                  "V10: Joint Denoise writes RGB=0 when alpha=0 and preserves semi-transparent HDR > 1");
        }
    }

    // V06 (No-model Inpaint Fallback): alpha hole (A=0 & A=0.49) filled with A=1.0; A=0.50 untouched!
    {
        auto fn_inp = find_mod_fn(L"prepare_inpaint");
        std::vector<Pixel4f> hole_img(kW * kH, { 0.25f, 0.35f, 0.45f, 1.0f });
        for (uint32_t y = 48; y < 80; ++y)
            for (uint32_t x = 48; x < 80; ++x)
                hole_img[y * kW + x] = { 0.0f, 0.0f, 0.0f, 0.0f };
        for (uint32_t y = 16; y < 32; ++y)
            for (uint32_t x = 16; x < 32; ++x)
                hole_img[y * kW + x] = { 0.10f, 0.10f, 0.10f, 0.49f };
        for (uint32_t y = 16; y < 32; ++y)
            for (uint32_t x = 96; x < 112; ++x)
                hole_img[y * kW + x] = { 0.10f, 0.20f, 0.30f, 0.50f };
        upload_fp16(raw_ctx, hdr_tex.Get(), hole_img);
        g_call = MockModCall{};
        g_call.num_args = { 0.0, 0.5, 0.5, 0.25, 0.25, 4.0 };
        g_call.str_args[6] = "";
        fn_inp(&mp);
        dispatch_token(g_call.res_int, 238);
        auto out_fb = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
        const auto& c_hole = out_fb[64 * kW + 64];
        const auto& c_049  = out_fb[24 * kW + 24];
        const auto& c_050  = out_fb[24 * kW + 104];
        CHECK(count_non_finite(out_fb) == 0 &&
              c_hole.a > 0.99f && c_049.a > 0.99f &&
              std::abs(c_050.a - 0.50f) < 0.01f && std::abs(c_050.r - 0.10f) < 0.01f,
              "V06: No-model inpaint fallback fills A=0 & A=0.49 holes to A=1.0 and keeps A=0.50 untouched");
    }

    // === TEST 5: LIVE Zero-Copy D3D11<->D3D12 DirectML GPU Execution + Multi-IO Video AI Models ===
    if (has_ort_runtime) {
        char tmp_dir[MAX_PATH] = {};
        GetTempPathA(MAX_PATH, tmp_dir);
        const std::string p_sr     = std::string(tmp_dir) + "smartfx_test_sr_fp16.onnx";
        const std::string p_sr_h   = std::string(tmp_dir) + "smartfx_test_sr_half_fp16.onnx";
        const std::string p_rvm    = std::string(tmp_dir) + "smartfx_test_rvm.onnx";
        const std::string p_rife   = std::string(tmp_dir) + "smartfx_test_rife.onnx";
        const std::string p_sam2   = std::string(tmp_dir) + "smartfx_test_sam2.onnx";
        const std::string p_lama   = std::string(tmp_dir) + "smartfx_test_lama.onnx";
        const std::string p_dep512 = std::string(tmp_dir) + "smartfx_test_depth512.onnx";

        CHECK(onnx_pb::create_sr_fp16_model(p_sr) &&
              onnx_pb::create_sr_fp16_model(p_sr_h, -1, -1, 0.5f) &&
              onnx_pb::create_rvm_model(p_rvm) &&
              onnx_pb::create_rife_model(p_rife) &&
              onnx_pb::create_sam2_model(p_sam2) &&
              onnx_pb::create_lama_model(p_lama) &&
              onnx_pb::create_depth512_model(p_dep512),
              "Generated 7 valid ONNX test models (SR-FP16, SR-0.5x, RVM, RIFE, SAM2, LaMa, Depth512)");

        auto fn_inspect = find_mod_fn(L"inspect_model");
        CHECK(fn_inspect != nullptr, "Resolved SmartFX.inspect_model");

        // 5a. Verify multi-IO metadata auto-classification across ALL 5 archetypes!
        auto check_model_meta = [&](const std::string& path, int exp_arch, int exp_in, int exp_out, const char* label) {
            g_call = MockModCall{};
            g_call.str_args[0] = path;
            fn_inspect(&mp);
            std::printf("  [INFO] inspect_model(%s): valid=%d arch=%d in=%d out=%d fp16=%d rec=%d pr=%d ts=%d zc=%d\n",
                        label, g_call.res_table_int["valid"], g_call.res_table_int["archetype"],
                        g_call.res_table_int["input_count"], g_call.res_table_int["output_count"],
                        g_call.res_table_int["in_is_fp16"], g_call.res_table_int["has_recurrent"],
                        g_call.res_table_int["has_prompts"], g_call.res_table_int["has_timestep"],
                        g_call.res_table_int["using_zerocopy"]);
            CHECK(g_call.res_table_int["valid"] == 1 &&
                  g_call.res_table_int["archetype"] == exp_arch &&
                  g_call.res_table_int["input_count"] == exp_in &&
                  g_call.res_table_int["output_count"] == exp_out, label);
        };
        check_model_meta(p_sr,   0, 1, 1, "Multi-IO Inspector classified SR-FP16 as SingleImage (1-in/1-out)");
        check_model_meta(p_rvm,  1, 6, 6, "Multi-IO Inspector classified RVM as RvmRecurrent (6-in/6-out)");
        check_model_meta(p_rife, 2, 3, 1, "Multi-IO Inspector classified RIFE as RifeFrameInterp (3-in/1-out)");
        check_model_meta(p_sam2, 3, 3, 1, "Multi-IO Inspector classified SAM2 as Sam2Prompt (3-in/1-out)");
        check_model_meta(p_lama, 4, 2, 1, "Multi-IO Inspector classified LaMa as LamaInpaint (2-in/1-out)");

        // A non-unit gain distinguishes successful inference from a silent fallback.
        for (auto [height, width] : {std::pair{8, 8}, std::pair{8, -1}, std::pair{-1, 8}}) {
            const auto path = std::string(tmp_dir) + "smartfx_dims_" +
                              std::to_string(height) + "_" + std::to_string(width) + ".onnx";
            CHECK(onnx_pb::create_sr_fp16_model(path, height, width, 0.5f), "Build small ONNX model");
            g_call = MockModCall{};
            g_call.str_args[0] = path;
            fn_inspect(&mp);
            CHECK(g_call.res_table_int["valid"] == 1 &&
                  (height < 0 || g_call.res_table_int["in_height"] == height) &&
                  (width < 0 || g_call.res_table_int["in_width"] == width), "Preserve fixed ONNX axes");
            upload_fp16(raw_ctx, hdr_tex.Get(), std::vector<Pixel4f>(kW*kH, Pixel4f{0.8f,0.6f,0.4f,1.f}));
            g_call = MockModCall{};
            g_call.num_args = {1.0,0.35,0.75,0.80,1.0,0.0,512.0,8.0,0.0};
            g_call.str_args[5] = path;
            find_mod_fn(L"prepare_anime4k")(&mp);
            CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, 6), "Run small ONNX model");
            auto result = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
            CHECK(result.size() == kW*kH && std::all_of(result.begin(), result.end(), [](const Pixel4f& px) {
                return std::abs(px.r-.4f)<.01f && std::abs(px.g-.3f)<.01f && std::abs(px.b-.2f)<.01f;
            }), "Fixed and mixed ONNX inputs produce half intensity across the frame");
            DeleteFileA(path.c_str());
        }

        // 5b. Live GPU FP16 cs_pack_nchw -> Zero-Copy D3D11<->D3D12 DML -> cs_unpack_nchw Round-Trip!
        {
            auto fn_a4k = find_mod_fn(L"prepare_anime4k");
            std::vector<Pixel4f> grad(kW * kH);
            for (uint32_t y = 0; y < kH; ++y) {
                for (uint32_t x = 0; x < kW; ++x) {
                    grad[y * kW + x] = {
                        static_cast<float>(x) / static_cast<float>(kW - 1),
                        static_cast<float>(y) / static_cast<float>(kH - 1),
                        0.5f,
                        1.0f
                    };
                }
            }
            upload_fp16(raw_ctx, hdr_tex.Get(), grad);
            g_call = MockModCall{};
            g_call.num_args = { 1.0, 0.35, 0.75, 0.80, 1.0, 0.0, 512.0, 64.0, 0.0 };
            g_call.str_args[5] = p_sr;
            fn_a4k(&mp);
            CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, 10),
                  "Executed live FP16 ONNX model via DirectML");

            auto out_sr = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
            float max_err = 0.0f;
            for (size_t i = 0; i < out_sr.size(); ++i) {
                max_err = (std::max)(max_err, std::abs(out_sr[i].r - grad[i].r));
                max_err = (std::max)(max_err, std::abs(out_sr[i].g - grad[i].g));
                max_err = (std::max)(max_err, std::abs(out_sr[i].b - grad[i].b));
            }
            g_call = MockModCall{};
            fn_caps(&mp);
            const int used_zc = g_call.res_table_int["last_ort_zerocopy"];
            std::printf("  [INFO] Live FP16 ONNX GPU Pack/Unpack Round-Trip: max_err=%.5f | zero_copy_d3d12=%d\n",
                        max_err, used_zc);
            CHECK(count_non_finite(out_sr) == 0 && max_err < 0.015f,
                  "GPU cs_pack_nchw/cs_unpack_nchw FP16 ONNX round-trip accurate (max_err < 0.015)");
            if (has_zerocopy_rt && std::strcmp(driver_name, "HARDWARE") == 0) {
                CHECK(used_zc == 1,
                      "Hardware DirectML ran via TRUE Zero-Copy D3D11<->D3D12 Shared NT-Handle GPU Interop!");
            }
        }

        // 5c. Live RVM Recurrent State Carry-Over + V11 Same-Frame Redraw + Interleaved Objects + Frame-Jump Auto-Reset!
        {
            auto fn_mat = find_mod_fn(L"prepare_matting");
            std::vector<Pixel4f> flat(kW * kH, { 0.4f, 0.5f, 0.6f, 1.0f });
            auto run_rvm_frame = [&](int eid, int fidx) -> float {
                obj.effect_id = eid;
                upload_fp16(raw_ctx, hdr_tex.Get(), flat);
                g_call = MockModCall{};
                // output_mode=1 (Alpha Matte), guided_radius=1, edge_refine=0, temporal_stab=0 (isolate pure RVM recurrent!)
                g_call.num_args = { 1.0, 1.0, 0.38, 0.18, 1.0, 0.0, 0.0, 0.0, 0.0, 0.0 };
                g_call.str_args[8] = p_rvm;
                fn_mat(&mp);
                dispatch_token(g_call.res_int, fidx);
                auto out = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
                return out[(kH / 2) * kW + (kW / 2)].r;
            };
            const float f10   = run_rvm_frame(101, 10); // init r1i=0 -> r1o = 0.25
            const float f11_a = run_rvm_frame(101, 11); // carried r1i=0.25 -> r1o = 0.50
            const float b10   = run_rvm_frame(202, 10); // interleaved object B starts fresh at 0.25
            const float f11_b = run_rvm_frame(101, 11); // V11: same-frame redraw of 11 MUST stay 0.50 (not 0.25!)
            const float f12   = run_rvm_frame(101, 12); // sequential 12 -> 0.75!
            const float b11   = run_rvm_frame(202, 11); // interleaved object B advances to 0.50!
            const float f50   = run_rvm_frame(101, 50); // frame jump -> auto-reset r1i=0 -> 0.25!
            obj.effect_id = 101;
            std::printf("  [INFO] Live RVM V11: A(f10=%.3f, f11a=%.3f, f11b=%.3f, f12=%.3f, f50=%.3f) B(b10=%.3f, b11=%.3f)\n",
                        f10, f11_a, f11_b, f12, f50, b10, b11);
            CHECK(std::abs(f10 - 0.25f) < 0.04f &&
                  std::abs(f11_a - 0.50f) < 0.04f &&
                  std::abs(f11_b - 0.50f) < 0.04f &&
                  std::abs(f12 - 0.75f) < 0.04f &&
                  std::abs(b10 - 0.25f) < 0.04f &&
                  std::abs(b11 - 0.50f) < 0.04f &&
                  std::abs(f50 - 0.25f) < 0.04f,
                  "V11: RVM preserves 10->11->11->12 (0.25->0.50->0.50->0.75), interleaved objects, and resets on jump!");
        }

        // 5d. Live RIFE Dual-Frame Optical-Flow Synthesis + V07 Alpha Interpolation Verification!
        {
            auto fn_rife = find_mod_fn(L"prepare_frame_interp");
            CHECK(fn_rife != nullptr, "Resolved SmartFX.prepare_frame_interp");
            std::vector<Pixel4f> frameA(kW * kH, { 0.20f, 0.20f, 0.20f, 1.0f });
            std::vector<Pixel4f> frameB(kW * kH, { 0.80f, 0.80f, 0.80f, 1.0f });

            upload_fp16(raw_ctx, hdr_tex.Get(), frameA);
            g_call = MockModCall{};
            g_call.num_args = { 0.50, 0.0, 1.0 };
            g_call.str_args[1] = p_rife;
            fn_rife(&mp);
            dispatch_token(g_call.res_int, 30);

            upload_fp16(raw_ctx, hdr_tex.Get(), frameB);
            g_call = MockModCall{};
            g_call.num_args = { 0.25, 0.0, 0.0 }; // expected: 0.20 * 0.75 + 0.80 * 0.25 = 0.35!
            g_call.str_args[1] = p_rife;
            fn_rife(&mp);
            dispatch_token(g_call.res_int, 31);
            auto out_rife = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
            const float center_r = out_rife[(kH / 2) * kW + (kW / 2)].r;
            std::printf("  [INFO] Live RIFE Dual-Frame Interp (t=0.25 between 0.20 & 0.80): out=%.4f (expected 0.3500)\n",
                        center_r);
            CHECK(count_non_finite(out_rife) == 0 && std::abs(center_r - 0.35f) < 0.03f,
                  "RIFE bound dual inputs (img0, img1, timestep) & synthesized exact fractional frame!");

            // V07: Fade-in (transparent black -> opaque white) & Fade-out (opaque white -> transparent black)
            // Verify t=0, t=0.25, t=1.0 match exact alpha and premultiplied RGB!
            std::vector<Pixel4f> t_black(kW * kH, { 0.0f, 0.0f, 0.0f, 0.0f });
            std::vector<Pixel4f> o_white(kW * kH, { 1.0f, 1.0f, 1.0f, 1.0f });
            auto run_rife_pair = [&](const std::vector<Pixel4f>& f0, const std::vector<Pixel4f>& f1,
                                     double t, int base_f) -> Pixel4f {
                upload_fp16(raw_ctx, hdr_tex.Get(), f0);
                g_call = MockModCall{};
                g_call.num_args = { 0.0, 0.0, 1.0 };
                g_call.str_args[1] = p_rife;
                fn_rife(&mp);
                dispatch_token(g_call.res_int, base_f);

                upload_fp16(raw_ctx, hdr_tex.Get(), f1);
                g_call = MockModCall{};
                g_call.num_args = { t, 0.0, 0.0 };
                g_call.str_args[1] = p_rife;
                fn_rife(&mp);
                dispatch_token(g_call.res_int, base_f + 1);
                auto out = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
                return out[(kH / 2) * kW + (kW / 2)];
            };
            const Pixel4f fi_0   = run_rife_pair(t_black, o_white, 0.00, 300);
            const Pixel4f fi_025 = run_rife_pair(t_black, o_white, 0.25, 310);
            const Pixel4f fi_1   = run_rife_pair(t_black, o_white, 1.00, 320);
            const Pixel4f fo_0   = run_rife_pair(o_white, t_black, 0.00, 330);
            const Pixel4f fo_025 = run_rife_pair(o_white, t_black, 0.25, 340);
            const Pixel4f fo_1   = run_rife_pair(o_white, t_black, 1.00, 350);
            std::printf("  [INFO] V07 RIFE FadeIn: t0=(%.2f,a=%.2f) t.25=(%.2f,a=%.2f) t1=(%.2f,a=%.2f) | FadeOut: t0=(%.2f,a=%.2f) t.25=(%.2f,a=%.2f) t1=(%.2f,a=%.2f)\n",
                        fi_0.r, fi_0.a, fi_025.r, fi_025.a, fi_1.r, fi_1.a,
                        fo_0.r, fo_0.a, fo_025.r, fo_025.a, fo_1.r, fo_1.a);
            CHECK(std::abs(fi_0.r) < 0.02f && std::abs(fi_0.a) < 0.02f &&
                  std::abs(fi_025.r - 0.25f) < 0.03f && std::abs(fi_025.a - 0.25f) < 0.03f &&
                  std::abs(fi_1.r - 1.0f) < 0.02f && std::abs(fi_1.a - 1.0f) < 0.02f &&
                  std::abs(fo_0.r - 1.0f) < 0.02f && std::abs(fo_0.a - 1.0f) < 0.02f &&
                  std::abs(fo_025.r - 0.75f) < 0.03f && std::abs(fo_025.a - 0.75f) < 0.03f &&
                  std::abs(fo_1.r) < 0.02f && std::abs(fo_1.a) < 0.02f,
                  "V07: RIFE ONNX linearly interpolates alpha & preserves premultiplied RGB at t=0, 0.25, 1.0");
        }

        // 5e. Live SAM2 Interactive Prompt Matting + V08 Disabled Prompt No-Op Verification!
        {
            auto fn_mat = find_mod_fn(L"prepare_matting");
            std::vector<Pixel4f> flat(kW * kH, { 0.5f, 0.5f, 0.5f, 1.0f });
            auto run_sam2 = [&](double use_pr, double px, double py, double label_val, int fidx) -> float {
                upload_fp16(raw_ctx, hdr_tex.Get(), flat);
                g_call = MockModCall{};
                g_call.num_args = { 1.0, 1.0, 0.38, 0.18, 1.0, 0.0, 0.0, 0.0, 0.0, 0.0, use_pr, px, py, label_val, 0.0, 0.0, 1.0 };
                g_call.str_args[8] = p_sam2;
                fn_mat(&mp);
                dispatch_token(g_call.res_int, fidx);
                auto out = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
                return out[(kH / 2) * kW + (kW / 2)].r;
            };
            const float pos_m   = run_sam2(1.0, 0.5, 0.5, 1.0, 40); // expected ~0.85
            const float neg_m   = run_sam2(1.0, 0.5, 0.5, 0.0, 45); // expected ~0.10
            const float off_a   = run_sam2(0.0, 0.2, 0.3, 1.0, 46); // V08: disabled prompt
            const float off_b   = run_sam2(0.0, 0.8, 0.7, 0.0, 47); // V08: changing coords/label must have ZERO effect!
            std::printf("  [INFO] Live SAM2 Prompt Matting: pos=%.3f neg=%.3f | V08 disabled(a=%.4f, b=%.4f)\n",
                        pos_m, neg_m, off_a, off_b);
            CHECK(pos_m > 0.75f && neg_m < 0.20f && std::abs(off_a - off_b) < 1e-4f,
                  "V08: SAM2 active pos/neg prompts work & use_prompt=false completely ignores coords/label!");
        }

        // 5f. Live LaMa Dual Image+Mask Inpainting + V06 Transparent Hole Alpha=1 & A=0.49 vs A=0.50 Boundary!
        {
            auto fn_inp = find_mod_fn(L"prepare_inpaint");
            CHECK(fn_inp != nullptr, "Resolved SmartFX.prepare_inpaint");
            std::vector<Pixel4f> bg(kW * kH, { 0.15f, 0.25f, 0.35f, 1.0f });
            upload_fp16(raw_ctx, hdr_tex.Get(), bg);
            g_call = MockModCall{};
            // mask_mode=1 (box), center=(0.5, 0.5), size=(0.4, 0.4) -> center filled to 0.75, border stays 0.15!
            g_call.num_args = { 1.0, 0.5, 0.5, 0.4, 0.4, 4.0 };
            g_call.str_args[6] = p_lama;
            fn_inp(&mp);
            dispatch_token(g_call.res_int, 60);
            auto out_lama = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
            const float c_in  = out_lama[(kH / 2) * kW + (kW / 2)].r;
            const float c_out = out_lama[4 * kW + 4].r;
            std::printf("  [INFO] Live LaMa Inpaint: masked_center=%.3f (exp 0.75), unmasked_border=%.3f (exp 0.15)\n",
                        c_in, c_out);
            CHECK(count_non_finite(out_lama) == 0 && std::abs(c_in - 0.75f) < 0.04f && std::abs(c_out - 0.15f) < 0.04f,
                  "LaMa bound dual (image + mask) tensors & inpainted masked region accurately!");

            // V06: mask_mode=0 (Alpha Hole): A=0 hole -> RGB=0.75, A=1.0; A=0.49 -> RGB=0.75, A=1.0; A=0.50 -> untouched!
            std::vector<Pixel4f> hole_board(kW * kH, { 0.15f, 0.25f, 0.35f, 1.0f });
            for (uint32_t y = 48; y < 80; ++y)
                for (uint32_t x = 48; x < 80; ++x)
                    hole_board[y * kW + x] = { 0.0f, 0.0f, 0.0f, 0.0f };
            for (uint32_t y = 16; y < 32; ++y)
                for (uint32_t x = 16; x < 32; ++x)
                    hole_board[y * kW + x] = { 0.10f, 0.10f, 0.10f, 0.49f };
            for (uint32_t y = 16; y < 32; ++y)
                for (uint32_t x = 96; x < 112; ++x)
                    hole_board[y * kW + x] = { 0.10f, 0.20f, 0.30f, 0.50f };
            upload_fp16(raw_ctx, hdr_tex.Get(), hole_board);
            g_call = MockModCall{};
            g_call.num_args = { 0.0, 0.5, 0.5, 0.25, 0.25, 4.0 };
            g_call.str_args[6] = p_lama;
            fn_inp(&mp);
            dispatch_token(g_call.res_int, 61);
            auto out_hole = readback_fp16(raw_ctx, hdr_tex.Get(), staging_tex.Get());
            const auto& p_a0   = out_hole[64 * kW + 64];
            const auto& p_a49  = out_hole[24 * kW + 24];
            const auto& p_a50  = out_hole[24 * kW + 104];
            const auto& p_keep = out_hole[4 * kW + 4];
            std::printf("  [INFO] V06 LaMa ONNX AlphaHole: A=0->(%.2f,a=%.2f) A=0.49->(%.2f,a=%.2f) A=0.50->(%.2f,%.2f,%.2f,a=%.2f)\n",
                        p_a0.r, p_a0.a, p_a49.r, p_a49.a, p_a50.r, p_a50.g, p_a50.b, p_a50.a);
            CHECK(count_non_finite(out_hole) == 0 &&
                  std::abs(p_a0.r - 0.75f) < 0.04f && p_a0.a > 0.99f &&
                  std::abs(p_a49.r - 0.75f) < 0.04f && p_a49.a > 0.99f &&
                  std::abs(p_a50.r - 0.10f) < 0.01f && std::abs(p_a50.g - 0.20f) < 0.01f &&
                  std::abs(p_a50.b - 0.30f) < 0.01f && std::abs(p_a50.a - 0.50f) < 0.01f &&
                  std::abs(p_keep.r - 0.15f) < 0.01f && std::abs(p_keep.a - 1.0f) < 0.01f,
                  "V06: LaMa ONNX writes A=1.0 inside A=0/A=0.49 holes and preserves exact RGBA at A=0.50 & outside!");
        }

        // 5g. V15: 512x512 Alternating Vertical/Shifted/Rotated Stripes Depth Range + V11 Depth EMA Redraw!
        {
            constexpr uint32_t kDW = 512, kDH = 512;
            ComPtr<ID3D11Texture2D> d_tex, d_stg;
            D3D11_TEXTURE2D_DESC dtd{};
            dtd.Width = kDW; dtd.Height = kDH; dtd.MipLevels = 1; dtd.ArraySize = 1;
            dtd.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; dtd.SampleDesc.Count = 1;
            dtd.Usage = D3D11_USAGE_DEFAULT;
            dtd.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_RENDER_TARGET;
            CHECK(SUCCEEDED(raw_dev->CreateTexture2D(&dtd, nullptr, d_tex.GetAddressOf())), "Created 512x512 Depth tex");
            dtd.Usage = D3D11_USAGE_STAGING; dtd.BindFlags = 0; dtd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            CHECK(SUCCEEDED(raw_dev->CreateTexture2D(&dtd, nullptr, d_stg.GetAddressOf())), "Created 512x512 Depth staging");

            if (d_tex && d_stg) {
                auto fn_dep = find_mod_fn(L"prepare_depth_relight");
                SCENE_INFO sc5{}; sc5.width = kDW; sc5.height = kDH; sc5.rate = 60; sc5.scale = 1;
                OBJECT_INFO ob5{}; ob5.width = kDW; ob5.height = kDH; ob5.frame = 400; ob5.effect_id = 515;
                FILTER_PROC_VIDEO fpv5{}; fpv5.scene = &sc5; fpv5.object = &ob5;
                fpv5.get_image_texture2d = &mock_get_image_texture2d;
                g_active_obj_tex = d_tex.Get();

                auto run_depth512 = [&](const std::vector<Pixel4f>& img, int fidx) {
                    upload_fp16_wh(raw_ctx, d_tex.Get(), kDW, kDH, img);
                    g_call = MockModCall{};
                    // output_mode=1 (Depth Map), depth_scale=1.0, temporal_stab=0.0, onnx_path=p_dep512
                    g_call.num_args = { 1.0, 1.0, 3.0, 0.4, -0.35, 1.1, 1.0, 0.95, 0.85, 1.5, 0.4, 0.35, 0.25, 0.4, 0.55, 0.75, 0.0, 0.0 };
                    g_call.str_args[16] = p_dep512;
                    fn_dep(&mp);
                    ob5.frame = fidx;
                    token_track->value = static_cast<double>(g_call.res_int);
                    f_disp->func_proc_video(&fpv5);
                    return readback_fp16_wh(raw_ctx, d_tex.Get(), d_stg.Get(), kDW, kDH);
                };

                // Pattern 1: Even cols = 0.20 (low), odd cols top = 0.50 (mid), odd cols bottom = 0.80 (high)
                std::vector<Pixel4f> pat_v(kDW * kDH);
                for (uint32_t y = 0; y < kDH; ++y)
                    for (uint32_t x = 0; x < kDW; ++x) {
                        float v = ((x & 1u) == 0u) ? 0.20f : ((y < kDH / 2) ? 0.50f : 0.80f);
                        pat_v[y * kDW + x] = { v, v, v, 1.0f };
                    }
                auto out_v = run_depth512(pat_v, 400);
                // Sample well away from top/bottom seam; note guided refine slightly smooths 1px stripes,
                // so check mean of even cols vs odd top vs odd bottom (all 3 tiers must be cleanly separated!)
                double mean_even = 0, mean_odd_top = 0, mean_odd_bot = 0;
                int c_e = 0, c_ot = 0, c_ob = 0;
                for (uint32_t y = 32; y < kDH - 32; y += 4) {
                    for (uint32_t x = 32; x < kDW - 32; x += 2) {
                        mean_even += out_v[y * kDW + x].r; ++c_e;
                        if (y < kDH / 2 - 16) { mean_odd_top += out_v[y * kDW + x + 1].r; ++c_ot; }
                        else if (y > kDH / 2 + 16) { mean_odd_bot += out_v[y * kDW + x + 1].r; ++c_ob; }
                    }
                }
                mean_even /= c_e; mean_odd_top /= c_ot; mean_odd_bot /= c_ob;

                // Pattern 2: Shifted 1 column (odd cols = 0.20, even top = 0.50, even bottom = 0.80)
                std::vector<Pixel4f> pat_s(kDW * kDH);
                for (uint32_t y = 0; y < kDH; ++y)
                    for (uint32_t x = 0; x < kDW; ++x) {
                        float v = ((x & 1u) == 1u) ? 0.20f : ((y < kDH / 2) ? 0.50f : 0.80f);
                        pat_s[y * kDW + x] = { v, v, v, 1.0f };
                    }
                auto out_s = run_depth512(pat_s, 420); // frame jump to reset EMA
                double s_lo = 0, s_mid = 0, s_hi = 0;
                int sc_lo = 0, sc_mid = 0, sc_hi = 0;
                for (uint32_t y = 32; y < kDH - 32; y += 4) {
                    for (uint32_t x = 32; x < kDW - 32; x += 2) {
                        s_lo += out_s[y * kDW + x + 1].r; ++sc_lo;
                        if (y < kDH / 2 - 16) { s_mid += out_s[y * kDW + x].r; ++sc_mid; }
                        else if (y > kDH / 2 + 16) { s_hi += out_s[y * kDW + x].r; ++sc_hi; }
                    }
                }
                s_lo /= sc_lo; s_mid /= sc_mid; s_hi /= sc_hi;

                // Pattern 3: Rotated 90 deg (even rows = 0.20, odd left = 0.50, odd right = 0.80)
                std::vector<Pixel4f> pat_r(kDW * kDH);
                for (uint32_t y = 0; y < kDH; ++y)
                    for (uint32_t x = 0; x < kDW; ++x) {
                        float v = ((y & 1u) == 0u) ? 0.20f : ((x < kDW / 2) ? 0.50f : 0.80f);
                        pat_r[y * kDW + x] = { v, v, v, 1.0f };
                    }
                auto out_r = run_depth512(pat_r, 440);
                double r_lo = 0, r_mid = 0, r_hi = 0;
                int rc_lo = 0, rc_mid = 0, rc_hi = 0;
                for (uint32_t y = 32; y < kDH - 32; y += 2) {
                    for (uint32_t x = 32; x < kDW - 32; x += 4) {
                        r_lo += out_r[y * kDW + x].r; ++rc_lo;
                        if (x < kDW / 2 - 16) { r_mid += out_r[(y + 1) * kDW + x].r; ++rc_mid; }
                        else if (x > kDW / 2 + 16) { r_hi += out_r[(y + 1) * kDW + x].r; ++rc_hi; }
                    }
                }
                r_lo /= rc_lo; r_mid /= rc_mid; r_hi /= rc_hi;

                std::printf("  [INFO] V15 512x512 Depth Stripes: vert(%.3f,%.3f,%.3f) shift(%.3f,%.3f,%.3f) rot(%.3f,%.3f,%.3f)\n",
                            mean_even, mean_odd_top, mean_odd_bot, s_lo, s_mid, s_hi, r_lo, r_mid, r_hi);
                CHECK(count_non_finite(out_v) == 0 && count_non_finite(out_s) == 0 && count_non_finite(out_r) == 0 &&
                      mean_odd_top > mean_even + 0.15 && mean_odd_bot > mean_odd_top + 0.15 &&
                      s_mid > s_lo + 0.15 && s_hi > s_mid + 0.15 &&
                      r_mid > r_lo + 0.15 && r_hi > r_mid + 0.15,
                      "V15: 512x512 alternating/shifted/rotated depth stripes separate all 3 tiers cleanly");

                // V11 GPU Depth EMA same-frame redraw idempotency check
                std::vector<Pixel4f> pat_narrow(kDW * kDH);
                for (uint32_t y = 0; y < kDH; ++y)
                    for (uint32_t x = 0; x < kDW; ++x) {
                        float v = (x < kDW / 2) ? 0.40f : 0.60f;
                        pat_narrow[y * kDW + x] = { v, v, v, 1.0f };
                    }
                (void)run_depth512(pat_v, 500);                // f500: wide range [0.2..0.8]
                auto ema_f501_a = run_depth512(pat_narrow, 501); // f501 first render (EMA blends wide->narrow)
                auto ema_f501_b = run_depth512(pat_narrow, 501); // f501 redraw (MUST NOT double-update EMA!)
                const float ema_diff = std::abs(ema_f501_a[256 * kDW + 400].r - ema_f501_b[256 * kDW + 400].r);
                std::printf("  [INFO] V11 Depth EMA same-frame redraw diff=%.6f\n", ema_diff);
                CHECK(ema_diff < 0.002f, "V11: GPU Depth EMA same-frame redraw is idempotent (no double-update)");

                g_active_obj_tex = hdr_tex.Get();
            }
        }

        // === TEST 6: 512px Overlap-Tiled 4K (3840x2160) Super-Resolution Hanning Blending Seam Test! ===
        {
            constexpr uint32_t k4KW = 3840;
            constexpr uint32_t k4KH = 2160;
            ComPtr<ID3D11Texture2D> tex_4k, stg_4k;
            D3D11_TEXTURE2D_DESC td4{};
            td4.Width = k4KW; td4.Height = k4KH; td4.MipLevels = 1; td4.ArraySize = 1;
            td4.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; td4.SampleDesc.Count = 1;
            td4.Usage = D3D11_USAGE_DEFAULT;
            td4.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_RENDER_TARGET;
            CHECK(SUCCEEDED(raw_dev->CreateTexture2D(&td4, nullptr, tex_4k.GetAddressOf())),
                  "Created 4K 3840x2160 HDR FP16 texture for overlap-tiled SR test");

            td4.Usage = D3D11_USAGE_STAGING; td4.BindFlags = 0; td4.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            CHECK(SUCCEEDED(raw_dev->CreateTexture2D(&td4, nullptr, stg_4k.GetAddressOf())),
                  "Created 4K staging readback texture");

            if (tex_4k && stg_4k) {
                std::vector<Pixel4f> grad4k(static_cast<size_t>(k4KW) * k4KH);
                for (uint32_t y = 0; y < k4KH; ++y) {
                    const float fy = static_cast<float>(y) / static_cast<float>(k4KH - 1);
                    for (uint32_t x = 0; x < k4KW; ++x) {
                        const float fx = static_cast<float>(x) / static_cast<float>(k4KW - 1);
                        // Non-trivial alpha gradient to verify tiled alpha preservation
                        grad4k[static_cast<size_t>(y) * k4KW + x] = { fx, fy, 0.25f + 0.5f * fx * fy, 0.25f + 0.75f * fx };
                    }
                }
                upload_fp16_wh(raw_ctx, tex_4k.Get(), k4KW, k4KH, grad4k);

                SCENE_INFO sc4{}; sc4.width = k4KW; sc4.height = k4KH; sc4.rate = 60; sc4.scale = 1;
                OBJECT_INFO ob4{}; ob4.width = k4KW; ob4.height = k4KH; ob4.frame = 70; ob4.effect_id = 777;
                FILTER_PROC_VIDEO fpv4{}; fpv4.scene = &sc4; fpv4.object = &ob4;
                fpv4.get_image_texture2d = &mock_get_image_texture2d;
                g_active_obj_tex = tex_4k.Get();

                auto fn_a4k = find_mod_fn(L"prepare_anime4k");
                g_call = MockModCall{};
                // Run REAL 512x512 (overlap=64, 9x5=45 tiles!) NON-UNIT GAIN (0.5x) FP16 ONNX SR across full 4K 3840x2160!
                g_call.num_args = { 1.0, 0.35, 0.75, 0.80, 1.0, 0.0, 512.0, 64.0, 0.0 };
                g_call.str_args[5] = p_sr_h;
                fn_a4k(&mp);
                token_track->value = static_cast<double>(g_call.res_int);
                auto t0 = std::chrono::high_resolution_clock::now();
                bool ok4k = f_disp->func_proc_video(&fpv4);
                auto out4k = readback_fp16_wh(raw_ctx, tex_4k.Get(), stg_4k.Get(), k4KW, k4KH);
                auto t1 = std::chrono::high_resolution_clock::now();
                double ms4k = std::chrono::duration<double, std::milli>(t1 - t0).count();

                // Verify EVERY pixel (full 4K + borders + alpha + non-unit 0.5x gain) AND vertical + horizontal + last-tile seams!
                float max_err_4k = 0.0f;
                float max_alpha_err_4k = 0.0f;
                float max_vseam_err = 0.0f;
                float max_hseam_err = 0.0f;
                int nf4k = 0;
                for (uint32_t y = 0; y < k4KH; ++y) {
                    for (uint32_t x = 0; x < k4KW; ++x) {
                        const auto& o = out4k[static_cast<size_t>(y) * k4KW + x];
                        const auto& r = grad4k[static_cast<size_t>(y) * k4KW + x];
                        if (!std::isfinite(o.r) || !std::isfinite(o.g) || !std::isfinite(o.b) || !std::isfinite(o.a)) {
                            ++nf4k;
                        } else {
                            float e = (std::max)({ std::abs(o.r - 0.5f * r.r), std::abs(o.g - 0.5f * r.g), std::abs(o.b - 0.5f * r.b) });
                            max_err_4k = (std::max)(max_err_4k, e);
                            max_alpha_err_4k = (std::max)(max_alpha_err_4k, std::abs(o.a - r.a));
                        }
                    }
                }
                // Vertical seams: every tile stride boundary (448*k), tile end (512 + 448*k), AND last-tile left edge (k4KW - 512)
                std::vector<uint32_t> vseams = { k4KW - 512u, k4KW - 448u };
                for (uint32_t sx = 448; sx < k4KW - 2; sx += 448) {
                    vseams.push_back(sx);
                    if (sx + 64 < k4KW - 2) vseams.push_back(sx + 64);
                }
                const float exp_dx = 0.5f / static_cast<float>(k4KW - 1);
                for (uint32_t sx : vseams) {
                    for (uint32_t y = 0; y < k4KH; ++y) {
                        const auto& a = out4k[static_cast<size_t>(y) * k4KW + sx - 1];
                        const auto& b = out4k[static_cast<size_t>(y) * k4KW + sx];
                        max_vseam_err = (std::max)(max_vseam_err, std::abs((b.r - a.r) - exp_dx));
                    }
                }
                // Horizontal seams: every tile stride boundary (448*k), tile end (512 + 448*k), AND last-tile top edge (k4KH - 512)
                std::vector<uint32_t> hseams = { k4KH - 512u, k4KH - 448u };
                for (uint32_t sy = 448; sy < k4KH - 2; sy += 448) {
                    hseams.push_back(sy);
                    if (sy + 64 < k4KH - 2) hseams.push_back(sy + 64);
                }
                const float exp_dy = 0.5f / static_cast<float>(k4KH - 1);
                for (uint32_t sy : hseams) {
                    for (uint32_t x = 0; x < k4KW; ++x) {
                        const auto& a = out4k[static_cast<size_t>(sy - 1) * k4KW + x];
                        const auto& b = out4k[static_cast<size_t>(sy) * k4KW + x];
                        max_hseam_err = (std::max)(max_hseam_err, std::abs((b.g - a.g) - exp_dy));
                    }
                }
                std::printf("  [INFO] 4K (3840x2160) 512px Hanning Tiled 0.5x FP16 SR: %.1f ms | max_err=%.5f | a_err=%.5f | vseam=%.5f | hseam=%.5f | nf=%d\n",
                            ms4k, max_err_4k, max_alpha_err_4k, max_vseam_err, max_hseam_err, nf4k);
                CHECK(ok4k && nf4k == 0 && max_err_4k < 0.015f && max_alpha_err_4k < 0.005f &&
                      max_vseam_err < 0.005f && max_hseam_err < 0.005f,
                      "4K 3840x2160 512px Hanning SR (0.5x gain + alpha) passed full-pixel, vertical, horizontal & border seam checks!");

                g_active_obj_tex = hdr_tex.Get();
            }
        }

        DeleteFileA(p_sr.c_str());
        DeleteFileA(p_sr_h.c_str());
        DeleteFileA(p_rvm.c_str());
        DeleteFileA(p_rife.c_str());
        DeleteFileA(p_sam2.c_str());
        DeleteFileA(p_lama.c_str());
        DeleteFileA(p_dep512.c_str());
    } else {
        std::printf("  [INFO] Skipping live ONNX tests (onnxruntime.dll not present on system)\n");
    }

    // === TEST 7: Missing-.onnx Graceful Fallback + All 6 Direct Filters + Aul2GpuTimerRing ===
    {
        auto fn_dep = find_mod_fn(L"prepare_depth_relight");
        std::vector<Pixel4f> clean(kW * kH, { 0.4f, 0.5f, 0.6f, 1.0f });
        inject_poison_pixels(clean);
        upload_fp16(raw_ctx, hdr_tex.Get(), clean);

        g_call = MockModCall{};
        g_call.num_args = { 0.0, 1.0, 3.0, 0.4, -0.35, 1.1, 1.0, 0.95, 0.85, 1.5, 0.4, 0.35, 0.25, 0.4, 0.55, 0.75 };
        g_call.str_args[16] = "C:\\__smartfx_nonexistent_test_model__.onnx";
        fn_dep(&mp);
        CHECK(g_call.res_int > 0 && dispatch_token(g_call.res_int, 80),
              "DirectML/ORT missing-.onnx graceful fallback succeeded without crash");

        CHECK(f_a4k->func_proc_video(&fpv) && f_depth->func_proc_video(&fpv) &&
              f_matte->func_proc_video(&fpv) && f_den->func_proc_video(&fpv) &&
              f_rife->func_proc_video(&fpv) && f_lama->func_proc_video(&fpv),
              "All 6 user-facing .auf2 filters executed directly cleanly");

        // Flush GPU and run 2 more calls so triple-buffered Aul2GpuTimerRing resolves non-blockingly!
        raw_ctx->Flush();
        Sleep(20);
        f_a4k->func_proc_video(&fpv);
        f_depth->func_proc_video(&fpv);
        g_call = MockModCall{};
        fn_caps(&mp);
        std::printf("  [INFO] Aul2GpuTimerRing hardware GPU time: %d us (%.3f ms)\n",
                    g_call.res_table_int["gpu_time_us"],
                    static_cast<double>(g_call.res_table_int["gpu_time_us"]) / 1000.0);
        CHECK(g_call.res_table_int["gpu_time_us"] > 0,
              "Aul2GpuTimerRing reported real non-zero hardware GPU execution time");
    }

    // === TEST 7.5: Control Center Runtime Settings Wiring (enabled, use_directml, fp16_inference, max_infer_res) ===
    {
        auto ctrl = reinterpret_cast<aul2box_ctrl::PluginControlFn>(GetProcAddress(hmod, "Aul2Box_PluginControl"));
        auto fn_init_cfg = reinterpret_cast<void (*)(CONFIG_HANDLE*)>(GetProcAddress(hmod, "InitializeConfig"));
        auto fn_status = find_mod_fn(L"dispatch_status");
        CHECK(ctrl && fn_init_cfg && fn_status, "SmartFX exposes Control Center, InitializeConfig, and dispatch_status");
        if (ctrl && fn_init_cfg && fn_status) {
            wchar_t tmp_root[MAX_PATH] = {};
            GetTempPathW(MAX_PATH, tmp_root);
            std::wstring cfg_dir = std::wstring(tmp_root) + L"SmartFX_CtrlTest_" + std::to_wstring(GetCurrentProcessId());
            CreateDirectoryW(cfg_dir.c_str(), nullptr);
            CONFIG_HANDLE mock_cfg{};
            mock_cfg.app_data_path = cfg_dir.c_str();
            fn_init_cfg(&mock_cfg);
            aul2box_ctrl::set_app_data_path(cfg_dir.c_str());

            // FP32 internal neural working surfaces + CPU-only ORT + 512px max_infer_res
            aul2box_ctrl::write_setting(aul2box_ctrl::kPluginSmartFX, 1, 0); // use_directml = 0
            aul2box_ctrl::write_setting(aul2box_ctrl::kPluginSmartFX, 2, 0); // fp16_inference = 0 (FP32)
            aul2box_ctrl::write_setting(aul2box_ctrl::kPluginSmartFX, 3, 0); // max_infer_res = 512
            CHECK(ctrl(aul2box_ctrl::kCtrlReloadSettings, 0, nullptr, 0), "SmartFX reloaded CPU/FP32/512 settings");
            CHECK(f_a4k->func_proc_video(&fpv) && f_depth->func_proc_video(&fpv),
                  "SmartFX FP32 internal compute path rendered cleanly with zero warnings");

            // Disabled state: dispatch marks receipt unavailable & passthrough
            CHECK(ctrl(aul2box_ctrl::kCtrlSetEnabled, 0, nullptr, 0), "SmartFX disabled via Control Center");
            auto fn_a4k = find_mod_fn(L"prepare_anime4k");
            g_call = MockModCall{};
            g_call.num_args = { 1.0, 0.35, 0.75, 0.80, 1.0 };
            fn_a4k(&mp);
            const int dis_tok = g_call.res_int;
            CHECK(dis_tok > 0 && dispatch_token(dis_tok, 99), "Disabled SmartFX dispatch returned cleanly");
            g_call = MockModCall{};
            g_call.num_args = { static_cast<double>(dis_tok) };
            fn_status(&mp);
            CHECK(g_call.res_int == aul2_dispatch::unavailable,
                  "Disabled SmartFX explicitly marked dispatch receipt unavailable");

            // Restore defaults
            aul2box_ctrl::write_setting(aul2box_ctrl::kPluginSmartFX, 0, 1);
            aul2box_ctrl::write_setting(aul2box_ctrl::kPluginSmartFX, 1, 1);
            aul2box_ctrl::write_setting(aul2box_ctrl::kPluginSmartFX, 2, 1);
            aul2box_ctrl::write_setting(aul2box_ctrl::kPluginSmartFX, 3, 2);
            CHECK(ctrl(aul2box_ctrl::kCtrlReloadSettings, 0, nullptr, 0), "SmartFX restored default settings");

            DeleteFileW((cfg_dir + L"\\Aul2Box\\settings.ini").c_str());
            RemoveDirectoryW((cfg_dir + L"\\Aul2Box").c_str());
            RemoveDirectoryW(cfg_dir.c_str());
        }
    }

    // === TEST 8: Multi-Slot PublicSDK D3D11StateGuard + clear_cache + D3D11 Debug Layer + ZERO COM LEAKS ===
    {
        // Inner scope ensures all sentinel COM views/resources are released before final refcount audit!
        {
            // Pre-bind multiple non-null CS SRVs (4 slots), CS UAVs (2 slots), CS CB, CS Sampler, and full viewport,
            // execute a multi-pass filter, and assert EVERY slot & viewport field is restored identically!
            ComPtr<ID3D11Texture2D> s_srv_tex[4], s_uav_tex[2];
            ComPtr<ID3D11ShaderResourceView>  s_srvs[4];
            ComPtr<ID3D11UnorderedAccessView> s_uavs[2];
            ComPtr<ID3D11Buffer>              s_cb;
            ComPtr<ID3D11SamplerState>        s_samp;
            D3D11_TEXTURE2D_DESC sd_t{};
            sd_t.Width = 16; sd_t.Height = 16; sd_t.MipLevels = 1; sd_t.ArraySize = 1;
            sd_t.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; sd_t.SampleDesc.Count = 1;
            sd_t.Usage = D3D11_USAGE_DEFAULT;
            sd_t.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            for (int i = 0; i < 4; ++i) {
                raw_dev->CreateTexture2D(&sd_t, nullptr, s_srv_tex[i].GetAddressOf());
                raw_dev->CreateShaderResourceView(s_srv_tex[i].Get(), nullptr, s_srvs[i].GetAddressOf());
            }
            sd_t.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
            for (int i = 0; i < 2; ++i) {
                raw_dev->CreateTexture2D(&sd_t, nullptr, s_uav_tex[i].GetAddressOf());
                raw_dev->CreateUnorderedAccessView(s_uav_tex[i].Get(), nullptr, s_uavs[i].GetAddressOf());
            }
            D3D11_BUFFER_DESC s_cbd{};
            s_cbd.ByteWidth = 64; s_cbd.Usage = D3D11_USAGE_DEFAULT; s_cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
            raw_dev->CreateBuffer(&s_cbd, nullptr, s_cb.GetAddressOf());
            D3D11_SAMPLER_DESC s_sd{};
            s_sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
            s_sd.AddressU = s_sd.AddressV = s_sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
            raw_dev->CreateSamplerState(&s_sd, s_samp.GetAddressOf());

            ID3D11ShaderResourceView*  pre_srvs[4] = { s_srvs[0].Get(), s_srvs[1].Get(), s_srvs[2].Get(), s_srvs[3].Get() };
            ID3D11UnorderedAccessView* pre_uavs[2] = { s_uavs[0].Get(), s_uavs[1].Get() };
            ID3D11Buffer*              pre_cbs[1]  = { s_cb.Get() };
            ID3D11SamplerState*        pre_smp[1]  = { s_samp.Get() };
            D3D11_VIEWPORT full_vp{ 7.0f, 11.0f, 123.0f, 97.0f, 0.125f, 0.875f };
            raw_ctx->RSSetViewports(1, &full_vp);
            raw_ctx->CSSetShaderResources(0, 4, pre_srvs);
            raw_ctx->CSSetUnorderedAccessViews(0, 2, pre_uavs, nullptr);
            raw_ctx->CSSetConstantBuffers(0, 1, pre_cbs);
            raw_ctx->CSSetSamplers(0, 1, pre_smp);

            CHECK(f_a4k->func_proc_video(&fpv), "Multi-slot StateGuard target filter executed");

            D3D11_VIEWPORT after_vp{};
            UINT vp_cnt = 1;
            raw_ctx->RSGetViewports(&vp_cnt, &after_vp);
            ID3D11ShaderResourceView*  post_srvs[4] = {};
            ID3D11UnorderedAccessView* post_uavs[2] = {};
            ID3D11Buffer*              post_cbs[1]  = {};
            ID3D11SamplerState*        post_smp[1]  = {};
            raw_ctx->CSGetShaderResources(0, 4, post_srvs);
            raw_ctx->CSGetUnorderedAccessViews(0, 2, post_uavs);
            raw_ctx->CSGetConstantBuffers(0, 1, post_cbs);
            raw_ctx->CSGetSamplers(0, 1, post_smp);

            bool clean_state = (vp_cnt == 1 &&
                                after_vp.TopLeftX == 7.0f && after_vp.TopLeftY == 11.0f &&
                                after_vp.Width == 123.0f && after_vp.Height == 97.0f &&
                                after_vp.MinDepth == 0.125f && after_vp.MaxDepth == 0.875f &&
                                post_cbs[0] == pre_cbs[0] && post_smp[0] == pre_smp[0]);
            for (int i = 0; i < 4; ++i) {
                if (post_srvs[i] != pre_srvs[i]) clean_state = false;
                if (post_srvs[i]) post_srvs[i]->Release();
            }
            for (int i = 0; i < 2; ++i) {
                if (post_uavs[i] != pre_uavs[i]) clean_state = false;
                if (post_uavs[i]) post_uavs[i]->Release();
            }
            if (post_cbs[0]) post_cbs[0]->Release();
            if (post_smp[0]) post_smp[0]->Release();

            // Unbind sentinels before clear_cache & refcount check
            ID3D11ShaderResourceView*  null_srvs[4] = {};
            ID3D11UnorderedAccessView* null_uavs[2] = {};
            ID3D11Buffer*              null_cbs[1]  = {};
            ID3D11SamplerState*        null_smp[1]  = {};
            raw_ctx->CSSetShaderResources(0, 4, null_srvs);
            raw_ctx->CSSetUnorderedAccessViews(0, 2, null_uavs, nullptr);
            raw_ctx->CSSetConstantBuffers(0, 1, null_cbs);
            raw_ctx->CSSetSamplers(0, 1, null_smp);
            CHECK(clean_state,
                  "PublicSDK D3D11StateGuard restored all 6 viewport fields + 4 CS SRVs + 2 CS UAVs + CB + Sampler");
        }

        g_call = MockModCall{};
        fn_caps(&mp);
        int vram_before = g_call.res_table_int["vram_used_kb"];
        CHECK(vram_before > 0, "VRAM pool & interop/shared surfaces active prior to clear_cache");

        auto fn_clr = find_mod_fn(L"clear_cache");
        CHECK(fn_clr != nullptr, "Resolved SmartFX.clear_cache");
        g_call = MockModCall{};
        fn_clr(&mp);
        ComPtr<ID3D11ShaderResourceView> d_clr, n_clr, m_clr;
        d_clr.Attach(fn_depth_srv());
        n_clr.Attach(fn_normal_srv());
        m_clr.Attach(fn_matte_srv());
        Aul2AovMeta meta_clr{}; meta_clr.struct_size = sizeof(Aul2AovMeta);
        CHECK(g_call.res_bool && d_clr == nullptr && n_clr == nullptr && m_clr == nullptr &&
              !fn_aov_meta(aul2box_bus::kAovChannelDepth, &meta_clr),
              "SmartFX.clear_cache freed 100% of VRAM pool, shared SRVs & AOV metadata");

        CHECK(f_a4k->func_proc_video(&fpv), "Post-purge render executed flush_vram_reclaim() cleanly");
        g_host_state.clear_cache_fn(nullptr);

        g_call = MockModCall{};
        fn_caps(&mp);
        std::printf("  [INFO] VRAM KB before purge=%d -> after final clear_cache=%d\n",
                    vram_before, g_call.res_table_int["vram_used_kb"]);
        CHECK(g_call.res_table_int["vram_used_kb"] == 0, "Host clear_cache handler freed 100% of VRAM & D3D12 interop");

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
                UINT64 msg_cnt = iq->GetNumStoredMessages();
                UINT64 warn_err_cnt = 0;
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
                                ++warn_err_cnt;
                            }
                        }
                    }
                }
                CHECK(warn_err_cnt == 0, "D3D11 Debug Layer reported 0 errors and 0 warnings");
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
        CHECK(ctx_rc == 0 && dev_rc == 0, "ZERO D3D11 COM LEAKS (ctx_rc=0, dev_rc=0)");
    }

    std::printf("\n=== SmartFX v1.0.0 Verification Summary: %s (failures=%d) ===\n",
                g_failures == 0 ? "ALL PASSED" : "FAILED", g_failures);
    return g_failures == 0 ? 0 : 1;
}
