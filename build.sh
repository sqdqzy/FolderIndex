#!/bin/bash
# Build FolderIndex (64-bit) with w64devkit (x86_64-w64-mingw32-gcc)
set -e
cd "$(dirname "$0")"

DEVKIT="${W64DEVKIT:-/d/DevTools/w64devkit}"
CC="$DEVKIT/bin/gcc.exe"
RC="$DEVKIT/bin/windres.exe"
OUT="${1:-FolderIndex.exe}"

if [ ! -x "$CC" ]; then echo "gcc not found: $CC"; exit 1; fi

CFLAGS="-O2 -Wall -Wextra -Wno-unused-parameter -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0601 -finput-charset=UTF-8"
LIBS="-mwindows -static -lcomctl32 -lole32 -luuid -lshell32 -lgdi32 -luser32 -ladvapi32"
SRC="src/main.c src/ui.c src/tree.c src/scan.c src/search.c src/fileops.c src/util.c"

mkdir -p build
"$RC" -I res res/app.rc -O coff -o build/app.res
"$CC" $CFLAGS -Isrc $SRC build/app.res -o "$OUT" $LIBS
echo "built $OUT"
"$CC" -dumpmachine
ls -la "$OUT"
