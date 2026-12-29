// Test-only Script2 array transport. The kernel receives the same numeric
// callbacks as in AviUtl2. The two LuaJIT states remain independent.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bit>
#include "module2.h"

namespace {
using VM = void*;
using Entry = void(*)(SCRIPT_MODULE_PARAM*);
Entry entry, curl;
thread_local VM state;
int (*gettop)(VM);
int (*type)(VM,int);
double (*tonumber)(VM,int);
size_t (*objlen)(VM,int);
void (*rawgeti)(VM,int,int);
void (*rawseti)(VM,int,int);
void (*pushnumber)(VM,double);
void (*pushboolean)(VM,int);
void (*createtable)(VM,int,int);
void (*settop)(VM,int);
}

static int call(VM vm, Entry fn) {
    const int args=gettop(vm);
    state=vm;
    SCRIPT_MODULE_PARAM p{};
    p.get_param_num=[](){ return gettop(state); };
    p.get_param_type=[](int i){ return PARAM_TYPE(type(state,i+1)); };
    p.get_param_double=[](int i){ return tonumber(state,i+1); };
    p.get_param_int=[](int i){ return int(tonumber(state,i+1)); };
    p.get_param_array_num=[](int i){ return int(objlen(state,i+1)); };
    p.get_param_array_double=[](int i,int j) {
        rawgeti(state,i+1,j+1);
        const double v=tonumber(state,-1);
        settop(state,-2);
        return v;
    };
    p.push_result_array_double=[](double* ptr,int count) {
        createtable(state,count,0);
        for (int i=0;i<count;++i) {
            pushnumber(state,ptr[i]);
            rawseti(state,-2,i+1);
        }
    };
    p.push_result_boolean=[](bool v){ pushboolean(state,v); };
    p.set_error=[](LPCSTR){ pushboolean(state,0); };
    fn(&p);
    state=nullptr;
    return gettop(vm)-args;
}

// Bind both the existing SIMD Script2 entry and the integrated VM for
// end-to-end comparisons of all three curl output arrays.
extern "C" __declspec(dllexport) int invoke(VM vm) { return call(vm,entry); }
extern "C" __declspec(dllexport) int invoke_curl(VM vm) { return call(vm,curl); }
extern "C" __declspec(dllexport) int setup_curl(Entry fn) { curl=fn; return curl!=nullptr; }

extern "C" __declspec(dllexport) int setup(Entry fn) {
    const auto mod=GetModuleHandleW(L"luaJIT.dll");
    if (!mod || !fn) return 0;
#define TEST_BIND(name) name=std::bit_cast<decltype(name)>(GetProcAddress(mod,"lua_" #name)); if (!name) return 0
    TEST_BIND(gettop);
    TEST_BIND(type);
    TEST_BIND(tonumber);
    TEST_BIND(objlen);
    TEST_BIND(rawgeti);
    TEST_BIND(rawseti);
    TEST_BIND(pushnumber);
    TEST_BIND(pushboolean);
    TEST_BIND(createtable);
    TEST_BIND(settop);
#undef TEST_BIND
    entry=fn;
    return 1;
}
