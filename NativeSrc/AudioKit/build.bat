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
set "OUT_DIR=..\..\Plugin\AudioKit"
set "OBJ_DIR=build_obj"

if not exist "%OUT_DIR%" mkdir "%OUT_DIR%"
if not exist "%OBJ_DIR%" mkdir "%OBJ_DIR%"

fxc /nologo /T cs_5_0 /E csmain /WX /Ges /O3 /Vn g_spectrum_hdr_cs_dxbc /Fh "%OBJ_DIR%\spectrum_hdr_dxbc.hpp" "shaders\spectrum_hdr.hlsl"
if errorlevel 1 goto :fail

echo === [1/5] Compiling Base SSE2 Translation Units (/arch:SSE2 /MT /GS /sdl /guard:cf /W4 /WX) ===
cl /nologo /std:c++20 /O2 /Oi /Ot /arch:SSE2 /MT /EHsc /utf-8 /GS /sdl /guard:cf /Gw /Zc:inline /W4 /WX /wd4100 /wd4828 ^
   /external:I"%SDK_DIR%" /external:W0 /I"%OBJ_DIR%" ^
   /c /Fo"%OBJ_DIR%\\" ^
   src\plugin_main.cpp ^
   src\gpu_spectrum.cpp ^
   src\live_bus.cpp ^
   src\meter_dock.cpp ^
   src\dsp_denoise.cpp ^
   src\dsp_eq.cpp ^
   src\dsp_dynamics.cpp ^
   src\dsp_reverb.cpp ^
   src\dsp_pitch_vocal.cpp ^
   src\dsp_filters.cpp ^
   src\audio_mir.cpp ^
   src\timeline_automator.cpp ^
   src\mod_bridge.cpp
if errorlevel 1 goto :fail

echo.
echo === [2/5] Compiling Isolated AVX2+FMA3 Kernel TU (/arch:AVX2 /MT /GS /sdl /guard:cf /W4 /WX) ===
cl /nologo /std:c++20 /O2 /Oi /Ot /arch:AVX2 /MT /EHsc /utf-8 /GS /sdl /guard:cf /Gw /Zc:inline /W4 /WX /wd4100 /wd4828 ^
   /c src\audio_simd_avx2.cpp /Fo"%OBJ_DIR%\audio_simd_avx2.obj"
if errorlevel 1 goto :fail

echo.
echo === [3/5] Linking Hardened AudioKit.aux2 (ASLR/HighEntropy/DEP/CFG/CETCOMPAT, System-Only IAT) ===
link /nologo /DLL ^
   /DEF:AudioKit.def ^
   /IMPLIB:"%OBJ_DIR%\AudioKit.lib" ^
   /OUT:"%OUT_DIR%\AudioKit.aux2" ^
   /DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT /GUARD:CF /CETCOMPAT /OPT:REF /OPT:ICF /INCREMENTAL:NO ^
   "%OBJ_DIR%\plugin_main.obj" ^
   "%OBJ_DIR%\gpu_spectrum.obj" ^
   "%OBJ_DIR%\live_bus.obj" ^
   "%OBJ_DIR%\meter_dock.obj" ^
   "%OBJ_DIR%\dsp_denoise.obj" ^
   "%OBJ_DIR%\dsp_eq.obj" ^
   "%OBJ_DIR%\dsp_dynamics.obj" ^
   "%OBJ_DIR%\dsp_reverb.obj" ^
   "%OBJ_DIR%\dsp_pitch_vocal.obj" ^
   "%OBJ_DIR%\dsp_filters.obj" ^
   "%OBJ_DIR%\audio_mir.obj" ^
   "%OBJ_DIR%\timeline_automator.obj" ^
   "%OBJ_DIR%\mod_bridge.obj" ^
   "%OBJ_DIR%\audio_simd_avx2.obj" ^
   kernel32.lib user32.lib gdi32.lib
if errorlevel 1 goto :fail

echo.
echo === [4/5] Binary Security ^& Deep IAT Audit (au2kit inspect-bin --deep) ===
python "%AU2KIT%" inspect-bin --deep "%OUT_DIR%\AudioKit.aux2"
if errorlevel 1 goto :fail

echo.
echo === [5/5] Building ^& Running Comprehensive Verification Suite (test_audiokit.exe) ===
cl /nologo /std:c++20 /O2 /arch:SSE2 /MT /EHsc /utf-8 /GS /W4 /WX /wd4100 /wd4828 ^
   /external:I"%SDK_DIR%" /external:W0 ^
   /Fo"%OBJ_DIR%\\" ^
   tests\test_audiokit.cpp ^
   /Fe:"%OBJ_DIR%\test_audiokit.exe" ^
   /link kernel32.lib user32.lib gdi32.lib
if errorlevel 1 goto :fail

"%OBJ_DIR%\test_audiokit.exe" "%OUT_DIR%\AudioKit.aux2"
set "TEST_RC=%ERRORLEVEL%"

popd
if not "%TEST_RC%"=="0" (
    echo [FAIL] test_audiokit.exe failed with exit code %TEST_RC%
    exit /b %TEST_RC%
)

echo.
echo === ALL AudioKit.aux2 BUILD, SECURITY AUDIT, DSP, MIR ^& LUA VERIFICATION GATES PASSED ===
endlocal
exit /b 0

:fail
echo [FAIL] Build or audit step failed!
popd
exit /b 1
