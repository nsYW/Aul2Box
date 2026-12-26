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
set "OUT_DIR=..\..\Plugin\PerfOpt"
set "OBJ_DIR=build_obj"
set "SH_DIR=shaders"
set "GEN_DIR=shaders\generated"

if not exist "%OUT_DIR%" mkdir "%OUT_DIR%"
if not exist "%OBJ_DIR%" mkdir "%OBJ_DIR%"
if not exist "%GEN_DIR%" mkdir "%GEN_DIR%"

echo === [1/4] Compiling 16 HLSL 5.0 Compute Shaders via au2kit hlsl-embed (/WX /Ges /O3) ===
python "%AU2KIT%" hlsl-embed "%SH_DIR%\sopt_blur_h.hlsl"         -o "%GEN_DIR%\sopt_blur_h_dxbc.hpp"       --profile cs_5_0 --entry cs_gauss_h      --var g_sopt_blur_h_dxbc       || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\sopt_blur_h.hlsl"         -o "%GEN_DIR%\sopt_kawase_down_dxbc.hpp"  --profile cs_5_0 --entry cs_kawase_down  --var g_sopt_kawase_down_dxbc  || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\sopt_blur_v.hlsl"         -o "%GEN_DIR%\sopt_blur_v_dxbc.hpp"       --profile cs_5_0 --entry cs_gauss_v      --var g_sopt_blur_v_dxbc       || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\sopt_blur_v.hlsl"         -o "%GEN_DIR%\sopt_kawase_up_dxbc.hpp"    --profile cs_5_0 --entry cs_kawase_up    --var g_sopt_kawase_up_dxbc    || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\sopt_glow.hlsl"           -o "%GEN_DIR%\sopt_glow_extract_dxbc.hpp" --profile cs_5_0 --entry cs_glow_extract --var g_sopt_glow_extract_dxbc || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\sopt_glow.hlsl"           -o "%GEN_DIR%\sopt_glow_compose_dxbc.hpp" --profile cs_5_0 --entry cs_glow_compose --var g_sopt_glow_compose_dxbc || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\sopt_jfa_outline.hlsl"    -o "%GEN_DIR%\sopt_jfa_seed_dxbc.hpp"     --profile cs_5_0 --entry cs_jfa_seed     --var g_sopt_jfa_seed_dxbc     || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\sopt_jfa_outline.hlsl"    -o "%GEN_DIR%\sopt_jfa_step_dxbc.hpp"     --profile cs_5_0 --entry cs_jfa_step     --var g_sopt_jfa_step_dxbc     || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\sopt_jfa_outline.hlsl"    -o "%GEN_DIR%\sopt_jfa_compose_dxbc.hpp"  --profile cs_5_0 --entry cs_jfa_compose  --var g_sopt_jfa_compose_dxbc  || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\sopt_resize_anime4k.hlsl" -o "%GEN_DIR%\sopt_resize_dxbc.hpp"       --profile cs_5_0 --entry cs_resize       --var g_sopt_resize_dxbc       || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\sopt_resize_anime4k.hlsl" -o "%GEN_DIR%\sopt_anime4k_dxbc.hpp"      --profile cs_5_0 --entry cs_anime4k      --var g_sopt_anime4k_dxbc      || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\sopt_resize_anime4k.hlsl" -o "%GEN_DIR%\sopt_cas_dxbc.hpp"          --profile cs_5_0 --entry cs_fidelityfx_cas --var g_sopt_cas_dxbc        || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\sopt_oklab_key.hlsl"      -o "%GEN_DIR%\sopt_oklab_key_dxbc.hpp"    --profile cs_5_0 --entry cs_oklab_key    --var g_sopt_oklab_key_dxbc    || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\sopt_oklab_key.hlsl"      -o "%GEN_DIR%\sopt_matte_refine_dxbc.hpp" --profile cs_5_0 --entry cs_matte_refine --var g_sopt_matte_refine_dxbc || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\sopt_noise_grain.hlsl"    -o "%GEN_DIR%\sopt_noise_grain_dxbc.hpp"  --profile cs_5_0 --entry cs_noise_grain  --var g_sopt_noise_grain_dxbc  || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\sopt_reduce_stats.hlsl"   -o "%GEN_DIR%\sopt_reduce_stats_dxbc.hpp" --profile cs_5_0 --entry cs_reduce_stats --var g_sopt_reduce_stats_dxbc || goto :fail

echo.
echo === [2/4] Compiling Hardened PerfOpt.aux2 (/arch:SSE2 /MT /GS /sdl /guard:cf /CETCOMPAT) ===
cl /I"%GEN_DIR%" /nologo /std:c++20 /O2 /arch:SSE2 /MT /LD /EHsc /utf-8 /GS /sdl /guard:cf /W4 /WX /wd4100 /wd4828 ^
   /external:I"%SDK_DIR%" /external:W0 ^
   /Fo"%OBJ_DIR%\\" ^
   src\plugin_main.cpp ^
   src\telemetry_hub.cpp ^
   src\memory_governor.cpp ^
   src\gpu_engine.cpp ^
   src\timeline_auditor.cpp ^
   src\prewarmer.cpp ^
   src\dock_panel.cpp ^
   src\mod_bridge.cpp ^
   src\filter_dispatch.cpp ^
   /Fe:"%OUT_DIR%\PerfOpt.aux2" ^
   /link user32.lib gdi32.lib /DEF:PerfOpt.def /IMPLIB:"%OBJ_DIR%\PerfOpt.lib" ^
   /DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT /GUARD:CF /CETCOMPAT /OPT:REF /OPT:ICF /INCREMENTAL:NO
if errorlevel 1 goto :fail

echo.
echo === [3/4] Binary Security ^& Deep DXBC Audit (au2kit inspect-bin --deep) ===
python "%AU2KIT%" inspect-bin --deep "%OUT_DIR%\PerfOpt.aux2"
if errorlevel 1 goto :fail

echo.
echo === [4/4] Building and Running Live Hardware D3D11 Verification Suite (test_perfopt_d3d11.exe) ===
cl /I"%GEN_DIR%" /nologo /std:c++20 /O2 /arch:SSE2 /MT /EHsc /utf-8 /GS /W4 /WX /wd4100 /wd4828 ^
   /external:I"%SDK_DIR%" /external:W0 ^
   /Fo"%OBJ_DIR%\\" ^
   tests\test_perfopt_d3d11.cpp ^
   /Fe:"%OBJ_DIR%\test_perfopt_d3d11.exe" ^
   /link d3d11.lib dxgi.lib user32.lib gdi32.lib
if errorlevel 1 goto :fail

"%OBJ_DIR%\test_perfopt_d3d11.exe" "%OUT_DIR%\PerfOpt.aux2"
set "TEST_RC=%ERRORLEVEL%"

popd
if not "%TEST_RC%"=="0" (
    echo [FAIL] Live D3D11 tests failed with exit code %TEST_RC%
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
