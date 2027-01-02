#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <random>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <limits>
#include <map>
#include <string>
#include <thread>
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
    static Val make_dbl(double v) { Val x; x.kind = DBL; x.d = v; x.i = (v >= INT_MIN && v <= INT_MAX) ? static_cast<int>(v) : 0; x.b = (v != 0.0); return x; }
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

    int meta_len(const Val& m) {
        if (m.kind != Val::META || !m.meta) return 0;
        for (auto* f = m.meta; f->method && f->func; ++f) {
            if (std::strcmp(f->method, "__len") == 0) {
                auto r = call(f->func, {m}, m.userdata);
                return r.empty() ? 0 : r[0].i;
            }
        }
        return 0;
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
    else { ++g_failed; std::cerr << "  [FAIL] " << msg << " (line " << __LINE__ << ")\n"; std::exit(EXIT_FAILURE); } \
} while (0)

static std::string wide_to_utf8(const wchar_t* ws) {
    if (!ws || !*ws) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, ws, -1, nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, ws, -1, out.data(), n, nullptr, nullptr);
    out.pop_back();
    return out;
}

#include "tests/core_properties.hpp"

} // namespace

int wmain(int argc, wchar_t** argv) {
    // A fresh noninteractive station provides a separate USER clipboard.
    // Windows can deny an explicitly named station to non-admin processes.
    // Refuse to proceed on a visible, existing or populated station.
    if (argc<=2) {
        const HWINSTA original=GetProcessWindowStation();
        SetLastError(ERROR_SUCCESS);
        HWINSTA station=CreateWindowStationW(nullptr,0,WINSTA_ALL_ACCESS,nullptr);
        const DWORD create_error=GetLastError();
        USEROBJECTFLAGS flags{};
        CHECK(station && station!=original && create_error!=ERROR_ALREADY_EXISTS,
              "create private clipboard station, status " << create_error);
        CHECK(GetUserObjectInformationW(station,UOI_FLAGS,&flags,sizeof(flags),nullptr)
              && !(flags.dwFlags & WSF_VISIBLE), "clipboard station is noninteractive");
        CHECK(SetProcessWindowStation(station), "switch clipboard station");
        HDESK desk=CreateDesktopW(L"Aul2BoxQA",nullptr,nullptr,0,GENERIC_ALL,nullptr);
        CHECK(desk && SetThreadDesktop(desk) && GetProcessWindowStation()==station
              && GetThreadDesktop(GetCurrentThreadId())==desk, "isolated station and desktop active");
        CHECK(CountClipboardFormats()==0,"initial clipboard is empty");
    }
    SetConsoleOutputCP(CP_UTF8);
    std::cout << std::unitbuf;
    const wchar_t* dll_path = argc > 1 ? argv[1] : L"..\\..\\Script\\aul2box_core.mod2";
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
    CHECK(fn_names.size() >= 211, "Export count >= 211 (183 existing + 28 new 2D exports)");

    // Dump export manifest JSON (portable: env AUL2_EXPORTS_JSON_OUT or system temp dir)
    {
        std::filesystem::path manifest_path;
        wchar_t env_buf[1024] = {};
        DWORD env_len = GetEnvironmentVariableW(L"AUL2_EXPORTS_JSON_OUT", env_buf, 1024);
        if (env_len > 0 && env_len < 1024) {
            manifest_path = std::filesystem::path(env_buf);
        } else {
            manifest_path = std::filesystem::temp_directory_path() / L"aul2box_core_exports.json";
        }
        std::ofstream ofs(manifest_path, std::ios::binary);
        ofs << "{\n  \"module\": \"aul2box_core.mod2\",\n  \"required_version\": " << req
            << ",\n  \"export_count\": " << fn_names.size() << ",\n  \"exports\": [\n";
        for (size_t i = 0; i < fn_names.size(); ++i) {
            ofs << "    \"" << fn_names[i] << "\"" << (i + 1 < fn_names.size() ? "," : "") << "\n";
        }
        ofs << "  ]\n}\n";
        CHECK(ofs.good(), "Wrote portable aul2box_core_exports.json");
    }

    MockHost H;
    std::map<std::string, unsigned> exercised;
    auto call = [&](const std::string& name, std::vector<Val> args = {}) -> std::vector<Val> {
        auto it = fns.find(name);
        if (it == fns.end()) {
            ++g_failed;
            std::cerr << "  [FAIL] Missing export: " << name << "\n";
            return {};
        }
        auto ret = H.call(it->second, std::move(args));
        if (H.last_error.empty() && !ret.empty()) ++exercised[name];
        return ret;
    };
    // Pixel differential tests run the old 32-bit module in a separate process.
    // The fixtures use BGRA byte order, matching the legacy channel definitions.
    if (argc==3 && std::wstring(argv[2])==L"--classic-probe") {
        std::string line;
        while (std::getline(std::cin,line)) {
            std::istringstream s(line);
            int w,h;
            std::string in,out,name,key;
            if (!(s>>in>>out>>w>>h>>name) || w<1 || h<1 || w>4096 || h>4096 ||
                !in.ends_with(".rgba") || !out.ends_with(".rgba") || std::filesystem::exists(out)) return 4;
            std::vector<PIXEL_RGBA> image(static_cast<size_t>(w)*h);
            const auto bytes=static_cast<std::streamsize>(image.size()*sizeof(PIXEL_RGBA));
            if (!std::ifstream(in,std::ios::binary).read(reinterpret_cast<char*>(image.data()),bytes)) return 5;
            for (auto& px:image) std::swap(px.r,px.b);
            std::vector<Val> args={Val::make_data(image.data()),Val::make_int(w),Val::make_int(h)};
            if (name!="classic_filter" && name!="morph_2d" && name!="kmeans_oklab" && name!="canny_edges_2d") return 6;
            while (s>>key) {
                if (key=="true" || key=="false") args.push_back(Val::make_bool(key=="true"));
                else if (key=="dst") args.push_back(Val::make_data(image.data()));
                else if (key=="rgb") {
                    int r,g,b;
                    if (!(s>>r>>g>>b)) return 7;
                    args.push_back(Val::make_arr_int({r,g,b}));
                } else if (key=="empty") args.push_back(Val::make_arr_int({}));
                else if (key.find_first_of(".eE")!=std::string::npos) args.push_back(Val::make_dbl(std::stod(key)));
                else args.push_back(Val::make_int(std::stoi(key)));
            }
            auto result=call(name,std::move(args));
            CHECK(H.last_error.empty() && !result.empty(),"pixel probe " << name << " " << H.last_error);
            for (auto& px:image) std::swap(px.r,px.b);
            if (!std::ofstream(out,std::ios::binary).write(reinterpret_cast<char*>(image.data()),bytes)) return 8;
        }
        fn_uninit();
        FreeLibrary(mod);
        return 0;
    }
    if (argc>2 && std::wstring(argv[2])==L"--transport-bench") {
        std::mt19937 rng(1234);
        std::vector<double> v(256), w(256), ms;
        for(auto& x:v) x=double(rng())/rng.max();
        for(auto& x:w) x=double(rng())/rng.max();
        double error=0;
        for(int j=-3;j<20;++j) {
            auto start=std::chrono::steady_clock::now();
            auto plan=call("ot_sinkhorn",{Val::make_arr_dbl(v),Val::make_arr_dbl(w),Val::make_dbl(.05),Val::make_int(60)})[0].ad;
            auto end=std::chrono::steady_clock::now();
            if(j>=0) ms.push_back(std::chrono::duration<double,std::milli>(end-start).count());
            CHECK(plan.size()==128*128,"transport benchmark matrix size");
            for(int y=0;y<128;++y) {
                double row=0,col=0;
                for(int x=0;x<128;++x) {row+=plan[y*128+x]; col+=plan[x*128+y];}
                error=std::max({error,std::abs(row-1./128),std::abs(col-1./128)});
            }
        }
        std::sort(ms.begin(),ms.end());
        std::cout << "Sinkhorn 128x128 n=20 p50=" << (ms[9]+ms[10])*.5 << " p95=" << ms[18]
                  << " ms marginal error=" << error << "\n";
        fn_uninit();
        FreeLibrary(mod);
        return 0;
    }
    if (argc>2 && std::wstring(argv[2])==L"--resize-bench") {
        resize_benchmark(call,argc>3 && std::wstring(argv[3])==L"--antialias");
        fn_uninit();
        FreeLibrary(mod);
        return 0;
    }


    {
        for(const std::string solver: {"fluid","xpbd"}){
            std::vector<Val> args;
            if(solver=="fluid")args={Val::make_int(16),Val::make_int(16)};
            Val resource=call(solver+"_create",args).at(0);
            for(int target: {300,300,0}){
                auto result=call(solver+"_step_frame",{resource,Val::make_int(target),Val::make_dbl(60)}).at(0);
                CHECK(result.i == target, "Long seek, redraw and rewind to initial state");
            }
            call("destroy",{resource});
        }
    }

    {
        for(double k:{1.,1.e-6,1.e-8,1.e-10}) {
            std::vector<double> m={k,k,0,0,k,0,0,0,k};
            auto results=call("svd3x3",{Val::make_arr_dbl(m)});
            const auto &u=results.at(0).ad, &sig=results.at(1).ad, &v=results.at(2).ad;
            double e=0;
            for (int i=0;i<3;++i) for(int j=0;j<3;++j){
                double x=-m[i*3+j];
                for (int a=0;a<3;++a)x+=u[i*3+a]*sig[a]*v[j*3+a];
                e+=x*x;
            }
            CHECK(std::sqrt(e)/(2*k)<1e-12, "Scale-invariant SVD");
            std::cout<<"SVD scale="<<k<<" relative Frobenius="<<std::sqrt(e)/(2*k)<<"\n";
        }
        auto x=Val::make_arr_dbl({0,0, 1,0, 2,0, 3,0});
        auto dlt=call("homography_dlt",{x,x});
        CHECK(dlt.empty() && !H.last_error.empty(),"Reject collinear points");
        auto src=Val::make_arr_dbl({0,0,1,0,1,1,0,1});
        auto dst=Val::make_arr_dbl({1,2,3,2,3,5,1,5});
        const auto hom=call("homography_dlt",{src,dst}).at(0).ad;
        CHECK(std::abs(hom.at(0)-2)<1e-10 && std::abs(hom.at(4)-3)<1e-10 && std::abs(hom.at(5)-2)<1e-10, "Normalized DLT");
        const double c=std::sqrt(0.5);
        const auto a=Val::make_arr_dbl({0,0,0,1,0,0,0,0}), b=Val::make_arr_dbl({0,0,c,c,0,-c,0,0});
        auto dq=call("dual_quat_sclerp",{a,b,Val::make_dbl(0.5)}).at(0).ad;
        double tx=2*(dq.at(4)*dq.at(3)-dq.at(5)*dq.at(2)), ty=2*(dq.at(4)*dq.at(2)+dq.at(5)*dq.at(3));
        CHECK(std::hypot(c+tx-1,c+ty)<1e-12,"ScLERP stationary point");
        std::cout<<"ScLERP translation "<<tx<<", "<<ty<<" fixed pivot drift="<<std::hypot(c+tx-1,c+ty)<<"\n";
    }

    // 1. Info / Stats / SIMD Toggle / wrap_handle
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

        // M43: Duplicate wrap_handle uses per-slot wrapper refcount so first GC does NOT destroy live resource
        auto hm2 = call("mpm_create", {Val::make_int(32), Val::make_int(1000)});
        double hdl2 = hm2[0].d;
        auto w1 = call("wrap_handle", {Val::make_dbl(hdl2)});
        auto w2 = call("wrap_handle", {Val::make_dbl(hdl2)});
        CHECK(w1.size() == 1 && w1[0].kind == Val::META && w2.size() == 1 && w2[0].kind == Val::META,
              "M43 duplicate wrap_handle returned two wrappers");
        H.meta_gc(w1[0]);
        CHECK(call("is_valid", {Val::make_dbl(hdl2)})[0].b, "M43 first GC preserves resource while second wrapper lives");
        H.meta_gc(w2[0]);
        CHECK(!call("is_valid", {Val::make_dbl(hdl2)})[0].b, "M43 final GC destroys resource once");
        H.meta_gc(w2[0]); // extra defensive GC must be a safe no-op

        // M42: purge_cache(kind) must NOT treat unknown/out-of-range kind as wildcard
        double h_mpm = call("mpm_create", {Val::make_int(32), Val::make_int(1000)})[0].d;
        double h_lut = call("lut3d_create_identity", {Val::make_int(8)})[0].d;
        CHECK(call("purge_cache", {Val::make_int(20)})[0].d == 0.0 &&
              call("is_valid", {Val::make_dbl(h_mpm)})[0].b &&
              call("is_valid", {Val::make_dbl(h_lut)})[0].b,
              "M42 purge_cache(20) deletes zero handles");
        CHECK(call("purge_cache", {Val::make_int(-1)})[0].d == 0.0 &&
              call("is_valid", {Val::make_dbl(h_mpm)})[0].b &&
              call("is_valid", {Val::make_dbl(h_lut)})[0].b,
              "M42 purge_cache(-1) deletes zero handles");
        CHECK(call("purge_cache", {Val::make_int(19)})[0].d > 0.0 &&
              !call("is_valid", {Val::make_dbl(h_mpm)})[0].b &&
              call("is_valid", {Val::make_dbl(h_lut)})[0].b,
              "M42 purge_cache(19) deletes only MpmSim handles");
        CHECK(call("purge_cache", {Val::make_int(0)})[0].d > 0.0 &&
              !call("is_valid", {Val::make_dbl(h_lut)})[0].b,
              "M42 purge_cache(0) explicitly purges all remaining handles");
    }

    // 2. MLS-MPM 4-Material Continuum Physics + SVD2x2 + Benchmark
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
        int lit = 0, bright_rgb = 0;
        for (const auto& px : imgA) {
            if (px.a > 10) ++lit;
            if (px.r > 50 || px.g > 50 || px.b > 50) ++bright_rgb;
        }
        CHECK(lit > 50 && bright_rgb > 50, "MPM rendered visible colorful particles (0..1 float RGB not truncated to 0)");

        // Verify 0..255 integer RGB also works cleanly in mpm_add_rect
        {
            double hc = call("mpm_create", {Val::make_int(32), Val::make_int(4000)})[0].d;
            call("mpm_add_rect", {Val::make_dbl(hc), Val::make_dbl(0.3), Val::make_dbl(0.3), Val::make_dbl(0.7), Val::make_dbl(0.7),
                                  Val::make_int(1), Val::make_int(220), Val::make_int(120), Val::make_int(40), Val::make_dbl(0.0), Val::make_dbl(0.0), Val::make_dbl(0.02)});
            std::vector<PIXEL_RGBA> ci(32 * 32);
            call("mpm_render", {Val::make_dbl(hc), Val::make_data(ci.data()), Val::make_int(32), Val::make_int(32), Val::make_dbl(2.0)});
            const auto& cp = ci[16 * 32 + 16];
            CHECK(cp.r > 180 && cp.g > 80 && cp.g < 160 && cp.b < 80, "mpm_add_rect 0..255 integer RGB preserved accurately");
            call("destroy", {Val::make_dbl(hc)});
        }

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

    // 3. 3D PGA Motor ScLERP & AVX2 Batch Transform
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

    // 4. Shewchuk Robust Predicates (orient2d & incircle)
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

    // 5. Generalized Winding Numbers (2D & 3D)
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

    // 6. 0D Persistent Homology Topological Denoising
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

    // 7. Keenan Crane Heat Method Geodesic Distance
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

    // 8. Hodge-Helmholtz 2D Spectral Decomposition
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

    // 9. Screened Poisson Exact 2D DCT-II Blending (Pow2 & Non-Pow2 97x63)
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

    // 10. Consolidated Best-of-Breed (Group J)
    std::cout << "[10] Consolidated Best-of-Breed (Group J)...\n";
    {
        auto has_character = [&](const char* family, int cp, bool bold) {
            auto result = call("font_outline", {Val::make_str(family), Val::make_int(cp), Val::make_int(32),
                Val::make_dbl(0.35), Val::make_str("coverage"), Val::make_bool(bold)});
            return result.size() == 1 && result[0].kind == Val::BOOL && result[0].b;
        };
        CHECK(has_character("Arial", 'A', false) && has_character("Arial", 'A', true)
              && !has_character("Aul2Box Missing Family", 'A', false)
              && !has_character("Arial", 0x10ffff, false) && !has_character("Arial", 0xd800, false),
              "DirectWrite font coverage checks the requested family and codepoint");
        auto outline = call("font_outline", {Val::make_str("Arial"), Val::make_int('A')});
        CHECK(outline.size() == 3, "font_outline keeps the existing geometry result");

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
        std::filesystem::create_directories("build_obj");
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
            vf.close();
            CHECK(vf.good(), "write VMD fixture");
        }
        auto vr = call("vmd_load", {Val::make_str(vmd_path)});
        CHECK(vr.size() == 2 && vr[0].d >= 0.0 && vr[1].i == 2, "vmd_load loaded 2 keyframes");
        auto cam15 = call("vmd_get_camera", {Val::make_dbl(vr[0].d), Val::make_dbl(15.0), Val::make_dbl(10.0)})[0].td;
        CHECK(std::fabs(cam15["tx"] - 50.0) < 1e-3 && std::fabs(cam15["viewAngle"] - 40.0) < 1e-3,
              "vmd_get_camera exact midpoint interpolation");
        CHECK(call("vmd_free", {Val::make_dbl(vr[0].d)})[0].b, "vmd_free destroyed handle");

        // 10j. dir_list
        auto dl = call("dir_list", {Val::make_str("build_obj"), Val::make_str(".vmd")})[0].as;
        CHECK(!dl.empty(), "dir_list found VMD fixture");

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
        CHECK(call("clipboard_get").at(0).s.empty(), "private clipboard begins empty");
        for (const std::string& text : std::vector<std::string>{
                 "aul2box_core_ok", "字幕🎨\r\n中文・日本語・한국어", std::string(65537,'x'), ""}) {
            auto set=call("clipboard_set", {Val::make_str(text)});
            CHECK(!set.empty() && set[0].b, "isolated clipboard write");
            auto got=call("clipboard_get");
            CHECK(!got.empty() && got[0].s==text, "isolated clipboard round-trip");
        }
        CHECK(OpenClipboard(nullptr),"open test clipboard");
        CHECK(EmptyClipboard() && CloseClipboard(),"clean up isolated clipboard");
        std::cout << "    isolated clipboard passed (Unicode, multiline, 64 KiB+, empty)\n";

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

    {
        std::vector<PIXEL_RGBA> base(256);
        for(int i=0;i<256;++i) base[i]={static_cast<BYTE>(i),static_cast<BYTE>(i*i),static_cast<BYTE>(255-i),static_cast<BYTE>(i)};
        for (int mode : {0,1,2}) for (int k : {1,2,8}) {
            auto image=base;
            const auto fn=mode==0 ? "kmeans_oklab" : "palette_quantize";
            std::vector<Val> args={Val::make_data(image.data()),Val::make_int(16),Val::make_int(16),Val::make_int(k),mode==0 ? Val::make_int(12):Val::make_bool(mode==2)};
            const auto preview=call(fn,args);
            CHECK(!preview.empty() && preview[0].ai.size()==static_cast<size_t>(k*3) && !std::memcmp(image.data(),base.data(),256*sizeof(PIXEL_RGBA)), "palette preview is read-only");
            args.push_back(Val::make_bool(true));
            const auto output=call(fn,args);
            CHECK(!output.empty() && preview[0].ai==output[0].ai, "palette reproducible");
            bool ok=true;
            for(int i=0;i<256;++i) {
                const auto x=image[i];
                bool found=false;
                for (int j=0;j<k;++j) {
                    const auto& rgb=preview[0].ai;
                    found |= x.r==rgb[3*j] && x.g==rgb[3*j+1] && x.b==rgb[3*j+2];
                }
                ok &= x.a==i && (i ? found : !std::memcmp(&x,&base[0],sizeof(x)));
            }
            CHECK(ok,"all visible pixels use palette and preserve alpha");
        }
        auto f=call("palette_quantize",{Val::make_data(base.data()),Val::make_int(16),Val::make_int(16),
            Val::make_int(0),Val::make_bool(true),Val::make_bool(true),Val::make_arr_int({0x123456}),Val::make_int(0)});
        CHECK(!f.empty() && base[100].r==18 && base[100].g==52 && base[100].b==86 && base[100].a==100,"fixed RGB24 palette");
    }


    {
        std::vector<PIXEL_RGBA> strip(9,PIXEL_RGBA{0,100,100,73});
        strip[4]={200,0,0,73};
        std::vector<Val> args={Val::make_data(strip.data()),Val::make_int(9),Val::make_int(1),Val::make_int(1),Val::make_int(0),Val::make_int(0),Val::make_int(0),Val::make_int(2)};
        args.push_back(Val::make_arr_int({1,-1,0}));
        call("morph_2d",args);
        CHECK(strip[2].r==200 && strip[2].g==0 && strip[2].b==100 && strip[1].r==0 && strip[4].a==73, "RGB signed repeated morphology");
        args.pop_back();
        args[5]=Val::make_int(2);
        args[7]=Val::make_int(3);
        call("morph_2d",args);
        CHECK(strip[4].r==0 && strip[4].a==73,"three erosions before three dilations");
    }


    {
        // 3x3 BGRA returned by four consecutive v1 kmeansdecolor calls.
        // Request the same frames out of order, including a backward seek.
        constexpr const char *expected[] = {
            "35557562b6d7b0d6ff00214a355575beb6d7b032355575a6b6d7b01a3555758eb6d7b002",
            "5c4d6d625c4d6dd65c4d6d4a5c4d6dbedeff00325c4d6da6b6d7f71a5c4d6d8eb6d7f702",
            "25456562a5c7add6ff00214aa5c7adbea5c7ad32254565a6a5c7ad1a2545658ea5c7ad02",
            "573e5e62a0c1e2d6573e5e4a573e5ebedeff0032573e5ea6a0c1e21a573e5e8ea0c1e202",
        };
        for (int frame : {3, 0, 2, 1, 3, 0}) {
            PIXEL_RGBA pixels[9]{};
            auto input = [](int i) { return static_cast<uint8_t>(11 + 29*i); };
            for (int i=0; i<9; ++i)
                pixels[i] = {input(4*i+2), input(4*i+1), input(4*i), input(4*i+3)};
            call("classic_filter", {Val::make_data(pixels), Val::make_int(3), Val::make_int(3),
                Val::make_int(9), Val::make_int(3), Val::make_int(21), Val::make_int(233),
                Val::make_dbl(frame * 13.)});
            std::string bytes;
            constexpr char hex[] = "0123456789abcdef";
            for (auto p : pixels) {
                for (auto value : {p.b, p.g, p.r, p.a}) {
                    bytes.push_back(hex[value >> 4]);
                    bytes.push_back(hex[value & 15]);
                }
            }
            CHECK(H.last_error.empty() && bytes == expected[frame], "v1 cluster frame " << frame);
        }
    }

    {
        // Explicit legacy flag must not affect pre-existing callers.
        for (bool compat : {false,true}) {
            std::vector<PIXEL_RGBA> pixels(9,PIXEL_RGBA{70,80,90,128});
            pixels[4]={0,0,0,0};
            call("classic_filter",{Val::make_data(pixels.data()),Val::make_int(3),Val::make_int(3),
                Val::make_int(0),Val::make_int(1),Val::make_int(0),Val::make_int(0),Val::make_int(0),
                Val::make_int(0),Val::make_int(0),Val::make_bool(compat)});
            CHECK(pixels[4].r==70 && pixels[4].a==(compat?128:0),"legacy median alpha opt-in");
        }
        for (int op=4;op<=10;++op) {
            PIXEL_RGBA p{51,51,51,71};
            call("classic_filter",{Val::make_data(&p),Val::make_int(1),Val::make_int(1),
                Val::make_int(op),Val::make_int(op==7?0:5),Val::make_int(0),Val::make_int(op==7?50:0)});
            const int gray=(op==4 || op==8 || op==9)?0:(op==7?255:51);
            CHECK(H.last_error.empty() && p.r==gray && p.g==gray && p.b==gray && p.a==(op==4?0:71),
                  "one-pixel legacy aperture and alpha " << op);
        }
        for (int op=0; op<=3; ++op) {
            std::vector<PIXEL_RGBA> pixels(49,PIXEL_RGBA{35,65,95,177});
            if (op==0) pixels[24]={245,13,255,177};
            call("classic_filter",{Val::make_data(pixels.data()),Val::make_int(7),Val::make_int(7),Val::make_int(op),Val::make_int(2)});
            const auto x=pixels[24];
            CHECK(x.a==177 && (op==0 || op==3 ? (x.r==35 && x.g==65 && x.b==95) : (x.r==0 && x.g==0 && x.b==0)),"classic median, flat derivative and shift");
        }
        std::vector<PIXEL_RGBA> pixels(49,PIXEL_RGBA{0,0,0,111});
        for (int i=0;i<49;++i) if(i%7>=3) pixels[i].r=255;
        call("canny_edges_2d",{Val::make_data(pixels.data()),Val::make_int(7),Val::make_int(7),Val::make_dbl(0.02),Val::make_dbl(0.05),Val::make_data(pixels.data()),Val::make_int(2),Val::make_bool(true),Val::make_bool(true)});
        int white=0;
        for(const auto& x:pixels) {white+=x.r==255; CHECK(x.a==111,"Canny preserves alpha");}
        CHECK(white>0 && white<49,"Canny RGB step response");
    }


    {
        PIXEL_RGBA px[]={{41,42,43,99},{41,42,44,114}};
        call("palette_quantize",{Val::make_data(px),Val::make_int(2),Val::make_int(1),Val::make_int(0),Val::make_bool(true),
            Val::make_bool(true),Val::make_arr_int({0x292a2b,0x292a2c})});
        CHECK(px[0].b==43 && px[1].b==44 && px[0].a==99,"locked colors within a single histogram cell");
    }
    {
        // The perpendicular bisector cuts the interior of a cell containing
        // neither palette color. An exact tie must choose the first entry.
        PIXEL_RGBA px[]={{10,0,0,207},{12,0,0,15},{14,0,0,202},{14,1,2,0}};
        call("palette_quantize",{Val::make_data(px),Val::make_int(4),Val::make_int(1),Val::make_int(0),
            Val::make_bool(true),Val::make_bool(true),Val::make_arr_int({0x180000,0x000000})});
        CHECK(px[0].r==0 && px[1].r==24 && px[2].r==24 && px[3].r==14 && px[3].g==1,
              "nearest fixed RGB color across a histogram cell boundary and ties");
    }
    {
        std::vector<int> fixed;
        for (unsigned k=0;k<67;++k) fixed.push_back(static_cast<int>((k*0x13277dU)&0xffffffU));
        std::vector<PIXEL_RGBA> input(8192);
        unsigned seed=4819;
        for (size_t i=0;i<input.size();++i) {
            if (!(i%8)) seed=seed*1664525U+1013904223U;
            const unsigned x=(seed&0xf8f8f8U)+static_cast<unsigned>(i%8)*0x010101U;
            input[i]={static_cast<BYTE>(x>>16),static_cast<BYTE>(x>>8),static_cast<BYTE>(x),static_cast<BYTE>(i)};
        }
        auto compare_rgb=[&](int colors,int refine,const std::vector<int>& locked) {
            auto output=input;
            const auto result=call("palette_quantize",{Val::make_data(output.data()),
                Val::make_int(128),Val::make_int(64),Val::make_int(colors),
                Val::make_bool(true),Val::make_bool(true),Val::make_arr_int(locked),Val::make_int(refine)});
            if (result.size()!=1) return false;
            const auto& rgb=result.front().ai;
            if (rgb.size()!=(locked.size()+static_cast<size_t>(refine ? refine : colors))*3) return false;
            std::vector<int> palette;
            for (size_t i=0;i<rgb.size();i+=3)
                palette.push_back(rgb[i]*65536+rgb[i+1]*256+rgb[i+2]);
            if (!std::equal(locked.begin(),locked.end(),palette.begin())) return false;
            for (size_t j=0;j<input.size();++j) {
                const auto s=input[j],dst=output[j];
                int distance=1000000, expected=s.r*65536+s.g*256+s.b;
                if (s.a) for (const int c:palette) {
                    const int r=s.r-(c>>16),g=s.g-((c>>8)&255),b=s.b-(c&255);
                    const int d=r*r+g*g+b*b;
                    if (d<distance) {distance=d; expected=c;}
                }
                if (expected!=dst.r*65536+dst.g*256+dst.b || s.a!=dst.a) return false;
            }
            return true;
        };
        CHECK(compare_rgb(0,0,fixed),"fixed palette equals exhaustive RGB search");
        CHECK(compare_rgb(32,19,{}),"refined palette equals exhaustive RGB search");
        CHECK(compare_rgb(17,0,fixed),"mixed fixed and median palette equals exhaustive RGB search");
        CHECK(compare_rgb(32,23,fixed),"mixed fixed and refined palette equals exhaustive RGB search");
        const std::vector<int> duplicates(512,0x123456);
        CHECK(compare_rgb(0,0,duplicates),"duplicate fixed entries keep deterministic ties");
    }

    // 11. Baseline gfxlib_mod2 Regression & Adversarial Fuzz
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

    // 12. Group M: 2D Vector, Polygons, Curves, Stroke, Morph & CDT
    std::cout << "[12] Group M: 2D Vector, Polygons, SVG, Stroke, Morph & CDT...\n";
    {
        auto poly_area = [](const std::vector<double>& xy) -> double {
            size_t n = xy.size() / 2;
            if (n < 3) return 0.0;
            double s = 0.0;
            for (size_t i = 0, j = n - 1; i < n; j = i++) {
                s += xy[2*j] * xy[2*i+1] - xy[2*i] * xy[2*j+1];
            }
            return 0.5 * s;
        };
        auto list_signed_area = [&](const Val& m) -> double {
            int n = H.meta_len(m);
            double tot = 0.0;
            for (int i = 1; i <= n; ++i) tot += poly_area(H.meta_get_i(m, i).ad);
            return tot;
        };

        // 12a. poly2d_boolean: Union, Intersect, Diff, XOR + polygon with hole
        std::vector<double> sqA = {0,0, 10,0, 10,10, 0,10};
        std::vector<double> sqB = {5,0, 15,0, 15,10, 5,10};
        auto u_r = call("poly2d_boolean", {Val::make_arr_dbl(sqA), Val::make_arr_dbl(sqB), Val::make_int(0), Val::make_int(1)});
        auto i_r = call("poly2d_boolean", {Val::make_arr_dbl(sqA), Val::make_arr_dbl(sqB), Val::make_int(1), Val::make_int(1)});
        auto d_r = call("poly2d_boolean", {Val::make_arr_dbl(sqA), Val::make_arr_dbl(sqB), Val::make_int(2), Val::make_int(1)});
        auto x_r = call("poly2d_boolean", {Val::make_arr_dbl(sqA), Val::make_arr_dbl(sqB), Val::make_int(3), Val::make_int(1)});
        double aU = list_signed_area(u_r[0]);
        double aI = list_signed_area(i_r[0]);
        double aD = list_signed_area(d_r[0]);
        double aX = list_signed_area(x_r[0]);
        int nX = H.meta_len(x_r[0]);
        H.meta_gc(u_r[0]); H.meta_gc(i_r[0]); H.meta_gc(d_r[0]); H.meta_gc(x_r[0]);
        CHECK(std::fabs(aU - 150.0) < 1e-3 && std::fabs(aI - 50.0) < 1e-3 &&
              std::fabs(aD - 50.0) < 1e-3 && std::fabs(aX - 100.0) < 1e-3 && nX == 2,
              "poly2d_boolean Union(150)/Intersect(50)/Diff(50)/XOR(100, 2 loops) exact");

        // Hole subtraction & multi-contour NaN-separated input with hole
        std::vector<double> big = {0,0, 20,0, 20,20, 0,20};
        std::vector<double> hole = {6,6, 14,6, 14,14, 6,14};
        auto dh = call("poly2d_boolean", {Val::make_arr_dbl(big), Val::make_arr_dbl(hole), Val::make_int(2), Val::make_int(1)});
        int n_dh = H.meta_len(dh[0]);
        double area_dh = list_signed_area(dh[0]); // 400 - 64 = 336 (outer +400, hole -64)
        // Chain ContourList directly into another boolean (Intersect with right half x in [10,20] -> area 168)
        std::vector<double> rhalf = {10,0, 20,0, 20,20, 10,20};
        auto dh_clip = call("poly2d_boolean", {dh[0], Val::make_arr_dbl(rhalf), Val::make_int(1), Val::make_int(1)});
        double area_dh_clip = list_signed_area(dh_clip[0]);
        H.meta_gc(dh_clip[0]); H.meta_gc(dh[0]);
        CHECK(n_dh == 2 && std::fabs(area_dh - 336.0) < 1e-2 && std::fabs(area_dh_clip - 168.0) < 1e-2,
              "poly2d_boolean hole creation (336) & hole-preserving clip (168) exact");

        // 12b. poly2d_offset: outset miter/round + inset with topology split (dumbbell!)
        auto off_out = call("poly2d_offset", {Val::make_arr_dbl(sqA), Val::make_dbl(2.0), Val::make_int(0), Val::make_dbl(4.0), Val::make_dbl(0.1)});
        double a_off_out = list_signed_area(off_out[0]); // 14*14 = 196
        H.meta_gc(off_out[0]);
        auto off_rnd = call("poly2d_offset", {Val::make_arr_dbl(sqA), Val::make_dbl(2.0), Val::make_int(1), Val::make_dbl(4.0), Val::make_dbl(0.05)});
        double a_off_rnd = list_signed_area(off_rnd[0]); // 100 + 4*20 + pi*4 = 192.566
        H.meta_gc(off_rnd[0]);
        // Dumbbell: two 10x10 squares joined by 4-wide bridge, inset by 2.5 -> splits into 2 disjoint 5x5 squares!
        std::vector<double> dumb = {0,0, 10,0, 10,3, 14,3, 14,0, 24,0, 24,10, 14,10, 14,7, 10,7, 10,10, 0,10};
        auto off_split = call("poly2d_offset", {Val::make_arr_dbl(dumb), Val::make_dbl(-2.5), Val::make_int(0), Val::make_dbl(4.0), Val::make_dbl(0.1)});
        int n_split = H.meta_len(off_split[0]);
        double a_split = list_signed_area(off_split[0]); // 2 * (5*5) = 50
        H.meta_gc(off_split[0]);
        CHECK(std::fabs(a_off_out - 196.0) < 0.2 && std::fabs(a_off_rnd - 192.566) < 0.8 &&
              n_split == 2 && std::fabs(a_split - 50.0) < 0.2,
              "poly2d_offset miter outset(196), round outset(192.6), dumbbell inset topology split(2 loops, 50)");

        // 12c. poly2d_simplify_rdp
        std::vector<double> zig = {0,0, 1,0.05, 2,-0.04, 5,0.01, 10,0, 10,5, 10,10};
        auto simp = call("poly2d_simplify_rdp", {Val::make_arr_dbl(zig), Val::make_dbl(0.2)})[0].ad;
        CHECK(simp.size() == 6 && simp[0] == 0.0 && simp[2] == 10.0 && simp[3] == 0.0 && simp[4] == 10.0 && simp[5] == 10.0,
              "poly2d_simplify_rdp collapsed collinear noisy points to 3 corners");

        // 12d. poly2d_convex_hull
        std::vector<double> cloud = {0,0, 10,0, 10,10, 0,10, 5,5, 2,3, 7,8, 5,0, 10,5};
        auto ch = call("poly2d_convex_hull", {Val::make_arr_dbl(cloud)})[0].ad;
        CHECK(ch.size() == 8 && std::fabs(poly_area(ch) - 100.0) < 1e-6,
              "poly2d_convex_hull Andrew monotone chain exact 4-corner hull");

        // 12e. poly2d_clipped_voronoi + Lloyd relaxation
        std::vector<double> vsites = {2,2, 8,2, 2,8, 8,8};
        auto vr = call("poly2d_clipped_voronoi", {Val::make_arr_dbl(vsites), Val::make_arr_dbl({0,0, 10,10}), Val::make_int(3)});
        int nv = H.meta_len(vr[0]);
        double vtot = list_signed_area(vr[0]);
        auto rsites = H.meta_get(vr[0], "sites").ad;
        H.meta_gc(vr[0]);
        CHECK(nv == 4 && std::fabs(vtot - 100.0) < 1e-4 && rsites.size() == 8 &&
              std::fabs(rsites[0] - 2.5) < 0.05 && std::fabs(rsites[1] - 2.5) < 0.05,
              "poly2d_clipped_voronoi exact area partition (100) + Lloyd centroid convergence (2.5, 2.5)");

        // 12f. poly2d_straight_skeleton_inset (rectangle 20x6 inset by 2 -> 16x2, short-edge collapse handled)
        std::vector<double> rect20x6 = {0,0, 20,0, 20,6, 0,6};
        auto sk1 = call("poly2d_straight_skeleton_inset", {Val::make_arr_dbl(rect20x6), Val::make_dbl(2.0)});
        double ask1 = list_signed_area(sk1[0]); // 16 * 2 = 32
        H.meta_gc(sk1[0]);
        // Pentagon with short top edge that collapses during inset
        std::vector<double> house = {0,0, 10,0, 10,6, 6,8, 4,8, 0,6};
        auto sk2 = call("poly2d_straight_skeleton_inset", {Val::make_arr_dbl(house), Val::make_dbl(2.0)});
        double ask2 = list_signed_area(sk2[0]);
        H.meta_gc(sk2[0]);
        CHECK(std::fabs(ask1 - 32.0) < 0.1 && ask2 > 10.0 && ask2 < 50.0,
              "poly2d_straight_skeleton_inset exact rect inset (32) + short-edge collapse survival");

        // 12g. svg_path_parse (M/L/H/V/C/S/Q/T/A/Z + compressed numbers & arc flags)
        const char* svg_d = "M0,0 H10 V10 L0,10 Z M20 0 A10 10 0 0130 10 C30 20 20 20 20 10 Q15 5 20 0 Z";
        auto svgr = call("svg_path_parse", {Val::make_str(svg_d), Val::make_dbl(0.25)});
        int n_sp = H.meta_len(svgr[0]);
        auto sp1 = H.meta_get_i(svgr[0], 1);
        auto sp2 = H.meta_get_i(svgr[0], 2);
        bool c1 = H.meta_get(sp1, "closed").b;
        auto pts1 = H.meta_get(sp1, "pts").ad;
        bool c2 = H.meta_get(sp2, "closed").b;
        auto pts2 = H.meta_get(sp2, "pts").ad;
        H.meta_gc(sp1); H.meta_gc(sp2); H.meta_gc(svgr[0]);
        CHECK(n_sp == 2 && c1 && c2 && pts1.size() >= 8 && std::fabs(poly_area(pts1) - 100.0) < 1e-4 && pts2.size() >= 16,
              "svg_path_parse M/H/V/L/Z + A(compressed flags)/C/Q/Z accurate");

        // 12h. stroke_expand_2d (variable-width tapered calligraphy stroke, clean & triangulable)
        std::vector<double> line_pts = {0,0, 10,0, 10,10};
        std::vector<double> var_w = {2.0, 6.0, 2.0};
        auto strk = call("stroke_expand_2d", {Val::make_arr_dbl(line_pts), Val::make_arr_dbl(var_w),
                                              Val::make_bool(false), Val::make_int(1), Val::make_int(1), Val::make_dbl(4.0)});
        int n_strk = H.meta_len(strk[0]);
        double a_strk = list_signed_area(strk[0]);
        auto strk_outer = H.meta_get_i(strk[0], 1).ad;
        auto strk_tris = call("earcut_triangulate", {Val::make_arr_dbl(strk_outer)})[0].ai;
        H.meta_gc(strk[0]);
        CHECK(n_strk == 1 && a_strk > 50.0 && a_strk < 120.0 && strk_tris.size() >= 12,
              "stroke_expand_2d variable-width stroke produces clean triangulable outline");

        // 12i. shape_morph_match_2d (rotated square alignment)
        std::vector<double> sq_ref = {0,0, 10,0, 10,10, 0,10};
        std::vector<double> sq_rot = {10,10, 0,10, 0,0, 10,0}; // shifted by 2 vertices (50% perimeter)
        auto mr = call("shape_morph_match_2d", {Val::make_arr_dbl(sq_ref), Val::make_arr_dbl(sq_rot), Val::make_int(64)});
        double mcost = H.meta_get(mr[0], "cost").d;
        auto ma = H.meta_get(mr[0], "a").ad;
        auto mb = H.meta_get(mr[0], "b").ad;
        H.meta_gc(mr[0]);
        CHECK(ma.size() == 128 && mb.size() == 128 && mcost < 1e-6,
              "shape_morph_match_2d recovers exact zero-cost cyclic shift on rotated square");

        // 12j. cdt_triangulate_2d (square with hole + interior Steiner points + Lawson Delaunay check)
        std::vector<double> cdt_out = {0,0, 10,0, 10,10, 0,10};
        std::vector<double> cdt_hole = {4,4, 6,4, 6,6, 4,6};
        std::vector<double> cdt_st = {2,2, 8,2, 8,8, 2,8};
        auto cdt = call("cdt_triangulate_2d", {Val::make_arr_dbl(cdt_out), Val::make_arr_dbl(cdt_hole), Val::make_arr_dbl(cdt_st)});
        CHECK(cdt.size() == 2 && cdt[0].ai.size() >= 36 && cdt[1].ad.size() == 24,
              "cdt_triangulate_2d outer + hole + 4 Steiner points valid");
        double tri_area_sum = 0.0;
        const auto& cidx = cdt[0].ai;
        const auto& cv = cdt[1].ad;
        for (size_t i = 0; i + 2 < cidx.size(); i += 3) {
            int i0 = cidx[i], i1 = cidx[i + 1], i2 = cidx[i + 2];
            double ax = cv[2*i0], ay = cv[2*i0+1], bx = cv[2*i1], by = cv[2*i1+1], cx = cv[2*i2], cy = cv[2*i2+1];
            tri_area_sum += 0.5 * ((bx - ax) * (cy - ay) - (by - ay) * (cx - ax));
        }
        CHECK(std::fabs(tri_area_sum - 96.0) < 1e-4, "cdt_triangulate_2d exact area preservation (100 - 4 = 96)");
    }

    // 13. Group N: 2D FFT, Phase Corr, Guided Filter, Canny, Features, RANSAC,
    //              Inpaint, Skeleton & Seam Carve
    std::cout << "[13] Group N: 2D FFT, Vision, CV, Inpaint, Skeleton & Seam Carve...\n";
    {
        // 13a. fft2d_forward & fft2d_inverse (both pow2 32x32 and non-pow2 15x11!)
        for (auto [fw, fh] : std::vector<std::pair<int,int>>{{32, 32}, {15, 11}}) {
            std::vector<double> re(fw * fh), im(fw * fh, 0.0);
            for (int i = 0; i < fw * fh; ++i) {
                re[static_cast<size_t>(i)] = std::sin(i * 0.37) + 0.5 * std::cos(i * 0.91);
                im[static_cast<size_t>(i)] = std::cos(i * 0.23);
            }
            auto fwd = call("fft2d_forward", {Val::make_arr_dbl(re), Val::make_arr_dbl(im), Val::make_int(fw), Val::make_int(fh)});
            auto inv = call("fft2d_inverse", {Val::make_arr_dbl(fwd[0].ad), Val::make_arr_dbl(fwd[1].ad), Val::make_int(fw), Val::make_int(fh)});
            double max_e = 0.0;
            for (size_t i = 0; i < re.size(); ++i) {
                max_e = std::max(max_e, std::fabs(inv[0].ad[i] - re[i]));
                max_e = std::max(max_e, std::fabs(inv[1].ad[i] - im[i]));
            }
            CHECK(max_e < 1e-4, "fft2d_forward -> fft2d_inverse round-trip exact");
        }

        // 13b. phase_corr_2d sub-pixel accuracy (< 0.1px on fractional shift (+4.35, -3.72)!)
        {
            const int W = 128, H_img = 128;
            const double true_dx = 4.35, true_dy = -3.72;
            auto synth_luma = [](double x, double y) -> uint8_t {
                double v = 0.0;
                // Smooth multi-frequency texture bandlimited well below Nyquist
                v += 0.35 * std::sin(x * 0.23 + y * 0.11);
                v += 0.30 * std::cos(x * 0.17 - y * 0.29);
                v += 0.25 * std::exp(-((x - 64.0)*(x - 64.0) + (y - 64.0)*(y - 64.0)) / 240.0);
                v += 0.20 * std::exp(-((x - 42.0)*(x - 42.0) + (y - 80.0)*(y - 80.0)) / 90.0);
                v += 0.20 * std::exp(-((x - 86.0)*(x - 86.0) + (y - 45.0)*(y - 45.0)) / 70.0);
                double u = std::clamp(0.5 + 0.45 * v, 0.0, 1.0);
                return static_cast<uint8_t>(u * 255.0 + 0.5);
            };
            std::vector<PIXEL_RGBA> imgA(W * H_img), imgB(W * H_img);
            for (int y = 0; y < H_img; ++y) {
                for (int x = 0; x < W; ++x) {
                    uint8_t va = synth_luma(static_cast<double>(x), static_cast<double>(y));
                    uint8_t vb = synth_luma(static_cast<double>(x) - true_dx, static_cast<double>(y) - true_dy);
                    imgA[static_cast<size_t>(y) * W + x] = {va, va, va, 255};
                    imgB[static_cast<size_t>(y) * W + x] = {vb, vb, vb, 255};
                }
            }
            auto pc = call("phase_corr_2d", {Val::make_data(imgA.data()), Val::make_data(imgB.data()), Val::make_int(W), Val::make_int(H_img)})[0].td;
            double err_x = std::fabs(pc["dx"] - true_dx);
            double err_y = std::fabs(pc["dy"] - true_dy);
            std::cout << "    phase_corr_2d: est=(" << pc["dx"] << ", " << pc["dy"] << ") true=("
                      << true_dx << ", " << true_dy << ") err=(" << err_x << ", " << err_y << ") peak=" << pc["peak"] << "\n";
            CHECK(err_x < 0.1 && err_y < 0.1 && pc["peak"] > 0.1,
                  "phase_corr_2d sub-pixel shift accuracy < 0.1px");

            // Large fractional shift (-18.63, +14.27) test!
            const double ldx = -18.63, ldy = 14.27;
            for (int y = 0; y < H_img; ++y) {
                for (int x = 0; x < W; ++x) {
                    uint8_t vb = synth_luma(static_cast<double>(x) - ldx, static_cast<double>(y) - ldy);
                    imgB[static_cast<size_t>(y) * W + x] = {vb, vb, vb, 255};
                }
            }
            auto pc2 = call("phase_corr_2d", {Val::make_data(imgA.data()), Val::make_data(imgB.data()), Val::make_int(W), Val::make_int(H_img)})[0].td;
            double lerr_x = std::fabs(pc2["dx"] - ldx), lerr_y = std::fabs(pc2["dy"] - ldy);
            std::cout << "    phase_corr_2d (large): est=(" << pc2["dx"] << ", " << pc2["dy"] << ") true=("
                      << ldx << ", " << ldy << ") err=(" << lerr_x << ", " << lerr_y << ") peak=" << pc2["peak"] << "\n";
            CHECK(lerr_x < 0.1 && lerr_y < 0.1 && pc2["peak"] > 0.1,
                  "phase_corr_2d large-shift (-18.63, +14.27) sub-pixel accuracy < 0.1px");
        }

        // 13c. guided_filter_2d (preserves sharp step edge while smoothing flat-region noise!)
        {
            const int W = 64, H_img = 64;
            std::vector<PIXEL_RGBA> guide(W * H_img), noisy(W * H_img);
            for (int y = 0; y < H_img; ++y) {
                for (int x = 0; x < W; ++x) {
                    uint8_t base = (x < 32) ? 40 : 210;
                    guide[static_cast<size_t>(y) * W + x] = {base, base, base, 255};
                    int n = ((x * 37 + y * 91) % 31) - 15;
                    uint8_t nv = static_cast<uint8_t>(std::clamp(int(base) + n, 0, 255));
                    noisy[static_cast<size_t>(y) * W + x] = {nv, nv, nv, 255};
                }
            }
            auto gf = call("guided_filter_2d", {Val::make_data(noisy.data()), Val::make_data(guide.data()),
                                                Val::make_int(W), Val::make_int(H_img), Val::make_int(4), Val::make_dbl(0.01)});
            // Check step edge sharpness right across x=31 -> x=32 AND smoothness in flat region
            int jump = int(noisy[32 * W + 32].r) - int(noisy[32 * W + 31].r);
            int flat_err = std::abs(int(noisy[32 * W + 12].r) - 40);
            CHECK(gf[0].b && jump > 150 && flat_err <= 5,
                  "guided_filter_2d preserves sharp step edge (>150 jump) while denoising flat region");
        }

        // 13d. canny_edges_2d (white square on black background -> 1px outline)
        {
            const int W = 64, H_img = 64;
            std::vector<PIXEL_RGBA> img(W * H_img, {0, 0, 0, 255});
            for (int y = 16; y < 48; ++y)
                for (int x = 16; x < 48; ++x)
                    img[static_cast<size_t>(y) * W + x] = {240, 240, 240, 255};
            int ec = call("canny_edges_2d", {Val::make_data(img.data()), Val::make_int(W), Val::make_int(H_img),
                                             Val::make_dbl(0.08), Val::make_dbl(0.20)})[0].i;
            // Perimeter of 32x32 square is ~128px; interior (32,32) and exterior (4,4) must be 0
            CHECK(ec >= 90 && ec <= 260 && img[32 * W + 32].r == 0 && img[4 * W + 4].r == 0,
                  "canny_edges_2d extracts clean thin square boundary");
        }

        // 13e. detect_features_2d (checkerboard / white square corners)
        {
            const int W = 64, H_img = 64;
            std::vector<PIXEL_RGBA> img(W * H_img, {20, 20, 20, 255});
            for (int y = 16; y < 48; ++y)
                for (int x = 16; x < 48; ++x)
                    img[static_cast<size_t>(y) * W + x] = {235, 235, 235, 255};
            auto fr = call("detect_features_2d", {Val::make_data(img.data()), Val::make_int(W), Val::make_int(H_img),
                                                  Val::make_int(10), Val::make_dbl(0.1)});
            int nf = H.meta_len(fr[0]);
            auto p1 = H.meta_get_i(fr[0], 1).td;
            H.meta_gc(fr[0]);
            CHECK(nf == 4 && p1["score"] > 0.0, "detect_features_2d found exact 4 corners of square");
        }

        // 13f. ransac_homography_2d with 30% gross outliers!
        {
            const double Ht[9] = { 1.12, -0.18, 25.0,  0.15, 0.96, -12.0,  0.0004, -0.0003, 1.0 };
            std::vector<double> ps, pd;
            uint64_t rng = 0x51515151ULL;
            auto rnd01 = [&]() -> double {
                rng = rng * 6364136223846793005ULL + 1442695040888963407ULL;
                return static_cast<double>((rng >> 11) & 0xFFFFFFFFULL) / 4294967295.0;
            };
            const int N_pts = 40; // 28 inliers + 12 (30%) gross outliers
            for (int i = 0; i < N_pts; ++i) {
                double x = rnd01() * 200.0 - 100.0;
                double y = rnd01() * 200.0 - 100.0;
                ps.push_back(x); ps.push_back(y);
                if (i < 28) {
                    double w_ = Ht[6]*x + Ht[7]*y + Ht[8];
                    double u = (Ht[0]*x + Ht[1]*y + Ht[2]) / w_ + (rnd01() - 0.5) * 0.2;
                    double v = (Ht[3]*x + Ht[4]*y + Ht[5]) / w_ + (rnd01() - 0.5) * 0.2;
                    pd.push_back(u); pd.push_back(v);
                } else {
                    pd.push_back(rnd01() * 500.0 - 250.0);
                    pd.push_back(rnd01() * 500.0 - 250.0);
                }
            }
            auto hr = call("ransac_homography_2d", {Val::make_arr_dbl(ps), Val::make_arr_dbl(pd), Val::make_dbl(2.0), Val::make_int(1500)});
            bool ok = H.meta_get(hr[0], "ok").b;
            int inl = H.meta_get(hr[0], "inliers").i;
            auto Hest = H.meta_get(hr[0], "H").ad;
            H.meta_gc(hr[0]);
            double max_h_err = 0.0;
            if (Hest.size() == 9) {
                for (int k = 0; k < 9; ++k) max_h_err = std::max(max_h_err, std::fabs(Hest[static_cast<size_t>(k)] - Ht[k]));
            }
            std::cout << "    ransac_homography_2d (30% outliers): ok=" << ok << " inliers=" << inl << "/28 max_H_err=" << max_h_err << "\n";
            CHECK(ok && inl == 28 && max_h_err < 0.05, "ransac_homography_2d recovers exact H despite 30% gross outliers");
        }

        // 13g. inpaint_2d (Telea FMM removes damaged stripe over smooth gradient)
        {
            const int W = 48, H_img = 48;
            std::vector<PIXEL_RGBA> img(W * H_img), mask(W * H_img, {0, 0, 0, 255});
            for (int y = 0; y < H_img; ++y) {
                for (int x = 0; x < W; ++x) {
                    uint8_t r = static_cast<uint8_t>(60 + x * 3);
                    uint8_t g = static_cast<uint8_t>(80 + y * 2);
                    img[static_cast<size_t>(y) * W + x] = {r, g, 150, 255};
                    if (x >= 22 && x <= 25 && y >= 10 && y <= 38) {
                        img[static_cast<size_t>(y) * W + x] = {0, 255, 0, 255}; // bright green defect
                        mask[static_cast<size_t>(y) * W + x] = {255, 255, 255, 255};
                    }
                }
            }
            auto ir = call("inpaint_2d", {Val::make_data(img.data()), Val::make_data(mask.data()),
                                          Val::make_int(W), Val::make_int(H_img), Val::make_int(5)});
            // Center of healed stripe at (23, 24): true color is {129, 128, 150}
            const auto& px = img[24 * W + 23];
            CHECK(ir[0].b && std::abs(int(px.r) - 129) <= 8 && std::abs(int(px.g) - 128) <= 8 && std::abs(int(px.b) - 150) <= 5,
                  "inpaint_2d Telea FMM heals damaged stripe over smooth gradient");
        }

        // 13h. skeleton_2d (thick '+' cross -> 1px skeleton with 4 branches)
        {
            const int W = 48, H_img = 48;
            std::vector<PIXEL_RGBA> img(W * H_img, {0, 0, 0, 0});
            for (int y = 20; y <= 28; ++y) for (int x = 6; x <= 42; ++x) img[static_cast<size_t>(y) * W + x] = {255, 255, 255, 255};
            for (int y = 6; y <= 42; ++y)  for (int x = 20; x <= 28; ++x) img[static_cast<size_t>(y) * W + x] = {255, 255, 255, 255};
            auto skr = call("skeleton_2d", {Val::make_data(img.data()), Val::make_int(W), Val::make_int(H_img), Val::make_dbl(128.0)});
            int pxc = H.meta_get(skr[0], "pixel_count").i;
            int nb = H.meta_get(skr[0], "num_branches").i;
            auto smask = H.meta_get(skr[0], "mask").ai;
            H.meta_gc(skr[0]);
            // Original foreground had ~600 pixels; 1px cross skeleton has ~60-85 pixels and >= 4 branches
            CHECK(smask.size() == static_cast<size_t>(W * H_img) && pxc > 40 && pxc < 120 && nb >= 4,
                  "skeleton_2d Zhang-Suen thinned cross to 1px medial skeleton with >=4 branches");
        }

        // 13i. seam_carve_2d (shrinks flat background while preserving high-contrast foreground object!)
        {
            const int W = 48, H_img = 32;
            std::vector<PIXEL_RGBA> img(W * H_img, {100, 100, 100, 255});
            // Place a high-contrast 10x16 vertical red/white striped pillar at x in [19..28]
            for (int y = 8; y < 24; ++y) {
                for (int x = 19; x < 29; ++x) {
                    img[static_cast<size_t>(y) * W + x] = ((x & 1) ? PIXEL_RGBA{255, 20, 20, 255} : PIXEL_RGBA{20, 20, 255, 255});
                }
            }
            auto sc = call("seam_carve_2d", {Val::make_data(img.data()), Val::make_int(W), Val::make_int(H_img),
                                             Val::make_int(36), Val::make_int(28)});
            int red_px = 0;
            for (int i = 0; i < 36 * 28; ++i) if (img[static_cast<size_t>(i)].r > 200) ++red_px;
            // All 5 red columns * 16 rows = 80 red pixels should survive untouched!
            CHECK(sc[0].b && sc[1].i == 36 && sc[2].i == 28 && red_px >= 72,
                  "seam_carve_2d removed low-energy background seams & preserved high-energy foreground");
        }
    }

    // 14. Group O: Phys2D Joints + Raycast, 2-Bone IK, FABRIK, A*, ORCA,
    //              Blue Noise & WFC + Concurrent ThreadPool Stress
    std::cout << "[14] Group O: Phys2D Joints/Raycast, IK, A*, ORCA, BlueNoise, WFC & Pool Stress...\n";
    {
        // 14a. phys2d_add_joint (distance pendulum pinned to world) + phys2d_raycast
        double pw = call("phys2d_create", {Val::make_dbl(1.0)})[0].d;
        // Static anchor at (0, 0), dynamic bob at (5, 0) connected by distance joint of length 5
        call("phys2d_add_body", {Val::make_dbl(pw), Val::make_int(1), Val::make_int(2), Val::make_int(2),
                                 Val::make_dbl(0.0), Val::make_dbl(0.0), Val::make_dbl(1.0), Val::make_dbl(1.0)});
        call("phys2d_add_body", {Val::make_dbl(pw), Val::make_int(2), Val::make_int(1), Val::make_int(2),
                                 Val::make_dbl(5.0), Val::make_dbl(0.0), Val::make_dbl(1.0), Val::make_dbl(1.0)});
        int jid = call("phys2d_add_joint", {Val::make_dbl(pw), Val::make_int(1), Val::make_int(2), Val::make_int(0),
                                            Val::make_dbl(0.0), Val::make_dbl(0.0), Val::make_dbl(0.0), Val::make_dbl(0.0),
                                            Val::make_dbl(0.0), Val::make_dbl(0.05)})[0].i;
        call("phys2d_step", {Val::make_dbl(pw), Val::make_int(40), Val::make_dbl(60.0), Val::make_int(4)});
        auto b_arr = call("phys2d_get_bodies", {Val::make_dbl(pw)})[0].ad;
        double bx = b_arr[7 + 1], by = b_arr[7 + 2];
        double pend_len = std::hypot(bx, by);
        // Pendulum bob should swing downward (by > 1.0) while preserving distance ~5.0!
        CHECK(jid == 1 && by > 1.0 && std::fabs(pend_len - 5.0) < 0.15,
              "phys2d_add_joint distance pendulum swings under gravity preserving length 5.0");

        // Raycast from (-5, 0) along (+1, 0) hits static circle at (0, 0) with radius 0.5 at x = -0.5, t = 4.5
        auto rc_hit = call("phys2d_raycast", {Val::make_dbl(pw), Val::make_dbl(-5.0), Val::make_dbl(0.0),
                                              Val::make_dbl(1.0), Val::make_dbl(0.0), Val::make_dbl(20.0)});
        bool hit = H.meta_get(rc_hit[0], "hit").b;
        double ht = H.meta_get(rc_hit[0], "t").d;
        double hnx = H.meta_get(rc_hit[0], "nx").d;
        int hid = H.meta_get(rc_hit[0], "body_id").i;
        H.meta_gc(rc_hit[0]);
        auto rc_miss = call("phys2d_raycast", {Val::make_dbl(pw), Val::make_dbl(-5.0), Val::make_dbl(50.0),
                                               Val::make_dbl(1.0), Val::make_dbl(0.0), Val::make_dbl(20.0)});
        bool miss = !H.meta_get(rc_miss[0], "hit").b;
        H.meta_gc(rc_miss[0]);
        CHECK(hit && std::fabs(ht - 4.5) < 1e-4 && std::fabs(hnx + 1.0) < 1e-4 && hid == 1 && miss,
              "phys2d_raycast exact circle hit (t=4.5, nx=-1, id=1) & miss");
        call("phys2d_destroy", {Val::make_dbl(pw)});

        // M56b: phys2d_raycast against vertical capsule central shaft (previously inverted winding caused guaranteed miss)
        {
            double pw_cap = call("phys2d_create", {Val::make_dbl(1.0)})[0].d;
            call("phys2d_add_body", {Val::make_dbl(pw_cap), Val::make_int(1), Val::make_int(2), Val::make_int(4),
                                     Val::make_dbl(0.0), Val::make_dbl(0.0), Val::make_dbl(2.0), Val::make_dbl(10.0), Val::make_dbl(0.0)});
            auto rc_cap = call("phys2d_raycast", {Val::make_dbl(pw_cap), Val::make_dbl(-10.0), Val::make_dbl(0.0),
                                                  Val::make_dbl(1.0), Val::make_dbl(0.0), Val::make_dbl(50.0)});
            bool cap_hit = H.meta_get(rc_cap[0], "hit").b;
            double cap_t = H.meta_get(rc_cap[0], "t").d;
            double cap_nx = H.meta_get(rc_cap[0], "nx").d;
            int cap_id = H.meta_get(rc_cap[0], "body_id").i;
            H.meta_gc(rc_cap[0]);
            CHECK(cap_hit && std::fabs(cap_t - 9.0) < 1e-4 && std::fabs(cap_nx + 1.0) < 1e-4 && cap_id == 1,
                  "M56b phys2d_raycast hits capsule central shaft (t=9.0, nx=-1, id=1)");
            call("phys2d_destroy", {Val::make_dbl(pw_cap)});
        }

        // M61b: ransac_homography_2d with negative H[8] = -0.5 (vanishing line separating origin from points)
        {
            std::vector<double> rsrc, rdst;
            double pts_xy[8][2] = {{200,100},{600,100},{600,500},{200,500},{300,200},{500,200},{500,400},{300,400}};
            for (auto& pt : pts_xy) {
                double w_ = 0.005 * pt[0] - 0.5;
                rsrc.push_back(pt[0]); rsrc.push_back(pt[1]);
                rdst.push_back(pt[0] / w_); rdst.push_back(pt[1] / w_);
            }
            auto rh = call("ransac_homography_2d", {Val::make_arr_dbl(rsrc), Val::make_arr_dbl(rdst),
                                                    Val::make_dbl(1.0), Val::make_int(200), Val::make_bool(false)});
            bool rh_ok = H.meta_get(rh[0], "ok").b;
            int rh_inl = H.meta_get(rh[0], "inliers").i;
            double rh_rmse = H.meta_get(rh[0], "rmse").d;
            H.meta_gc(rh[0]);
            CHECK(rh_ok && rh_inl == 8 && rh_rmse < 1e-4,
                  "M61b ransac_homography_2d succeeds with negative H[8] (vanishing line separates origin)");
        }

        // M62: Vector meta-table regressions (overflow sizes, open tapered stroke square cap, SVG arc/cubic, micro Voronoi)
        {
            auto pb = call("poly2d_boolean", {
                Val::make_arr_dbl({0,0, 10,0, 10,10}), Val::make_arr_dbl({5,5, 15,5, 15,15}),
                Val::make_int(0), Val::make_int(1),
                Val::make_arr_int({0x40000000, 0x40000000, 0x40000000, 0x40000000, 3})
            });
            CHECK(!pb.empty() && pb[0].kind == Val::META, "M62a poly2d_boolean handles 32-bit int overflow sizes safely");
            H.meta_gc(pb[0]);

            auto st = call("stroke_expand_2d", {
                Val::make_arr_dbl({0.0, 0.0, 10.0, 0.0}), Val::make_arr_dbl({2.0, 10.0}),
                Val::make_bool(false), Val::make_int(2), Val::make_int(1), Val::make_dbl(4.0)
            });
            int st_cnt = H.meta_get(st[0], "count").i;
            H.meta_gc(st[0]);
            CHECK(st_cnt == 1, "M62b stroke_expand_2d open tapered stroke + square cap + round join stays 1 connected contour");

            auto sv = call("svg_path_parse", {
                Val::make_str("M 0 0 A 1e80 1e80 0 0 1 10 0 M 0 0 C 100 0 -100 0 10 0"), Val::make_dbl(0.25)
            });
            auto sv_flat = H.meta_get(sv[0], "flat_points").ad;
            bool sv_finite = !sv_flat.empty();
            double sv_max_x = -1e30;
            for (size_t k = 0; k < sv_flat.size(); k += 2) {
                if (!std::isfinite(sv_flat[k]) || !std::isfinite(sv_flat[k + 1])) sv_finite = false;
                sv_max_x = std::max(sv_max_x, sv_flat[k]);
            }
            H.meta_gc(sv[0]);
            CHECK(sv_finite && sv_max_x > 15.0,
                  "M62c svg_path_parse huge arc finite & collinear cubic captures overshoot excursion");

            auto vo = call("poly2d_clipped_voronoi", {
                Val::make_arr_dbl({1e-7, 5e-7, 9e-7, 5e-7}), Val::make_arr_dbl({0.0, 0.0, 1e-6, 1e-6}), Val::make_int(0)
            });
            auto c1 = H.meta_get_i(vo[0], 1).ad;
            double v_max_x = -1e30;
            for (size_t k = 0; k < c1.size(); k += 2) v_max_x = std::max(v_max_x, c1[k]);
            H.meta_gc(vo[0]);
            CHECK(c1.size() >= 6 && v_max_x < 0.55e-6,
                  "M62d poly2d_clipped_voronoi clips micro-scale 1e-7 cells properly");
        }

        // 14b. ik2d_two_bone (3-4-5 right triangle exact solution!)
        auto ik2 = call("ik2d_two_bone", {Val::make_dbl(0.0), Val::make_dbl(0.0), Val::make_dbl(5.0), Val::make_dbl(0.0),
                                          Val::make_dbl(3.0), Val::make_dbl(4.0), Val::make_dbl(1.0)})[0].td;
        double l1_chk = std::hypot(ik2["jx"], ik2["jy"]);
        double l2_chk = std::hypot(ik2["ex"] - ik2["jx"], ik2["ey"] - ik2["jy"]);
        double end_err = std::hypot(ik2["ex"] - 5.0, ik2["ey"] - 0.0);
        CHECK(std::fabs(l1_chk - 3.0) < 1e-9 && std::fabs(l2_chk - 4.0) < 1e-9 && end_err < 1e-9 && ik2["jy"] > 2.0,
              "ik2d_two_bone exact 3-4-5 law-of-cosines solution");

        // 14c. ik2d_fabrik_limited (preserves exact bone lengths & respects angular limits)
        std::vector<double> chain = {0,0, 10,0, 20,0, 30,0};
        std::vector<double> min_a = {-0.5, -0.5, -0.5};
        std::vector<double> max_a = {+0.5, +0.5, +0.5};
        auto fk = call("ik2d_fabrik_limited", {Val::make_arr_dbl(chain), Val::make_dbl(20.0), Val::make_dbl(15.0),
                                               Val::make_arr_dbl(min_a), Val::make_arr_dbl(max_a), Val::make_int(24)})[0].ad;
        double max_len_err = 0.0;
        double max_ang_viol = 0.0;
        double prev_ang = 0.0;
        for (int i = 0; i < 3; ++i) {
            double dx = fk[(i + 1) * 2] - fk[i * 2];
            double dy = fk[(i + 1) * 2 + 1] - fk[i * 2 + 1];
            max_len_err = std::max(max_len_err, std::fabs(std::hypot(dx, dy) - 10.0));
            double ang = std::atan2(dy, dx);
            double rel = ang - prev_ang;
            while (rel > 3.141592653589793) rel -= 6.283185307179586;
            while (rel < -3.141592653589793) rel += 6.283185307179586;
            if (rel < -0.5001) max_ang_viol = std::max(max_ang_viol, -0.5 - rel);
            if (rel > +0.5001) max_ang_viol = std::max(max_ang_viol, rel - 0.5);
            prev_ang = ang;
        }
        CHECK(fk.size() == 8 && max_len_err < 1e-9 && max_ang_viol < 1e-6 && fk[7] > 8.0,
              "ik2d_fabrik_limited exact bone lengths (<1e-9) & strict angular limits");

        // 14d. path2d_astar (wall maze detour)
        const int GW = 16, GH = 16;
        std::vector<int> grid(GW * GH, 0);
        for (int y = 0; y < 14; ++y) grid[static_cast<size_t>(y) * GW + 8] = 1; // vertical wall leaving gap at y=14..15
        auto path = call("path2d_astar", {Val::make_arr_int(grid), Val::make_int(GW), Val::make_int(GH),
                                          Val::make_int(2), Val::make_int(2), Val::make_int(14), Val::make_int(2), Val::make_bool(true)})[0].ad;
        bool path_ok = (path.size() >= 20 && path[0] == 2.0 && path[1] == 2.0 &&
                        path[path.size() - 2] == 14.0 && path[path.size() - 1] == 2.0);
        for (size_t i = 0; i + 1 < path.size(); i += 2) {
            int px = static_cast<int>(path[i]), py = static_cast<int>(path[i + 1]);
            if (grid[static_cast<size_t>(py) * GW + px] != 0) path_ok = false;
        }
        CHECK(path_ok, "path2d_astar routes around wall with zero obstacle collisions");

        // 14e. crowd2d_orca_step (4 agents crossing at origin stay collision-free!)
        std::vector<double> agents = {
            -40,  0.5,  20, 0,  20, 0,
             40, -0.5, -20, 0, -20, 0,
             0.5, -40,  0, 20,  0, 20,
            -0.5,  40,  0,-20,  0,-20
        };
        double min_sep = 1e9;
        for (int step = 0; step < 120; ++step) {
            agents = call("crowd2d_orca_step", {Val::make_arr_dbl(agents), Val::make_dbl(0.05),
                                                Val::make_dbl(4.0), Val::make_dbl(25.0), Val::make_dbl(2.5)})[0].ad;
            for (int i = 0; i < 4; ++i) {
                for (int j = i + 1; j < 4; ++j) {
                    double d = std::hypot(agents[i*6] - agents[j*6], agents[i*6+1] - agents[j*6+1]);
                    min_sep = std::min(min_sep, d);
                }
            }
        }
        // Agents crossed past origin while keeping distance >= 2*radius - small numerical tolerance
        CHECK(min_sep >= 7.5 && agents[0] > 20.0 && agents[6] < -20.0,
              "crowd2d_orca_step 4-way crossing collision-free (min_sep >= 7.5 for 2R=8)");

        // 14f. blue_noise_2d (exact uniform histogram + low-frequency energy suppression!)
        auto bn = call("blue_noise_2d", {Val::make_int(32), Val::make_int(42)})[0].ad;
        double bn_mean = 0.0, bn_min = 1e9, bn_max = -1e9;
        for (double v : bn) { bn_mean += v; bn_min = std::min(bn_min, v); bn_max = std::max(bn_max, v); }
        bn_mean /= std::max<size_t>(1, bn.size());
        // Compare 2D FFT low-freq power vs high-freq power -> true blue noise has high_freq >> low_freq!
        std::vector<double> bn_zm(bn.size()), bn_zi(bn.size(), 0.0);
        for (size_t i = 0; i < bn.size(); ++i) bn_zm[i] = bn[i] - bn_mean;
        auto bn_fft = call("fft2d_forward", {Val::make_arr_dbl(bn_zm), Val::make_arr_dbl(bn_zi), Val::make_int(32), Val::make_int(32)});
        double low_p = 0.0, high_p = 0.0;
        int low_n = 0, high_n = 0;
        for (int y = 0; y < 32; ++y) {
            int fy = (y <= 16) ? y : (y - 32);
            for (int x = 0; x < 32; ++x) {
                int fx = (x <= 16) ? x : (x - 32);
                int r2 = fx * fx + fy * fy;
                if (r2 == 0) continue;
                size_t i = static_cast<size_t>(y) * 32 + x;
                double psd = bn_fft[0].ad[i] * bn_fft[0].ad[i] + bn_fft[1].ad[i] * bn_fft[1].ad[i];
                if (r2 <= 16) { low_p += psd; ++low_n; }
                else if (r2 >= 100) { high_p += psd; ++high_n; }
            }
        }
        double ratio_hl = (high_p / std::max(1, high_n)) / std::max(1e-9, low_p / std::max(1, low_n));
        std::cout << "    blue_noise_2d 32x32: mean=" << bn_mean << " high/low PSD ratio=" << ratio_hl << "x\n";
        CHECK(bn.size() == 1024 && std::fabs(bn_mean - 0.5) < 1e-3 && bn_min > 0.0 && bn_max < 1.0 && ratio_hl > 10.0,
              "blue_noise_2d Void-and-Cluster exact uniform mean & >10x blue-noise spectral shaping");

        // 14g. wfc_2d (all 5 presets valid + verify island preset adjacency constraint <= 1!)
        for (int pr = 0; pr < 5; ++pr) {
            auto tiles = call("wfc_2d", {Val::make_int(16), Val::make_int(16), Val::make_int(pr), Val::make_int(100 + pr)})[0].ai;
            CHECK(tiles.size() == 256, "wfc_2d preset produced 16x16 grid");
            if (pr == 4) {
                // Island elevation preset: adjacent cells differ by at most 1!
                bool adj_ok = true;
                for (int y = 0; y < 16; ++y) {
                    for (int x = 0; x < 16; ++x) {
                        int t = tiles[static_cast<size_t>(y) * 16 + x];
                        if (t < 0 || t > 5) adj_ok = false;
                        if (x + 1 < 16 && std::abs(t - tiles[static_cast<size_t>(y) * 16 + x + 1]) > 1) adj_ok = false;
                        if (y + 1 < 16 && std::abs(t - tiles[static_cast<size_t>(y + 1) * 16 + x]) > 1) adj_ok = false;
                    }
                }
                CHECK(adj_ok, "wfc_2d island preset satisfies 100% of neighbor elevation constraints");
            }
        }

        // 14h. Concurrent ThreadPool dispatch stress (4 threads calling parallel FFT2D concurrently!)
        {
            std::atomic<int> ok_threads{0};
            std::vector<std::thread> threads;
            for (int t = 0; t < 4; ++t) {
                threads.emplace_back([&, t]() {
                    MockHost LH;
                    std::vector<double> re(64 * 64), im(64 * 64, 0.0);
                    for (size_t i = 0; i < re.size(); ++i) re[i] = std::sin(static_cast<double>(i + t * 17) * 0.13);
                    auto fwd = LH.call(fns["fft2d_forward"], {Val::make_arr_dbl(re), Val::make_arr_dbl(im), Val::make_int(64), Val::make_int(64)});
                    auto inv = LH.call(fns["fft2d_inverse"], {Val::make_arr_dbl(fwd[0].ad), Val::make_arr_dbl(fwd[1].ad), Val::make_int(64), Val::make_int(64)});
                    double me = 0.0;
                    for (size_t i = 0; i < re.size(); ++i) me = std::max(me, std::fabs(inv[0].ad[i] - re[i]));
                    if (me < 1e-4) ok_threads.fetch_add(1);
                });
            }
            for (auto& th : threads) th.join();
            CHECK(ok_threads.load() == 4, "Concurrent 4-thread ThreadPool dispatch stress passed with zero deadlock/contention errors");
        }
    }

    core_properties(call);
    int live_before_exit = call("handle_count")[0].i;
    std::cout << "Covered " << exercised.size() << "/" << fn_names.size() << " exports. Missing:";
    for (const auto& key : fn_names) if (!exercised.count(key)) std::cout << " " << key;
    std::cout << "\n";
    for (const auto& key : fn_names) {
        CHECK(exercised.count(key),key << " missing an ABI case");
    }
    CHECK(live_before_exit == 0, "Zero leaked handles before UninitializePlugin");

    // M40: ThreadPool stop() during active parallel_for must never deadlock or livelock
    {
        std::atomic<bool> stop_test_done{false};
        std::thread watchdog([&]() {
            for (int i = 0; i < 100 && !stop_test_done.load(std::memory_order_acquire); ++i) {
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
            }
            if (!stop_test_done.load(std::memory_order_acquire)) {
                std::cerr << "  [FAIL] M40 ThreadPool::stop() deadlocked under concurrent parallel_for!\n";
                std::exit(2);
            }
        });
        constexpr int tw = 256, th = 256;
        std::vector<PIXEL_RGBA> src_t(tw * th, PIXEL_RGBA{120, 80, 40, 255}), dst_t(tw * th);
        auto P_t = Val::make_arr_dbl({0,0, 255,0, 0,255, 255,255});
        auto Q_t = Val::make_arr_dbl({4,2, 259,2, 4,257, 259,257});
        bool all_rounds_ok = true;
        for (int round = 0; round < 5; ++round) {
            std::atomic<bool> started{false};
            std::thread worker([&]() {
                MockHost LH;
                started.store(true, std::memory_order_release);
                auto res = LH.call(fns["mls_warp_rgba"], {
                    Val::make_data(src_t.data()), Val::make_data(dst_t.data()),
                    Val::make_int(tw), Val::make_int(th), P_t, Q_t, Val::make_int(0), Val::make_dbl(1.0)
                });
                if (res.empty() || !res[0].b) all_rounds_ok = false;
            });
            while (!started.load(std::memory_order_acquire)) std::this_thread::yield();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            fn_uninit();
            worker.join();
            if (!fn_init(2005300)) all_rounds_ok = false;
        }
        stop_test_done.store(true, std::memory_order_release);
        watchdog.join();
        CHECK(all_rounds_ok, "M40 concurrent parallel_for + UninitializePlugin/stop() completes cleanly without deadlock");
    }

    fn_uninit();
    FreeLibrary(mod);

    std::cout << "\n========================================\n";
    std::cout << "TOTAL PASSED: " << g_passed << " | FAILED: " << g_failed << "\n";
    std::cout << "========================================\n";
    return (g_failed == 0) ? 0 : 1;
}
