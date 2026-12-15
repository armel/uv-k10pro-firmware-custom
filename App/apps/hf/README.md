# HF (hf)

Standalone big-slot overlay app for the UV-K10 Pro: a continuous **FM / AM receiver on the Si4732 alone** (never the BK1080), covering the whole range the chip tunes.

- **FM**: 64.00 - 108.00 MHz, continuous (no broadcast sub-bands). RDS RadioText shown.
- **AM**: 150 - 26100 kHz, continuous, shown as the frequency only (no LW / MW / SW labels).

FM via the Si4732 is only possible because its FMI pin (pin 6), left unwired by Quansheng, is hand-wired to the BK1080 FMIN node (C248 / Q14, the VHF preamp). So in FM the app enables the BK4829 VHF LNA (REG_33 bit 0x04); AM uses its own antenna path (AMI). The BK4829 AF output and REG_33 are restored on exit.

## Step

The tuning and seek step is chosen in kHz with `F` and remembered across restarts: **1 / 5 / 10 / 25 / 50 / 100 kHz**. In AM it is applied as-is. The Si4732 FM tuner has a 10 kHz grain, so in FM the value is rounded to the nearest 10 kHz (minimum 10):

| Step (kHz) | AM | FM (10 kHz grain) |
|-----------:|-----|-------------------|
| 1 | 1 kHz | 10 kHz |
| 5 | 5 kHz | 10 kHz |
| 10 | 10 kHz | 10 kHz |
| 25 | 25 kHz | 30 kHz |
| 50 | 50 kHz | 50 kHz |
| 100 | 100 kHz | 100 kHz |

The active step is shown as `STEP n kHz` (the value actually applied). Seek uses the same spacing.

## Keys

| Key | Action |
|-----|--------|
| `MENU` | AM <-> FM |
| `UP` / `DOWN` | tune by the step |
| `F` | cycle the step |
| `*` | direct frequency entry in kHz (type, then `*` or `MENU` to validate; the band is picked from the value) |
| `SIDE1` / `SIDE2` | seek up / down (live, wraps in the band) |
| `EXIT` / `PTT` | quit (cancels a direct entry first) |

Direct entry picks the band automatically: 64000-108000 kHz goes to FM, 150-26100 kHz to AM.

## Persistence

The last AM and FM frequency, the current mode and the step index are saved through the config proxy (6 bytes) and restored on the next launch.

## Build

From the repository root, inside the `uvk1-uvk5v3` toolchain image:

```sh
./compile-app.sh hf
```

Output `HF.app` in `build/Apps/`. It is a **non-paged big-slot** app: a single blob that runs in the 4 KiB overlay, installed into a big slot (so a `rec_log` area is available for later growth).

Current footprint: 3880 B of 4096 (95 %, 216 B free), no assets.

Possible later, only if space allows (currently ~216 B free, so not yet): amateur-band presets for all ITU regions (jump to the band edges of 160 / 80 / 60 / 40 / 30 / 20 / 17 / 15 / 12 / 10 m within the AM/SSB coverage). This needs either tightening or a paged split first. The overlay is nearly full, so a further feature will need either tightening or a paged split (see the broadcastradio app for the paged pattern).

---

Copyright 2026 Johan Denoyer (F4WAT) - https://github.com/jdenoy
Derived in part from F4WAT's si4732test and Armel F4HWN's UV-K10 overlay framework. Licensed under the Apache License, Version 2.0.
