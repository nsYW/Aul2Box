@echo off
chcp 65001 >nul
setlocal
pushd "%~dp0"
call "D:\Code IDE\Visual Studio 2026\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1

set "SDK=F:\AviUtl工程\AviUtl2\kb_toolchain\sdk\aviutl2_sdk"
set "OBJ=build_obj"
set "OUT=..\..\Script\aul2box_core.mod2"

if not exist "%OBJ%" mkdir "%OBJ%"

set "BASE_FLAGS=/nologo /std:c++20 /O2 /Oi /Ot /MT /EHsc /utf-8 /arch:SSE2 /GS /sdl /guard:cf /Gw /Zc:inline /W4 /WX /wd4100 /wd4828 /external:I"%SDK%" /external:W0"
set "AVX2_FLAGS=/nologo /std:c++20 /O2 /Oi /Ot /MT /EHsc /utf-8 /arch:AVX2 /GS /sdl /guard:cf /Gw /Zc:inline /W4 /WX /wd4100 /wd4828 /external:I"%SDK%" /external:W0"

echo [1/3] Compiling base SSE2 translation units...
cl /MP %BASE_FLAGS% /c src\main.cpp src\numeric.cpp src\classic_filter.cpp src\palette_quantize.cpp src\pbr_3d_geom.cpp src\sim_particles_fluid_xpbd.cpp src\color_optflow_deform.cpp src\noise_math_mir_typo.cpp src\consolidated_best.cpp src\frontier_mpm.cpp src\frontier_geom_topo.cpp src\frontier_2d_vector.cpp src\frontier_2d_vision.cpp src\frontier_2d_phys_gen.cpp /Fo"%OBJ%\\" || exit /b 1

echo [2/3] Compiling isolated AVX2+FMA3 kernel TU...
cl %AVX2_FLAGS% /c src\aul2box_avx2.cpp src\numeric_avx2.cpp /Fo"%OBJ%\\" || exit /b 1

echo [3/3] Linking hardened aul2box_core.mod2...
link /nologo /DLL /OPT:REF /OPT:ICF /INCREMENTAL:NO /DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT /GUARD:CF /CETCOMPAT /DEF:src\exports.def /OUT:"%OUT%" /IMPLIB:"%OBJ%\aul2box_core.lib" "%OBJ%\main.obj" "%OBJ%\numeric.obj" "%OBJ%\numeric_avx2.obj" "%OBJ%\classic_filter.obj" "%OBJ%\palette_quantize.obj" "%OBJ%\pbr_3d_geom.obj" "%OBJ%\sim_particles_fluid_xpbd.obj" "%OBJ%\color_optflow_deform.obj" "%OBJ%\noise_math_mir_typo.obj" "%OBJ%\consolidated_best.obj" "%OBJ%\frontier_mpm.obj" "%OBJ%\frontier_geom_topo.obj" "%OBJ%\frontier_2d_vector.obj" "%OBJ%\frontier_2d_vision.obj" "%OBJ%\frontier_2d_phys_gen.obj" "%OBJ%\aul2box_avx2.obj" kernel32.lib user32.lib gdi32.lib ole32.lib oleaut32.lib bcrypt.lib || exit /b 1

echo aul2box_core.mod2 build succeeded: %OUT%
if exist "test_aul2box_core.cpp" (
    echo [TEST] Compiling ^& running test_aul2box_core.exe...
    cl /nologo /std:c++20 /O2 /MT /EHsc /utf-8 /arch:SSE2 /W4 /WX /wd4100 /wd4828 /external:I"%SDK%" /external:W0 test_aul2box_core.cpp user32.lib /Fo"%OBJ%\test_aul2box_core.obj" /Fe:"%OBJ%\test_aul2box_core.exe" || exit /b 1
    "%OBJ%\test_aul2box_core.exe" || exit /b 1
    echo test_aul2box_core.exe passed.
)
popd
