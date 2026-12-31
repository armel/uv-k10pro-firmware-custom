# KISS BT: the KISS TNC over Bluetooth (UV-K10 Pro)

The radio as a KISS TNC for APRS, without a cable: the phone runs the APRS
application, the radio receives and transmits. Same source as the USB app
(`../kisstnc/kisstnc_app.c`, built with `KISS_BT`): the modem, the screen and the
keys are described in `../kisstnc/README.md`. Only the link changes, through
`../bt_port.h`. The radio advertises itself as `K10-KISS`.

UV-K10 Pro only, with a firmware that has `APP_RADIO_BT_POWER` (`app_api.h`): on
any other one the app shows `NEW K10 FW ONLY` and returns.

## Supported application

**[APRS Vector](https://aprsvector.ores.one)** by SP3LSN, for Android and iOS, is
the only APRS application supported for now. If the version in your app store does
not find the radio yet, the update is coming very soon.

This version is for APRS only. A version for AX.25 connected mode is being worked
on.

## Use

1. On the radio: VFO on the APRS frequency (144.800 MHz in Europe), FM, low power
   for the first tests. Launch **KISS BT**.
2. In APRS Vector: `Protocol` on `TNC (KISS)`, `Connection Type` on `Bluetooth Low
   Energy`, then pick `K10-KISS` in the TNC list.
3. Back on the map, press the power button. The radio's status bar goes from
   `NO BT` to `BT`.

**Transmission is allowed at launch**; key 3 switches to RX only. The chip needs no
pairing: while the app runs, anyone in Bluetooth range can connect and transmit
through the radio.

## State

| Check | State |
|---|---|
| Host test (`test/test_kissbt.c`) | all pass, simulated chip |
| Reception with APRS Vector | works: packets decoded and shown in the application (2026-12-30) |
| Transmission with APRS Vector | works: packets sent by the radio are decoded (2026-12-30), no Bluetooth disconnection |
| Distant stations, long runs, each power level | **not tested** |

## For application developers

The BLE chip has a fixed service: `FF12`, write `FFF2`, notify `FFF3`. It is not the
one of the KISS over BLE specification (`00000001-ba2a-46c9-ae49-01b0961f68bb`), so
an application has to know it to find the radio. The bytes are plain KISS.

- Leave silence between the two directions: the chip loses packets when they
  overlap. The radio waits for 30 ms of silence before it sends.
- One frame can arrive during a transmission and goes next; further ones are
  dropped.

## Differences with the USB app

- The BLE chip stays powered during a transmission: the app switches it through
  `radio_ctl(APP_RADIO_BT_POWER)`, so the resident keeps BT_EN when it rewrites
  BK4829 REG_33.
- Received frames go one per 50 ms slot, and long ones in bursts of about 120
  bytes: the chip drops the first 180 bytes of a longer burst.
- The status bar shows `BT` or `NO BT`; in RX only it shows `RX ONLY` whatever the
  link state.
- `lost` counts the frames refused, as in the USB app. A received frame with
  nobody connected is counted as RX and not kept.

4,040 of 4,096 bytes: anything more needs the paged format.
Build: `./compile-app.sh kissbt`, or `./compile-app.sh` with all the apps.
