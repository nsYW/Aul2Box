@echo off
chcp 65001 >nul
setlocal

if not defined VSCMD_VER call "D:\Code IDE\Visual Studio 2026\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1
pushd "%~dp0" || exit /b 1

rem Use the same sources, profiles (including gs_5_0), headers and libraries
rem as a full build. Do not stage a binary until the verification gates pass.
if not defined AU2KIT set "AU2KIT=F:\AviUtl工程\AviUtl2\kb_toolchain\tools\au2kit.py"
if not defined AUL2_MESH3D_BUILD set "AUL2_MESH3D_BUILD=%CD%\build_obj\cmake"
if not defined AUL2_MESH3D_OUTPUT set "AUL2_MESH3D_OUTPUT=%CD%\..\..\Plugin\Mesh3D"
set "BIN=%AUL2_MESH3D_BUILD%\bin\Mesh3D.aux2"

cmake -S "..\.." -B "%AUL2_MESH3D_BUILD%" -G Ninja -DCMAKE_BUILD_TYPE=Release ^
    -DAUL2_STAGE_OUTPUTS=OFF -DAUL2_UPDATE_IN_TREE_DXBC=OFF -DAUL2_BUILD_TESTS=ON
if errorlevel 1 goto :fail
cmake --build "%AUL2_MESH3D_BUILD%" --target Mesh3D test_mesh3d_d3d11 test_layer_clip test_layer_blend
if errorlevel 1 goto :fail
python "%AU2KIT%" inspect-bin --deep "%BIN%"
if errorlevel 1 goto :fail
ctest --test-dir "%AUL2_MESH3D_BUILD%" --no-tests=error --output-on-failure -R "^test_(mesh3d_d3d11|layer_clip|layer_blend)$"
if errorlevel 1 goto :fail

cmake -E make_directory "%AUL2_MESH3D_OUTPUT%"
if errorlevel 1 goto :fail
cmake -E copy_if_different "%BIN%" "%AUL2_MESH3D_OUTPUT%\Mesh3D.aux2"
if errorlevel 1 goto :fail
popd
exit /b 0

:fail
popd
echo [FAIL] Mesh3D build, audit, test or staging failed.
exit /b 1
