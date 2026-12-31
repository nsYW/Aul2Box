@echo off
chcp 65001 >nul
setlocal

set "VCVARS="
if exist "D:\Code IDE\Visual Studio 2026\VC\Auxiliary\Build\vcvars64.bat" (
    set "VCVARS=D:\Code IDE\Visual Studio 2026\VC\Auxiliary\Build\vcvars64.bat"
)
if "%VCVARS%"=="" if exist "%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" (
    for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do (
        if exist "%%i\VC\Auxiliary\Build\vcvars64.bat" set "VCVARS=%%i\VC\Auxiliary\Build\vcvars64.bat"
    )
)
if "%VCVARS%"=="" (
    echo [ERROR] Could not locate vcvars64.bat
    exit /b 1
)

call "%VCVARS%" >nul
if errorlevel 1 (
    echo [ERROR] Failed to initialize MSVC x64 environment
    exit /b 1
)

pushd "%~dp0"

set "SDK_DIR=..\..\ThirdParty\aviutl2_sdk"
set "OUT_DIR=..\..\Plugin\QuickFX"
set "OBJ_DIR=build_obj"

if not exist "%OUT_DIR%" mkdir "%OUT_DIR%"
if not exist "%OBJ_DIR%" mkdir "%OBJ_DIR%"

echo === [1/2] Compiling Hardened QuickFX.aux2 (/MT /GS /sdl /guard:cf /CETCOMPAT /W4 /WX) ===
cl /nologo /std:c++20 /O2 /Oi /Ot /MT /LD /EHsc /utf-8 /GS /sdl /guard:cf /Gw /Zc:inline /W4 /WX /wd4100 /wd4828 ^
   /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
   /external:I"%SDK_DIR%" /external:W0 ^
   /Fo"%OBJ_DIR%\\" ^
   src\pinyin_fuzzy.cpp ^
   src\indexer.cpp ^
   src\popup_ui.cpp ^
   src\plugin_main.cpp ^
   /Fe:"%OUT_DIR%\QuickFX.aux2" ^
   /link kernel32.lib user32.lib gdi32.lib /DEF:QuickFX.def /IMPLIB:"%OBJ_DIR%\QuickFX.lib" ^
   /DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT /GUARD:CF /CETCOMPAT /OPT:REF /OPT:ICF /INCREMENTAL:NO
if errorlevel 1 goto :fail

echo.
echo === [2/2] Building and Running QuickFX Verification Suite (test_quickfx.exe) ===
cl /nologo /std:c++20 /O2 /MT /EHsc /utf-8 /UNDEBUG /GS /guard:cf /W4 /WX /wd4100 /wd4828 ^
   /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
   /Isrc /external:I"%SDK_DIR%" /external:W0 ^
   /Fo"%OBJ_DIR%\\" ^
   tests\test_quickfx.cpp ^
   src\pinyin_fuzzy.cpp ^
   src\indexer.cpp ^
   /Fe:"%OBJ_DIR%\test_quickfx.exe" ^
   /link kernel32.lib user32.lib gdi32.lib ^
   /DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT /GUARD:CF /CETCOMPAT /OPT:REF /OPT:ICF /INCREMENTAL:NO
if errorlevel 1 goto :fail

"%OBJ_DIR%\test_quickfx.exe" "%OUT_DIR%\QuickFX.aux2" "..\.."
set "TEST_RC=%ERRORLEVEL%"

popd
if not "%TEST_RC%"=="0" (
    echo [FAIL] QuickFX verification suite failed with exit code %TEST_RC%
    exit /b %TEST_RC%
)

echo.
echo === QuickFX.aux2 BUILD AND VERIFICATION PASSED ===
endlocal
exit /b 0

:fail
echo [FAIL] QuickFX build step failed!
popd
exit /b 1
