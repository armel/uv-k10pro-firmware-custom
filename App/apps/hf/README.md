# HF (hf)

Overlay app for the UV-K10 Pro: a continuous **AM / USB / LSB / CW receiver on the Si4732**, 150 - 26100 kHz, shown as the frequency only (no band labels).

- **AM**: whole-kHz tuning, the Si4732 AM receiver as shipped.
- **USB / LSB**: Si4732 SSB mode, using the Silicon Labs SSB patch loaded into the chip at startup (see [SSB patch](#ssb-patch)). Fine tuning down to 10 Hz.
- **CW**: SSB mode with a 700 Hz BFO offset and narrow filters, so a zero-beat CW signal is heard as a 700 Hz tone. Aural copy only (see [CW decoder](#cw-decoder-deactivated)).

AM and SSB use the Si4732 AM antenna input (AMI). The app forces the BK4829 VHF LNA off (REG_33 bit 0x04) so the BK front end does not inject into that path, and mutes the BK4829 AF output while the Si4732 plays. REG_33 and the BK4829 AF register are restored on exit. The screen saver is disabled while the app runs.

## Keys

| Key | Action |
|-----|--------|
| `MENU` | cycle the mode: AM -> USB -> LSB -> CW -> AM |
| `UP` / `DOWN` | tune by the step (hold to repeat) |
| `F` | cycle the step |
| `BAND` | cycle the receive bandwidth |
| blue `SIDE3` | cycle the soft mute: off / 10 dB / 20 dB |
| `A/B` | SSB/CW AVC on / off |
| `*` | direct frequency entry in kHz (type, then `*` to validate, `EXIT` to cancel) |
| `SIDE1` / `SIDE2` | seek up / down (live display) |
| `EXIT` / `PTT` | quit (cancels a direct entry first) |

## Step

`F` cycles six step positions. The meaning depends on the mode:

| Position | AM | USB / LSB / CW |
|---------:|----|----------------|
| 1 | 1 kHz | 10 Hz |
| 2 | 5 kHz | 50 Hz |
| 3 | 10 kHz | 100 Hz |
| 4 | 25 kHz | 500 Hz |
| 5 | 50 kHz | 1 kHz |
| 6 | 100 kHz | 5 kHz |

In USB/LSB/CW the fine part of the frequency is the Si4732 BFO; the tuner itself stays on a 1 kHz grid. When the BFO passes a 1 kHz boundary, the 1 kHz part is carried into the tuner and the chip retunes. That retune is muted, so you hear a very short gap at each 1 kHz crossing.

Seek scans 150 - 26100 kHz with a spacing taken from the same step position read in kHz (1 / 5 / 10 / 25 / 50 / 100 kHz), whatever the mode.

## Bandwidth, soft mute, AVC

The second line of the screen shows `BW x.xk SMn AVCn`.

- **Bandwidth** (`BAND`): AM 1.0 / 2.0 / 3.0 / 4.0 kHz, USB/LSB 1.2 / 2.2 / 3.0 kHz, CW 0.5 / 1.0 kHz. 0.5 kHz is the narrowest audio filter the Si4732 SSB mode offers.
- **Soft mute** (blue `SIDE3`): 0 off, 1 = 10 dB, 2 = 20 dB of attenuation on weak, noisy signals.
- **AVC** (`A/B`): the Si4732 SSB automatic volume control. **Off by default.** With AVC on, weak stations come out louder, but every 1 kHz retune makes the volume swell loud and then settle (the AVC reacting to the short retune gap). Turn it on to listen to a weak station, off to tune around. In SSB/CW, switching it causes one short retune, because the chip only applies the SSB mode settings at a tune. In AM the key only stores the preference for SSB/CW: AM has its own AVC, which is always on.

## SSB patch

USB, LSB and CW need the Silicon Labs SSB patch, which is loaded into the Si4732 RAM each time the app enters a sideband mode from AM (an `SSB INIT / LOADING PATCH` screen shows during the load, which takes a moment).

The patch is Silicon Labs proprietary firmware, redistributed by the community through [pu2clr/SI4735](https://github.com/pu2clr/SI4735), and it is **not** covered by the MIT license of the pu2clr library. It is never stored in this repository: `fetch_patch.py` downloads it at build time from a pinned upstream commit and checks its SHA-256, and the generated files are git-ignored. It is included in this app for **non-commercial use only**.

## CW decoder (deactivated)

An on-screen Morse decoder (`leaf_cw.c`: Goertzel tone detector at 700 Hz, adaptive envelope, dit/dah timing) was built and tested on air, then deactivated in 2.1: the CW signals heard on this receiver sit too deep in the noise to be decoded reliably. The Si4732 offers no audio filter below 500 Hz and the receive audio is analog (Si4732 to the audio amplifier), so the MCU cannot filter what it decodes or what you hear.

`leaf_cw.c` stays in the tree but is not built. Restoring it is documented in `build.sh` and `hf_app.h`; note that the patch data leaves follow the code leaves, so `PATCH_FIRST_LEAF_ID` in `gen_assets.py` must go back to 3 at the same time.

## Persistence

The mode, the last frequency, the step position, the bandwidth, the soft mute level and the AVC setting are saved through the config proxy (7 bytes) and restored on the next launch.

## Build

From the repository root, inside the `uvk1-uvk5v3` toolchain image:

```sh
./compile-app.sh hf
```

Output `HF.app` in `build/Apps/`. It is a **paged** app: a resident root (I2C driver, tuning, patch loader, key loop) plus code leaves swapped into a shared overlay window (`leaf_ui.c`: screen, direct entry, bandwidth and soft mute; `leaf_seek.c`: seek). The SSB patch is split between the asset area of the header page and four raw data leaves that the root streams through the same window.

Current footprint (2.6): HF.app 8602 B plus 3834 B of assets. Root 2896 / 2912 B, UI leaf 1182 / 1184 B (window `LEAF_WIN_SIZE` 0x4A0), seek leaf 416 B. Both the root and the UI leaf are full: a new feature needs space freed first.

---

Copyright 2026 Johan Denoyer (F4WAT) - https://github.com/jdenoy
Derived in part from F4WAT's si4732test and Armel F4HWN's UV-K10 overlay framework. Licensed under the Apache License, Version 2.0. The Si4732 SSB patch is not part of this license (see [SSB patch](#ssb-patch)).
