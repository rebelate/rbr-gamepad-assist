#!/usr/bin/env bash
set -euo pipefail

CXX="${CXX:-i686-w64-mingw32-g++}"
OUT_DIR="build"
MODE="${1:-release}"

case "$MODE" in
    release) MODE_FLAGS=(-O2 -s) ;;   # optimised, symbols stripped
    debug)   MODE_FLAGS=(-Og -g) ;;   # debuggable, symbols kept
    *) echo "Usage: $0 [release|debug]" >&2; exit 1 ;;
esac

mkdir -p "$OUT_DIR"

"$CXX" \
    -std=c++17 -Wall -Wextra \
    "${MODE_FLAGS[@]}" \
    -mstackrealign \
    -DWIN32_LEAN_AND_MEAN -DNOMINMAX \
    -Isrc \
    -shared \
    -static \
    src/plugin.cpp \
    -o "$OUT_DIR/rbr_steer_assist.dll" \
    -Wl,--kill-at

echo "Built $OUT_DIR/rbr_steer_assist.dll ($MODE)"