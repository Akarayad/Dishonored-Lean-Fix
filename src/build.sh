#!/bin/sh
# Builds NativeMods/dm.dll. Needs 32-bit MinGW-w64.
# Debian: apt install g++-mingw-w64-i686
# usage: build.sh [output directory]
set -eu
cd "$(dirname "$0")"
OUT=${1:-../NativeMods}; BUILD=${BUILD:-/tmp/dm-build}
mkdir -p "$BUILD" "$OUT"
Y=i686-w64-mingw32
$Y-gcc -O2 -msse2 -Wall -c lean.c -o "$BUILD/lean.o"
for f in core device mantle menu textures; do
    $Y-g++ -std=c++17 -O2 -msse2 -mstackrealign -Wall -fno-exceptions -fno-rtti -D_WIN32_WINNT=0x0601 -c $f.cpp -o "$BUILD/$f.o"
done
$Y-g++ -shared -s -static -o "$OUT/dm.dll" "$BUILD/lean.o" "$BUILD/core.o" "$BUILD/device.o" "$BUILD/mantle.o" "$BUILD/menu.o" "$BUILD/textures.o" -Wl,--enable-stdcall-fixup
ls -l "$OUT/dm.dll"
