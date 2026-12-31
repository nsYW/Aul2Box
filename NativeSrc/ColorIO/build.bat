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
set "OUT_DIR=..\..\Plugin\ColorIO"
set "OBJ_DIR=build_obj"
set "SH_DIR=shaders"
set "GEN_DIR=shaders\generated"

if not exist "%OUT_DIR%" mkdir "%OUT_DIR%"
if not exist "%OBJ_DIR%" mkdir "%OBJ_DIR%"
if not exist "%GEN_DIR%" mkdir "%GEN_DIR%"

echo === [1/4] Compiling 3 HLSL 5.0 Compute Shaders via au2kit hlsl-embed (/WX /Ges /O3) ===
python "%AU2KIT%" hlsl-embed "%SH_DIR%\aces_log_grade.hlsl" -o "%GEN_DIR%\aces_log_grade_dxbc.hpp" --profile cs_5_0 --entry cs_aces_log_grade --var g_aces_log_grade_dxbc || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\gpu_scopes.hlsl"     -o "%GEN_DIR%\scopes_clear_dxbc.hpp"   --profile cs_5_0 --entry cs_scopes_clear   --var g_scopes_clear_dxbc   || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\gpu_scopes.hlsl"     -o "%GEN_DIR%\gpu_scopes_dxbc.hpp"     --profile cs_5_0 --entry cs_gpu_scopes     --var g_gpu_scopes_dxbc     || goto :fail

echo.
echo === [2/4] Compiling Hardened ColorIO.aux2 (/arch:SSE2 /MT /GS /sdl /guard:cf /CETCOMPAT) ===
cl /I"%GEN_DIR%" /nologo /std:c++20 /O2 /arch:SSE2 /MT /LD /EHsc /utf-8 /GS /sdl /guard:cf /W4 /WX /wd4100 /wd4828 ^
   /external:I"%SDK_DIR%" /external:W0 ^
   /Fo"%OBJ_DIR%\\" ^
   src\plugin_main.cpp ^
   src\gpu_engine.cpp ^
   src\scope_window.cpp ^
   src\grade_state.cpp ^
   src\grade_window.cpp ^
   src\cube_lut.cpp ^
   src\hdr_codecs.cpp ^
   src\filter_dispatch.cpp ^
   src\mod_bridge.cpp ^
   /Fe:"%OUT_DIR%\ColorIO.aux2" ^
   /link user32.lib gdi32.lib comdlg32.lib /DEF:ColorIO.def /IMPLIB:"%OBJ_DIR%\ColorIO.lib" ^
   /DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT /GUARD:CF /CETCOMPAT /OPT:REF /OPT:ICF /INCREMENTAL:NO
if errorlevel 1 goto :fail

echo.
echo === [3/4] Binary Security ^& Deep DXBC Audit (au2kit inspect-bin --deep) ===
python "%AU2KIT%" inspect-bin --deep "%OUT_DIR%\ColorIO.aux2"
if errorlevel 1 goto :fail

echo.
echo === [4/4] Building and Running Live Hardware D3D11 + Native HDR Codec Verification Suite ===
cl /I"%GEN_DIR%" /nologo /std:c++20 /O2 /arch:SSE2 /MT /EHsc /utf-8 /GS /W4 /WX /wd4100 /wd4828 ^
   /external:I"%SDK_DIR%" /external:W0 ^
   /Fo"%OBJ_DIR%\\" ^
   tests\test_colorio_d3d11.cpp ^
   /Fe:"%OBJ_DIR%\test_colorio_d3d11.exe" ^
   /link d3d11.lib dxgi.lib user32.lib gdi32.lib
if errorlevel 1 goto :fail

"%OBJ_DIR%\test_colorio_d3d11.exe" "%OUT_DIR%\ColorIO.aux2"
set "TEST_RC=%ERRORLEVEL%"

popd
if not "%TEST_RC%"=="0" (
    echo [FAIL] Live D3D11 + HDR Codec tests failed with exit code %TEST_RC%
    exit /b %TEST_RC%
)

echo.
echo === ALL BUILD, AUDIT, AND D3D11 VERIFICATION GATES PASSED ===
endlocal
exit /b 0

:fail
echo [FAIL] Build or audit step failed!
popd
exit /b 1
