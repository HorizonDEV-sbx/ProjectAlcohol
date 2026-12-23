#!/bin/bash
# Makes "build/DGR Stream.exe" on a Mac. First time: brew install mingw-w64 nasm, then ./deps.sh
set -euo pipefail
cd "$(dirname "$0")"
LIB=${DGR_LIBS:-$HOME/Library/Caches/dgr-windows}/lib; T=x86_64-w64-mingw32; O=build/obj; mkdir -p $O
CORE=../vita/src/core; COMMON="-O2 -Wall -Wextra -DUNICODE -D_UNICODE -I$CORE"
[ -f build/app.ico ] || python3 icon.py ../host/build/AppIcon.iconset build/app.ico
P=()
for f in common server steam capture sound control router encode main; do $T-g++ -std=c++17 $COMMON -I"$LIB/include" -c src/$f.cpp -o $O/$f.o & P+=($!); done
for f in crypto finder pair; do $T-gcc -std=c99 -D_DEFAULT_SOURCE $COMMON -c $CORE/$f.c -o $O/$f.o & P+=($!); done
(cd src && $T-windres -c 65001 -I ../build app.rc ../$O/res.o) & P+=($!)
for p in "${P[@]}"; do wait $p; done
$T-g++ -municode -mwindows -static -s $O/*.o -L"$LIB/lib" -lx264 -lopus -lws2_32 -lbcrypt -ld3d11 -ldxgi -ldwmapi -lole32 -loleaut32 -lruntimeobject -lgdi32 -lcomctl32 -lshell32 -luuid -lwinmm -ladvapi32 -o "build/DGR Stream.exe"
ls -l "build/DGR Stream.exe"
