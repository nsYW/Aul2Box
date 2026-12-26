@echo off
chcp 65001 >nul
setlocal

call "D:\Code IDE\Visual Studio 2026\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 (
    echo [ERROR] Failed to initialize VS2026 x64 environment
    exit /b 1
)

pushd "%~dp0"

set "SDK_DIR=F:\AviUtl工程\AviUtl2\kb_toolchain\sdk\aviutl2_sdk"
set "AU2KIT=F:\AviUtl工程\AviUtl2\kb_toolchain\tools\au2kit.py"
set "OUT_DIR=..\..\Plugin\TextVec"
set "OBJ_DIR=build_obj"
set "SH_DIR=shaders"
set "GEN_DIR=shaders\generated"

if not exist "%OUT_DIR%" mkdir "%OUT_DIR%"
if not exist "%OBJ_DIR%" mkdir "%OBJ_DIR%"
if not exist "%GEN_DIR%" mkdir "%GEN_DIR%"

echo === [1/4] Compiling 8 HLSL 5.0 Vector ^& Analytical MTSDF Shaders via au2kit hlsl-embed (/WX /Ges /O3) ===
python "%AU2KIT%" hlsl-embed "%SH_DIR%\vec_tri_vs.hlsl"      -o "%GEN_DIR%\vec_tri_vs_dxbc.hpp"      --profile vs_5_0 --entry vsmain --var g_vec_tri_vs_dxbc
if errorlevel 1 goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\vec_tri_ps.hlsl"      -o "%GEN_DIR%\vec_tri_ps_dxbc.hpp"      --profile ps_5_0 --entry psmain --var g_vec_tri_ps_dxbc
if errorlevel 1 goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\mtsdf_gen.hlsl"       -o "%GEN_DIR%\mtsdf_gen_dxbc.hpp"       --profile cs_5_0 --entry csmain --var g_mtsdf_gen_cs_dxbc
if errorlevel 1 goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\mtsdf_correct.hlsl"   -o "%GEN_DIR%\mtsdf_correct_dxbc.hpp"   --profile cs_5_0 --entry csmain --var g_mtsdf_correct_cs_dxbc
if errorlevel 1 goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\mtsdf_render_vs.hlsl" -o "%GEN_DIR%\mtsdf_render_vs_dxbc.hpp" --profile vs_5_0 --entry vsmain --var g_mtsdf_render_vs_dxbc
if errorlevel 1 goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\mtsdf_render_ps.hlsl" -o "%GEN_DIR%\mtsdf_render_ps_dxbc.hpp" --profile ps_5_0 --entry psmain --var g_mtsdf_render_ps_dxbc
if errorlevel 1 goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\fullscreen_vs.hlsl"   -o "%GEN_DIR%\fullscreen_vs_dxbc.hpp"   --profile vs_5_0 --entry vsmain --var g_fullscreen_vs_dxbc
if errorlevel 1 goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\blit_ps.hlsl"         -o "%GEN_DIR%\blit_ps_dxbc.hpp"         --profile ps_5_0 --entry psmain --var g_blit_ps_dxbc
if errorlevel 1 goto :fail

echo.
echo === [2/4] Compiling Hardened TextVec.aux2 (/W4 /WX /GS /sdl /guard:cf /CETCOMPAT /arch:SSE2, KERNEL32-only IAT) ===
cl /I"%GEN_DIR%" /nologo /std:c++20 /O2 /arch:SSE2 /MT /LD /EHsc /utf-8 /GS /sdl /guard:cf /W4 /WX /wd4828 ^
   /external:I"%SDK_DIR%" /external:W0 ^
   /Fo"%OBJ_DIR%\\" ^
   src\plugin_main.cpp ^
   src\vector_tess.cpp ^
   src\svg_engine.cpp ^
   src\lottie_engine.cpp ^
   src\typo_mtsdf.cpp ^
   src\gpu_renderer.cpp ^
   src\filter_textvec.cpp ^
   src\mod_textvec.cpp ^
   /Fe:"%OUT_DIR%\TextVec.aux2" ^
   /link /DEF:TextVec.def /IMPLIB:"%OBJ_DIR%\TextVec.lib" ^
   /DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT /GUARD:CF /CETCOMPAT /OPT:REF /OPT:ICF /INCREMENTAL:NO
if errorlevel 1 goto :fail

echo.
echo === [3/4] Binary Security ^& Deep DXBC Audit (au2kit inspect-bin --deep) ===
python "%AU2KIT%" inspect-bin --deep "%OUT_DIR%\TextVec.aux2"
if errorlevel 1 goto :fail

echo.
echo === [4/4] Building and Running Live Hardware D3D11 Verification Suite (test_textvec_d3d11.exe) ===
cl /I"%GEN_DIR%" /nologo /std:c++20 /O2 /arch:SSE2 /MT /EHsc /utf-8 /GS /W4 /WX /wd4828 ^
   /external:I"%SDK_DIR%" /external:W0 ^
   /Fo"%OBJ_DIR%\\" ^
   tests\test_textvec_d3d11.cpp ^
   /Fe:"%OBJ_DIR%\test_textvec_d3d11.exe" ^
   /link d3d11.lib dxgi.lib
if errorlevel 1 goto :fail

"%OBJ_DIR%\test_textvec_d3d11.exe" "%OUT_DIR%\TextVec.aux2"
set "TEST_RC=%ERRORLEVEL%"

popd
if not "%TEST_RC%"=="0" (
    echo [FAIL] Live D3D11 tests failed with exit code %TEST_RC%
    exit /b %TEST_RC%
)

echo.
echo === ALL TEXTVEC BUILD, AUDIT, AND LIVE HARDWARE D3D11 VERIFICATION GATES PASSED ===
endlocal
exit /b 0

:fail
popd
echo [FAIL] Build or audit failed!
exit /b 1
