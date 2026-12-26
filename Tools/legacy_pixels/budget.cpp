// Offline test only. Use the supplied LuaJIT C API in the Python test process.
// Raising from a native hook keeps Lua's longjmp away from Python callbacks.
#include <windows.h>
struct lua_State;
using Hook = void (*)(lua_State *, void *);
static int (*raise_error)(lua_State *, const char *, ...);
static int (*set_hook)(lua_State *, Hook, int, int);
static void limit(lua_State *L, void *) {
    set_hook(L, nullptr, 0, 0);
    raise_error(L, "instruction budget");
}
extern "C" __declspec(dllexport) int budget(HMODULE dll, lua_State *L, int steps) {
    raise_error = reinterpret_cast<decltype(raise_error)>(GetProcAddress(dll, "luaL_error"));
    set_hook = reinterpret_cast<decltype(set_hook)>(GetProcAddress(dll, "lua_sethook"));
    if (!set_hook || !raise_error)
        return 0;
    set_hook(L, steps ? limit : nullptr, steps ? 8 : 0, steps);
    return 1;
}
