#!/bin/bash
# Downloads and builds the two libraries used by the Windows program: x264 (video) and Opus (sound). Needs: brew install mingw-w64 nasm
# Works in a folder without spaces in its name, because the libraries' scripts do not accept them.
set -euo pipefail
OUT=${1:-$HOME/Library/Caches/dgr-windows}; mkdir -p "$OUT"; cd "$OUT"
HOST=x86_64-w64-mingw32; JOBS=$(( $(sysctl -n hw.ncpu) / 2 ))
if [ ! -d x264 ]; then git clone -q https://code.videolan.org/videolan/x264.git; git -C x264 checkout -q b35605ace3ddf7c1a5d67a2eb553f034aef41d55; fi
if [ ! -d opus-1.6.1 ]; then
    curl -sSfLO https://ftp.osuosl.org/pub/xiph/releases/opus/opus-1.6.1.tar.gz
    echo "6ffcb593207be92584df15b32466ed64bbec99109f007c82205f0194572411a1  opus-1.6.1.tar.gz" | shasum -a 256 -c -
    tar xzf opus-1.6.1.tar.gz
fi
build_x264() { cd x264; ./configure --host=$HOST --cross-prefix=$HOST- --prefix="$OUT/lib" --enable-static --disable-cli --disable-opencl --bit-depth=8 --chroma-format=420 >/dev/null; make -j$JOBS >/dev/null; make install >/dev/null; }
build_opus() { cd opus-1.6.1; ./configure --host=$HOST --prefix="$OUT/lib" --disable-shared --enable-static --disable-doc --disable-extra-programs CFLAGS="-O2 -D_FORTIFY_SOURCE=0" >/dev/null; make -j$JOBS >/dev/null; make install >/dev/null; }
[ -f lib/lib/libx264.a ] || (build_x264) & A=$!
[ -f lib/lib/libopus.a ] || (build_opus) & B=$!
wait $A; wait $B
ls lib/lib/*.a
