@echo off
rem Usage: build.bat [release|debug]
rem Needs 32-bit MinGW g++ on PATH.
setlocal

if not defined CXX set "CXX=i686-w64-mingw32-g++"
set "MODE=%~1"
if not defined MODE set "MODE=release"

if /i "%MODE%"=="release" (
    set "MODE_FLAGS=-O2 -s"
) else if /i "%MODE%"=="debug" (
    set "MODE_FLAGS=-Og -g"
) else (
    echo Usage: build.bat [release^|debug]
    exit /b 1
)

cd /d "%~dp0"
if not exist build mkdir build

"%CXX%" ^
    -std=c++17 -Wall -Wextra ^
    %MODE_FLAGS% ^
    -mstackrealign ^
    -DWIN32_LEAN_AND_MEAN -DNOMINMAX ^
    -Isrc ^
    -shared ^
    -static ^
    src\plugin.cpp ^
    -o build\rbr_steer_assist.dll ^
    -Wl,--kill-at

if errorlevel 1 exit /b 1
echo Built build\rbr_steer_assist.dll (%MODE%)