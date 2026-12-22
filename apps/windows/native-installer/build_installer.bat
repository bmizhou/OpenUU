@echo off
rem Build OpenUU Direct2D+LZMA2 setup bootstrapper and pack published Windows folder into dist\OpenUU-Windows-x64-Setup-<version>.exe
setlocal
set "OU_ROOT=%~dp0"
cd /d "%OU_ROOT%"

set /p OU_VERSION=<version.txt
if not defined OU_VERSION (
    echo Missing version in version.txt
    exit /b 1
)

for %%I in ("%OU_ROOT%..\..\..\build\OpenUU-Windows-WgcTest") do set "OU_SOURCE=%%~fI"
if not exist "%OU_SOURCE%\OpenUU.exe" (
    for %%I in ("%OU_ROOT%..\..\..\build\OpenUU-Windows") do set "OU_SOURCE=%%~fI"
)
set "OU_SKIP_BUILD="
:parse_args
if "%~1"=="" goto done_args
if /i "%~1"=="/skipbuild" (
    set "OU_SKIP_BUILD=1"
) else (
    set "OU_SOURCE=%~1"
)
shift /1
goto parse_args
:done_args

if exist "C:\Users\yuanchao\.venv-html-to-docx\Scripts\python.exe" (
    set "OU_PYTHON=C:\Users\yuanchao\.venv-html-to-docx\Scripts\python.exe"
) else (
    set "OU_PYTHON=python"
    where python >nul 2>&1 || set "OU_PYTHON=py -3"
)

if defined OU_SKIP_BUILD goto pack_only

call "%OU_ROOT%scripts\vcvars.bat" || exit /b 1
chcp 65001 >nul
set "VSLANG=1033"

where ninja >nul 2>&1
if errorlevel 1 (
    echo Ninja not found on PATH; configuring with Visual Studio 2022 generator...
    cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DPython3_EXECUTABLE="%OU_PYTHON%" || exit /b 1
    cmake --build build --config Release --target openuu_setup openuu_setup_p0 || exit /b 1
    if exist "build\Release\openuu_setup.exe" copy /y "build\Release\openuu_setup.exe" "build\openuu_setup.exe" >nul
    if exist "build\Release\openuu_setup_p0.exe" copy /y "build\Release\openuu_setup_p0.exe" "build\openuu_setup_p0.exe" >nul
) else (
    cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DPython3_EXECUTABLE="%OU_PYTHON%" || exit /b 1
    cmake --build build --target openuu_setup openuu_setup_p0 || exit /b 1
)

:pack_only
if not exist "build\openuu_setup.exe" (
    echo Missing build\openuu_setup.exe
    exit /b 1
)
if not exist "%OU_SOURCE%\OpenUU.exe" (
    echo Missing OpenUU.exe in "%OU_SOURCE%"
    exit /b 1
)

"%OU_PYTHON%" tools\pack_installer.py --source "%OU_SOURCE%" --stub "build\openuu_setup.exe" --version "%OU_VERSION%" --out "dist\OpenUU-Windows-x64-Setup-%OU_VERSION%.exe" || exit /b 1
if exist "%OU_ROOT%..\..\..\build" (
    copy /y "dist\OpenUU-Windows-x64-Setup-%OU_VERSION%.exe" "%OU_ROOT%..\..\..\build\OpenUU-Windows-x64-Setup-%OU_VERSION%.exe" >nul
)
echo.
echo Installer written to dist\OpenUU-Windows-x64-Setup-%OU_VERSION%.exe
exit /b 0
