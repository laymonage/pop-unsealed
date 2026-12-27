@echo off
rem Build the 32-bit PC loader (src -> out/build/pc/dinput8.dll) of the checkout this script is in.
for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set VS=%%i
if not defined VS echo Visual Studio with the C++ tools was not found & exit /b 1
call "%VS%\VC\Auxiliary\Build\vcvars32.bat" >nul
set PATH=%VS%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;%VS%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;%PATH%
cd /d "%~dp0.."
if not defined UNSEALED_VERSION set UNSEALED_VERSION=dev
cmake -G Ninja -S src -B out\build\pc -DCMAKE_BUILD_TYPE=RelWithDebInfo -DUNSEALED_VERSION=%UNSEALED_VERSION% >nul || exit /b 1
cmake --build out\build\pc
