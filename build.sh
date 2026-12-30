#!/usr/bin/env bash
set -euo pipefail

CXX="${CXX:-i686-w64-mingw32-g++}"
OUT_DIR="build"
mkdir -p "$OUT_DIR"

"$CXX" \
    -std=c++17 \
    -O2 \
    -Wall -Wextra \
    -DWIN32_LEAN_AND_MEAN \
    -DNOMINMAX \
    -Isrc \
    -c src/plugin.cpp \
    -o "$OUT_DIR/plugin.o"

"$CXX" \
    -shared \
    -static \
    "$OUT_DIR/plugin.o" \
    -o "$OUT_DIR/rbr_steer_assist.dll" \
    -Wl,--kill-at

echo "Built $OUT_DIR/rbr_steer_assist.dll"