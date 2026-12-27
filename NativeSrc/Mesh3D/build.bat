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
set "OUT_DIR=..\..\Plugin\Mesh3D"
set "OBJ_DIR=build_obj"
set "SH_DIR=shaders"
set "GEN_DIR=shaders\generated"

if not exist "%OUT_DIR%" mkdir "%OUT_DIR%"
if not exist "%OBJ_DIR%" mkdir "%OBJ_DIR%"
if not exist "%GEN_DIR%" mkdir "%GEN_DIR%"

echo === [1/4] Compiling 6 HLSL 5.0 3D PBR Shaders via au2kit hlsl-embed (/WX /Ges /O3) ===
python "%AU2KIT%" hlsl-embed "%SH_DIR%\pbr_shadow_vs.hlsl" -o "%GEN_DIR%\pbr_shadow_vs_dxbc.hpp" --profile vs_5_0 --entry vsmain --var g_pbr_shadow_vs_dxbc
if errorlevel 1 goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\pbr_main_vs.hlsl" -o "%GEN_DIR%\pbr_main_vs_dxbc.hpp" --profile vs_5_0 --entry vsmain --var g_pbr_main_vs_dxbc
if errorlevel 1 goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\pbr_main_ps.hlsl" -o "%GEN_DIR%\pbr_main_ps_dxbc.hpp" --profile ps_5_0 --entry psmain --var g_pbr_main_ps_dxbc
if errorlevel 1 goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\wireframe_ps.hlsl" -o "%GEN_DIR%\wireframe_ps_dxbc.hpp" --profile ps_5_0 --entry psmain --var g_wireframe_ps_dxbc
if errorlevel 1 goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\fullscreen_vs.hlsl" -o "%GEN_DIR%\fullscreen_vs_dxbc.hpp" --profile vs_5_0 --entry vsmain --var g_fullscreen_vs_dxbc
if errorlevel 1 goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\view_probe.hlsl" -o "%GEN_DIR%\view_probe_dxbc.hpp" --profile gs_5_0 --entry gsmain --var g_view_probe_dxbc
if errorlevel 1 goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\editor_edges.hlsl" -o "%GEN_DIR%\editor_edges_dxbc.hpp" --profile ps_5_0 --entry psmain --var g_editor_edges_dxbc
if errorlevel 1 goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\blit_ps.hlsl" -o "%GEN_DIR%\blit_ps_dxbc.hpp" --profile ps_5_0 --entry psmain --var g_blit_ps_dxbc
if errorlevel 1 goto :fail

echo.
python "%AU2KIT%" hlsl-embed "%SH_DIR%\scene_pbr.hlsl" -o "%GEN_DIR%\scene_ps_dxbc.hpp" --profile ps_5_0 --entry psmain --var g_scene_ps_dxbc
if errorlevel 1 goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\scene_pbr.hlsl" -o "%GEN_DIR%\scene_collect_dxbc.hpp" --profile ps_5_0 --entry ps_collect --var g_scene_collect_dxbc
if errorlevel 1 goto :fail
echo === [2/4] Compiling Hardened Mesh3D.aux2 (/W4 /WX /GS /sdl /guard:cf /CETCOMPAT /arch:SSE2) ===
cl /I"%GEN_DIR%" /nologo /std:c++20 /O2 /arch:SSE2 /MT /LD /EHsc /utf-8 /GS /sdl /guard:cf /W4 /WX /wd4828 ^
   /external:I"%SDK_DIR%" /external:W0 ^
   /Fo"%OBJ_DIR%\\" ^
   src\plugin_main.cpp ^
   src\wic_loader.cpp ^
   src\mesh_loaders.cpp ^
   src\hdri_loader.cpp ^
   src\vmd_loader.cpp ^
   src\host_mesh.cpp ^
   src\editor_view.cpp ^
   src\gpu_scene_trace.cpp ^
   src\scene_controls.cpp ^
   src\gpu_renderer.cpp ^
   src\filter_mesh3d.cpp ^
   src\mod_mesh3d.cpp ^
   /Fe:"%OUT_DIR%\Mesh3D.aux2" ^
   /link /DEF:Mesh3D.def /IMPLIB:"%OBJ_DIR%\Mesh3D.lib" ole32.lib ^
   /DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT /GUARD:CF /CETCOMPAT /OPT:REF /OPT:ICF /INCREMENTAL:NO
if errorlevel 1 goto :fail

echo.
echo === [3/4] Binary Security ^& Deep DXBC Audit (au2kit inspect-bin --deep) ===
python "%AU2KIT%" inspect-bin --deep "%OUT_DIR%\Mesh3D.aux2"
if errorlevel 1 goto :fail

echo.
echo === [4/4] Building and Running Live Hardware D3D11 Verification Suite (test_mesh3d_d3d11.exe) ===
cl /I"%GEN_DIR%" /nologo /std:c++20 /O2 /arch:SSE2 /MT /EHsc /utf-8 /GS /W4 /WX /wd4828 ^
   /external:I"%SDK_DIR%" /external:W0 ^
   /Fo"%OBJ_DIR%\\" ^
   tests\test_mesh3d_d3d11.cpp ^
   /Fe:"%OBJ_DIR%\test_mesh3d_d3d11.exe" ^
   /link d3d11.lib dxgi.lib
if errorlevel 1 goto :fail

"%OBJ_DIR%\test_mesh3d_d3d11.exe" "%OUT_DIR%\Mesh3D.aux2"
set "TEST_RC=%ERRORLEVEL%"

popd
if not "%TEST_RC%"=="0" (
    echo [FAIL] Live D3D11 tests failed with exit code %TEST_RC%
    exit /b %TEST_RC%
)

echo.
echo === ALL MESH3D BUILD, AUDIT, AND LIVE HARDWARE D3D11 VERIFICATION GATES PASSED ===
endlocal
exit /b 0

:fail
popd
echo [FAIL] Build or audit failed!
exit /b 1
