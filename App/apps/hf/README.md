# HF (hf)

Overlay app for the UV-K10 Pro: a continuous **AM / USB / LSB / CW receiver on the Si4732**, 150 - 26100 kHz.

- **AM**: whole-kHz tuning, the Si4732 AM receiver as shipped.
- **USB / LSB**: Si4732 SSB mode, using the Silicon Labs SSB patch loaded into the chip at startup (see [SSB patch](#ssb-patch)). Fine tuning down to 10 Hz.
- **CW**: SSB mode with a 700 or 950 Hz BFO offset (`1`) and narrow filters, so a CW signal on the frequency shown is heard at that pitch. The app can also decode it (see [CW decoder](#cw-decoder-4)).

AM and SSB use the Si4732 AM antenna input (AMI). The app forces the BK4829 VHF LNA off (REG_33 bit 0x04) so the BK front end does not inject into that path, and mutes the BK4829 AF output while the Si4732 plays. REG_33 and the BK4829 AF register are restored on exit. The screen saver is disabled while the app runs.

## Screen

```
HF [USB] 40m HAM            battery
     7.074 00  MHz          frequency, the stepped digit underlined
S ||||||||||||.........     S-meter
     5   7   9   +20
 22 dBuV   SNR  9 dB        signal level and signal-to-noise ratio
[BW 2.2k] [SM1] [AVC1]  STEP 1k
```

- **Status bar**: the mode (inverted), then the name of the band you are in when there is one: amateur bands (IARU Region 1) as `40m HAM`, broadcast bands as `41m BC`, `MW BC`, `LW BC`. Outside a listed band it stays empty.
- **Frequency**: in MHz, in the big digits of the radio's main screen. In USB/LSB/CW the two small digits after the kHz are the hundreds and tens of Hz; AM shows whole kHz. The digit that `LEFT`/`RIGHT` changes is underlined (for the 5 / 25 / 50 / 500 steps, the digit they act on).
- **S-meter**: the Si4732 RSSI, read every 300 ms. S9 = 34 dBuV (50 uV), 6 dB per S unit below, then the bar continues past +20 dB. The line below gives the level in dBuV and the SNR in dB. On the K10 the Si4732 sees the signal after the radio's own RF gain, so 49 dB is subtracted (`HF_RSSI_OFS` in `leaf_ctl.c`) to show the level at the antenna. That offset was measured with a tinySA: -73 dBm injected at the antenna reads 83 dBuV at the chip, flat from 3.5 to 14.2 MHz. The chip reading saturates at 99 dBuV, so the meter tops out near S9+16. The SNR is capped around 25 dB by the chip.
- **Bottom line**: bandwidth, soft mute and (USB/LSB/CW) AVC. A setting is shown inverted when it is active, plain when it is off. The current step is on the right.

## Keys

| Key | Action |
|-----|--------|
| `0` | cycle the mode: AM -> USB -> LSB -> CW -> AM |
| `MENU` | help: numbered pages listing every key (`MENU`/`RIGHT` next page, `LEFT` previous, `EXIT` closes; `MENU` on the last page closes too) |
| `LEFT` / `RIGHT` | tune down / up by the step (hold to repeat) |
| `F` | cycle the step |
| `BAND` | cycle the receive bandwidth |
| blue `SIDE3` | cycle the soft mute: off / 10 dB / 20 dB |
| `A/B` | SSB/CW AVC on / off |
| `SIDE1` / `SIDE2` | next band up / down (see [Band jump](#band-jump-side1-side2)) |
| `VM` | memories, `VM` again for the presets (see [Memories and presets](#memories-and-presets-vm)) |
| `2` / `5` / `8` | attenuator: less / automatic / more (see [Attenuator](#attenuator-2-5-8)) |
| `1` | in CW: pitch of the stations, 700 or 950 Hz |
| `4` | in USB, LSB and CW: Morse decoder (see [CW decoder](#cw-decoder-4)) |
| `7` | band scope (see [Band scope](#band-scope-7)) |
| `9` | calibrate the frequency (see [Calibration](#calibration-9)) |
| `*` | direct frequency entry in kHz (type, then `*` to validate, `EXIT` to cancel) |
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

In USB/LSB/CW the fine part of the frequency is the Si4732 BFO; the tuner itself stays on a 1 kHz grid. The BFO covers up to 13.8 kHz either side of the tuner before whole kHz are carried into it and the chip retunes. The retune places the BFO about 10 kHz on the other side, so after it you can keep tuning about 24 kHz in the same direction, or turn back about 4 kHz, before the next one. The retune itself is muted: you hear a very short gap, then, with AVC on, a brief swell (see [AVC](#avc-ab)).

## Band jump (`SIDE1`, `SIDE2`)

In AM the keys go through the broadcast bands, in USB/LSB/CW through the amateur bands, so a jump never reloads the SSB patch. After the last band comes the first.

- **AM**: the first channel of the band.
- **USB / LSB**: a frequency in the voice part of the band. The sideband follows the usual practice: LSB below 10 MHz, USB above and on 60 m. The 30 m band has no voice part: 10136 kHz, USB.
- **CW**: 10 kHz above the bottom of the band.

## Memories and presets (`VM`)

`VM` opens the 40 memories, `VM` again the presets. The receiver keeps playing.

| Key | Memories | Presets |
|-----|----------|---------|
| `LEFT` / `RIGHT` | move (hold to repeat) | same |
| `MENU` | tune to it and close | same |
| `F` | save the current station here; a used memory asks for `F` again | |
| `*` | delete, asks for `*` again | |
| `VM` | go to the presets | back to the memories |
| `EXIT` / `PTT` | close | same |

A memory holds the frequency (to 10 Hz), the mode, the bandwidth and the step.

**Updating or reinstalling the app erases the memories**: the firmware clears an app's storage when it installs it. Write down the ones you want to keep first.

The presets are fixed (`PRESETS` in `gen_assets.py`): the IARU emergency centres of activity (80 m and 40 m are those of Region 1), the maritime voice distress channels, the aeronautical search and rescue frequencies, VOLMET aviation weather (Shannon and RAF), and the RWM and WWV time signals.

## Calibration (`9`)

Corrects the error of the Si4732's crystal in USB/LSB/CW. AM is not affected: it is tuned by whole kHz.

1. In AM, tune to a strong broadcast station, preferably above 9 MHz: the higher the frequency, the finer the correction. Broadcast stations are exactly on a whole kHz.
2. Press `9`. The app goes to USB on the nearest whole kHz.
3. Press `0` to switch between USB and LSB. If the voice or music has a different pitch in the two, adjust with `LEFT` / `RIGHT` (10 Hz a step) until both sound the same.
4. `MENU` saves, `EXIT` cancels, `*` goes back to no correction.

One calibration is enough for all bands: the correction is stored in proportion to the frequency. The limit is 61 ppm (1.6 kHz at 26 MHz).

## Attenuator (`2`, `5`, `8`)

At first the Si4732 sets its RF gain by itself (`AGC` on the right, above the step). `8` adds attenuation, `2` removes some, `5` goes back to `AGC`. `ATT 00` is no attenuation, `ATT 36` the most. The number is the chip's own index, not decibels.

It only attenuates. On a weak signal the AGC already uses the most gain the chip has, so `ATT 00` is not stronger than `AGC`, and the other gains are at their maximum too. To hear a weak station better, turn the soft mute off (`SM0`): it lowers weak signals by up to 10 or 20 dB.

Use it when a strong station nearby makes the one you want weak or noisy, or on a big antenna. The radio's own amplifier comes before the Si4732 and is not changed: if that stage is the one overloaded, `ATT` does not help. The S-meter was calibrated with `AGC`: do not trust its value with `ATT`.

## Band scope (`7`)

Shows the signal level on 63 frequencies around the one you listen to. The Si4732 has a single receiver, so it is tuned to each in turn: **there is no sound while the scope is open**, and a signal shorter than a sweep can be missed.

- `LEFT` / `RIGHT` move the arrow (hold to repeat); its dotted line goes down to the signal it points at; past an edge, the scope moves on.
- `MENU` tunes to the arrow and closes, `EXIT` goes back to where you were.
- `F` changes the spacing: 1, 5 or 10 kHz (62, 310 or 620 kHz wide). A signal between two points can be missed at 5 and 10 kHz.

Bars are 1 pixel per dB above the lowest level of the sweep, 35 dB at most.

## Bandwidth, soft mute, AVC

The bottom line of the screen shows `BW x.xk`, `SMn` and, in USB/LSB/CW, `AVCn`. These three settings shape what you hear; none of them changes the frequency. The receiver's RF gain control (AGC) is separate and always active.

### Bandwidth (`BAND`)

The width of the receive filter: how much spectrum around the tuned frequency reaches the speaker.

| Mode | Choices |
|------|---------|
| AM | 1.0 / 2.0 / 3.0 / 4.0 kHz |
| USB / LSB | 1.2 / 2.2 / 3.0 kHz |
| CW | 0.5 / 1.0 / 2.2 / 3.0 kHz |

- **Wider** sounds more natural and easier to understand, but lets in more noise and more of the stations next door.
- **Narrower** cuts noise and adjacent stations, but the audio gets duller and muffled.

What to use: in AM, 3 to 4 kHz for a strong broadcast station, 1 to 2 kHz when a neighbour splatters over it. In USB/LSB, 2.2 or 3.0 kHz for normal voice, 1.2 kHz on a crowded band. In CW, 0.5 kHz to isolate one signal among several, 1.0 kHz to find signals while tuning. 0.5 kHz is the narrowest filter the Si4732 offers.

### Soft mute (blue `SIDE3`)

Automatically turns the audio down when the signal becomes weak and noisy, so you hear less hiss.

- `SM0`: off, the audio is never turned down.
- `SM1`: up to 10 dB down, when the signal-to-noise ratio drops below about 4 dB.
- `SM2`: up to 20 dB down, when it drops below about 8 dB (acts sooner and harder).

What to use: SM1 or SM2 for relaxed listening or tuning across the band, where it quiets the hiss between stations. SM0 when you are trying to copy a weak station: soft mute cannot tell a weak signal from noise, so it turns down the station you want along with the hiss.

### AVC (`A/B`)

Automatic volume control: keeps the audio at a similar level whether the station is strong or weak, and smooths out fading.

- `AVC1` (on, the default): weak and fading stations come out louder and steadier. Drawback: each retune makes the volume swell loud for a moment, then settle (the AVC overreacts to the short retune gap). Since 2.11 a retune only happens every 14 to 24 kHz of tuning (see [Step](#step)), so you rarely hear it.
- `AVC0` (off): no swell at all, but weak stations come out much quieter: the Si4732 audio is a low-level analog output, and without AVC nothing makes up for a weak signal.

What to use: leave it on. Switch it off only if the swell bothers you while sweeping a whole band.

In USB/LSB/CW, switching AVC causes one short retune, because the chip only applies its SSB settings at a tune. In AM the key only stores the preference for USB/LSB/CW: AM has its own AVC, which is always on.

## SSB patch

USB, LSB and CW need the Silicon Labs SSB patch, which is loaded into the Si4732 RAM each time the app enters a sideband mode from AM (an `SSB INIT / LOADING PATCH` screen shows during the load, which takes a moment).

The patch is Silicon Labs proprietary firmware, redistributed by the community through [pu2clr/SI4735](https://github.com/pu2clr/SI4735), and it is **not** covered by the MIT license of the pu2clr library. It is never stored in this repository: `fetch_patch.py` downloads it at build time from a pinned upstream commit and checks its SHA-256, and the generated files are git-ignored. It is included in this app for **non-commercial use only**.

## CW decoder (`4`)

In USB, LSB and CW, `4` opens a Morse decoder. The sound stays on. The screen shows the frequency, the pitch of the tone the decoder listens to (`TONE`), the speed in words per minute, the last four rows of text and a tuning scale.

- **Tuning scale**: the post is the CW pitch, 700 or 950 Hz (`1`), the dot is the tone heard, on the left when it is lower, on the right when it is higher (7 Hz a pixel). It flashes, and is fixed within 15 Hz of the post. No dot: nothing heard for a second.

- `LEFT` / `RIGHT` tune down / up by 20 Hz (hold to repeat), without stopping the decoder. In USB and CW, tuning up lowers the tone: the dot goes left. In LSB it goes right. The decoder looks for a tone between 450 and 1200 Hz and follows it: being on the post is not required to decode. After 4.5 s without a mark it looks for another tone.
- `1` moves the post from 700 to 950 Hz and back. In CW the station moves with it.
- `*` clears the text, `EXIT` closes.

The speed is learnt from what is received, so the first characters may be wrong. `_` is a character that was not recognised. It decodes what is clearly heard: a signal weaker than the noise is not readable, and noise alone gives a few stray letters. The soft mute is off while the decoder is open.

How it works: the Si4732's audio also reaches the processor's PA4 pin. The level of the tone is compared with the noise, read on 16 other pitches in turn, which makes it independent of the AVC. The filters get faster as the Morse does. `cw_core.h` has no hardware in it: `test/cw_host.c` runs it on a recording.

While the receiver plays, every screen is sent a byte at a time (the resident `lcd_feed`): a whole screen sent at once, an 11 ms burst, was heard as a tick at each refresh of the meter and at each digit typed (2.21, 2.22). Only the start-up, calibration and band scope screens are still sent at once.

## Persistence

The mode, the last frequency, the step position, the bandwidth, the soft mute level, the AVC setting, the calibration and the gain are saved through the config proxy (10 bytes) and restored on the next launch. The settings of older versions are kept.

The memories are one 240-byte record in the app's log area (8 KB), written again at each change.

## Build

From the repository root, inside the `uvk1-uvk5v3` toolchain image:

```sh
./compile-app.sh hf
```

Output `HF.app` in `build/Apps/`. It is a **paged** app: a resident root (I2C driver, tuning, patch loader, key loop) plus ten code leaves swapped into a shared overlay window:

- `leaf_ui.c` (id 0): the screen, drawn on each key press;
- `leaf_ctl.c` (id 1): bandwidth / soft mute / AVC, gain, direct entry and the S-meter. It is the leaf that stays loaded while the receiver idles, so the 300 ms S-meter refresh reloads nothing;
- `leaf_list.c` (id 2): the screen of the memories and presets;
- `leaf_mem.c` (id 3): their keys, and the storage of the memories;
- `leaf_tune.c` (id 4): the tuning step, the band jump and the config;
- `leaf_cal.c` (id 5): the calibration;
- `leaf_scope.c` (id 6): the band scope;
- `leaf_cw.c` (id 7) , `leaf_cwui.c` (id 8) and `leaf_cwdraw.c` (id 9): the CW decoder, listening, its text and keys, its screen. They take turns in the window, their state is on the stack.

The band table (25 entries, 350 B), the presets (26 entries, 520 B), the hints (160 B) and the help text (3 pages of 6 lines, 576 B) sit at the start of the asset area. The SSB patch follows them, then continues in five raw data leaves (ids 10 to 14) that the root streams through the same window.

Current footprint (2.24): HF.app 17626 B plus 3837 B of assets, and 8 KB of log. Root 2896 / 2896 B, CTL leaf 1195 / 1200 B and UI leaf 1186 / 1200 B are full: the next feature must first move code out of them.

## Test

`python3 test/test_hf.py` runs the real app code on a computer against a simulated firmware and Si4732 (build the app once first, it needs the SSB patch). With Pillow installed it also writes the screens to `test/out/`.

---

Copyright 2026 Johan Denoyer (F4WAT) - https://github.com/jdenoy
Derived in part from F4WAT's si4732test and Armel F4HWN's UV-K10 overlay framework. Licensed under the Apache License, Version 2.0. The Si4732 SSB patch is not part of this license (see [SSB patch](#ssb-patch)).
