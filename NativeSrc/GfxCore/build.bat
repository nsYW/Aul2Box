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
set "OUT_DIR=..\..\Plugin\GfxCore"
set "OBJ_DIR=build_obj"
set "SH_DIR=shaders"
set "GEN_DIR=shaders\generated"

if not exist "%OUT_DIR%" mkdir "%OUT_DIR%"
if not exist "%OBJ_DIR%" mkdir "%OBJ_DIR%"
if not exist "%GEN_DIR%" mkdir "%GEN_DIR%"

echo === [1/4] Compiling 13 HLSL 5.0 Compute Shaders via au2kit hlsl-embed (/WX /Ges /O3) ===
for %%S in (jfa_seed jfa_step jfa_sdf rc_2d_cascade rc_2d_resolve kawase_down kawase_up kuwahara_aniso fluid_maccormack fluid_vorticity_proj agx_lut3d_spectral) do (
    python "%AU2KIT%" hlsl-embed "%SH_DIR%\%%S.hlsl" -o "%GEN_DIR%\%%S_dxbc.hpp" --profile cs_5_0 --entry csmain --var g_%%S_cs_dxbc
    if errorlevel 1 (
        echo [FAIL] Shader compile failed: %%S.hlsl
        popd
        exit /b 1
    )
)
python "%AU2KIT%" hlsl-embed "%SH_DIR%\kuwahara_aniso.hlsl" -o "%GEN_DIR%\kuwahara_tensor_h_dxbc.hpp" --profile cs_5_0 --entry cs_tensor_h --var g_kuwahara_tensor_h_cs_dxbc
if errorlevel 1 (
    echo [FAIL] Shader compile failed: kuwahara_aniso.hlsl [cs_tensor_h]
    popd
    exit /b 1
)
python "%AU2KIT%" hlsl-embed "%SH_DIR%\kuwahara_aniso.hlsl" -o "%GEN_DIR%\kuwahara_tensor_v_dxbc.hpp" --profile cs_5_0 --entry cs_tensor_v --var g_kuwahara_tensor_v_cs_dxbc
if errorlevel 1 (
    echo [FAIL] Shader compile failed: kuwahara_aniso.hlsl [cs_tensor_v]
    popd
    exit /b 1
)

echo.
python -B "..\..\Tools\compile_script_shaders.py" --out "%OBJ_DIR%\script_shaders.inc"
if errorlevel 1 exit /b 1
echo === [2/4] Compiling Hardened GfxCore.aux2 ===
cl /I"%OBJ_DIR%" /I"%GEN_DIR%" /nologo /std:c++20 /O2 /arch:SSE2 /MT /LD /EHsc /utf-8 /GS /sdl /guard:cf /W4 /wd4100 /wd4828 ^
   /external:I"%SDK_DIR%" /external:W0 ^
   /Fo"%OBJ_DIR%\\" ^
   src\plugin_main.cpp ^
   src\gpu_engine.cpp ^
   src\gpu_scripts.cpp ^
   src\render_api.cpp ^
   src\mod_bridge.cpp ^
   src\filter_dispatch.cpp ^
   /Fe:"%OUT_DIR%\GfxCore.aux2" ^
   /link /DEF:GfxCore.def /IMPLIB:"%OBJ_DIR%\GfxCore.lib" ^
   /DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT /GUARD:CF /CETCOMPAT /OPT:REF /OPT:ICF /INCREMENTAL:NO
if errorlevel 1 (
    echo [FAIL] GfxCore.aux2 compilation failed!
    popd
    exit /b 1
)

echo.
echo === [3/4] Binary Security ^& Deep DXBC Audit (au2kit inspect-bin --deep) ===
python "%AU2KIT%" inspect-bin --deep "%OUT_DIR%\GfxCore.aux2"
if errorlevel 1 (
    echo [FAIL] au2kit inspect-bin failed!
    popd
    exit /b 1
)

echo.
echo === [4/4] Building and Running Live D3D11 Verification Suite (test_gfxcore_d3d11.exe) ===
cl /I"%GEN_DIR%" /nologo /std:c++20 /O2 /arch:SSE2 /MT /EHsc /utf-8 /GS /W4 /wd4100 /wd4828 ^
   /external:I"%SDK_DIR%" /external:W0 ^
   /Fo"%OBJ_DIR%\\" ^
   tests\test_gfxcore_d3d11.cpp ^
   /Fe:"%OBJ_DIR%\test_gfxcore_d3d11.exe" ^
   /link d3d11.lib dxgi.lib
if errorlevel 1 (
    echo [FAIL] test_gfxcore_d3d11.exe build failed!
    popd
    exit /b 1
)

"%OBJ_DIR%\test_gfxcore_d3d11.exe" "%OUT_DIR%\GfxCore.aux2"
set "TEST_RC=%ERRORLEVEL%"

popd
if not "%TEST_RC%"=="0" (
    echo [FAIL] Live D3D11 tests failed with exit code %TEST_RC%
    exit /b %TEST_RC%
)

echo.
echo === ALL BUILD, AUDIT, AND D3D11 VERIFICATION GATES PASSED ===
endlocal
