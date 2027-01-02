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
set "OUT_DIR=..\..\Plugin\SmartFX"
set "OBJ_DIR=build_obj"
set "SH_DIR=shaders"
set "GEN_DIR=shaders\generated"

if not exist "%OUT_DIR%" mkdir "%OUT_DIR%"
if not exist "%OBJ_DIR%" mkdir "%OBJ_DIR%"
if not exist "%GEN_DIR%" mkdir "%GEN_DIR%"

echo === [1/4] Compiling 21 HLSL 5.0 Compute Shaders via au2kit hlsl-embed (/WX /Ges /O3) ===
python "%AU2KIT%" hlsl-embed "%SH_DIR%\anime4k_cnn_feat.hlsl"        -o "%GEN_DIR%\cs_anime4k_feat_dxbc.hpp"           --profile cs_5_0 --entry cs_anime4k_feat          --var g_sai_anime4k_feat_dxbc    || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\anime4k_cnn_reconstruct.hlsl" -o "%GEN_DIR%\cs_anime4k_reconstruct_dxbc.hpp"    --profile cs_5_0 --entry cs_anime4k_reconstruct   --var g_sai_anime4k_recon_dxbc   || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\depth_cue_pyramid.hlsl"       -o "%GEN_DIR%\cs_depth_cues_dxbc.hpp"             --profile cs_5_0 --entry cs_depth_cues            --var g_sai_depth_cues_dxbc      || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\depth_cue_pyramid.hlsl"       -o "%GEN_DIR%\cs_depth_blur_h_dxbc.hpp"           --profile cs_5_0 --entry cs_depth_blur_h          --var g_sai_depth_blur_h_dxbc    || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\depth_cue_pyramid.hlsl"       -o "%GEN_DIR%\cs_depth_blur_v_dxbc.hpp"           --profile cs_5_0 --entry cs_depth_blur_v          --var g_sai_depth_blur_v_dxbc    || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\depth_normal_relight.hlsl"    -o "%GEN_DIR%\cs_depth_guided_refine_dxbc.hpp"    --profile cs_5_0 --entry cs_depth_guided_refine   --var g_sai_depth_refine_dxbc    || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\depth_normal_relight.hlsl"    -o "%GEN_DIR%\cs_depth_relight_dxbc.hpp"          --profile cs_5_0 --entry cs_depth_relight         --var g_sai_depth_relight_dxbc   || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\matting_salience.hlsl"        -o "%GEN_DIR%\cs_matte_border_stats_dxbc.hpp"     --profile cs_5_0 --entry cs_matte_border_stats    --var g_sai_matte_border_dxbc    || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\matting_salience.hlsl"        -o "%GEN_DIR%\cs_matte_salience_dxbc.hpp"         --profile cs_5_0 --entry cs_matte_salience        --var g_sai_matte_salience_dxbc  || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\matting_guided_filter.hlsl"   -o "%GEN_DIR%\cs_guided_ab_dxbc.hpp"              --profile cs_5_0 --entry cs_guided_ab             --var g_sai_guided_ab_dxbc       || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\matting_guided_filter.hlsl"   -o "%GEN_DIR%\cs_guided_apply_dxbc.hpp"           --profile cs_5_0 --entry cs_guided_apply          --var g_sai_guided_apply_dxbc    || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\joint_denoise.hlsl"           -o "%GEN_DIR%\cs_denoise_guide_dxbc.hpp"          --profile cs_5_0 --entry cs_denoise_guide         --var g_sai_denoise_guide_dxbc   || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\joint_denoise.hlsl"           -o "%GEN_DIR%\cs_joint_nlm_dxbc.hpp"              --profile cs_5_0 --entry cs_joint_nlm             --var g_sai_joint_nlm_dxbc       || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\ort_tensor_bridge.hlsl"       -o "%GEN_DIR%\cs_pack_nchw_dxbc.hpp"              --profile cs_5_0 --entry cs_pack_nchw             --var g_sai_pack_nchw_dxbc       || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\ort_tensor_bridge.hlsl"       -o "%GEN_DIR%\cs_unpack_nchw_dxbc.hpp"            --profile cs_5_0 --entry cs_unpack_nchw           --var g_sai_unpack_nchw_dxbc     || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\ort_tensor_bridge.hlsl"       -o "%GEN_DIR%\cs_depth_ema_range_dxbc.hpp"        --profile cs_5_0 --entry cs_depth_ema_range       --var g_sai_depth_ema_range_dxbc || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\ort_tensor_bridge.hlsl"       -o "%GEN_DIR%\cs_tile_clear_dxbc.hpp"             --profile cs_5_0 --entry cs_tile_clear            --var g_sai_tile_clear_dxbc      || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\ort_tensor_bridge.hlsl"       -o "%GEN_DIR%\cs_tile_finalize_dxbc.hpp"          --profile cs_5_0 --entry cs_tile_finalize         --var g_sai_tile_finalize_dxbc   || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\temporal_stab.hlsl"           -o "%GEN_DIR%\cs_temporal_stab_dxbc.hpp"          --profile cs_5_0 --entry cs_temporal_stab         --var g_sai_temporal_stab_dxbc   || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\temporal_stab.hlsl"           -o "%GEN_DIR%\cs_frame_interp_fallback_dxbc.hpp"  --profile cs_5_0 --entry cs_frame_interp_fallback --var g_sai_frame_interp_fb_dxbc || goto :fail
python "%AU2KIT%" hlsl-embed "%SH_DIR%\temporal_stab.hlsl"           -o "%GEN_DIR%\cs_inpaint_fallback_dxbc.hpp"       --profile cs_5_0 --entry cs_inpaint_fallback      --var g_sai_inpaint_fb_dxbc      || goto :fail

echo.
echo === [2/4] Compiling Hardened SmartFX.aux2 (/MT /GS /sdl /guard:cf /W4 /WX /CETCOMPAT) ===
cl /nologo /std:c++20 /O2 /arch:AVX2 /MT /c /EHsc /utf-8 /GS /sdl /guard:cf /W4 /WX /wd4100 /wd4828 ^
   /Fo"%OBJ_DIR%\tensor_simd_avx2.obj" src\tensor_simd_avx2.cpp || goto :fail

cl /nologo /std:c++20 /O2 /MT /LD /EHsc /utf-8 /GS /sdl /guard:cf /W4 /WX /wd4100 /wd4828 ^
   /I"%GEN_DIR%" /I"..\PublicSDK" /external:I"%SDK_DIR%" /external:W0 ^
   /Fo"%OBJ_DIR%\\" ^
   src\plugin_main.cpp ^
   src\dml_ort_engine.cpp ^
   src\gpu_engine.cpp ^
   src\mod_bridge.cpp ^
   src\filter_dispatch.cpp ^
   "%OBJ_DIR%\tensor_simd_avx2.obj" ^
   /Fe:"%OUT_DIR%\SmartFX.aux2" ^
   /link /DEF:SmartFX.def /IMPLIB:"%OBJ_DIR%\SmartFX.lib" ^
   /DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT /GUARD:CF /CETCOMPAT /OPT:REF /OPT:ICF /INCREMENTAL:NO
if errorlevel 1 goto :fail

echo.
echo === [3/4] Binary Security ^& Deep DXBC Audit (au2kit inspect-bin --deep) ===
python "%AU2KIT%" inspect-bin --deep "%OUT_DIR%\SmartFX.aux2"
if errorlevel 1 goto :fail

echo.
echo === [4/4] Building and Running Live Hardware D3D11 Verification Suite (test_smartfx_d3d11.exe) ===
cl /nologo /std:c++20 /O2 /MT /EHsc /utf-8 /GS /W4 /WX /wd4100 /wd4828 ^
   /I"..\PublicSDK" /external:I"%SDK_DIR%" /external:W0 ^
   /Fo"%OBJ_DIR%\\" ^
   tests\test_smartfx_d3d11.cpp ^
   "%OBJ_DIR%\tensor_simd_avx2.obj" ^
   /Fe:"%OBJ_DIR%\test_smartfx_d3d11.exe" ^
   /link d3d11.lib dxgi.lib
if errorlevel 1 goto :fail

"%OBJ_DIR%\test_smartfx_d3d11.exe" "%OUT_DIR%\SmartFX.aux2"
set "TEST_RC=%ERRORLEVEL%"

popd
if not "%TEST_RC%"=="0" (
    echo [FAIL] Live D3D11 tests failed with exit code %TEST_RC%
    exit /b %TEST_RC%
)

echo.
echo === ALL SMARTFX BUILD, AUDIT, AND D3D11 VERIFICATION GATES PASSED ===
endlocal
exit /b 0

:fail
echo [FAIL] Build or audit step failed!
popd
exit /b 1
