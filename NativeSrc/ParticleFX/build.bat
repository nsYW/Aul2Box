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
set "OUT_DIR=..\..\Plugin\ParticleFX"
set "OBJ_DIR=build_obj"
set "SH_DIR=shaders"
set "GEN_DIR=shaders\generated"

if not exist "%OUT_DIR%" mkdir "%OUT_DIR%"
if not exist "%OBJ_DIR%" mkdir "%OBJ_DIR%"
if not exist "%GEN_DIR%" mkdir "%GEN_DIR%"

echo === [1/4] Compiling HLSL 5.0 Shaders via au2kit hlsl-embed (/WX /Ges /O3) ===
for %%E in (hash ranges spread contact continue schedule advance cs) do (
    python "%AU2KIT%" hlsl-embed "%SH_DIR%\pt_field.hlsl" -o "%GEN_DIR%\pt_field_%%E_dxbc.hpp" --profile cs_5_0 --entry field_%%E --var g_pt_field_%%E_dxbc || goto :fail
)
python "%AU2KIT%" hlsl-embed "%SH_DIR%\pt_field_tail.hlsl" -o "%GEN_DIR%\pt_field_tail_dxbc.hpp" --profile cs_5_0 --entry field_tail --var g_pt_field_tail_dxbc || goto :fail
for %%E in (vs ps) do (
    for %%F in (field grid field_scene) do (
        python "%AU2KIT%" hlsl-embed "%SH_DIR%\pt_field.hlsl" -o "%GEN_DIR%\pt_%%F_%%E_dxbc.hpp" --profile %%E_5_0 --entry %%F_%%E --var g_pt_%%F_%%E_dxbc || goto :fail
    )
)
python "%AU2KIT%" hlsl-embed "%SH_DIR%\pt_field.hlsl" -o "%GEN_DIR%\pt_field_overlay_dxbc.hpp" --profile ps_5_0 --entry field_overlay_ps --var g_pt_field_overlay_dxbc || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\pt_init.hlsl"        -o "%GEN_DIR%\pt_init_dxbc.hpp"            --profile cs_5_0 --entry csmain                --var g_pt_init_cs_dxbc            || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\pt_init.hlsl"        -o "%GEN_DIR%\pt_layer_collect_dxbc.hpp"   --profile cs_5_0 --entry cs_layer_collect      --var g_pt_layer_collect_cs_dxbc   || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\pt_init.hlsl"        -o "%GEN_DIR%\pt_emit_layer_rgb_dxbc.hpp"  --profile cs_5_0 --entry cs_emit_layer_rgb     --var g_pt_emit_layer_rgb_cs_dxbc  || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\pt_step.hlsl"        -o "%GEN_DIR%\pt_step_dxbc.hpp"            --profile cs_5_0 --entry csmain                --var g_pt_step_cs_dxbc            || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\pt_step.hlsl"        -o "%GEN_DIR%\pt_snap_pack_dxbc.hpp"       --profile cs_5_0 --entry cs_pt_snap_pack       --var g_pt_snap_pack_cs_dxbc       || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\pt_step.hlsl"        -o "%GEN_DIR%\pt_snap_unpack_dxbc.hpp"     --profile cs_5_0 --entry cs_pt_snap_unpack     --var g_pt_snap_unpack_cs_dxbc     || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\pt_sort.hlsl"        -o "%GEN_DIR%\pt_radix_hist_dxbc.hpp"      --profile cs_5_0 --entry cs_radix_hist         --var g_pt_radix_hist_cs_dxbc      || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\pt_sort.hlsl"        -o "%GEN_DIR%\pt_radix_scan_blk_dxbc.hpp"  --profile cs_5_0 --entry cs_radix_scan_blocks  --var g_pt_radix_scan_blk_cs_dxbc  || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\pt_sort.hlsl"        -o "%GEN_DIR%\pt_radix_scan_spn_dxbc.hpp"  --profile cs_5_0 --entry cs_radix_scan_spine   --var g_pt_radix_scan_spn_cs_dxbc  || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\pt_sort.hlsl"        -o "%GEN_DIR%\pt_radix_scatter_dxbc.hpp"   --profile cs_5_0 --entry cs_radix_scatter      --var g_pt_radix_scatter_cs_dxbc   || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\pt_draw_vs.hlsl"     -o "%GEN_DIR%\pt_draw_vs_dxbc.hpp"         --profile vs_5_0 --entry vsmain                --var g_pt_draw_vs_dxbc            || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\pt_draw_ps.hlsl"     -o "%GEN_DIR%\pt_draw_ps_dxbc.hpp"         --profile ps_5_0 --entry psmain                --var g_pt_draw_ps_dxbc            || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\vol_clouds.hlsl"     -o "%GEN_DIR%\vol_clouds_half_dxbc.hpp"    --profile cs_5_0 --entry cs_vol_clouds_half    --var g_vol_clouds_half_cs_dxbc    || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\vol_clouds.hlsl"     -o "%GEN_DIR%\vol_clouds_up_dxbc.hpp"      --profile cs_5_0 --entry cs_vol_clouds_upsample --var g_vol_clouds_up_cs_dxbc     || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\vol_fire_smoke.hlsl" -o "%GEN_DIR%\vol_fire_smoke_dxbc.hpp"     --profile cs_5_0 --entry csmain                --var g_vol_fire_smoke_cs_dxbc     || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\vol_fog_rays.hlsl"   -o "%GEN_DIR%\vol_fog_rays_dxbc.hpp"       --profile cs_5_0 --entry csmain                --var g_vol_fog_rays_cs_dxbc       || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\mpm_2d.hlsl"         -o "%GEN_DIR%\mpm_2d_init_dxbc.hpp"        --profile cs_5_0 --entry cs_mpm_init           --var g_mpm_2d_init_cs_dxbc        || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\mpm_2d.hlsl"         -o "%GEN_DIR%\mpm_2d_p2g_dxbc.hpp"         --profile cs_5_0 --entry cs_mpm_p2g            --var g_mpm_2d_p2g_cs_dxbc         || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\mpm_2d.hlsl"         -o "%GEN_DIR%\mpm_2d_grid_dxbc.hpp"        --profile cs_5_0 --entry cs_mpm_grid           --var g_mpm_2d_grid_cs_dxbc        || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\mpm_2d.hlsl"         -o "%GEN_DIR%\mpm_2d_g2p_dxbc.hpp"         --profile cs_5_0 --entry cs_mpm_g2p            --var g_mpm_2d_g2p_cs_dxbc         || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\mpm_2d.hlsl"         -o "%GEN_DIR%\mpm_2d_splat_dxbc.hpp"       --profile cs_5_0 --entry cs_mpm_splat          --var g_mpm_2d_splat_cs_dxbc       || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\mpm_2d.hlsl"         -o "%GEN_DIR%\mpm_2d_resolve_dxbc.hpp"     --profile cs_5_0 --entry cs_mpm_resolve        --var g_mpm_2d_resolve_cs_dxbc     || goto :fail

echo.
echo === [2/4] Compiling Hardened ParticleFX.aux2 (/W4 /WX /GS /sdl /guard:cf /CETCOMPAT /arch:SSE2) ===
cl /I"%GEN_DIR%" /nologo /std:c++20 /O2 /arch:SSE2 /MT /LD /EHsc /utf-8 /GS /sdl /guard:cf /W4 /WX /wd4828 ^
   /external:I"%SDK_DIR%" /external:W0 ^
   /Fo"%OBJ_DIR%\\" ^
   src\plugin_main.cpp ^
   src\gpu_engine.cpp ^
   src\filter_volfx.cpp ^
   src\mod_volfx.cpp ^
   /Fe:"%OUT_DIR%\ParticleFX.aux2" ^
   /link /DEF:ParticleFX.def /IMPLIB:"%OBJ_DIR%\ParticleFX.lib" ^
   /DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT /GUARD:CF /CETCOMPAT /OPT:REF /OPT:ICF /INCREMENTAL:NO
if errorlevel 1 goto :fail

echo.
echo === [3/4] Binary Security ^& Deep DXBC Audit (au2kit inspect-bin --deep) ===
python "%AU2KIT%" inspect-bin --deep "%OUT_DIR%\ParticleFX.aux2"
if errorlevel 1 goto :fail

echo.
echo === [4/4] Building and Running Live Hardware D3D11 Verification Suite (test_particlefx_d3d11.exe) ===
if not exist "%OBJ_DIR%\depth_bridge" mkdir "%OBJ_DIR%\depth_bridge"
cl /nologo /std:c++20 /O2 /MT /LD /EHsc /utf-8 /GS /guard:cf /W4 /WX /wd4100 /wd4828 ^
   /external:I"%SDK_DIR%" /external:W0 /Fo"%OBJ_DIR%\\" ^
   tests\test_depth_bridge.cpp /Fe:"%OBJ_DIR%\depth_bridge\SmartFX.aux2" ^
   /link /DEF:tests\test_depth_bridge.def /IMPLIB:"%OBJ_DIR%\depth_bridge\SmartFX.lib" /DYNAMICBASE /NXCOMPAT /CETCOMPAT /GUARD:CF
if errorlevel 1 goto :fail
cl /I"%GEN_DIR%" /nologo /std:c++20 /O2 /arch:SSE2 /MT /EHsc /utf-8 /GS /W4 /WX /wd4828 ^
   /external:I"%SDK_DIR%" /external:W0 ^
   /Fo"%OBJ_DIR%\\" ^
   tests\test_particlefx_d3d11.cpp ^
   /Fe:"%OBJ_DIR%\test_particlefx_d3d11.exe" ^
   /link d3d11.lib dxgi.lib
if errorlevel 1 goto :fail

"%OBJ_DIR%\test_particlefx_d3d11.exe" "%OUT_DIR%\ParticleFX.aux2"
set "TEST_RC=%ERRORLEVEL%"

popd
if not "%TEST_RC%"=="0" (
    echo [FAIL] Live D3D11 tests failed with exit code %TEST_RC%
    exit /b %TEST_RC%
)

echo.
echo === ALL PARTICLEFX BUILD, AUDIT, AND LIVE HARDWARE D3D11 VERIFICATION GATES PASSED ===
endlocal
exit /b 0

:fail
popd
echo [FAIL] Build or audit failed!
exit /b 1
