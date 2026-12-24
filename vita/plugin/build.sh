#!/bin/bash
# Makes build/plugin/dgr_femme.suprx, the optional plugin that shows the messages of Femme.
set -euo pipefail
cd "$(dirname "$0")"
export VITASDK=${VITASDK:-$HOME/vitasdk}; BIN=$VITASDK/bin; OUT=../build/plugin; mkdir -p "$OUT"
rm -rf "$OUT/taihen"; "$BIN/vita-libs-gen" taihen.yml "$OUT/taihen" > /dev/null
PATH=$BIN:$PATH make -s -C "$OUT/taihen" > /dev/null
"$BIN/arm-vita-eabi-gcc" -std=gnu11 -Os -Wall -Wextra -mthumb -ffreestanding -fno-builtin -fno-tree-loop-distribute-patterns -nostdlib -Wl,-q \
    main.c -o "$OUT/femme.elf" -lSceIofilemgr_stub_weak -lSceKernelThreadMgr_stub -lSceLibKernel_stub -lSceRtc_stub_weak -lSceSysmodule_stub_weak -lSceKernelModulemgr_stub_weak \
    -lSceNotificationUtil_stub_weak -L"$OUT/taihen" -ltaihen_stub_weak -lgcc
"$BIN/vita-elf-create" -e exports.yml "$OUT/femme.elf" "$OUT/femme.velf" > /dev/null
"$BIN/vita-make-fself" -c "$OUT/femme.velf" "$OUT/dgr_femme.suprx" > /dev/null
ls -l "$OUT/dgr_femme.suprx"
