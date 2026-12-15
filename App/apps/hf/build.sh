#!/usr/bin/env bash
# Copyright 2026 Johan Denoyer (F4WAT) - https://github.com/jdenoy
# Build the HF overlay app blob (.app) as a PAGED big-slot app: a resident root
# plus one leaf (leaf_ui) swapped into the overlay window. Invoked by
# ../../../compile-app.sh inside the uvk1-uvk5v3 Docker image, from this dir.
set -euo pipefail

APP="$(basename "$PWD")"            # hf
APP_NAME="HF"                       # launcher label (baked into the 64-byte header)
APP_VER="0.2"                       # bumped: paged conversion (iso-behaviour)
APP_API_MIN=5                       # paged app is an API 5 feature
APP_VMA=${APP_VMA:-0x20000280}      # pinned overlay VMA (Core/py32f071xb.ld)
LEAF_WIN_SIZE=0x500                 # 1280 B leaf window; root budget = 4096 - this (2816 B)
NLEAF=1
LEAF_NAMES="ui"                     # leaf order (LEAF_UI)
OUT="${APP_NAME// /}";OUT="${OUT//\//}"

CC=/opt/toolchain/bin/arm-none-eabi-gcc
OBJCOPY=/opt/toolchain/bin/arm-none-eabi-objcopy
command -v arm-none-eabi-gcc >/dev/null 2>&1 && { CC=arm-none-eabi-gcc; OBJCOPY=arm-none-eabi-objcopy; }

CFLAGS="-mcpu=cortex-m0plus -mthumb -Oz -fno-jump-tables -std=gnu11 -ffreestanding -fno-builtin -fno-common \
  -fomit-frame-pointer -ffunction-sections -fdata-sections -Wall -Wextra"
LDFLAGS="-nostdlib -nostartfiles -T app.ld -Wl,--defsym,APP_VMA=${APP_VMA} \
  -Wl,--defsym,LEAF_WIN_SIZE=${LEAF_WIN_SIZE} -Wl,--gc-sections -Wl,-Map=${APP}.map \
  -Wl,--build-id=none -Wl,--no-warn-rwx-segments"

rm -f ./*.app ./*.elf ./*.bin ./*.o

step() { printf '\r  🔨 %-13s [%d/5] %-8s' "$APP_NAME" "$1" "$2"; }
trap 'printf "\r  ❌ %-13s build failed            \n" "$APP_NAME"' ERR

step 1 assets  ; python3 ./gen_assets.py "${APP}_assets.bin" "${APP}_assets.h"
step 2 compile ; "$CC" $CFLAGS -c "${APP}_app.c" -o "${APP}_root.o"
                 "$CC" $CFLAGS -c leaf_ui.c -o leaf0.o
step 3 link    ; "$CC" $CFLAGS $LDFLAGS "${APP}_root.o" leaf0.o -lgcc -o "${APP}.elf"
step 4 objcopy ; "$OBJCOPY" -O binary -j .app "${APP}.elf" "${APP}.bin"
                 leaves=()
                 for ((i = 0; i < NLEAF; i++)); do
                   "$OBJCOPY" -O binary -j ".leaf${i}" "${APP}.elf" "leaf${i}.bin"
                   leaves+=(--leaf "leaf${i}.bin")
                 done
step 5 pack    ; python3 ../pack_app.py "${APP}.bin" "${OUT}.app" \
                   --name "$APP_NAME" --ver "$APP_VER" --api-min "$APP_API_MIN" --vma "${APP_VMA}" \
                   --win-size "$LEAF_WIN_SIZE" --screensaver --big-slot \
                   --assets "${APP}_assets.bin" "${leaves[@]}" >/dev/null
trap - ERR

ROOT=$(wc -c < "${APP}.bin")
CODE=$(od -An -tu4 -j8 -N4 "${OUT}.app" | tr -d ' ')   # app_header_t.code_size
WIN=$((LEAF_WIN_SIZE)); BIG=0
for ((i = 0; i < NLEAF; i++)); do
  size=$(wc -c < "leaf$i.bin"); [ "$size" -gt "$BIG" ] && BIG=$size
done
if [ "$ROOT" -gt "$((4096 - WIN))" ]; then
  printf '\r  🚨 %-13s ROOT %d B OVERFLOWS budget %d B\n' "$APP_NAME" "$ROOT" "$((4096 - WIN))"; exit 1
fi
if [ "$CODE" -gt 12288 ]; then
  printf '\r  🚨 %-13s CODE %d B OVERFLOWS 12 KiB\n' "$APP_NAME" "$CODE"; exit 1
fi
printf '\r  ✅ %-13s %5d B  (%3d%% of 12 KiB)  ->  %s.app   (big slot · paged · root %d/%d B · %d leaf, largest %d/%d B)\n' \
       "$APP_NAME" "$CODE" "$(( CODE * 100 / 12288 ))" "$OUT" \
       "$ROOT" "$((4096 - WIN))" "$NLEAF" "$BIG" "$WIN"
