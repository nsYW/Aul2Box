@echo off
chcp 65001 >nul
setlocal

echo ============================================================================
echo  Aul2Box Consolidated Native Build Suite (11 x64 Binaries)
echo  [1] aul2box_core.mod2
echo  [2..11] GfxCore, PerfOpt, AudioKit, Mesh3D, SmartFX,
echo          ParticleFX, CompKit, ColorIO, TextVec, QuickFX (.aux2)
echo ============================================================================
echo.

echo [1/10] Building aul2box_core.mod2...
call "%~dp0aul2box_core\build.bat"
if errorlevel 1 goto :fail

echo.
echo [2/10] Building GfxCore.aux2...
call "%~dp0GfxCore\build.bat"
if errorlevel 1 goto :fail

echo.
echo [3/10] Building PerfOpt.aux2...
call "%~dp0PerfOpt\build.bat"
if errorlevel 1 goto :fail

echo.
echo [4/10] Building AudioKit.aux2...
call "%~dp0AudioKit\build.bat"
if errorlevel 1 goto :fail

echo.
echo [5/10] Building Mesh3D.aux2...
call "%~dp0Mesh3D\build.bat"
if errorlevel 1 goto :fail

echo.
echo [6/10] Building SmartFX.aux2...
call "%~dp0SmartFX\build.bat"
if errorlevel 1 goto :fail

echo.
echo [7/10] Building ParticleFX.aux2...
call "%~dp0ParticleFX\build.bat"
if errorlevel 1 goto :fail

echo.
echo [8/10] Building CompKit.aux2...
call "%~dp0CompKit\build.bat"
if errorlevel 1 goto :fail

echo.
echo [9/10] Building ColorIO.aux2...
call "%~dp0ColorIO\build.bat"
if errorlevel 1 goto :fail

echo.
echo [10/11] Building TextVec.aux2...
call "%~dp0TextVec\build.bat"
if errorlevel 1 goto :fail

echo.
echo [11/11] Building QuickFX.aux2...
call "%~dp0QuickFX\build.bat"
if errorlevel 1 goto :fail

echo.
echo ============================================================================
echo  ALL 11 AUL2BOX X64 BINARIES BUILT AND VERIFIED SUCCESSFULLY
echo ============================================================================
endlocal
exit /b 0

:fail
echo.
echo [FAIL] Aul2Box build_all.bat aborted due to build/verification failure!
endlocal
exit /b 1
