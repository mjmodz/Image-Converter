@echo off
setlocal EnableExtensions
pushd "%~dp0"

cls
echo +======================================================================+
echo ^|                  ImageConverter  //  Created by MJ                   ^|
echo +======================================================================+
echo.

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (
    echo   [ERROR ] Visual Studio Build Tools were not found.
    echo.
    echo   Install Visual Studio 2022 Community or Build Tools with:
    echo   - Desktop development with C++
    echo   - Windows 10 or Windows 11 SDK
    echo.
    pause
    popd
    exit /b 1
)

set "VS_INSTALL="
for /f "usebackq tokens=*" %%I in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS_INSTALL=%%I"
if not defined VS_INSTALL (
    echo   [ERROR ] The Visual C++ x64 toolchain was not found.
    echo.
    pause
    popd
    exit /b 1
)

set "MSBUILD="
for /f "usebackq tokens=*" %%I in (`"%VSWHERE%" -latest -products * -requires Microsoft.Component.MSBuild -find MSBuild\**\Bin\MSBuild.exe`) do set "MSBUILD=%%I"
if not defined MSBUILD (
    echo   [ERROR ] MSBuild was not found.
    echo.
    pause
    popd
    exit /b 1
)

where powershell.exe >nul 2>nul
if errorlevel 1 (
    echo   [ERROR ] Windows PowerShell was not found.
    echo.
    pause
    popd
    exit /b 1
)

set "PREMAKE_EXE="
where premake5.exe >nul 2>nul
if not errorlevel 1 (
    for /f "delims=" %%I in ('where premake5.exe') do (
        set "PREMAKE_EXE=%%I"
        goto premake_found
    )
)

if exist ".premake\premake5.exe" (
    set "PREMAKE_EXE=%~dp0.premake\premake5.exe"
    goto premake_found
)

echo   [FETCH ] Downloading Premake 5...
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0tools\fetch_premake.ps1" -Destination "%~dp0.premake"
if errorlevel 1 goto premake_failed
set "PREMAKE_EXE=%~dp0.premake\premake5.exe"

:premake_found
echo   [CHECK ] Visual C++ x64 toolchain found.
echo   [CHECK ] Premake found.

set "CODEC_ROOT=%~dp0.deps\prebuilt"
if not exist "%CODEC_ROOT%\include\webp\encode.h" goto fetch_codecs
if not exist "%CODEC_ROOT%\lib\x64\Release\webp.lib" goto fetch_codecs
if not exist "%CODEC_ROOT%\tools\avif\avifenc.exe" goto fetch_codecs
if not exist "%CODEC_ROOT%\tools\avif\avifdec.exe" goto fetch_codecs
goto codecs_ready

:fetch_codecs
echo   [FETCH ] Downloading WebP codec and AVIF tools...
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0tools\fetch_codecs.ps1" -Destination "%CODEC_ROOT%"
if errorlevel 1 goto codec_failed

:codecs_ready
if not exist "src\generated" mkdir "src\generated"
copy /Y "%CODEC_ROOT%\tools\avif\avifenc.exe" "src\generated\avifenc.exe" >nul
if errorlevel 1 goto codec_failed
copy /Y "%CODEC_ROOT%\tools\avif\avifdec.exe" "src\generated\avifdec.exe" >nul
if errorlevel 1 goto codec_failed

echo   [CHECK ] Image codecs are ready.

if not exist "dist" mkdir "dist"
if exist "dist\ImageConverter.exe" del /q "dist\ImageConverter.exe"

echo   [GEN   ] Generating Visual Studio 2022 project files...
"%PREMAKE_EXE%" vs2022
if errorlevel 1 goto build_failed

echo   [BUILD ] Compiling ImageConverter.exe...
"%MSBUILD%" ".build\ImageConverter.sln" /m /p:Configuration=Release /p:Platform=x64 /t:ImageConverter
if errorlevel 1 goto build_failed

if not exist "dist\ImageConverter.exe" goto build_failed

echo   [READY ] Build completed successfully.
echo   [OUTPUT] %~dp0dist\ImageConverter.exe
echo.
pause
popd
exit /b 0

:premake_failed
echo.
echo   [ERROR ] Could not download Premake 5.
echo   Check the internet connection and run the builder again.
echo.
pause
popd
exit /b 1

:codec_failed
echo.
echo   [ERROR ] Could not prepare the WebP codec or embedded AVIF tools.
echo   Check the internet connection and run the builder again.
echo.
pause
popd
exit /b 1

:build_failed
echo.
echo   [ERROR ] Build failed.
echo.
pause
popd
exit /b 1
