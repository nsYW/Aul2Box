// Offline x86 reference runner. Trusted local Lua 5.1 and filter DLLs only.
#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <string>
#include <cstring>
#include <fstream>
#include <sstream>
#include <iostream>
struct lua_State;
int wmain(int argc, wchar_t **argv) {
    if (argc != 3 && argc != 5)
        return 1;
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    std::wstring path = argv[2];
    auto base = path.substr(path.find_last_of(L"\\/") + 1);
    auto module = base.substr(0, base.find_last_of(L'.'));
    std::string name;
    for (wchar_t c : module) {
        if (c > 127)
            return 9;
        name.push_back(static_cast<char>(c));
    }
    const bool pure_lua = argc == 5 && path == L"--lua-only";
    if (argc == 3 && name != "ocv_module")
        return 9;
    if (!pure_lua && name != "ocv_module" && name != "T_Color_Module" && name != "T_Filter_Module" &&
        name != "T_RotBlur_Module" && name != "T_RandomBlur_Module" &&
        name != "hkmod" && name != "T_Alpha_Module" && name != "T_Familiar_Module" &&
        name != "T_LineFill_Module" && name != "T_LineExtra_Module" && name != "T_CrackedGlass_Module" &&
        name != "T_RoughLine_Module" && name != "T_Sketch_Module" && name != "T_PolarConversion_Module" &&
        name != "T_Framing_Module" && name != "T_R_gradation" && name != "T_burning_Module" &&
        name != "UVmapping" && name != "Modulator" &&
        name != "OpticsCompensation_s" && name != "PixelSorter_s" && name != "RadialWipe_s" &&
        name != "irozure_ri" && name != "mosaic" && name != "LensDistortion" && name != "hagikora" &&
        name != "gradationmapping" && name != "dithering" && name != "kakeami" && name != "AviPhysics2D_v1" && name != "dimensionize")
        return 9;
    auto lib = LoadLibraryW(argv[1]);
    if (name == "LensDistortion" || name == "dithering") {
        const std::wstring lua = argv[1];
        const auto threads = lua.substr(0, lua.find_last_of(L"\\/") + 1) + L"pthreadGC2.dll";
        if (!LoadLibraryW(threads.c_str())) {
            std::cerr << "Missing local pthreadGC2.dll";
            return 2;
        }
    }
    auto mod = pure_lua ? nullptr : LoadLibraryExW(argv[2], nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!lib || (!pure_lua && !mod)) {
        printf("DLL load error %lu\n", GetLastError());
        return 2;
    }
    auto state = reinterpret_cast<lua_State *(*)()>(GetProcAddress(lib, "luaL_newstate"));
    auto init = reinterpret_cast<void (*)(lua_State *)>(GetProcAddress(lib, "luaL_openlibs"));
    auto func = pure_lua ? nullptr : reinterpret_cast<int (*)(lua_State *)>(GetProcAddress(mod, ("luaopen_" + name).c_str()));
    auto load = reinterpret_cast<int (*)(lua_State *, const char *)>(GetProcAddress(lib, "luaL_loadstring"));
    auto call = reinterpret_cast<int (*)(lua_State *, int, int, int)>(GetProcAddress(lib, "lua_pcall"));
    auto msg = reinterpret_cast<const char *(*)(lua_State *, int, size_t *)>(GetProcAddress(lib, "lua_tolstring"));
    auto close = reinterpret_cast<void (*)(lua_State *)>(GetProcAddress(lib, "lua_close"));
    auto push = reinterpret_cast<void (*)(lua_State *, void *)>(GetProcAddress(lib, "lua_pushlightuserdata"));
    auto number = reinterpret_cast<void (*)(lua_State *, double)>(GetProcAddress(lib, "lua_pushnumber"));
    auto boolean = reinterpret_cast<void (*)(lua_State *, int)>(GetProcAddress(lib, "lua_pushboolean"));
    auto field = reinterpret_cast<void (*)(lua_State *, int, const char *)>(GetProcAddress(lib, "lua_getfield"));
    auto top = reinterpret_cast<void (*)(lua_State *, int)>(GetProcAddress(lib, "lua_settop"));
    if (!state || (!pure_lua && !func) || !init || !load || !call || !msg || !close || !push || !number || !boolean || !field ||
        !top)
        return 3;
    auto L = state();
    if (!L)
        return 11;
    init(L);
    if (!pure_lua)
        func(L);
    top(L, 0);
    if (argc == 5) {
        // One short-lived Lua state per trusted v1 fixture. No UI or host API.
        constexpr int W = 64, H = 64;
        constexpr int bytes = W * H * 4;
        // Separate object, scratch and copy storage. Reserve room for resizes.
        std::vector<unsigned char> pixels(1024 * 1024 * 4), work(pixels.size()), copy(pixels.size());
        if (!std::ifstream(argv[3], std::ios::binary).read(reinterpret_cast<char *>(pixels.data()), bytes))
            return 6;
        std::ostringstream source;
        source << std::cin.rdbuf();
        if (load(L, source.str().c_str())) {
            std::cerr << msg(L, -1, nullptr);
            return 12;
        }
        push(L, pixels.data());
        number(L, W);
        number(L, H);
        std::copy_n(pixels.data(),bytes,copy.data());
        push(L,work.data());
        push(L,copy.data());
        if (call(L, 5, 2, 0)) {
            std::cerr << msg(L, -1, nullptr);
            return 13;
        }
        const char *slot = msg(L, -1, nullptr);
        if (!slot) return 15;
        const auto& selected = slot[0]=='1'?work:slot[0]=='2'?copy:pixels;
        const char *answer = msg(L, -2, nullptr);
        if (!answer)
            return 14;
        std::cout << answer << std::endl;
        if (!std::ofstream(argv[4], std::ios::binary)
                 .write(reinterpret_cast<const char *>(selected.data()), bytes))
            return 8;
        close(L);
        return 0;
    }
    std::string line;
    while (std::getline(std::cin, line)) {
        std::istringstream s(line);
        int w, h;
        std::string in, out, fn, key;
        if (!(s >> in >> out >> w >> h >> fn) || w < 1 || w > 4096 || h < 1 || h > 4096)
            return 4;
        const std::string allowed =
            " medianblur boxfilter gaussianfilter bilateralfilter dilateerode dilateerodergb morphology sobel "
            "laplacian cannyfilter meanshiftfilter threshold adaptivethreshold kmeansdecolor ";
        if (allowed.find(" " + fn + " ") == std::string::npos)
            return 5;
        std::vector<unsigned char> px(w * h * 4);
        if (!std::ifstream(in, std::ios::binary).read(reinterpret_cast<char *>(px.data()), px.size()))
            return 6;
        field(L, -10002, "ocv_module");
        field(L, -1, fn.c_str());
        push(L, px.data());
        number(L, w);
        number(L, h);
        int n = 3;
        while (s >> key) {
            if (key == "true" || key == "false")
                boolean(L, key == "true");
            else
                number(L, std::stod(key));
            ++n;
        }
        int rc = call(L, n, 0, 0);
        if (rc) {
            std::cerr << fn << " " << msg(L, -1, nullptr) << '\n';
            return 7;
        }
        top(L, 0);
        if (!std::ofstream(out, std::ios::binary).write(reinterpret_cast<char *>(px.data()), px.size()))
            return 8;
        std::cout << out << std::endl;
    }
    close(L);
    return 0;
}