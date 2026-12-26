@echo off
setlocal
if "%~2"=="" exit /b 2
if not exist "%~1\vcvars32.bat" exit /b 3
if not exist "%~2" exit /b 4
pushd "%~2" || exit /b 5
setlocal
call "%~1\vcvars32.bat" >nul || exit /b 6
cl /nologo "%~dp0reference.cpp" /O2 /EHsc /MT /std:c++17 /utf-8 || exit /b 7
endlocal
call "%~1\vcvars64.bat" >nul || exit /b 8
cl /nologo "%~dp0budget.cpp" /LD /O2 /EHsc /MT /std:c++17 /utf-8 || exit /b 9
popd
