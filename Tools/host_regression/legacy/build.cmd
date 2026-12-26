@echo off
setlocal
if not exist "%~1\vcvars32.bat" exit /b 2
if not exist "%~2\aviutl\FilterPlugin.hpp" exit /b 3
if not exist "%~3" exit /b 4
call "%~1\vcvars32.bat" >nul || exit /b 5
pushd "%~3" || exit /b 6
cl /nologo /O2 /EHsc /MT /std:c++20 /utf-8 /W4 /LD /I"%~2" "%~dp0probe.cpp" user32.lib /link /out:legacyqa.auf /EXPORT:GetFilterTable=_GetFilterTable@0 || exit /b 7
popd
