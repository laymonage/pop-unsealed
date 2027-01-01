@echo off
rem Native helpers of the tools. lzo2a.dll makes tools/lzo2a.py fast, ubi_ima.dll tools/ubi_ima.py. xexdelta.dll (research only, for tools/research/xex.py) needs the source of
rem libmspack, which the ReXGlue SDK contains: build.bat [SDK folder]
for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set VS=%%i
if not defined VS echo Visual Studio with the C++ tools was not found & exit /b 1
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul
set PATH=%VS%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;%VS%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;%PATH%
cd /d "%~dp0"
cl /nologo /O2 /LD /Felzo2a.dll lzo2a.c || exit /b 1
cl /nologo /O2 /LD /Feubi_ima.dll ubi_ima.c || exit /b 1
if not "%~1"=="" cl /nologo /O2 /LD /I"%~1\thirdparty\libmspack\libmspack\mspack" /Fexexdelta.dll xexdelta.c "%~1\thirdparty\libmspack\libmspack\mspack\lzxd.c" || exit /b 1
del *.obj *.exp 2>nul
