#!/usr/bin/env bash
# Copyright 2026 Johan Denoyer (F4WAT) - https://github.com/jdenoy
# Build the HF overlay app blob (.app) as a PAGED big-slot app: a resident root
# plus a code leaf (leaf_ui) and the Si4732 SSB patch, split into the asset area
# and raw data leaves. Invoked by ../../../compile-app.sh inside the
# uvk1-uvk5v3 Docker image, from this dir.
set -euo pipefail

APP="$(basename "$PWD")"            # hf
APP_NAME="HF"                       # launcher label (baked into the 64-byte header)
APP_VER="2.25"                      # bumped: fine tuning in USB/LSB/CW was backwards (BFO sign). Prev 2.23: CW decoder in USB and LSB too, CW bandwidths 2.2 and 3.0 kHz, CW pitch 700 or 950 Hz (1). Prev 2.22: no click on a key either, every screen goes out byte by byte. Prev 2.21: no more ticks, the meter and the CW decoder send the screen byte by byte (lcd_feed). Prev 2.20: CW decoder finds the tone by itself (450 to 1000 Hz), tuning dot. Prev 2.19: CW decoder is back (4, leaf_cw + leaf_cwui + cw_core.h, rewritten); start-up screens moved to leaf_cal; patch data leaves start at id 9. Prev 2.18: 2/5/8 named attenuator (help). Prev 2.17: RIGHT increases, LEFT decreases (tuning, scope, calibration, help pages). Prev 2.16: scope arrow has a dotted line down to the signal. Prev 2.15: RF gain (2/5/8), band scope (7, leaf_scope), config moved to leaf_tune; patch data leaves start at id 7. Prev 2.14: memories and presets (VM, leaf_list + leaf_mem), band jump (SIDE1/SIDE2) and calibration (9, leaf_cal); tuning step moved out of the root (leaf_tune); BFO window 14 kHz (room for the calibration); patch data leaves start at id 6; the log takes 2 sectors. Prev 2.13: S-meter calibrated to antenna level: RSSI minus 49 dB (HF_RSSI_OFS, the RF gain ahead of the Si4732, measured with a tinySA: -73 dBm reads 83 dBuV, flat 3.5-14.2 MHz); bar and dBuV figure now show the level at the antenna. Prev 2.12: a retune lands the BFO 10 kHz on the far side (BFO_LAND) instead of near 0: ~25 kHz to the next retune going on in the same direction, 5 kHz turning back. Prev 2.11: SSB/CW BFO window fixed at +/-15 kHz (BFO_WIN): the VFO retunes, and the AVC swells, only every ~15 kHz of tuning (W15 H0 chosen on air from the 2.10 diag); diag keys 8/9 removed; AVC on by default again (saved setting still wins). Prev 2.10: DIAG for the SSB AVC swell. Key 9 cycles the BFO window before a VFO retune (1/2/4/8/15 kHz, 1 = old behaviour; a retune recenters the BFO), key 8 cycles a mute hold after each retune (0/100/250/500 ms). Shown on the RSSI line as W.. H.. Not saved. Prev 2.9: seek removed (SIDE1/SIDE2 keys, leaf_seek.c, the AM seek properties 0x3400-0x3402, its help lines); leaf_ctl is now leaf 1 and the patch data leaves start at id 2. Prev 2.8: key 0 now cycles the mode (AM/USB/LSB/CW); MENU opens numbered help pages listing every key (text in the assets, MENU/UP next, DOWN back, EXIT closes). Prev 2.7: new screen (layout "A"): big-digit VFO like the main screen with the stepped digit underlined, mode chip + band name in the status bar, S-meter + RSSI/SNR from AM_RSQ_STATUS, BW/SM/AVC chips. BW/SM/AVC apply and direct entry moved to a new code leaf (leaf_ctl, id 2) to free the UI leaf; patch data leaves now start at id 3; band table in the assets. Prev 2.6: SSB/CW AVC off by default (it caused the swell on each 1 kHz retune, isolated on air in 2.5), switchable with the A/B key (AVC0/AVC1 on screen, saved in config). 2.4's AGC freeze removed (no effect, shorter retune mute). Prev 2.5: diagnostic, AVC forced off. 2.4: freeze the RF/IF AGC across each 1 kHz step retune to kill the volume swell (2.3's AVC max-gain clamp did nothing, so it is the AGC, not the audio AVC). Read AGC index (cmd 0x47), override-disable at that index (cmd 0x48, AGCDIS=1) before tune, re-enable (0x48 AGCDIS=0) after. Prev 2.3: AVC max-gain clamp (ineffective). 2.2: fix SSB patch-load crash introduced by 2.1. Dropping the CW code leaf renumbered the patch data leaves, so PATCH_FIRST_LEAF_ID must be 2 (two code leaves UI/SEEK), not 3; the loader was reading the wrong leaves and feeding the Si4732 a corrupt patch. Prev 2.1: CW Morse decoder DEACTIVATED (received signals sit too deep in the Si4732 noise floor to decode reliably; 500 Hz filter floor + analog audio path is the ceiling). CW stays a selectable mode for aural copy via the 700 Hz BFO and now shows the normal freq/BW/SM screen (hf_draw). leaf_cw.c kept in the tree, unbuilt. Prev 2.0: CW capture duty-cycle fix (redraw on new char only). 1.9: fix CW screen flashing the AM/SSB layout under it on each key (uidraw gate: key handlers skip hf_draw in CW). 1.8: CW screen shows STEP/BW/SM + decode text; CW decoder envelope debounce. 1.7: CW tuning bar + screen saver disabled. 1.6: RX bandwidth (BAND) + soft mute (blue SIDE3). 1.5: CW Morse decoder; FM removed
APP_API_MIN=5                       # paged app + leaf_load is an API 5 feature
APP_VMA=${APP_VMA:-0x20000280}      # pinned overlay VMA (Core/py32f071xb.ld)
LEAF_WIN_SIZE=0x4B0                 # 1200 B window (2.10: UI leaf 1185 B with the +/-15 kHz BFO display). Root cap = 4096 - window = 2896 B. Smaller window => larger resident root.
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
                 "$CC" $CFLAGS -c leaf_ctl.c -o leaf1.o
                 "$CC" $CFLAGS -c leaf_list.c -o leaf2.o
                 "$CC" $CFLAGS -c leaf_mem.c -o leaf3.o
                 "$CC" $CFLAGS -c leaf_tune.c -o leaf4.o
                 "$CC" $CFLAGS -c leaf_cal.c -o leaf5.o
                 "$CC" $CFLAGS -c leaf_scope.c -o leaf6.o
                 "$CC" $CFLAGS -c leaf_cw.c -o leaf7.o
                 "$CC" $CFLAGS -c leaf_cwui.c -o leaf8.o
                 "$CC" $CFLAGS -c leaf_cwdraw.c -o leaf9.o
step 3 link    ; "$CC" $CFLAGS $LDFLAGS "${APP}_root.o" leaf0.o leaf1.o leaf2.o leaf3.o leaf4.o leaf5.o leaf6.o leaf7.o leaf8.o leaf9.o -lgcc -o "${APP}.elf"
step 4 objcopy ; "$OBJCOPY" -O binary -j .app "${APP}.elf" "${APP}.bin"
                 "$OBJCOPY" -O binary -j .leaf0 "${APP}.elf" "leaf0.bin"      # UI,   leaf id 0
                 "$OBJCOPY" -O binary -j .leaf1 "${APP}.elf" "leaf1.bin"      # CTL,  leaf id 1
                 "$OBJCOPY" -O binary -j .leaf2 "${APP}.elf" "leaf2.bin"      # LIST, leaf id 2
                 "$OBJCOPY" -O binary -j .leaf3 "${APP}.elf" "leaf3.bin"      # MEM,  leaf id 3
                 "$OBJCOPY" -O binary -j .leaf4 "${APP}.elf" "leaf4.bin"      # TUNE, leaf id 4
                 "$OBJCOPY" -O binary -j .leaf5 "${APP}.elf" "leaf5.bin"      # CAL,  leaf id 5
                 "$OBJCOPY" -O binary -j .leaf6 "${APP}.elf" "leaf6.bin"      # SCOPE, leaf id 6
                 "$OBJCOPY" -O binary -j .leaf7 "${APP}.elf" "leaf7.bin"      # CW,   leaf id 7
                 "$OBJCOPY" -O binary -j .leaf8 "${APP}.elf" "leaf8.bin"      # CWUI, leaf id 8
                 "$OBJCOPY" -O binary -j .leaf9 "${APP}.elf" "leaf9.bin"      # CWDRAW, leaf id 9
                 leaves=(--leaf "leaf0.bin" --leaf "leaf1.bin" --leaf "leaf2.bin" --leaf "leaf3.bin" --leaf "leaf4.bin" --leaf "leaf5.bin" --leaf "leaf6.bin" --leaf "leaf7.bin" --leaf "leaf8.bin" --leaf "leaf9.bin"); pleaves=(); i=0
                 while [ -f "patch_leaf${i}.bin" ]; do                        # patch data leaves, id 10..N
                   leaves+=(--leaf "patch_leaf${i}.bin"); pleaves+=("patch_leaf${i}.bin"); i=$((i + 1))
                 done
step 5 pack    ; python3 ../pack_app.py "${APP}.bin" "${OUT}.app" \
                   --name "$APP_NAME" --ver "$APP_VER" --api-min "$APP_API_MIN" --vma "${APP_VMA}" \
                   --win-size "$LEAF_WIN_SIZE" --log-sectors 2 \
                   --assets "${APP}_assets.bin" "${leaves[@]}" >/dev/null
trap - ERR

# Its size class, root and largest leaf (app_report.sh).
. ../app_report.sh
app_report "$APP_NAME" "${OUT}.app" "${APP}.bin"

