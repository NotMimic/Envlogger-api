@echo off
rem LeakD Env Logger - by Prostone - leakd.fr
setlocal EnableExtensions DisableDelayedExpansion
title rbxenv web
set "ROOT=%~dp0"
set "BUILD=%~dp0build\web"
set "DIST=%~dp0dist"
set "ARGS=%*"

if /i not "%~1"=="build" goto :serve
set "ARGS="
:collect
shift
if "%~1"=="" goto :compile
set ARGS=%ARGS% %1
goto :collect

:serve
set "VERSION="
if exist "%DIST%\current.txt" set /p VERSION=<"%DIST%\current.txt"
if not defined VERSION goto :compile
set "PROGRAM=%DIST%\versions\%VERSION%\rbxenv-web.exe"
if not exist "%PROGRAM%" goto :compile
"%PROGRAM%" --open %ARGS%
if errorlevel 1 goto :stopped
exit /b 0

:compile
if defined BUILT goto :nothing
powershell -NoProfile -ExecutionPolicy Bypass -Command "$d = $env:BUILD + '\'; Get-Process rbxenv-web, rbxenv -ErrorAction SilentlyContinue | Where-Object { $_.Path -and $_.Path.StartsWith($d, [StringComparison]::OrdinalIgnoreCase) } | Stop-Process -Force -ErrorAction SilentlyContinue"

set "INSTALLER=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer"
if not exist "%INSTALLER%\vswhere.exe" goto :no_vs
set "VS="
for /f "usebackq delims=" %%I in (`"%INSTALLER%\vswhere.exe" -latest -prerelease -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%I"
if not defined VS goto :no_vs
set "PATH=%PATH%;%INSTALLER%"
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 goto :no_vs

set "CMAKE=%VS%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
if not exist "%CMAKE%" set "CMAKE=cmake"
set "CC=cl"
set "CXX=cl"

echo Building rbxenv web from the current sources...
call :configure
if not errorlevel 1 goto :build
echo.
echo Configuring failed. Trying once more with a fresh configuration...
if exist "%BUILD%\CMakeCache.txt" del /q "%BUILD%\CMakeCache.txt"
if exist "%BUILD%\CMakeFiles" rmdir /s /q "%BUILD%\CMakeFiles"
call :configure
if errorlevel 1 goto :failed

rem Discord: prostone_hel - leakd.fr
:build
"%CMAKE%" --build "%BUILD%" --target rbxenv_version --parallel 3
if errorlevel 1 goto :failed
echo.
set "BUILT=1"
goto :serve

:configure
"%CMAKE%" -S "%ROOT%." -B "%BUILD%" -G Ninja -DCMAKE_BUILD_TYPE=Release -DRBXENV_TESTS=OFF
exit /b %errorlevel%

:failed
echo.
echo ============================================================
echo  BUILD FAILED. The compiler errors are above.
echo  The last version that worked, if there is one, still starts
echo  with start-web.bat alone.
echo ============================================================
pause
exit /b 1

:nothing
echo.
echo The build ended but its version was not placed in dist: the reason is above.
pause
exit /b 1

:no_vs
echo.
echo Visual Studio with the "Desktop development with C++" workload was not found.
pause
exit /b 1

:stopped
pause
exit /b 1
