#!/bin/sh
# Builds the mod and runs it under Wine in Docker: a fake game and the real exe's bytes.
# usage: run_tests.sh <Dishonored folder> [work dir]
# Cannot cover: the real game, which needs Windows.
set -eu
T=$(cd "$(dirname "$0")" && pwd); SRC=$(cd "$T/../src" && pwd); GAME=$(cd "$1" && pwd); W=${2:-$(mktemp -d)}
CASES="none bl excl small fps uncapped tex"
mkdir -p "$W/out" "$W/image"; for d in $CASES; do rm -rf "$W/$d"; mkdir -p "$W/$d"; done; W=$(cd "$W" && pwd)
export BUILD="$W/build"; sh "$SRC/build.sh" "$W/out"

Y="i686-w64-mingw32-g++ -std=c++17 -O1 -msse2 -mstackrealign -D_WIN32_WINNT=0x0601 -DDM_NO_MAIN -I$SRC -I$T"
i686-w64-mingw32-gcc -O2 -msse2 -c "$SRC/lean.c" -o "$W/lean.o"
$Y "$T/game.cpp" "$SRC/core.cpp" "$SRC/device.cpp" "$SRC/mantle.cpp" "$SRC/menu.cpp" "$SRC/textures.cpp" "$W/lean.o" -o "$W/game.exe" -static -ld3d9 -ldxguid -lgdi32 -luser32 & G=$!
$Y "$T/image.cpp" "$SRC/core.cpp" "$SRC/device.cpp" "$SRC/mantle.cpp" "$SRC/menu.cpp" "$SRC/textures.cpp" "$W/lean.o" -o "$W/image/image.exe" -static -ldxguid -luser32 -Wl,--image-base,0x10000000; wait $G
for d in $CASES; do cp "$W/game.exe" "$W/$d/"; done
printf '[Display]\r\nBorderless=0\r\n' > "$W/excl/dm.ini"; printf '[Display]\r\nFpsLimit=100\r\n' > "$W/fps/dm.ini"
printf '[Display]\r\nFpsLimit=-5\r\nBorderless=99\r\n' > "$W/none/dm.ini"      # nonsense must be harmless

# WINE_IMAGE=name uses an existing image that has a finished Wine prefix at /wp (the build needs ~6 GB free)
IMG=${WINE_IMAGE:-dm-wine}; [ -n "${WINE_IMAGE:-}" ] || docker build -q -t dm-wine "$T" >/dev/null
docker run --rm "$IMG" true     # unpacks a fresh image once, not once per test
run() { d=$1; shift; docker run --rm --network none -v "$W/$d:/t" -v "$GAME/Binaries/Win32:/game:ro" -e WINEPREFIX=/wp -e WINEDEBUG=-all -w /t "$IMG" sh -c \
    "timeout 60 xvfb-run -a -s '-screen 0 1280x1024x24' wine $*" > "$W/$d/out.txt" 2>&1 \
    && echo "exit 0" >> "$W/$d/out.txt" || echo "FAIL exit $?" >> "$W/$d/out.txt"; }
run image image.exe & run tex game.exe 40 tex & run none game.exe 40 &
run bl game.exe 150 full & run excl game.exe 40 full excl & run small game.exe 40 full small &
wait; run uncapped game.exe 200 fps=-1; run fps game.exe 300 fps=100          # timing: on their own
bad=0
for d in image $CASES; do
    echo "== $d"; grep -v 'X conn' "$W/$d/out.txt" || true
    [ -f "$W/$d/dm.log" ] && sed 's/^/   log: /' "$W/$d/dm.log"
    if grep -q FAIL "$W/$d/out.txt" || ! grep -q PASS "$W/$d/out.txt"; then bad=1; fi
done
[ $bad = 0 ] && echo "ALL PASSED ($W)" || { echo "FAILED ($W)"; exit 1; }
