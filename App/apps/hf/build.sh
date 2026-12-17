#!/usr/bin/env bash
# Copyright 2026 Johan Denoyer (F4WAT) - https://github.com/jdenoy
# Build the HF overlay app blob (.app) as a PAGED big-slot app: a resident root
# plus a code leaf (leaf_ui) and the Si4732 SSB patch, split into the asset area
# and raw data leaves. Invoked by ../../../compile-app.sh inside the
# uvk1-uvk5v3 Docker image, from this dir.
set -euo pipefail

APP="$(basename "$PWD")"            # hf
APP_NAME="HF"                       # launcher label (baked into the 64-byte header)
APP_VER="1.5"                       # bumped: CW Morse decoder (Goertzel 700 Hz -> envelope -> adaptive timing -> text); FM removed (HF-only: AM/USB/LSB/CW)
APP_API_MIN=5                       # paged app + leaf_load is an API 5 feature
APP_VMA=${APP_VMA:-0x20000280}      # pinned overlay VMA (Core/py32f071xb.ld)
LEAF_WIN_SIZE=0x488                 # 1160 B window; fits the CW decoder leaf (largest, 1140 B) + patch leaves. Smaller window => larger resident root
export HF_LEAF_WIN="$LEAF_WIN_SIZE" # gen_assets.py sizes the patch data leaves to this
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

step 0 patch   ; [ -f patch_ssb_content.bin ] || python3 ./fetch_patch.py patch_ssb_generated.h
step 1 assets  ; python3 ./gen_assets.py "${APP}_assets.bin" "${APP}_assets.h"
step 2 compile ; "$CC" $CFLAGS -c "${APP}_app.c" -o "${APP}_root.o"
                 "$CC" $CFLAGS -c leaf_ui.c -o leaf0.o
                 "$CC" $CFLAGS -c leaf_seek.c -o leaf1.o
                 "$CC" $CFLAGS -c leaf_cw.c -o leaf2.o
step 3 link    ; "$CC" $CFLAGS $LDFLAGS "${APP}_root.o" leaf0.o leaf1.o leaf2.o -lgcc -o "${APP}.elf"
step 4 objcopy ; "$OBJCOPY" -O binary -j .app "${APP}.elf" "${APP}.bin"
                 "$OBJCOPY" -O binary -j .leaf0 "${APP}.elf" "leaf0.bin"      # UI,   leaf id 0
                 "$OBJCOPY" -O binary -j .leaf1 "${APP}.elf" "leaf1.bin"      # SEEK, leaf id 1
                 "$OBJCOPY" -O binary -j .leaf2 "${APP}.elf" "leaf2.bin"      # CW,   leaf id 2
                 leaves=(--leaf "leaf0.bin" --leaf "leaf1.bin" --leaf "leaf2.bin"); pleaves=(); i=0
                 while [ -f "patch_leaf${i}.bin" ]; do                        # patch data leaves, id 3..N
                   leaves+=(--leaf "patch_leaf${i}.bin"); pleaves+=("patch_leaf${i}.bin"); i=$((i + 1))
                 done
step 5 pack    ; python3 ../pack_app.py "${APP}.bin" "${OUT}.app" \
                   --name "$APP_NAME" --ver "$APP_VER" --api-min "$APP_API_MIN" --vma "${APP_VMA}" \
                   --win-size "$LEAF_WIN_SIZE" --screensaver \
                   --assets "${APP}_assets.bin" "${leaves[@]}" >/dev/null
trap - ERR

# Its size class, root and largest leaf (app_report.sh).
. ../app_report.sh
app_report "$APP_NAME" "${OUT}.app" "${APP}.bin"

