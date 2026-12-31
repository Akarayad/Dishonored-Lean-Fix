#!/bin/sh
# Builds NativeMods/dm.dll. Needs: MinGW-w64 (i686 and x86_64 UCRT), LLD, curl.
# Debian: apt install g++-mingw-w64-i686 g++-mingw-w64-ucrt64 lld curl
# usage: build.sh [output directory]     NVIDIA's SDK files are downloaded to $BUILD.
set -eu
cd "$(dirname "$0")"
OUT=${1:-../NativeMods}; BUILD=${BUILD:-/tmp/dm-build}
SDK=https://raw.githubusercontent.com/NVIDIA/DLSS/main
mkdir -p "$BUILD/ngx" "$OUT"
for f in include/nvsdk_ngx.h include/nvsdk_ngx_defs.h include/nvsdk_ngx_params.h include/nvsdk_ngx_helpers.h \
         include/nvsdk_ngx_helpers_d3d.h include/nvsdk_ngx_helpers_cuda.h lib/Windows_x86_64/x64/nvsdk_ngx_d.lib; do
    n=$BUILD/ngx/$(basename $f); [ -s "$n" ] || curl -fsS "$SDK/$f" -o "$n"
done

# 64-bit helper. Linked with LLD: GNU ld cannot read NVIDIA's MSVC library.
X=x86_64-w64-mingw32ucrt; C="$X-g++ -std=c++17 -O2 -Wall -fno-exceptions -fno-rtti -DUNICODE -D_UNICODE -isystem $BUILD/ngx"
$C -c dlss_helper.cpp -o "$BUILD/helper.o" & a=$!
$C -c msvc_runtime.cpp -o "$BUILD/rt.o" & b=$!
wait $a; wait $b
$X-objcopy --redefine-sym 'ms_new=??2@YAPEAX_K@Z' --redefine-sym 'ms_delete=??3@YAXPEAX@Z' "$BUILD/rt.o"
for l in MSVCRT OLDNAMES msvcprt; do printf '!<arch>\n' > "$BUILD/lib$l.a"; done   # named by NVIDIA's library, not needed
# the one C++ runtime function UCRT lacks; msvcrt.dll in System32 has it
printf 'LIBRARY msvcrt.dll\nEXPORTS\n__CxxFrameHandler3\n' > "$BUILD/eh.def"
$X-dlltool -d "$BUILD/eh.def" -l "$BUILD/libeh.a"
G=$(dirname "$($X-g++ -print-libgcc-file-name)"); R=/usr/$X/lib
ld.lld -m i386pep -s --subsystem windows -Bstatic -o "$BUILD/helper.exe" "$R/crt2u.o" "$G/crtbegin.o" -L"$G" -L"$R" -L"$BUILD" \
    "$BUILD/helper.o" "$BUILD/rt.o" "$BUILD/ngx/nvsdk_ngx_d.lib" -ld3d11 -ldxgi -ldxguid -lstdc++ -lmingw32 -lgcc -lgcc_eh \
    -lmoldname -lmingwex -lmsvcrt -leh -ladvapi32 -lshell32 -luser32 -lkernel32 "$G/crtend.o"

# 32-bit DLL with the helper inside
Y=i686-w64-mingw32
printf '101 RCDATA "%s"\n' "$BUILD/helper.exe" > "$BUILD/helper.rc"
$Y-windres "$BUILD/helper.rc" -O coff -o "$BUILD/helper.res"
$Y-gcc -O2 -msse2 -Wall -c lean.c -o "$BUILD/lean.o"
for f in core device dlss; do
    $Y-g++ -std=c++17 -O2 -msse2 -mstackrealign -Wall -fno-exceptions -fno-rtti -D_WIN32_WINNT=0x0601 -c $f.cpp -o "$BUILD/$f.o"
done
$Y-g++ -shared -s -static -o "$OUT/dm.dll" "$BUILD/lean.o" "$BUILD/core.o" "$BUILD/device.o" "$BUILD/dlss.o" "$BUILD/helper.res" -Wl,--enable-stdcall-fixup
ls -l "$OUT/dm.dll"
