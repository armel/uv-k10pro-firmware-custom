# HF RTTY (rtty)

Overlay app for the UV-K10 Pro: receives and decodes **radioteletype** (Baudot / ITA2) with the Si4732, 150 - 26100 kHz. Receive only.

The chip runs in USB with the Silicon Labs SSB patch, fetched at build time and never in git: see the HF app's README, whose driver and patch loader this app reuses. The app needs a few seconds at start-up to load it.

## Use

1. Choose a preset with `VM`. The German weather service (DWD) is the easiest to start with: 50 baud, 450 Hz, on 4583, 7646 and 10100.8 kHz, and on 11039 and 14467.3 kHz.
2. Two peaks appear in the spectrum at the bottom. The decoder goes to them by itself; the two posts show where it is.
3. `RX N` or `RX R` appears at the top right after about 16 characters read correctly, and the text starts, those characters included.

The frequency shown is the middle of the two tones. It does not have to be exact: anything that puts both peaks on the screen works.

## Screen

```
[HF RTTY 0.3] DWD 10100.8     battery
10100.80  50/450  S100         RX N    frequency, baud/shift, tuning step, state
(five lines of 32 characters)
.:|:....|.:|:..                        500 to 1500 Hz of audio, two posts
```

State: `--` no text found, `RX N` text, the upper tone being the mark, `RX R` the reverse. Both are tried all the time.

## Keys

| Key | Action |
|-----|--------|
| `VM`, `SIDE1` / `SIDE2` | next / previous preset |
| `LEFT` / `RIGHT` | tune down / up by the step (hold to repeat) |
| `F` | step: 10, 100, 1000 Hz |
| `*` | type a frequency in kHz, `*` or `MENU` to accept, any other key to cancel |
| `1` | shift: 85, 170, 450, 850 Hz |
| `2` | speed: 45.45 or 50 baud |
| `0` | clear the text |
| `MENU` | help |
| `EXIT`, PTT | quit; frequency, speed, shift and step are kept |

At 45 baud (amateurs) a space brings the letters back and the figures are the American ones; at 50 baud they are those of ITA2.

## How it decodes

`rtty_core.h`, without any hardware in it: 4000 samples a second from PA4, two mixers, a window of exactly one bit, each tone compared with its own recent peak (so one tone may fade alone), then two start-stop receivers, one per polarity. The squelch is the stop bits: 15 right out of 16 open it, fewer than 13 close it. The two tones are followed together, 30 Hz/s at most. Without text, the pair of peaks with the right distance in the spectrum is tried.

## Code

- `rtty_app.c`: resident root (I2C driver, patch loader, leaf loop).
- `leaf_rx.c`: listening, text and spectrum. The screen goes out two bytes per audio sample.
- `leaf_ui.c`: keys, tuning, presets, settings. `leaf_draw.c`: screens, power up, pitch search.
- `gen_assets.py`: presets, help, patch layout.

## Test

`python3 test/test_rtty.py` after a first build: the real app code on this computer, with made-up RTTY as its audio.
