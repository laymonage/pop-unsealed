@echo off
rem Build the 32-bit PC loader (src_pc -> out/build/pc/dinput8.dll) of the checkout this script is in.
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars32.bat" >nul
set PATH=C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;%PATH%
cd /d "%~dp0.."
if not exist out\build\pc\build.ninja cmake -G Ninja -S src_pc -B out\build\pc -DCMAKE_BUILD_TYPE=RelWithDebInfo || exit /b 1
cmake --build out\build\pc
