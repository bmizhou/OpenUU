@echo off
chcp 65001 >nul
set "VSLANG=1033"
if /i "%VSCMD_ARG_TGT_ARCH%"=="x64" exit /b 0

set "WM_VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%WM_VSWHERE%" (
    echo Visual Studio C++ build tools are required.
    exit /b 1
)
set "WM_VS_PATH="
for /f "usebackq delims=" %%i in (`"%WM_VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "WM_VS_PATH=%%i"
if not defined WM_VS_PATH (
    echo No Visual Studio C++ toolchain found.
    exit /b 1
)

if exist "%WM_VS_PATH%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe" (
    set "PATH=%WM_VS_PATH%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;%PATH%"
)
call "%WM_VS_PATH%\VC\Auxiliary\Build\vcvars64.bat"
exit /b %errorlevel%
