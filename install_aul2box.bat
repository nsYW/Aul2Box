@echo off
chcp 65001 >nul
setlocal
set "SCRIPT_DIR=%~dp0"

if not "%~1"=="" goto :forward

echo ============================================================
echo   Aul2Box 1-Click Installer for AviUtl ExEdit2 (AviUtl2)
echo ============================================================
echo   [1] Install Complete Tier (Default - All Plugins + Scripts)
echo   [2] Install Core Tier     (GfxCore + All Scripts)
echo   [3] Install Studio Tier   (All 9 Native Plugins + Core)
echo   [4] Install PerfOpt Tier  (Zero-Hook Optimizer + Profiler)
echo   [5] Developer DevLink     (NTFS Junctions for Live Editing)
echo   [6] Uninstall Aul2Box     (Safe - Keeps 3rd-Party Plugins)
echo   [0] Exit
echo ============================================================
set /p "CHOICE=Select option [1-6, default=1]: "
if "%CHOICE%"=="" set "CHOICE=1"

if "%CHOICE%"=="0" exit /b 0
if "%CHOICE%"=="1" powershell -NoProfile -ExecutionPolicy Bypass -File "%SCRIPT_DIR%install_aul2box.ps1" -Tier Complete & goto :done
if "%CHOICE%"=="2" powershell -NoProfile -ExecutionPolicy Bypass -File "%SCRIPT_DIR%install_aul2box.ps1" -Tier Core & goto :done
if "%CHOICE%"=="3" powershell -NoProfile -ExecutionPolicy Bypass -File "%SCRIPT_DIR%install_aul2box.ps1" -Tier Studio & goto :done
if "%CHOICE%"=="4" powershell -NoProfile -ExecutionPolicy Bypass -File "%SCRIPT_DIR%install_aul2box.ps1" -Tier PerfOpt & goto :done
if "%CHOICE%"=="5" powershell -NoProfile -ExecutionPolicy Bypass -File "%SCRIPT_DIR%install_aul2box.ps1" -Tier Complete -DevLink & goto :done
if "%CHOICE%"=="6" powershell -NoProfile -ExecutionPolicy Bypass -File "%SCRIPT_DIR%install_aul2box.ps1" -Uninstall & goto :done
echo Invalid option: %CHOICE%
pause
exit /b 1

:forward
powershell -NoProfile -ExecutionPolicy Bypass -File "%SCRIPT_DIR%install_aul2box.ps1" %*
exit /b %ERRORLEVEL%

:done
set "RC=%ERRORLEVEL%"
echo.
pause
exit /b %RC%
