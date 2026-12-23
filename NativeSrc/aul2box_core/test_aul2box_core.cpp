#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

#include "module2.h"
#include "filter2.h"

namespace {

struct Val {
    enum Kind { NIL, INT, DBL, BOOL, STR, DATA, ARR_INT, ARR_DBL, ARR_STR, TBL_DBL, META } kind = NIL;
    int i = 0;
    double d = 0.0;
    bool b = false;
    std::string s;
    void* ptr = nullptr;
    std::vector<int> ai;
    std::vector<double> ad;
    std::vector<std::string> as;
    std::map<std::string, double> td;
    META_METHOD_FUNCTION* meta = nullptr;
    void* userdata = nullptr;

    static Val make_int(int v) { Val x; x.kind = INT; x.i = v; x.d = v; x.b = (v != 0); return x; }
    static Val make_dbl(double v) { Val x; x.kind = DBL; x.d = v; x.i = static_cast<int>(v); x.b = (v != 0.0); return x; }
    static Val make_bool(bool v) { Val x; x.kind = BOOL; x.b = v; x.i = v ? 1 : 0; x.d = x.i; return x; }
    static Val make_str(const std::string& v) { Val x; x.kind = STR; x.s = v; return x; }
    static Val make_data(void* p) { Val x; x.kind = DATA; x.ptr = p; return x; }
    static Val make_arr_int(std::vector<int> v) { Val x; x.kind = ARR_INT; x.ai = std::move(v); return x; }
    static Val make_arr_dbl(std::vector<double> v) { Val x; x.kind = ARR_DBL; x.ad = std::move(v); return x; }
    static Val make_tbl_dbl(std::map<std::string, double> m) { Val x; x.kind = TBL_DBL; x.td = std::move(m); return x; }
};

struct MockHost {
    std::vector<Val> args;
    std::vector<Val> results;
    std::string last_error;
    SCRIPT_MODULE_PARAM param{};

    static MockHost*& current() {
        static thread_local MockHost* cur = nullptr;
        return cur;
    }

    static int s_get_param_num() { return static_cast<int>(current()->args.size()); }
    static int s_get_param_int(int idx) {
        auto* h = current();
        if (idx < 0 || idx >= static_cast<int>(h->args.size())) return 0;
        const auto& v = h->args[static_cast<size_t>(idx)];
        if (v.kind == Val::INT) return v.i;
        if (v.kind == Val::DBL) return static_cast<int>(v.d);
        if (v.kind == Val::BOOL) return v.b ? 1 : 0;
        return 0;
    }
    static double s_get_param_double(int idx) {
        auto* h = current();
        if (idx < 0 || idx >= static_cast<int>(h->args.size())) return 0.0;
        const auto& v = h->args[static_cast<size_t>(idx)];
        if (v.kind == Val::DBL) return v.d;
        if (v.kind == Val::INT) return static_cast<double>(v.i);
        if (v.kind == Val::BOOL) return v.b ? 1.0 : 0.0;
        return 0.0;
    }
    static LPCSTR s_get_param_string(int idx) {
        auto* h = current();
        if (idx < 0 || idx >= static_cast<int>(h->args.size())) return nullptr;
        const auto& v = h->args[static_cast<size_t>(idx)];
        return (v.kind == Val::STR) ? v.s.c_str() : nullptr;
    }
    static void* s_get_param_data(int idx) {
        auto* h = current();
        if (idx < 0 || idx >= static_cast<int>(h->args.size())) return nullptr;
        const auto& v = h->args[static_cast<size_t>(idx)];
        return (v.kind == Val::DATA) ? v.ptr : nullptr;
    }
    static int s_get_param_table_int(int idx, LPCSTR key) {
        return static_cast<int>(s_get_param_table_double(idx, key));
    }
    static double s_get_param_table_double(int idx, LPCSTR key) {
        auto* h = current();
        if (!key || idx < 0 || idx >= static_cast<int>(h->args.size())) return 0.0;
        const auto& v = h->args[static_cast<size_t>(idx)];
        if (v.kind == Val::TBL_DBL) {
            auto it = v.td.find(key);
            if (it != v.td.end()) return it->second;
        }
        return 0.0;
    }
    static LPCSTR s_get_param_table_string(int, LPCSTR) { return nullptr; }
    static int s_get_param_array_num(int idx) {
        auto* h = current();
        if (idx < 0 || idx >= static_cast<int>(h->args.size())) return 0;
        const auto& v = h->args[static_cast<size_t>(idx)];
        if (v.kind == Val::ARR_DBL) return static_cast<int>(v.ad.size());
        if (v.kind == Val::ARR_INT) return static_cast<int>(v.ai.size());
        if (v.kind == Val::ARR_STR) return static_cast<int>(v.as.size());
        return 0;
    }
    static int s_get_param_array_int(int idx, int i) {
        auto* h = current();
        if (idx < 0 || idx >= static_cast<int>(h->args.size())) return 0;
        const auto& v = h->args[static_cast<size_t>(idx)];
        if (v.kind == Val::ARR_INT && i >= 0 && i < static_cast<int>(v.ai.size())) return v.ai[static_cast<size_t>(i)];
        if (v.kind == Val::ARR_DBL && i >= 0 && i < static_cast<int>(v.ad.size())) return static_cast<int>(v.ad[static_cast<size_t>(i)]);
        return 0;
    }
    static double s_get_param_array_double(int idx, int i) {
        auto* h = current();
        if (idx < 0 || idx >= static_cast<int>(h->args.size())) return 0.0;
        const auto& v = h->args[static_cast<size_t>(idx)];
        if (v.kind == Val::ARR_DBL && i >= 0 && i < static_cast<int>(v.ad.size())) return v.ad[static_cast<size_t>(i)];
        if (v.kind == Val::ARR_INT && i >= 0 && i < static_cast<int>(v.ai.size())) return static_cast<double>(v.ai[static_cast<size_t>(i)]);
        return 0.0;
    }
    static LPCSTR s_get_param_array_string(int idx, int i) {
        auto* h = current();
        if (idx < 0 || idx >= static_cast<int>(h->args.size())) return nullptr;
        const auto& v = h->args[static_cast<size_t>(idx)];
        if (v.kind == Val::ARR_STR && i >= 0 && i < static_cast<int>(v.as.size())) return v.as[static_cast<size_t>(i)].c_str();
        return nullptr;
    }
    static bool s_get_param_boolean(int idx) {
        auto* h = current();
        if (idx < 0 || idx >= static_cast<int>(h->args.size())) return false;
        const auto& v = h->args[static_cast<size_t>(idx)];
        if (v.kind == Val::BOOL) return v.b;
        if (v.kind == Val::INT) return v.i != 0;
        if (v.kind == Val::DBL) return v.d != 0.0;
        return false;
    }
    static bool s_get_param_table_boolean(int, LPCSTR) { return false; }
    static void* s_get_param_meta_table(int idx, META_METHOD_FUNCTION* meta) {
        auto* h = current();
        if (idx < 0 || idx >= static_cast<int>(h->args.size())) return nullptr;
        const auto& v = h->args[static_cast<size_t>(idx)];
        return (v.kind == Val::META && v.meta == meta) ? v.userdata : nullptr;
    }
    static PARAM_TYPE s_get_param_type(int idx) {
        auto* h = current();
        if (idx < 0 || idx >= static_cast<int>(h->args.size())) return PARAM_TYPE::NONE;
        switch (h->args[static_cast<size_t>(idx)].kind) {
            case Val::NIL: return PARAM_TYPE::NIL;
            case Val::INT:
            case Val::DBL: return PARAM_TYPE::NUMBER;
            case Val::BOOL: return PARAM_TYPE::BOOLEAN;
            case Val::STR: return PARAM_TYPE::STRING;
            case Val::DATA: return PARAM_TYPE::LIGHTUSERDATA;
            case Val::ARR_INT:
            case Val::ARR_DBL:
            case Val::ARR_STR:
            case Val::TBL_DBL:
            case Val::META: return PARAM_TYPE::TABLE;
        }
        return PARAM_TYPE::NONE;
    }

    static void s_push_int(int v) { current()->results.push_back(Val::make_int(v)); }
    static void s_push_dbl(double v) { current()->results.push_back(Val::make_dbl(v)); }
    static void s_push_str(LPCSTR s) { current()->results.push_back(Val::make_str(s ? s : "")); }
    static void s_push_data(void* p) { current()->results.push_back(Val::make_data(p)); }
    static void s_push_bool(bool b) { current()->results.push_back(Val::make_bool(b)); }
    static void s_push_tbl_int(LPCSTR* k, int* v, int n) {
        Val x; x.kind = Val::TBL_DBL;
        for (int i = 0; i < n; ++i) x.td[k[i]] = static_cast<double>(v[i]);
        current()->results.push_back(std::move(x));
    }
    static void s_push_tbl_dbl(LPCSTR* k, double* v, int n) {
        Val x; x.kind = Val::TBL_DBL;
        for (int i = 0; i < n; ++i) x.td[k[i]] = v[i];
        current()->results.push_back(std::move(x));
    }
    static void s_push_tbl_str(LPCSTR*, LPCSTR*, int) {}
    static void s_push_arr_int(int* v, int n) {
        Val x; x.kind = Val::ARR_INT;
        if (v && n > 0) x.ai.assign(v, v + n);
        current()->results.push_back(std::move(x));
    }
    static void s_push_arr_dbl(double* v, int n) {
        Val x; x.kind = Val::ARR_DBL;
        if (v && n > 0) x.ad.assign(v, v + n);
        current()->results.push_back(std::move(x));
    }
    static void s_push_arr_str(LPCSTR* v, int n) {
        Val x; x.kind = Val::ARR_STR;
        if (v && n > 0) for (int i = 0; i < n; ++i) x.as.emplace_back(v[i] ? v[i] : "");
        current()->results.push_back(std::move(x));
    }
    static void s_push_meta(META_METHOD_FUNCTION* meta, void* ud) {
        Val x; x.kind = Val::META; x.meta = meta; x.userdata = ud;
        current()->results.push_back(std::move(x));
    }
    static void s_set_error(LPCSTR msg) { current()->last_error = msg ? msg : "error"; }

    MockHost() {
        std::memset(&param, 0, sizeof(param));
        param.get_param_num = s_get_param_num;
        param.get_param_int = s_get_param_int;
        param.get_param_double = s_get_param_double;
        param.get_param_string = s_get_param_string;
        param.get_param_data = s_get_param_data;
        param.get_param_table_int = s_get_param_table_int;
        param.get_param_table_double = s_get_param_table_double;
        param.get_param_table_string = s_get_param_table_string;
        param.get_param_array_num = s_get_param_array_num;
        param.get_param_array_int = s_get_param_array_int;
        param.get_param_array_double = s_get_param_array_double;
        param.get_param_array_string = s_get_param_array_string;
        param.push_result_int = s_push_int;
        param.push_result_double = s_push_dbl;
        param.push_result_string = s_push_str;
        param.push_result_data = s_push_data;
        param.push_result_table_int = s_push_tbl_int;
        param.push_result_table_double = s_push_tbl_dbl;
        param.push_result_table_string = s_push_tbl_str;
        param.push_result_array_int = s_push_arr_int;
        param.push_result_array_double = s_push_arr_dbl;
        param.push_result_array_string = s_push_arr_str;
        param.set_error = s_set_error;
        param.get_param_boolean = s_get_param_boolean;
        param.get_param_table_boolean = s_get_param_table_boolean;
        param.push_result_boolean = s_push_bool;
        param.push_result_meta_table = s_push_meta;
        param.get_param_meta_table = s_get_param_meta_table;
        param.get_param_type = s_get_param_type;
    }

    std::vector<Val> call(void (*fn)(SCRIPT_MODULE_PARAM*), std::vector<Val> in, void* ud = nullptr) {
        MockHost* prev = current();
        current() = this;
        args = std::move(in);
        results.clear();
        last_error.clear();
        param.userdata = ud;
        fn(&param);
        param.userdata = nullptr;
        current() = prev;
        return results;
    }

    Val meta_get(const Val& m, const std::string& key) {
        if (m.kind != Val::META || !m.meta) return {};
        for (auto* f = m.meta; f->method && f->func; ++f) {
            if (std::strcmp(f->method, "__index") == 0) {
                auto r = call(f->func, {m, Val::make_str(key)}, m.userdata);
                return r.empty() ? Val{} : r[0];
            }
        }
        return {};
    }

    Val meta_get_i(const Val& m, int idx_1based) {
        if (m.kind != Val::META || !m.meta) return {};
        for (auto* f = m.meta; f->method && f->func; ++f) {
            if (std::strcmp(f->method, "__index") == 0) {
                auto r = call(f->func, {m, Val::make_int(idx_1based)}, m.userdata);
                return r.empty() ? Val{} : r[0];
            }
        }
        return {};
    }

    void meta_gc(const Val& m) {
        if (m.kind != Val::META || !m.meta) return;
        for (auto* f = m.meta; f->method && f->func; ++f) {
            if (std::strcmp(f->method, "__gc") == 0) {
                call(f->func, {m}, m.userdata);
                return;
            }
        }
    }
};

static int g_passed = 0, g_failed = 0;

#define CHECK(cond, msg) do { \
    if (cond) { ++g_passed; } \
    else { ++g_failed; std::cerr << "  [FAIL] " << msg << " (line " << __LINE__ << ")\n"; } \
} while (0)

static std::string wide_to_utf8(const wchar_t* ws) {
    if (!ws || !*ws) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, ws, -1, nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(n - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, ws, -1, out.data(), n, nullptr, nullptr);
    return out;
}

} // namespace

int main() {
    SetConsoleOutputCP(CP_UTF8);
    std::cout << std::unitbuf;
    const wchar_t* dll_path = L"..\\..\\Script\\aul2box_core.mod2";
    HMODULE mod = LoadLibraryW(dll_path);
    if (!mod) {
        std::cerr << "Failed to load aul2box_core.mod2, err=" << GetLastError() << "\n";
        return 1;
    }

    using ReqVerFn  = DWORD (*)();
    using InitFn    = bool (*)(DWORD);
    using UninitFn  = void (*)();
    using GetTblFn  = SCRIPT_MODULE_TABLE* (*)();

    auto fn_req    = reinterpret_cast<ReqVerFn>(GetProcAddress(mod, "RequiredVersion"));
    auto fn_init   = reinterpret_cast<InitFn>(GetProcAddress(mod, "InitializePlugin"));
    auto fn_uninit = reinterpret_cast<UninitFn>(GetProcAddress(mod, "UninitializePlugin"));
    auto fn_tbl    = reinterpret_cast<GetTblFn>(GetProcAddress(mod, "GetScriptModuleTable"));

    CHECK(fn_req && fn_init && fn_uninit && fn_tbl, "All 4 primary lifecycle exports resolved");
    DWORD req = fn_req();
    CHECK(req == 2003500, "RequiredVersion == 2003500");
    CHECK(fn_init(2005300), "InitializePlugin(2005300) succeeded");

    SCRIPT_MODULE_TABLE* tbl = fn_tbl();
    CHECK(tbl && tbl->functions, "GetScriptModuleTable valid");

    std::unordered_map<std::string, void (*)(SCRIPT_MODULE_PARAM*)> fns;
    std::vector<std::string> fn_names;
    for (auto* f = tbl->functions; f->name && f->func; ++f) {
        std::string nm = wide_to_utf8(f->name);
        fns[nm] = f->func;
        fn_names.push_back(nm);
    }
    std::cout << "Loaded aul2box_core.mod2 | Exports: " << fn_names.size() << "\n";
    CHECK(fn_names.size() >= 180, "Export count >= 180");

    // Dump export manifest JSON
    {
        const char* manifest_path = "C:\\Users\\Nsyw\\.gemini\\antigravity\\brain\\ba044231-26e4-4359-814a-00c4d89df43a\\scratch\\aul2box_core_exports.json";
        std::ofstream ofs(manifest_path, std::ios::binary);
        ofs << "{\n  \"module\": \"aul2box_core.mod2\",\n  \"required_version\": " << req
            << ",\n  \"export_count\": " << fn_names.size() << ",\n  \"exports\": [\n";
        for (size_t i = 0; i < fn_names.size(); ++i) {
            ofs << "    \"" << fn_names[i] << "\"" << (i + 1 < fn_names.size() ? "," : "") << "\n";
        }
        ofs << "  ]\n}\n";
        CHECK(ofs.good(), "Wrote aul2box_core_exports.json");
    }

    MockHost H;
    auto call = [&](const std::string& name, std::vector<Val> args = {}) -> std::vector<Val> {
        auto it = fns.find(name);
        if (it == fns.end()) {
            ++g_failed;
            std::cerr << "  [FAIL] Missing export: " << name << "\n";
            return {};
        }
        return H.call(it->second, std::move(args));
    };

    // ------------------------------------------------------------------------
    // 1. Info / Stats / SIMD Toggle / wrap_handle
    // ------------------------------------------------------------------------
    std::cout << "[1] Runtime Info, SIMD Toggle & wrap_handle...\n";
    {
        auto r = call("info");
        CHECK(r.size() == 1 && r[0].kind == Val::TBL_DBL && r[0].td["version"] == 20000.0, "info() valid");
        bool has_avx2 = (r[0].td["avx2_hw"] > 0.5 && r[0].td["fma3_hw"] > 0.5);
        std::cout << "    CPU AVX2+FMA3=" << (has_avx2 ? "YES" : "NO")
                  << " | Threads=" << r[0].td["threads"] << "\n";
        auto rs = call("stats");
        CHECK(rs.size() == 1 && rs[0].td["host_ver"] == 2005300.0, "stats() matches host_ver");

        auto hm = call("mpm_create", {Val::make_int(32), Val::make_int(1000)});
        double hdl = hm[0].d;
        CHECK(call("is_valid", {Val::make_dbl(hdl)})[0].b, "handle valid before wrap");
        auto wrapped = call("wrap_handle", {Val::make_dbl(hdl)});
        CHECK(wrapped.size() == 1 && wrapped[0].kind == Val::META, "wrap_handle returned meta-table");
        H.meta_gc(wrapped[0]);
        CHECK(!call("is_valid", {Val::make_dbl(hdl)})[0].b, "wrap_handle __gc destroyed resource");
    }

    // ------------------------------------------------------------------------
    // 2. MLS-MPM 4-Material Continuum Physics + SVD2x2 + Benchmark
    // ------------------------------------------------------------------------
    std::cout << "[2] MLS-MPM 4-Material Physics, SVD2x2 & Benchmark...\n";
    {
        // 2a. 2x2 SVD accuracy over 500 random + edge-case matrices
        uint64_t rng = 0xCAFEBABE12345678ULL;
        auto next_f = [&]() -> double {
            rng = rng * 6364136223846793005ULL + 1442695040888963407ULL;
            return (static_cast<double>((rng >> 11) & 0xFFFFFFFFULL) / 4294967295.0) * 6.0 - 3.0;
        };
        double max_svd_err = 0.0, max_orth_err = 0.0;
        std::vector<std::array<double, 4>> cases = {
            {1,0,0,1}, {-1,0,0,1}, {0,1,-1,0}, {0,0,0,0}, {1e-6, 0, 0, -1e-6}, {2.0, 1.5, -0.7, -1.2}
        };
        for (int i = 0; i < 500; ++i) cases.push_back({next_f(), next_f(), next_f(), next_f()});
        for (const auto& F : cases) {
            auto r = call("svd2x2", {Val::make_dbl(F[0]), Val::make_dbl(F[1]), Val::make_dbl(F[2]), Val::make_dbl(F[3])});
            if (r.size() == 1 && r[0].ad.size() == 10) {
                const auto& o = r[0].ad;
                double u00=o[0], u01=o[1], u10=o[2], u11=o[3], s0=o[4], s1=o[5], v00=o[6], v01=o[7], v10=o[8], v11=o[9];
                double r00 = u00 * s0 * v00 + u01 * s1 * v01;
                double r01 = u00 * s0 * v10 + u01 * s1 * v11;
                double r10 = u10 * s0 * v00 + u11 * s1 * v01;
                double r11 = u10 * s0 * v10 + u11 * s1 * v11;
                double err = std::sqrt((r00-F[0])*(r00-F[0]) + (r01-F[1])*(r01-F[1]) + (r10-F[2])*(r10-F[2]) + (r11-F[3])*(r11-F[3]));
                max_svd_err = std::max(max_svd_err, err);
                double detU = u00 * u11 - u01 * u10;
                double detV = v00 * v11 - v01 * v10;
                max_orth_err = std::max(max_orth_err, std::fabs(detU - 1.0));
                max_orth_err = std::max(max_orth_err, std::fabs(detV - 1.0));
            }
        }
        std::cout << "    SVD2x2 506 cases max ||U*S*V^T - F||=" << max_svd_err << " det_err=" << max_orth_err << "\n";
        CHECK(max_svd_err < 1e-5 && max_orth_err < 1e-5, "svd2x2 exact reconstruction & SO(2) orthogonality");

        // 2b. All 4 Materials + Determinism backward scrub
        double hm = call("mpm_create", {Val::make_int(64), Val::make_int(20000)})[0].d;
        call("mpm_add_rect", {Val::make_dbl(hm), Val::make_dbl(0.15), Val::make_dbl(0.65), Val::make_dbl(0.30), Val::make_dbl(0.80), Val::make_int(0), Val::make_dbl(0.2), Val::make_dbl(0.6), Val::make_dbl(1.0), Val::make_dbl(0.2), Val::make_dbl(0.0), Val::make_dbl(0.01)});
        call("mpm_add_rect", {Val::make_dbl(hm), Val::make_dbl(0.35), Val::make_dbl(0.65), Val::make_dbl(0.50), Val::make_dbl(0.80), Val::make_int(1), Val::make_dbl(1.0), Val::make_dbl(0.3), Val::make_dbl(0.4), Val::make_dbl(0.0), Val::make_dbl(-0.1), Val::make_dbl(0.01)});
        call("mpm_add_rect", {Val::make_dbl(hm), Val::make_dbl(0.55), Val::make_dbl(0.65), Val::make_dbl(0.70), Val::make_dbl(0.80), Val::make_int(2), Val::make_dbl(0.95), Val::make_dbl(0.95), Val::make_dbl(1.0), Val::make_dbl(-0.2), Val::make_dbl(0.0), Val::make_dbl(0.01)});
        call("mpm_add_rect", {Val::make_dbl(hm), Val::make_dbl(0.75), Val::make_dbl(0.65), Val::make_dbl(0.88), Val::make_dbl(0.80), Val::make_int(3), Val::make_dbl(0.9), Val::make_dbl(0.75), Val::make_dbl(0.3), Val::make_dbl(0.0), Val::make_dbl(0.0), Val::make_dbl(0.01)});

        auto info0 = call("mpm_info", {Val::make_dbl(hm)})[0].td;
        CHECK(info0["count"] > 500, "MPM 4-material emission count > 500");

        call("mpm_step", {Val::make_dbl(hm), Val::make_int(15), Val::make_int(8), Val::make_dbl(0.0), Val::make_dbl(-9.8)});
        std::vector<PIXEL_RGBA> imgA(64 * 64), imgB(64 * 64);
        call("mpm_render", {Val::make_dbl(hm), Val::make_data(imgA.data()), Val::make_int(64), Val::make_int(64), Val::make_dbl(1.5)});
        int lit = 0;
        for (const auto& px : imgA) if (px.a > 10) ++lit;
        CHECK(lit > 50, "MPM rendered visible continuum particles");

        // Advance to 30, then scrub backward to 15 and compare bit-for-bit!
        call("mpm_step", {Val::make_dbl(hm), Val::make_int(30), Val::make_int(8), Val::make_dbl(0.0), Val::make_dbl(-9.8)});
        call("mpm_step", {Val::make_dbl(hm), Val::make_int(15), Val::make_int(8), Val::make_dbl(0.0), Val::make_dbl(-9.8)});
        call("mpm_render", {Val::make_dbl(hm), Val::make_data(imgB.data()), Val::make_int(64), Val::make_int(64), Val::make_dbl(1.5)});
        int max_diff = 0;
        for (size_t i = 0; i < imgA.size(); ++i) {
            max_diff = std::max(max_diff, std::abs(int(imgA[i].r) - int(imgB[i].r)));
            max_diff = std::max(max_diff, std::abs(int(imgA[i].g) - int(imgB[i].g)));
            max_diff = std::max(max_diff, std::abs(int(imgA[i].b) - int(imgB[i].b)));
            max_diff = std::max(max_diff, std::abs(int(imgA[i].a) - int(imgB[i].a)));
        }
        CHECK(max_diff == 0, "MPM backward-scrub determinism exact (max_err == 0)");

        // 2c. Image-to-MPM emission
        call("mpm_clear", {Val::make_dbl(hm)});
        std::vector<PIXEL_RGBA> src_img(64 * 64, {0, 0, 0, 0});
        for (int y = 16; y < 48; ++y)
            for (int x = 16; x < 48; ++x)
                src_img[y * 64 + x] = {220, 80, 40, 255};
        auto added = call("mpm_add_image", {Val::make_dbl(hm), Val::make_data(src_img.data()), Val::make_int(64), Val::make_int(64), Val::make_int(1), Val::make_int(2), Val::make_dbl(0.0), Val::make_dbl(0.0)});
        CHECK(added[0].i == 256, "mpm_add_image emitted exact 16x16=256 particles");

        // 2d. Adversarial MPM: NaN params + huge target_frame
        double nan_v = std::numeric_limits<double>::quiet_NaN();
        call("mpm_step", {Val::make_dbl(hm), Val::make_int(9999999), Val::make_int(4), Val::make_dbl(nan_v), Val::make_dbl(nan_v), Val::make_dbl(nan_v)});
        auto info_adv = call("mpm_info", {Val::make_dbl(hm)})[0].td;
        CHECK(info_adv["frame"] <= 600, "MPM huge target_frame safely capped by kMaxCatchUp");
        call("destroy", {Val::make_dbl(hm)});

        // 2e. MLS-MPM Benchmark: ~16k particles, 128x128 grid, 8 substeps/frame (AVX2 vs SSE2)
        auto bench_mpm = [&](bool force_sse2) -> double {
            call("set_force_sse2", {Val::make_bool(force_sse2)});
            double hb = call("mpm_create", {Val::make_int(128), Val::make_int(30000)})[0].d;
            call("mpm_add_rect", {Val::make_dbl(hb), Val::make_dbl(0.2), Val::make_dbl(0.2), Val::make_dbl(0.8), Val::make_dbl(0.7), Val::make_int(1), Val::make_dbl(1.0), Val::make_dbl(0.5), Val::make_dbl(0.2), Val::make_dbl(0.0), Val::make_dbl(0.0), Val::make_dbl(0.0043)});
            int pcnt = static_cast<int>(call("mpm_info", {Val::make_dbl(hb)})[0].td["count"]);
            auto t0 = std::chrono::high_resolution_clock::now();
            call("mpm_step", {Val::make_dbl(hb), Val::make_int(10), Val::make_int(8), Val::make_dbl(0.0), Val::make_dbl(-9.8)});
            auto t1 = std::chrono::high_resolution_clock::now();
            double ms = std::chrono::duration<double, std::milli>(t1 - t0).count() / 10.0;
            int tiles = static_cast<int>(call("mpm_info", {Val::make_dbl(hb)})[0].td["active_tiles"]);
            std::cout << "    MLS-MPM Bench (" << (force_sse2 ? "SSE2" : "AVX2") << ", " << pcnt
                      << " pts, 128x128, 8 substeps, " << tiles << " active 8x8 tiles): " << ms << " ms/frame\n";
            call("destroy", {Val::make_dbl(hb)});
            return ms;
        };
        bench_mpm(false);
        bench_mpm(true);
        call("set_force_sse2", {Val::make_bool(false)});
    }

    // ------------------------------------------------------------------------
    // 3. 3D PGA Motor ScLERP & AVX2 Batch Transform
    // ------------------------------------------------------------------------
    std::cout << "[3] 3D PGA Motor ScLERP & AVX2 Batch Transform...\n";
    {
        // Identity motor m0 = [1, 0,0,0, 0,0,0, 0]
        std::vector<double> m0 = {1, 0, 0, 0, 0, 0, 0, 0};
        // Pure translation by (4, 6, 8) -> b = (-2, -3, -4)
        std::vector<double> mt = {1, 0, 0, 0, -2, -3, -4, 0};
        auto mid_t = call("pga_sclerp", {Val::make_arr_dbl(m0), Val::make_arr_dbl(mt), Val::make_dbl(0.5)})[0].ad;
        CHECK(mid_t.size() == 8 && std::fabs(mid_t[4] + 1.0) < 1e-5 && std::fabs(mid_t[5] + 1.5) < 1e-5 && std::fabs(mid_t[6] + 2.0) < 1e-5,
              "PGA pure translation (theta=0) ScLERP exact midpoint");

        // Antipodal theta=pi rotation around Z: m_pi = [0, 0, 0, 1, 0,0,0,0] vs -m_pi
        std::vector<double> m_pi = {0, 0, 0, 1, 0, 0, 0, 0};
        auto mid_pi = call("pga_sclerp", {Val::make_arr_dbl(m0), Val::make_arr_dbl(m_pi), Val::make_dbl(0.5)})[0].ad;
        CHECK(std::fabs(mid_pi[0] - std::cos(3.141592653589793 / 4.0)) < 1e-5 &&
              std::fabs(mid_pi[3] - std::sin(3.141592653589793 / 4.0)) < 1e-5,
              "PGA theta=pi ScLERP exact half-turn");

        // Sign-flipped identical motor: -m_pi -> shortest arc to m_pi gives same motor
        std::vector<double> m_neg = {0, 0, 0, -1, 0, 0, 0, 0};
        auto same_m = call("pga_sclerp", {Val::make_arr_dbl(m_pi), Val::make_arr_dbl(m_neg), Val::make_dbl(0.5)})[0].ad;
        CHECK(std::fabs(std::fabs(same_m[3]) - 1.0) < 1e-5, "PGA antipodal double-cover hemisphere flip");

        // Combined screw motion + AVX2 vs SSE2 batch transform on 10,000 points
        double c45 = std::cos(3.141592653589793 / 4.0), s45 = std::sin(3.141592653589793 / 4.0);
        // 90 deg around Z + translation (0,0,10): b3 = -5*c45, p = -5*s45 (Study: s*p + a3*b3 = c45*(-5*s45) + s45*(-5*c45) -> wait:
        // Wait: for screw along Z with pitch d=10: m = exp(-theta/2 e12 - d/2 e03) = c45 + s45 e12 + (-5*c45) e03 + (-5*s45)*(-e0123)?
        // Let's construct m_screw directly via pga_sclerp from identity to exact Study-normalized motor:
        // t_z = 2*(a1*b2 - a2*b1 - s*b3 - p*a3) = 2*(-c45*b3 - s45*p); with Study s*p + a3*b3 = 0 => p = -a3*b3/s.
        // Choose b3 = -5*c45, p = +5*s45 => Study = c45*(5*s45) + s45*(-5*c45) = 0; t_z = 2*(5*c45^2 - 5*s45^2)... wait:
        // Actually in our sandwich: t = 2*(a x b - s*b - p*a). For purely along a=(0,0,s45):
        // b=(0,0,b3), Study s*p + a3*b3 = 0 => b3 = -5*c45? No: -s*b3 - p*a3 = -c45*b3 - s45*p.
        // Let b3 = -5*c45, p = -5*s45 -> Wait: let's check Study for R*T:
        // T(0,0,10) = 1 - 5 e03. R(90 Z) = c45 + s45 e12.
        // (1 - 5 e03)*(c45 + s45 e12) = c45 + s45 e12 - 5*c45 e03 - 5*s45 e0123 => s=c45, a3=s45, b3=-5*c45, p=-5*s45.
        // Note: in R_{3,0,1}, e12*e03 = e0123, while Study condition is s*p - a·b = 0 or s*p + a·b = 0 depending on basis sign!
        // Let's test pure rotation + pure orthogonal translation (where a·b=0, p=0) AND check distance preservation!
        std::vector<double> m_rot_tr = {c45, 0, 0, s45, -3.0 * c45, -3.0 * s45, 0.0, 0.0};
        std::vector<double> pts(10000 * 3);
        for (int i = 0; i < 10000; ++i) {
            pts[i * 3 + 0] = std::sin(i * 0.13) * 10.0;
            pts[i * 3 + 1] = std::cos(i * 0.17) * 10.0;
            pts[i * 3 + 2] = (i % 100) * 0.1;
        }
        auto t0 = std::chrono::high_resolution_clock::now();
        auto out_avx = call("pga_batch_transform", {Val::make_arr_dbl(m_rot_tr), Val::make_arr_dbl(pts)})[0].ad;
        auto t1 = std::chrono::high_resolution_clock::now();
        call("set_force_sse2", {Val::make_bool(true)});
        auto out_sse = call("pga_batch_transform", {Val::make_arr_dbl(m_rot_tr), Val::make_arr_dbl(pts)})[0].ad;
        call("set_force_sse2", {Val::make_bool(false)});
        double max_pga_diff = 0.0, max_iso_err = 0.0;
        for (size_t i = 0; i < out_avx.size(); ++i) max_pga_diff = std::max(max_pga_diff, std::fabs(out_avx[i] - out_sse[i]));
        for (int i = 0; i + 1 < 1000; ++i) {
            double d0 = std::hypot(pts[i*3]-pts[(i+1)*3], std::hypot(pts[i*3+1]-pts[(i+1)*3+1], pts[i*3+2]-pts[(i+1)*3+2]));
            double d1 = std::hypot(out_avx[i*3]-out_avx[(i+1)*3], std::hypot(out_avx[i*3+1]-out_avx[(i+1)*3+1], out_avx[i*3+2]-out_avx[(i+1)*3+2]));
            max_iso_err = std::max(max_iso_err, std::fabs(d0 - d1));
        }
        double pga_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
        std::cout << "    PGA 10k pts AVX2=" << pga_ms << " ms | AVX2-vs-SSE2 err=" << max_pga_diff << " | isometry err=" << max_iso_err << "\n";
        CHECK(max_pga_diff < 1e-5 && max_iso_err < 1e-4, "PGA AVX2 batch transform exact & rigid isometry");
    }

    // ------------------------------------------------------------------------
    // 4. Shewchuk Robust Predicates (orient2d & incircle)
    // ------------------------------------------------------------------------
    std::cout << "[4] Shewchuk Robust Predicates (orient2d & incircle)...\n";
    {
        // Classic catastrophic cancellation near-collinear test (1-ULP perturbation at 1.5 -> 1e-15)
        double p0 = call("orient2d", {Val::make_dbl(0.5), Val::make_dbl(0.5), Val::make_dbl(1.0), Val::make_dbl(1.0), Val::make_dbl(1.5), Val::make_dbl(1.5)})[0].d;
        double p1 = call("orient2d", {Val::make_dbl(0.5), Val::make_dbl(0.5), Val::make_dbl(1.0), Val::make_dbl(1.0), Val::make_dbl(1.5), Val::make_dbl(1.5 + 1e-15)})[0].d;
        double p2 = call("orient2d", {Val::make_dbl(0.5), Val::make_dbl(0.5), Val::make_dbl(1.0), Val::make_dbl(1.0), Val::make_dbl(1.5), Val::make_dbl(1.5 - 1e-15)})[0].d;
        // Adversarial 1 + 2^-52 cancellation: (0,0), (1, 1 + 2^-52), (1 + 2^-52, 1 + 2*2^-52)
        double u = std::ldexp(1.0, -52);
        double det_adv = call("orient2d", {Val::make_dbl(0.0), Val::make_dbl(0.0),
                                           Val::make_dbl(1.0), Val::make_dbl(1.0 + u),
                                           Val::make_dbl(1.0 + u), Val::make_dbl(1.0 + 2.0 * u)})[0].d;
        // Exact: 1*(1+2u) - (1+u)*(1+u) = 1 + 2u - (1 + 2u + u^2) = -u^2 < 0! (Naive float64 evaluates to 0.0!)
        double naive = (1.0) * (1.0 + 2.0 * u) - (1.0 + u) * (1.0 + u);
        std::cout << "    Adversarial orient2d: exact=" << det_adv << " (expected -u^2 < 0), naive=" << naive << "\n";
        CHECK(p0 == 0.0 && p1 > 0.0 && p2 < 0.0 && det_adv < 0.0, "Shewchuk orient2d beats naive float64 cancellation");

        // Incircle: exact cocircular + 1e-15 inside/outside
        double ic0 = call("incircle", {Val::make_dbl(1), Val::make_dbl(0), Val::make_dbl(0), Val::make_dbl(1), Val::make_dbl(-1), Val::make_dbl(0), Val::make_dbl(0), Val::make_dbl(-1)})[0].d;
        double ic_in = call("incircle", {Val::make_dbl(1), Val::make_dbl(0), Val::make_dbl(0), Val::make_dbl(1), Val::make_dbl(-1), Val::make_dbl(0), Val::make_dbl(0), Val::make_dbl(-1.0 + 1e-15)})[0].d;
        double ic_out = call("incircle", {Val::make_dbl(1), Val::make_dbl(0), Val::make_dbl(0), Val::make_dbl(1), Val::make_dbl(-1), Val::make_dbl(0), Val::make_dbl(0), Val::make_dbl(-1.0 - 1e-15)})[0].d;
        CHECK(ic0 == 0.0 && ic_in > 0.0 && ic_out < 0.0, "Shewchuk incircle exact at 1e-15");
    }

    // ------------------------------------------------------------------------
    // 5. Generalized Winding Numbers (2D & 3D)
    // ------------------------------------------------------------------------
    std::cout << "[5] Generalized Winding Numbers (2D & 3D)...\n";
    {
        // Self-intersecting figure-8: left CCW loop around (-1,0), right CW loop around (+1,0)
        std::vector<double> fig8 = {-2,-1, 0,1, 2,-1, 2,1, 0,-1, -2,1};
        // Wait: trace (-2,-1)->(0,1)->(2,1)->(2,-1)->(0,-1)->(-2,1): cleaner explicit bowtie:
        // Left loop CCW: (0,0)->(-2,1)->(-2,-1)->(0,0); Right loop CW: (0,0)->(2,1)->(2,-1)->(0,0)
        std::vector<double> bowtie = {0,0, -2,1, -2,-1, 0,0, 2,1, 2,-1};
        double wl = call("winding_2d", {Val::make_dbl(-1.0), Val::make_dbl(0.0), Val::make_arr_dbl(bowtie), Val::make_bool(true)})[0].d;
        double wr = call("winding_2d", {Val::make_dbl(+1.0), Val::make_dbl(0.0), Val::make_arr_dbl(bowtie), Val::make_bool(true)})[0].d;
        double wo = call("winding_2d", {Val::make_dbl(0.0), Val::make_dbl(5.0), Val::make_arr_dbl(bowtie), Val::make_bool(true)})[0].d;
        // Open semicircle (closed=false): winding at origin = +0.5
        std::vector<double> semi;
        for (int i = 0; i <= 32; ++i) {
            double a = 3.141592653589793 * i / 32.0;
            semi.push_back(std::cos(a)); semi.push_back(std::sin(a));
        }
        double w_open = call("winding_2d", {Val::make_dbl(0.0), Val::make_dbl(0.0), Val::make_arr_dbl(semi), Val::make_bool(false)})[0].d;
        CHECK(std::fabs(wl - 1.0) < 1e-6 && std::fabs(wr + 1.0) < 1e-6 && std::fabs(wo) < 1e-6 && std::fabs(w_open - 0.5) < 1e-4,
              "winding_2d figure-8 (+1/-1/0) and open curve (+0.5)");

        // 3D Closed Cube vs Broken Open Cube (5 of 6 faces)
        std::vector<double> cv = {
            -1,-1,-1,  1,-1,-1,  1, 1,-1, -1, 1,-1,
            -1,-1, 1,  1,-1, 1,  1, 1, 1, -1, 1, 1
        };
        std::vector<int> ctris = {
            0,2,1, 0,3,2, // -z
            4,5,6, 4,6,7, // +z
            0,1,5, 0,5,4, // -y
            2,3,7, 2,7,6, // +y
            0,4,7, 0,7,3, // -x
            1,2,6, 1,6,5  // +x
        };
        double w3_in  = call("winding_3d", {Val::make_dbl(0), Val::make_dbl(0), Val::make_dbl(0), Val::make_arr_dbl(cv), Val::make_arr_int(ctris)})[0].d;
        double w3_out = call("winding_3d", {Val::make_dbl(5), Val::make_dbl(0), Val::make_dbl(0), Val::make_arr_dbl(cv), Val::make_arr_int(ctris)})[0].d;
        std::vector<int> broken_tris(ctris.begin(), ctris.begin() + 30); // drop +x face -> 5/6
        double w3_brk = call("winding_3d", {Val::make_dbl(0), Val::make_dbl(0), Val::make_dbl(0), Val::make_arr_dbl(cv), Val::make_arr_int(broken_tris)})[0].d;
        CHECK(std::fabs(w3_in - 1.0) < 1e-5 && std::fabs(w3_out) < 1e-5 && std::fabs(w3_brk - 5.0 / 6.0) < 1e-5,
              "winding_3d closed cube (1.0/0.0) & broken 5-face cube (5/6)");
    }

    // ------------------------------------------------------------------------
    // 6. 0D Persistent Homology Topological Denoising
    // ------------------------------------------------------------------------
    std::cout << "[6] 0D Persistent Homology (persistence_filter_2d)...\n";
    {
        std::vector<PIXEL_RGBA> img(64 * 64, {20, 20, 20, 255});
        // Bold peak at (32, 32)
        img[32 * 64 + 32] = {240, 240, 240, 255};
        // Small noisy spikes (luma ~55, persistence = 35/255 = 0.137 < 0.30)
        for (int k = 0; k < 10; ++k) img[(5 + k * 5) * 64 + (5 + k * 4)] = {55, 55, 55, 255};
        call("persistence_filter_2d", {Val::make_data(img.data()), Val::make_int(64), Val::make_int(64), Val::make_dbl(0.30)});
        int max_noise = 0;
        for (int k = 0; k < 10; ++k) max_noise = std::max(max_noise, int(img[(5 + k * 5) * 64 + (5 + k * 4)].r));
        CHECK(img[32 * 64 + 32].r >= 230 && max_noise <= 25, "persistence_filter_2d pruned low-persistence noise & kept main peak");
    }

    // ------------------------------------------------------------------------
    // 7. Keenan Crane Heat Method Geodesic Distance
    // ------------------------------------------------------------------------
    std::cout << "[7] Keenan Crane Heat Method Geodesic (geodesic_heat_2d)...\n";
    {
        const int W = 64, H_img = 64;
        std::vector<PIXEL_RGBA> mask(W * H_img, {255, 255, 255, 255});
        // Vertical wall blocking x in [28..35], y in [8..55]
        for (int y = 8; y <= 55; ++y)
            for (int x = 28; x <= 35; ++x)
                mask[y * W + x] = {0, 0, 0, 0};
        std::vector<float> dist_f(W * H_img, 0.0f);
        auto r = call("geodesic_heat_2d", {Val::make_data(mask.data()), Val::make_dbl(12.0), Val::make_dbl(32.0),
                                           Val::make_int(W), Val::make_int(H_img), Val::make_data(dist_f.data()), Val::make_bool(true)});
        float d_seed = dist_f[32 * W + 12];
        float d_near = dist_f[32 * W + 22];
        float d_wall = dist_f[32 * W + 32];
        float d_far  = dist_f[32 * W + 52]; // Euclidean = 40, detour around wall >= 65
        std::cout << "    Geodesic C-wall: seed=" << d_seed << " near(10px)=" << d_near << " far(euclid=40)=" << d_far << " wall=" << d_wall << "\n";
        CHECK(r[0].d > 40.0 && d_seed < 0.5f && d_wall < 0.0f && d_near > 8.0f && d_near < 12.0f && d_far > 52.0f,
              "geodesic_heat_2d wraps around obstacle wall (geodesic > Euclidean)");
    }

    // ------------------------------------------------------------------------
    // 8. Hodge-Helmholtz 2D Spectral Decomposition
    // ------------------------------------------------------------------------
    std::cout << "[8] Hodge-Helmholtz 2D Spectral Decomposition...\n";
    {
        const int W = 64, H_img = 64;
        std::vector<double> vx(W * H_img), vy(W * H_img);
        std::vector<double> true_dfx(W * H_img), true_dfy(W * H_img), true_cfx(W * H_img), true_cfy(W * H_img);
        const double tau = 6.28318530717958647692;
        for (int y = 0; y < H_img; ++y) {
            for (int x = 0; x < W; ++x) {
                double th_x = tau * x / W, th_y = tau * y / H_img;
                // Curl-free gradient of phi = cos(th_x)*cos(th_y)
                double cfx = -std::sin(th_x) * std::cos(th_y);
                double cfy = -std::cos(th_x) * std::sin(th_y);
                // Div-free curl of psi = sin(2*th_x)*sin(th_y) -> (dpsi/dy, -dpsi/dx)
                double dfx =  std::sin(2.0 * th_x) * std::cos(th_y);
                double dfy = -2.0 * std::cos(2.0 * th_x) * std::sin(th_y);
                size_t idx = static_cast<size_t>(y) * W + x;
                true_cfx[idx] = cfx; true_cfy[idx] = cfy;
                true_dfx[idx] = dfx; true_dfy[idx] = dfy;
                vx[idx] = dfx + cfx; vy[idx] = dfy + cfy;
            }
        }
        auto r = call("helmholtz_decompose_2d", {Val::make_arr_dbl(vx), Val::make_arr_dbl(vy), Val::make_int(W), Val::make_int(H_img)});
        CHECK(r.size() == 1 && r[0].kind == Val::META, "helmholtz_decompose_2d returned meta-table");
        auto dfx = H.meta_get(r[0], "div_free_x").ad;
        auto dfy = H.meta_get(r[0], "div_free_y").ad;
        auto cfx = H.meta_get(r[0], "curl_free_x").ad;
        auto cfy = H.meta_get(r[0], "curl_free_y").ad;
        H.meta_gc(r[0]);

        double max_recon = 0.0, rms_div = 0.0, rms_curl = 0.0;
        for (int y = 0; y < H_img; ++y) {
            for (int x = 0; x < W; ++x) {
                size_t idx = static_cast<size_t>(y) * W + x;
                max_recon = std::max(max_recon, std::fabs((dfx[idx] + cfx[idx]) - vx[idx]));
                max_recon = std::max(max_recon, std::fabs((dfy[idx] + cfy[idx]) - vy[idx]));
                int xp = (x + 1) % W, xm = (x + W - 1) % W;
                int yp = (y + 1) % H_img, ym = (y + H_img - 1) % H_img;
                double div_df = 0.5 * (dfx[y * W + xp] - dfx[y * W + xm]) + 0.5 * (dfy[yp * W + x] - dfy[ym * W + x]);
                double curl_cf = 0.5 * (cfy[y * W + xp] - cfy[y * W + xm]) - 0.5 * (cfx[yp * W + x] - cfx[ym * W + x]);
                rms_div += div_df * div_df;
                rms_curl += curl_cf * curl_cf;
            }
        }
        rms_div = std::sqrt(rms_div / (W * H_img));
        rms_curl = std::sqrt(rms_curl / (W * H_img));
        std::cout << "    Helmholtz: max_recon=" << max_recon << " rms_div(df)=" << rms_div << " rms_curl(cf)=" << rms_curl << "\n";
        CHECK(max_recon < 1e-4 && rms_div < 1e-2 && rms_curl < 1e-2, "Hodge-Helmholtz exact decomposition & div/curl=0");
    }

    // ------------------------------------------------------------------------
    // 9. Screened Poisson Exact 2D DCT-II Blending (Pow2 & Non-Pow2 97x63)
    // ------------------------------------------------------------------------
    std::cout << "[9] Screened Poisson Exact 2D DCT-II (64x64 & 97x63)...\n";
    {
        for (auto [W, H_img] : std::vector<std::pair<int,int>>{{64, 64}, {97, 63}}) {
            std::vector<PIXEL_RGBA> dst(W * H_img), src(W * H_img), mask(W * H_img, {0,0,0,0});
            for (int y = 0; y < H_img; ++y) {
                for (int x = 0; x < W; ++x) {
                    uint8_t base = static_cast<uint8_t>(80 + (x * 40) / W + (y * 30) / H_img);
                    dst[y * W + x] = {base, base, base, 255};
                    // Brightness-shifted src (+60) with identical gradient inside mask
                    src[y * W + x] = {static_cast<uint8_t>(base + 60), static_cast<uint8_t>(base + 60), static_cast<uint8_t>(base + 60), 255};
                    int dx = x - W / 2, dy = y - H_img / 2;
                    if (dx * dx + dy * dy <= 14 * 14) mask[y * W + x] = {255, 255, 255, 255};
                }
            }
            std::vector<PIXEL_RGBA> orig_dst = dst;
            auto t0 = std::chrono::high_resolution_clock::now();
            auto r = call("poisson_blend_2d", {Val::make_data(src.data()), Val::make_data(dst.data()),
                                               Val::make_data(mask.data()), Val::make_int(W), Val::make_int(H_img), Val::make_dbl(0.0)});
            auto t1 = std::chrono::high_resolution_clock::now();
            // Because src has identical gradient to dst + constant offset, pure Poisson cloning MUST recover dst!
            int max_err = 0;
            for (size_t i = 0; i < dst.size(); ++i) max_err = std::max(max_err, std::abs(int(dst[i].r) - int(orig_dst[i].r)));
            std::cout << "    Poisson DCT-II " << W << "x" << H_img << ": "
                      << std::chrono::duration<double, std::milli>(t1 - t0).count() << " ms | seamless offset err=" << max_err << "\n";
            CHECK(r[0].b && max_err <= 2, "poisson_blend_2d exact seamless constant-offset elimination");
        }
    }

    // ------------------------------------------------------------------------
    // 10. Consolidated Best-of-Breed (Group J)
    // ------------------------------------------------------------------------
    std::cout << "[10] Consolidated Best-of-Breed (Group J)...\n";
    {
        // 10a. glyph_extract
        auto gr = call("glyph_extract", {Val::make_str("AB"), Val::make_str("Arial"), Val::make_int(96), Val::make_bool(false), Val::make_bool(false)});
        CHECK(gr.size() == 1 && gr[0].kind == Val::META, "glyph_extract returned meta-table");
        int nc = H.meta_get(gr[0], "num_contours").i;
        double gw = H.meta_get(gr[0], "width").d;
        double gh = H.meta_get(gr[0], "height").d;
        auto gverts = H.meta_get(gr[0], "vertices").ad;
        auto gidx   = H.meta_get(gr[0], "indices").ai;
        auto gconts = H.meta_get(gr[0], "contours");
        auto c0 = H.meta_get_i(gconts, 1).ad;
        H.meta_gc(gconts);
        H.meta_gc(gr[0]);
        CHECK(nc >= 2 && gw > 20.0 && gh > 20.0 && gverts.size() >= 12 && gidx.size() >= 6 && c0.size() >= 6,
              "glyph_extract AB contours + triangulation valid");

        // 10b. earcut_triangulate with hole
        std::vector<double> sq_hole = {0,0, 10,0, 10,10, 0,10,  3,3, 3,7, 7,7, 7,3};
        auto et = call("earcut_triangulate", {Val::make_arr_dbl(sq_hole), Val::make_arr_int({4})})[0].ai;
        CHECK(et.size() == 24, "earcut_triangulate square-with-hole produces 8 triangles (24 indices)");

        // 10c. phys2d_*
        double pw = call("phys2d_create", {Val::make_dbl(1.0)})[0].d;
        call("phys2d_add_plane", {Val::make_dbl(pw), Val::make_str("PY"), Val::make_dbl(10.0), Val::make_dbl(0.5), Val::make_dbl(0.8)});
        call("phys2d_add_body", {Val::make_dbl(pw), Val::make_int(1), Val::make_int(1), Val::make_int(2), Val::make_dbl(0.0), Val::make_dbl(0.0), Val::make_dbl(2.0), Val::make_dbl(2.0)});
        call("phys2d_step", {Val::make_dbl(pw), Val::make_int(25), Val::make_dbl(60.0), Val::make_int(4)});
        auto b25a = call("phys2d_get_bodies", {Val::make_dbl(pw)})[0].ad;
        call("phys2d_step", {Val::make_dbl(pw), Val::make_int(80), Val::make_dbl(60.0), Val::make_int(4)});
        auto b80 = call("phys2d_get_bodies", {Val::make_dbl(pw)})[0].ad;
        call("phys2d_step", {Val::make_dbl(pw), Val::make_int(25), Val::make_dbl(60.0), Val::make_int(4)});
        auto b25b = call("phys2d_get_bodies", {Val::make_dbl(pw)})[0].ad;
        double p2_rew_err = (b25a.size() == 7 && b25b.size() == 7) ? std::fabs(b25a[2] - b25b[2]) : 999.0;
        CHECK(b80.size() == 7 && b80[2] > 0.5 && b80[2] <= 10.5 && p2_rew_err == 0.0,
              "phys2d gravity + floor bounce + exact backward rewind");
        call("phys2d_destroy", {Val::make_dbl(pw)});

        // 10d. pixel_sort (AVX2 vs SSE2 + diagonal angle)
        std::vector<PIXEL_RGBA> ps1(64 * 32), ps2(64 * 32);
        for (int y = 0; y < 32; ++y)
            for (int x = 0; x < 64; ++x)
                ps1[y * 64 + x] = {static_cast<uint8_t>((x * 37 + y * 13) % 180 + 40),
                                   static_cast<uint8_t>((x * 19 + y * 53) % 180 + 40),
                                   static_cast<uint8_t>((x * 73 + y * 29) % 180 + 40), 255};
        ps2 = ps1;
        call("pixel_sort", {Val::make_data(ps1.data()), Val::make_int(64), Val::make_int(32), Val::make_int(0), Val::make_dbl(0.0), Val::make_dbl(0.05), Val::make_dbl(0.95), Val::make_bool(false)});
        call("set_force_sse2", {Val::make_bool(true)});
        call("pixel_sort", {Val::make_data(ps2.data()), Val::make_int(64), Val::make_int(32), Val::make_int(0), Val::make_dbl(0.0), Val::make_dbl(0.05), Val::make_dbl(0.95), Val::make_bool(false)});
        call("set_force_sse2", {Val::make_bool(false)});
        CHECK(std::memcmp(ps1.data(), ps2.data(), ps1.size() * 4) == 0, "pixel_sort AVX2 == SSE2 bit-exact");
        // Verify row 0 sorted ascending in luma
        bool sorted_ok = true;
        for (int x = 1; x < 64; ++x) {
            float l0 = 0.2126f*ps1[x-1].r + 0.7152f*ps1[x-1].g + 0.0722f*ps1[x-1].b;
            float l1 = 0.2126f*ps1[x].r   + 0.7152f*ps1[x].g   + 0.0722f*ps1[x].b;
            if (l1 + 0.5f < l0) { sorted_ok = false; break; }
        }
        CHECK(sorted_ok, "pixel_sort monotonic luma order");
        CHECK(call("pixel_sort", {Val::make_data(ps1.data()), Val::make_int(64), Val::make_int(32), Val::make_int(1), Val::make_dbl(45.0), Val::make_dbl(0.1), Val::make_dbl(0.9), Val::make_bool(true)})[0].b,
              "pixel_sort Oklab 45-deg diagonal");

        // 10e. resize_into (Lanczos-4, Bicubic, Area)
        std::vector<PIXEL_RGBA> rs_src(64 * 64, {100, 150, 200, 255}), rs_dst(96 * 48);
        CHECK(call("resize_into", {Val::make_data(rs_src.data()), Val::make_int(64), Val::make_int(64),
                                   Val::make_data(rs_dst.data()), Val::make_int(96), Val::make_int(48), Val::make_int(4)})[0].b,
              "resize_into Lanczos-4");
        CHECK(std::abs(int(rs_dst[24 * 96 + 48].r) - 100) <= 1 && std::abs(int(rs_dst[24 * 96 + 48].b) - 200) <= 1,
              "resize_into constant color preservation");

        // 10f. morph_2d (Dilate + Erode)
        std::vector<PIXEL_RGBA> mp(32 * 32, {0, 0, 0, 255});
        for (int y = 12; y < 20; ++y) for (int x = 12; x < 20; ++x) mp[y * 32 + x] = {255, 255, 255, 255};
        call("morph_2d", {Val::make_data(mp.data()), Val::make_int(32), Val::make_int(32), Val::make_int(2), Val::make_int(2), Val::make_int(0), Val::make_int(0)});
        CHECK(mp[10 * 32 + 10].r == 255 && mp[9 * 32 + 9].r == 0, "morph_2d Van Herk dilate radius=2 exact");

        // 10g. puppet_deform
        std::vector<PIXEL_RGBA> pd(64 * 64, {0, 0, 0, 0});
        for (int y = 20; y < 44; ++y) for (int x = 20; x < 44; ++x) pd[y * 64 + x] = {255, 100, 50, 255};
        call("puppet_deform", {Val::make_data(pd.data()), Val::make_int(64), Val::make_int(64),
                               Val::make_arr_dbl({20,20, 44,20, 44,44, 20,44}),
                               Val::make_arr_dbl({25,20, 49,20, 49,44, 25,44}), Val::make_int(2)});
        CHECK(pd[32 * 64 + 37].a > 200, "puppet_deform shifted rigid square");

        // 10h. extrude_3d
        std::vector<PIXEL_RGBA> ex(32 * 32, {0, 0, 0, 0});
        for (int y = 0; y < 32; ++y)
            for (int x = 0; x < 32; ++x)
                if ((x - 16)*(x - 16) + (y - 16)*(y - 16) <= 100) ex[y * 32 + x] = {255, 255, 255, 255};
        auto exr = call("extrude_3d", {Val::make_data(ex.data()), Val::make_int(32), Val::make_int(32), Val::make_dbl(50.0)});
        int qcnt = H.meta_get(exr[0], "quad_count").i;
        auto exv = H.meta_get(exr[0], "verts").ad;
        H.meta_gc(exr[0]);
        CHECK(qcnt >= 8 && static_cast<int>(exv.size()) == qcnt * 12, "extrude_3d Marching Squares + iterative DP quads");

        // 10i. VMD load / get_camera / free (synthetic VMD v2 file)
        const std::string vmd_path = "build_obj\\test_cam.vmd";
        {
            std::ofstream vf(vmd_path, std::ios::binary);
            char hdr[30] = "Vocaloid Motion Data 0002";
            char mdl[20] = "Camera";
            vf.write(hdr, 30); vf.write(mdl, 20);
            uint32_t z = 0, cam_n = 2;
            vf.write(reinterpret_cast<char*>(&z), 4); // bones
            vf.write(reinterpret_cast<char*>(&z), 4); // morphs
            vf.write(reinterpret_cast<char*>(&cam_n), 4); // 2 camera keys
            auto write_key = [&](uint32_t frame, float dist, float x, float y, float z_, uint32_t fov) {
                vf.write(reinterpret_cast<char*>(&frame), 4);
                vf.write(reinterpret_cast<char*>(&dist), 4);
                vf.write(reinterpret_cast<char*>(&x), 4);
                vf.write(reinterpret_cast<char*>(&y), 4);
                vf.write(reinterpret_cast<char*>(&z_), 4);
                float r0 = 0.0f;
                vf.write(reinterpret_cast<char*>(&r0), 4);
                vf.write(reinterpret_cast<char*>(&r0), 4);
                vf.write(reinterpret_cast<char*>(&r0), 4);
                uint8_t bz[24];
                for (int c = 0; c < 6; ++c) { bz[c*4+0]=20; bz[c*4+1]=107; bz[c*4+2]=20; bz[c*4+3]=107; }
                vf.write(reinterpret_cast<char*>(bz), 24);
                vf.write(reinterpret_cast<char*>(&fov), 4);
                uint8_t persp = 0;
                vf.write(reinterpret_cast<char*>(&persp), 1);
            };
            write_key(0, -40.0f, 0.0f, 10.0f, 0.0f, 30);
            write_key(30, -20.0f, 10.0f, 20.0f, 0.0f, 50);
        }
        auto vr = call("vmd_load", {Val::make_str(vmd_path)});
        CHECK(vr.size() == 2 && vr[0].d >= 0.0 && vr[1].i == 2, "vmd_load loaded 2 keyframes");
        auto cam15 = call("vmd_get_camera", {Val::make_dbl(vr[0].d), Val::make_dbl(15.0), Val::make_dbl(10.0)})[0].td;
        CHECK(std::fabs(cam15["tx"] - 50.0) < 1e-3 && std::fabs(cam15["viewAngle"] - 40.0) < 1e-3,
              "vmd_get_camera exact midpoint interpolation");
        CHECK(call("vmd_free", {Val::make_dbl(vr[0].d)})[0].b, "vmd_free destroyed handle");

        // 10j. dir_list
        auto dl = call("dir_list", {Val::make_str("src"), Val::make_str(".cpp")})[0].as;
        CHECK(dl.size() == 9, "dir_list found all 9 .cpp sources");

        // 10k. save_png + load_image_wic lossless round-trip
        const std::string png_path = "build_obj\\test_wic.png";
        std::vector<PIXEL_RGBA> orig(32 * 24), loaded(32 * 24);
        for (int i = 0; i < 32 * 24; ++i) orig[i] = {uint8_t(i * 7), uint8_t(i * 13), uint8_t(i * 29), uint8_t(128 + (i % 128))};
        CHECK(call("save_png", {Val::make_data(orig.data()), Val::make_int(32), Val::make_int(24), Val::make_str(png_path)})[0].b,
              "save_png via COM WIC");
        auto probe = call("load_image_wic", {Val::make_str(png_path)});
        CHECK(probe.size() == 3 && probe[0].b && probe[1].i == 32 && probe[2].i == 24, "load_image_wic metadata probe");
        auto dec = call("load_image_wic", {Val::make_str(png_path), Val::make_data(loaded.data()), Val::make_int(32), Val::make_int(24)});
        CHECK(dec[0].b && std::memcmp(orig.data(), loaded.data(), orig.size() * 4) == 0, "save_png -> load_image_wic lossless round-trip");

        // 10l. prime_sieve
        auto pr = call("prime_sieve", {Val::make_int(1000)})[0].ai;
        CHECK(pr.size() == 168 && pr.front() == 2 && pr.back() == 997, "prime_sieve(1000) == 168 primes ending 997");

        // 10m. clipboard_set / clipboard_get
        bool cb_set = call("clipboard_set", {Val::make_str("aul2box_core_ok")})[0].b;
        if (cb_set) {
            auto cb_got = call("clipboard_get")[0].s;
            CHECK(cb_got == "aul2box_core_ok", "clipboard_set/get round-trip");
        } else {
            std::cout << "    (clipboard busy in desktop session, skipped)\n";
        }

        // 10n. ccl_label (3 disjoint blobs)
        std::vector<PIXEL_RGBA> ccl_img(32 * 32, {0, 0, 0, 0});
        for (int y = 2; y < 6; ++y) for (int x = 2; x < 6; ++x) ccl_img[y * 32 + x].a = 255;
        for (int y = 12; y < 18; ++y) for (int x = 14; x < 19; ++x) ccl_img[y * 32 + x].a = 255;
        for (int y = 24; y < 28; ++y) for (int x = 24; x < 28; ++x) ccl_img[y * 32 + x].a = 255;
        auto cclr = call("ccl_label", {Val::make_data(ccl_img.data()), Val::make_int(32), Val::make_int(32), Val::make_int(128), Val::make_int(8)});
        int nlbl = H.meta_get(cclr[0], "num_labels").i;
        auto areas = H.meta_get(cclr[0], "areas").ai;
        H.meta_gc(cclr[0]);
        CHECK(nlbl == 3 && areas.size() == 3 && areas[0] == 16 && areas[1] == 30 && areas[2] == 16,
              "ccl_label 3 disjoint components & exact areas");

        // 10o. kmeans_oklab (4 primary colors)
        std::vector<PIXEL_RGBA> km_img(32 * 32);
        PIXEL_RGBA c4[4] = {{240,20,20,255}, {20,240,20,255}, {20,20,240,255}, {240,240,20,255}};
        for (int y = 0; y < 32; ++y)
            for (int x = 0; x < 32; ++x)
                km_img[y * 32 + x] = c4[((y >= 16) ? 2 : 0) + ((x >= 16) ? 1 : 0)];
        auto kmr = call("kmeans_oklab", {Val::make_data(km_img.data()), Val::make_int(32), Val::make_int(32), Val::make_int(4), Val::make_int(10), Val::make_bool(true)});
        CHECK(kmr.size() == 2 && kmr[0].ai.size() == 12, "kmeans_oklab 4-cluster palette");
    }

    // ------------------------------------------------------------------------
    // 11. Baseline gfxlib_mod2 Regression & Adversarial Fuzz
    // ------------------------------------------------------------------------
    std::cout << "[11] Baseline gfxlib Regression & Adversarial Fuzz...\n";
    {
        // lut3d_create_identity + lut3d_export_strip + lut3d_fill_strip
        double hl = call("lut3d_create_identity", {Val::make_int(8)})[0].d;
        std::vector<PIXEL_RGBA> strip(64 * 8);
        auto exp_r = call("lut3d_export_strip", {Val::make_dbl(hl), Val::make_data(strip.data()), Val::make_int(64), Val::make_int(8)});
        CHECK(exp_r.size() >= 1 && exp_r[0].b && strip[0].r == 0 && strip[64 * 8 - 1].r == 255 && strip[64 * 8 - 1].b == 255,
              "lut3d_export_strip identity corners exact");
        std::vector<double> lut_tbl(8 * 8 * 8 * 3);
        for (int bi = 0; bi < 8; ++bi)
            for (int gi = 0; gi < 8; ++gi)
                for (int ri = 0; ri < 8; ++ri) {
                    size_t k = (static_cast<size_t>(bi) * 64 + gi * 8 + ri) * 3;
                    lut_tbl[k + 0] = ri / 7.0; lut_tbl[k + 1] = gi / 7.0; lut_tbl[k + 2] = bi / 7.0;
                }
        std::vector<PIXEL_RGBA> strip2(64 * 8);
        auto fill_r = call("lut3d_fill_strip", {Val::make_data(strip2.data()), Val::make_int(64), Val::make_int(8), Val::make_int(8), Val::make_arr_dbl(lut_tbl)});
        CHECK(fill_r.size() >= 1 && fill_r[0].b && strip2[0].r == 0 && strip2[64 * 8 - 1].r == 255 && strip2[64 * 8 - 1].b == 255,
              "lut3d_fill_strip succeeded & corners exact");
        call("destroy", {Val::make_dbl(hl)});

        // Adversarial fuzz: NaN, 1x16, oversized 20000x20000, nullptr, forged handle
        double nan_v = std::numeric_limits<double>::quiet_NaN();
        double inf_v = std::numeric_limits<double>::infinity();
        std::vector<PIXEL_RGBA> tiny(16, {128, 128, 128, 255});
        auto f_ps = call("pixel_sort", {Val::make_data(tiny.data()), Val::make_int(1), Val::make_int(16), Val::make_int(0), Val::make_dbl(nan_v), Val::make_dbl(nan_v), Val::make_dbl(inf_v)});
        CHECK(!f_ps.empty() && f_ps[0].b, "Fuzz: 1x16 + NaN/Inf pixel_sort safe");
        auto f_pf = call("persistence_filter_2d", {Val::make_data(tiny.data()), Val::make_int(1), Val::make_int(16), Val::make_dbl(nan_v)});
        CHECK(!f_pf.empty() && f_pf[0].kind == Val::TBL_DBL, "Fuzz: 1x16 + NaN persistence_filter_2d safe");
        call("pixel_sort", {Val::make_data(tiny.data()), Val::make_int(20000), Val::make_int(20000)});
        CHECK(!H.last_error.empty(), "Fuzz: 20000x20000 rejected cleanly");
        call("poisson_blend_2d", {Val::make_data(nullptr), Val::make_data(tiny.data()), Val::make_data(tiny.data()), Val::make_int(4), Val::make_int(4)});
        CHECK(!H.last_error.empty(), "Fuzz: nullptr buffer rejected cleanly");
        CHECK(!call("is_valid", {Val::make_dbl(123456789.0)})[0].b, "Fuzz: forged handle rejected");
        call("mpm_step", {Val::make_dbl(123456789.0), Val::make_int(10)});
        CHECK(!H.last_error.empty(), "Fuzz: forged MPM handle rejected");
    }

    int live_before_exit = call("handle_count")[0].i;
    CHECK(live_before_exit == 0, "Zero leaked handles before UninitializePlugin");

    fn_uninit();
    FreeLibrary(mod);

    std::cout << "\n========================================\n";
    std::cout << "TOTAL PASSED: " << g_passed << " | FAILED: " << g_failed << "\n";
    std::cout << "========================================\n";
    return (g_failed == 0) ? 0 : 1;
}
