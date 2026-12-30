@echo off
setlocal enabledelayedexpansion

if "%CXX%"=="" set "CXX=g++"
set "OUT_DIR=build"

if not exist "%OUT_DIR%" mkdir "%OUT_DIR%"

"%CXX%" ^
    -std=c++17 ^
    -O2 ^
    -Wall -Wextra ^
    -DWIN32_LEAN_AND_MEAN ^
    -DNOMINMAX ^
    -Isrc ^
    -c src/plugin.cpp ^
    -o "%OUT_DIR%\plugin.o"
if errorlevel 1 exit /b 1

"%CXX%" ^
    -shared ^
    -static ^
    "%OUT_DIR%\plugin.o" ^
    -o "%OUT_DIR%\rbr_steer_assist.dll" ^
    -Wl,--kill-at
if errorlevel 1 exit /b 1

echo Built %OUT_DIR%\rbr_steer_assist.dll