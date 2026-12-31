#!/bin/sh
# Builds the mod and runs it under Wine in Docker: a fake game, the real exe's bytes, and a motion-vector check.
# usage: run_tests.sh <Dishonored folder> [work dir]
# Cannot cover: the real game, shared textures and real DLSS. Those need Windows (and an RTX card).
set -eu
T=$(cd "$(dirname "$0")" && pwd); SRC=$(cd "$T/../src" && pwd); GAME=$(cd "$1" && pwd); W=${2:-$(mktemp -d)}
CASES="none off on onaa bl bldlaa excl small fps uncapped"
mkdir -p "$W/out" "$W/motion" "$W/image"; for d in $CASES; do rm -rf "$W/$d"; mkdir -p "$W/$d"; done; W=$(cd "$W" && pwd)
export BUILD="$W/build"; sh "$SRC/build.sh" "$W/out"
python3 -I "$T/extract_fixtures.py" "$GAME/DishonoredGame/CookedPCConsole/GlobalShaderCache-PC-D3D-SM3.bin" "$W/fxaa.h"

X=x86_64-w64-mingw32ucrt; F="-std=c++17 -fno-rtti -fno-exceptions -DUNICODE -D_UNICODE -I$SRC -I$T"
$X-g++ $F -O1 -isystem "$BUILD/ngx" -c "$T/motion.cpp" -o "$W/motion/mv.o"
$X-g++ $F -O2 -c "$SRC/dlss.cpp" -o "$W/motion/dlss64.o"; $X-g++ $F -O2 -c "$T/stub.cpp" -o "$W/motion/stub.o"
G=$(dirname "$($X-g++ -print-libgcc-file-name)"); R=/usr/$X/lib
ld.lld -m i386pep --subsystem console -Bstatic -o "$W/motion/mv.exe" "$R/crt2.o" "$G/crtbegin.o" -L"$G" -L"$R" -L"$BUILD" \
    "$W/motion/mv.o" "$W/motion/dlss64.o" "$W/motion/stub.o" "$BUILD/rt.o" "$BUILD/ngx/nvsdk_ngx_d.lib" -ld3d11 -ldxgi -ldxguid -lstdc++ -lmingw32 \
    -lgcc -lgcc_eh -lmoldname -lmingwex -lmsvcrt -leh -ladvapi32 -lshell32 -luser32 -lkernel32 "$G/crtend.o"
Y="i686-w64-mingw32-g++ -std=c++17 -O1 -msse2 -mstackrealign -D_WIN32_WINNT=0x0601 -DDM_NO_MAIN -I$SRC -I$T -I$W"
i686-w64-mingw32-gcc -O2 -msse2 -c "$SRC/lean.c" -o "$W/lean.o"
$Y "$T/game.cpp" "$SRC/core.cpp" "$SRC/device.cpp" "$SRC/dlss.cpp" "$W/lean.o" "$BUILD/helper.res" -o "$W/game.exe" -static -ld3d9 -ldxguid -lgdi32 -luser32
$Y "$T/image.cpp" "$SRC/core.cpp" "$SRC/device.cpp" "$SRC/dlss.cpp" "$W/lean.o" "$BUILD/helper.res" -o "$W/image/image.exe" -static -ldxguid -luser32 -Wl,--image-base,0x10000000
for d in $CASES; do cp "$W/game.exe" "$W/$d/"; done
dlaa() { mkdir -p "$W/$1/dlaa"; printf "[DLAA]\r\nMock=1\r\n$2\r\n" > "$W/$1/dlaa/dlaa.ini"; }
dlaa off Preload=0; for d in on onaa bldlaa; do dlaa $d StartOn=1; done
printf '[Display]\r\nBorderless=0\r\n' > "$W/excl/dm.ini"; printf '[Display]\r\nFpsLimit=100\r\n' > "$W/fps/dm.ini"
printf '[Display]\r\nFpsLimit=-5\r\nBorderless=99\r\n' > "$W/none/dm.ini"      # nonsense must be harmless

# WINE_IMAGE=name uses an existing image that has a finished Wine prefix at /wp (the build needs ~6 GB free)
IMG=${WINE_IMAGE:-dlaa-wine}; [ -n "${WINE_IMAGE:-}" ] || docker build -q -t dlaa-wine "$T" >/dev/null
docker run --rm "$IMG" true     # unpacks a fresh image once, not once per test
run() { d=$1; shift; docker run --rm --network none -v "$W/$d:/t" -v "$GAME/Binaries/Win32:/game:ro" -e WINEPREFIX=/wp -e WINEDEBUG=-all -w /t "$IMG" sh -c \
    "timeout 60 xvfb-run -a -s '-screen 0 1280x1024x24' wine $*" > "$W/$d/out.txt" 2>&1 \
    && echo "exit 0" >> "$W/$d/out.txt" || echo "FAIL exit $?" >> "$W/$d/out.txt"; }
run motion mv.exe & run image image.exe & run none game.exe 40 & run off game.exe 40 & run on game.exe 400 & run onaa game.exe 400 aa &
run bl game.exe 150 full & run bldlaa game.exe 400 full & run excl game.exe 40 full excl & run small game.exe 40 full small &
wait; run uncapped game.exe 200 fps=-1; run fps game.exe 300 fps=100          # timing: on their own
bad=0
for d in motion image $CASES; do
    echo "== $d"; grep -v 'X conn' "$W/$d/out.txt" || true
    [ -f "$W/$d/dm.log" ] && sed 's/^/   log: /' "$W/$d/dm.log"
    if grep -q FAIL "$W/$d/out.txt" || ! grep -q PASS "$W/$d/out.txt"; then bad=1; fi
done
[ $bad = 0 ] && echo "ALL PASSED ($W)" || { echo "FAILED ($W)"; exit 1; }
