#!/usr/bin/env python3
# KISS TNC read-only assets: the demodulator's initial state and cosine tables,
# as APRS RX builds them (keep the two in step), and the screen texts.
#
#   ./gen_assets.py kisstnc_assets.bin kisstnc_assets.h [bt]
# bt: the Bluetooth build (../kissbt), other texts and the BLE name frame.
import math, os, sys
sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, ".."))
from app_assets import Assets

FS = 9600

def cos_table(f):
    per = FS // math.gcd(FS, f)
    return [int(round(127 * math.cos(2 * math.pi * f * n / FS))) for n in range(per)]

BT = sys.argv[3:] == ["bt"]
del sys.argv[3:]
a = Assets("KISSTNC")
a.text("T_TITLE", "KISS BT" if BT else "KISS TNC")
# status capsule, by state: transmitting, RX only, host connected, none
a.table("T_CAPS", ["TX", "RX ONLY"] + (["BT", "NO BT"] if BT else ["USB", "NO USB"]))
a.text("T_RX", "RX ")
a.text("T_TXN", "  TX ")
a.text("T_DROP", "  lost ")
a.text("T_DBM", "dBm")
if BT:
    a.table("T_WHY", ["NEW K10 FW ONLY", "BT PORT IN USE"])
    # Message 801, the name the BLE chip advertises: 16 bytes, then 4 zeros.
    def x25(b):
        c = 0xFFFF
        for v in b:
            c ^= v
            for _ in range(8):
                c = (c >> 1) ^ 0x8408 if c & 1 else c >> 1
        return (~c & 0xFFFF).to_bytes(2, "little")
    p = b"\x21\x03\x14\x00" + b"K10-KISS".ljust(20, b"\0")
    # Register steps, {address, bits kept, bits set}: as bt_port_open(),
    # bt_pin_tx() and bt_port_close() of ../bt_port.h (keep them in step).
    U3, ALL = 1 << 18, 0xFFFFFFFF
    MODER, PUPDR, AFRH = 0x50000400, 0x5000040C, 0x50000424
    a.u32("R_OPEN", [
        0x40021038, ALL, 1,                         # RCC_AHBENR: DMA1
        0x40021040, ALL, 1,                         # RCC_APBENR2: SYSCFG
        0x4002103C, ALL, U3,                        # RCC_APBENR1: USART3
        0x4002102C, ALL, U3, 0x4002102C, ALL ^ U3, 0,       # its reset
        AFRH, ALL ^ 0xFF00, 0x4400,                 # PB10, PB11: AF4
        PUPDR, ALL ^ 0x00F00000, 0x00400000,        # PB11 pull-up
        MODER, ALL ^ 0x00F00000, 0x00800000,        # PB11 AF, PB10 input
        0x40010008, ALL ^ 0x3F, 0x0B,               # DMA channel 1: USART3 RX
        0x40004808, 0, 417,                         # 115200
        0x40004814, 0, 0x40, 0x4000480C, 0, 0x200C, # DMAR; UE, TE, RE
        0x40020010, 0, 0x40004804,                  # DMA: from USART3 DR
        0x4002000C, 0, 256])                        # BT_RING bytes
    a.u32("R_PIN_OFF", [MODER, ALL ^ 0x00300000, 0, PUPDR, ALL ^ 0x00300000, 0])
    a.u32("R_PIN_ON", [MODER, ALL ^ 0x00300000, 0x00200000, PUPDR, ALL ^ 0x00300000, 0x00100000])
    a.u32("R_CLOSE", [0x4000480C, 0, 0, MODER, ALL ^ 0x00F00000, 0,
                      PUPDR, ALL ^ 0x00F00000, 0, 0x4002103C, ALL ^ U3, 0])
    a.raw("NAMEF", b"\xAB\xCD\x18\x00" + p + x25(p) + b"\xDC\xBA")
else:
    a.text("T_TO", "to ")
    a.text("T_OV", " ov ")
    a.text("T_RE", " re ")
a.text("T_KEYS", "1 spk 2 test 3 RX")
# dem_t prefix: dc, eight filter/correlator words, pm/ps, r/ks, ring; then the
# cosine tables, so one read initializes the whole front end (as APRS RX).
a.u32("DEMOD_INIT", [2048 << 4] + [0] * 8 + [64, 64] + [0] * 18)
a.i8("COS1200", cos_table(1200))            # 8 entries
a.i8("COS2200", cos_table(2200))            # 48 entries
# The key-2 test frame: APZK1 <- (MyCall callsign, written by the app
# over the blanks), UI frame, status text. NOCALL when no callsign is set.
def ax25(call, last):
    return bytes(ord(c) << 1 for c in call.ljust(6)) + bytes([0x60 | last])
a.raw("TESTF", ax25("APZK1", 0) + ax25("NOCALL", 1) + b"\x03\xf0>" + (b"UV-K10 KISS BT test" if BT else b"UV-K1 KISS TNC test"))
# Powers of ten, 10^8 down to 1: numbers (the frequency too) are printed by
# subtraction, so the app links no division.
a.u32("PLACE", [10 ** k for k in range(8, -1, -1)])
a.main()
