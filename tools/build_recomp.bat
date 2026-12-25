@echo off
rem Build the recompiled Xbox 360 game (research only; needs the ReXGlue SDK, see notes/recomp.md).
for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set VS=%%i
if not defined VS echo Visual Studio with the C++ tools was not found & exit /b 1
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul
set PATH=%VS%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;%VS%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;%PATH%
cd /d "%~dp0..\research\recomp"
cmake --preset win-amd64 || exit /b 1
cmake --build --preset win-amd64-debug
