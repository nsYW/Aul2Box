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
set "OUT_DIR=..\..\Plugin\CompKit"
set "OBJ_DIR=build_obj"
set "SH_DIR=shaders"
set "GEN_DIR=shaders\generated"

if not exist "%OUT_DIR%" mkdir "%OUT_DIR%"
if not exist "%OBJ_DIR%" mkdir "%OBJ_DIR%"
if not exist "%GEN_DIR%" mkdir "%GEN_DIR%"

echo === [1/4] Compiling 34 HLSL 5.0 Compute Shaders via au2kit hlsl-embed (/WX /Ges /O3) ===
python "%AU2KIT%" hlsl-embed "%SH_DIR%\flow_pyramid_down.hlsl" -o "%GEN_DIR%\cs_luma_extract_dxbc.hpp"         --profile cs_5_0 --entry cs_luma_extract         --var g_cs_luma_extract_dxbc         || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\flow_pyramid_down.hlsl" -o "%GEN_DIR%\cs_pyramid_down_dxbc.hpp"         --profile cs_5_0 --entry cs_pyramid_down         --var g_cs_pyramid_down_dxbc         || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\flow_lk_refine.hlsl"    -o "%GEN_DIR%\cs_flow_lk_refine_dxbc.hpp"       --profile cs_5_0 --entry cs_flow_lk_refine       --var g_cs_flow_lk_refine_dxbc       || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\flow_lk_refine.hlsl"    -o "%GEN_DIR%\cs_flow_smooth_dxbc.hpp"          --profile cs_5_0 --entry cs_flow_smooth          --var g_cs_flow_smooth_dxbc          || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\flow_lk_refine.hlsl"    -o "%GEN_DIR%\cs_flow_reduce_dxbc.hpp"          --profile cs_5_0 --entry cs_flow_reduce          --var g_cs_flow_reduce_dxbc          || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\flow_lk_refine.hlsl"    -o "%GEN_DIR%\cs_planar_track_sample_dxbc.hpp"  --profile cs_5_0 --entry cs_planar_track_sample  --var g_cs_planar_track_sample_dxbc  || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\rsmb_blur.hlsl"         -o "%GEN_DIR%\cs_rsmb_tile_max_dxbc.hpp"        --profile cs_5_0 --entry cs_rsmb_tile_max        --var g_cs_rsmb_tile_max_dxbc        || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\rsmb_blur.hlsl"         -o "%GEN_DIR%\cs_rsmb_neighbor_max_dxbc.hpp"    --profile cs_5_0 --entry cs_rsmb_neighbor_max    --var g_cs_rsmb_neighbor_max_dxbc    || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\rsmb_blur.hlsl"         -o "%GEN_DIR%\cs_rsmb_blur_dxbc.hpp"            --profile cs_5_0 --entry cs_rsmb_blur            --var g_cs_rsmb_blur_dxbc            || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\flow_retime_mosh.hlsl"  -o "%GEN_DIR%\cs_flow_retime_mosh_dxbc.hpp"     --profile cs_5_0 --entry cs_flow_retime_mosh     --var g_cs_flow_retime_mosh_dxbc     || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\planar_warp.hlsl"       -o "%GEN_DIR%\cs_planar_warp_dxbc.hpp"          --profile cs_5_0 --entry cs_planar_warp          --var g_cs_planar_warp_dxbc          || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\svgf_denoise.hlsl"      -o "%GEN_DIR%\cs_svgf_temporal_dxbc.hpp"        --profile cs_5_0 --entry cs_svgf_temporal        --var g_cs_svgf_temporal_dxbc        || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\svgf_denoise.hlsl"      -o "%GEN_DIR%\cs_svgf_atrous_dxbc.hpp"          --profile cs_5_0 --entry cs_svgf_atrous          --var g_cs_svgf_atrous_dxbc          || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\ibk_keyer.hlsl"         -o "%GEN_DIR%\cs_ibk_cleanplate_init_dxbc.hpp"  --profile cs_5_0 --entry cs_ibk_cleanplate_init  --var g_cs_ibk_cleanplate_init_dxbc  || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\ibk_keyer.hlsl"         -o "%GEN_DIR%\cs_ibk_cleanplate_stack_dxbc.hpp" --profile cs_5_0 --entry cs_ibk_cleanplate_stack --var g_cs_ibk_cleanplate_stack_dxbc || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\ibk_keyer.hlsl"         -o "%GEN_DIR%\cs_ibk_matte_dxbc.hpp"            --profile cs_5_0 --entry cs_ibk_matte            --var g_cs_ibk_matte_dxbc            || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\ibk_keyer.hlsl"         -o "%GEN_DIR%\cs_ibk_edge_extend_dxbc.hpp"      --profile cs_5_0 --entry cs_ibk_edge_extend      --var g_cs_ibk_edge_extend_dxbc      || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\ibk_keyer.hlsl"         -o "%GEN_DIR%\cs_ibk_gauss_h_dxbc.hpp"          --profile cs_5_0 --entry cs_ibk_gauss_h          --var g_cs_ibk_gauss_h_dxbc          || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\ibk_keyer.hlsl"         -o "%GEN_DIR%\cs_ibk_gauss_v_dxbc.hpp"          --profile cs_5_0 --entry cs_ibk_gauss_v          --var g_cs_ibk_gauss_v_dxbc          || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\ibk_keyer.hlsl"         -o "%GEN_DIR%\cs_ibk_refine_wrap_dxbc.hpp"      --profile cs_5_0 --entry cs_ibk_refine_wrap      --var g_cs_ibk_refine_wrap_dxbc      || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\bezier_roto.hlsl"       -o "%GEN_DIR%\cs_bezier_roto_dxbc.hpp"          --profile cs_5_0 --entry cs_bezier_roto          --var g_cs_bezier_roto_dxbc          || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\optical_flares.hlsl"    -o "%GEN_DIR%\cs_optical_flares_dxbc.hpp"       --profile cs_5_0 --entry cs_optical_flares       --var g_cs_optical_flares_dxbc       || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\z_defocus.hlsl"         -o "%GEN_DIR%\cs_zdefocus_coc_dxbc.hpp"         --profile cs_5_0 --entry cs_zdefocus_coc         --var g_cs_zdefocus_coc_dxbc         || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\z_defocus.hlsl"         -o "%GEN_DIR%\cs_zdefocus_tile_coc_dxbc.hpp"    --profile cs_5_0 --entry cs_zdefocus_tile_coc    --var g_cs_zdefocus_tile_coc_dxbc    || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\z_defocus.hlsl"         -o "%GEN_DIR%\cs_zdefocus_dilate_coc_dxbc.hpp"  --profile cs_5_0 --entry cs_zdefocus_dilate_coc  --var g_cs_zdefocus_dilate_coc_dxbc  || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\z_defocus.hlsl"         -o "%GEN_DIR%\cs_zdefocus_bokeh_dxbc.hpp"       --profile cs_5_0 --entry cs_zdefocus_bokeh       --var g_cs_zdefocus_bokeh_dxbc       || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\smartvector_uv.hlsl"    -o "%GEN_DIR%\cs_smartvector_init_dxbc.hpp"     --profile cs_5_0 --entry cs_smartvector_init     --var g_cs_smartvector_init_dxbc     || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\smartvector_uv.hlsl"    -o "%GEN_DIR%\cs_smartvector_advect_dxbc.hpp"   --profile cs_5_0 --entry cs_smartvector_advect   --var g_cs_smartvector_advect_dxbc   || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\smartvector_uv.hlsl"    -o "%GEN_DIR%\cs_smartvector_resolve_dxbc.hpp"  --profile cs_5_0 --entry cs_smartvector_resolve  --var g_cs_smartvector_resolve_dxbc  || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\laplacian_blend.hlsl"   -o "%GEN_DIR%\cs_lap_prep_inputs_dxbc.hpp"      --profile cs_5_0 --entry cs_lap_prep_inputs      --var g_cs_lap_prep_inputs_dxbc      || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\laplacian_blend.hlsl"   -o "%GEN_DIR%\cs_lap_reduce_h_dxbc.hpp"         --profile cs_5_0 --entry cs_lap_reduce_h         --var g_cs_lap_reduce_h_dxbc         || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\laplacian_blend.hlsl"   -o "%GEN_DIR%\cs_lap_reduce_v_dxbc.hpp"         --profile cs_5_0 --entry cs_lap_reduce_v         --var g_cs_lap_reduce_v_dxbc         || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\laplacian_blend.hlsl"   -o "%GEN_DIR%\cs_lap_blend_band_dxbc.hpp"       --profile cs_5_0 --entry cs_lap_blend_band       --var g_cs_lap_blend_band_dxbc       || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\laplacian_blend.hlsl"   -o "%GEN_DIR%\cs_lap_reconstruct_dxbc.hpp"      --profile cs_5_0 --entry cs_lap_reconstruct      --var g_cs_lap_reconstruct_dxbc      || goto :fail

echo.
echo === [2/4] Compiling Hardened CompKit.aux2 (/W4 /WX /GS /sdl /guard:cf /CETCOMPAT /arch:SSE2 /MT) ===
cl /I"%GEN_DIR%" /nologo /std:c++20 /O2 /arch:SSE2 /MT /LD /EHsc /utf-8 /GS /sdl /guard:cf /W4 /WX /wd4828 ^
   /external:I"%SDK_DIR%" /external:W0 ^
   /Fo"%OBJ_DIR%\\" ^
   src\plugin_main.cpp ^
   src\gpu_comp_engine.cpp ^
   src\filter_compkit.cpp ^
   src\mod_compkit.cpp ^
   /Fe:"%OUT_DIR%\CompKit.aux2" ^
   /link /DEF:CompKit.def /IMPLIB:"%OBJ_DIR%\CompKit.lib" ^
   /DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT /GUARD:CF /CETCOMPAT /OPT:REF /OPT:ICF /INCREMENTAL:NO
if errorlevel 1 goto :fail

echo.
echo === [3/4] Binary Security ^& Deep DXBC Audit (au2kit inspect-bin --deep) ===
python "%AU2KIT%" inspect-bin --deep "%OUT_DIR%\CompKit.aux2"
if errorlevel 1 goto :fail

echo.
echo === [4/4] Building and Running Live Hardware D3D11 Verification Suite (test_compkit_d3d11.exe) ===
cl /I"%GEN_DIR%" /nologo /std:c++20 /O2 /arch:SSE2 /MT /EHsc /utf-8 /GS /W4 /WX /wd4828 ^
   /external:I"%SDK_DIR%" /external:W0 ^
   /Fo"%OBJ_DIR%\\" ^
   tests\test_compkit_d3d11.cpp ^
   /Fe:"%OBJ_DIR%\test_compkit_d3d11.exe" ^
   /link d3d11.lib dxgi.lib
if errorlevel 1 goto :fail

"%OBJ_DIR%\test_compkit_d3d11.exe" "%OUT_DIR%\CompKit.aux2"
set "TEST_RC=%ERRORLEVEL%"

popd
if not "%TEST_RC%"=="0" (
    echo [FAIL] Live D3D11 tests failed with exit code %TEST_RC%
    exit /b %TEST_RC%
)

echo.
echo === ALL COMPKIT BUILD, AUDIT, AND LIVE HARDWARE D3D11 VERIFICATION GATES PASSED ===
endlocal
exit /b 0

:fail
popd
echo [FAIL] Build or audit failed!
exit /b 1
