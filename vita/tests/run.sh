#!/bin/bash
# Builds and runs the portable core tests on the Mac (no VitaSDK needed).
set -euo pipefail
cd "$(dirname "$0")"
OUT=${TMPDIR:-/tmp}/dgr-vita-tests; mkdir -p "$OUT"
FLAGS="-std=c99 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -O2 -Wall -Wextra -Werror -fsanitize=address,undefined"
cc $FLAGS test_crypto.c ../src/core/crypto.c -o "$OUT/test_crypto"
cc $FLAGS test_femme.c ../src/core/text.c -o "$OUT/test_femme"
cc $FLAGS -Iplugin_mock test_plugin.c -o "$OUT/test_plugin"
cc $FLAGS test_finder.c ../src/core/finder.c ../src/core/pair.c ../src/core/crypto.c -o "$OUT/test_finder" &
cc $FLAGS interop.c ../src/core/client.c ../src/core/crypto.c ../src/core/finder.c -lpthread -o "$OUT/interop"
wait $!
"$OUT/test_crypto"
"$OUT/test_femme"
"$OUT/test_plugin"
"$OUT/test_finder"
echo "built $OUT/interop"
