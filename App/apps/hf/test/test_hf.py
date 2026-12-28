#!/usr/bin/env python3
# Copyright 2026 Johan Denoyer (F4WAT) - https://github.com/jdenoy
# Licensed under the Apache License, Version 2.0 (Apache-2.0).
"""Runs the real HF code on this computer: memories, presets, band jump,
calibration, tuning. Needs a first build (the SSB patch). Screens: test/out/*.png
(with Pillow)."""
import concurrent.futures, json, os, re, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
APP, OUT = os.path.dirname(HERE), os.path.join(HERE, "out")
MENU, LEFT, RIGHT, EXIT, STAR, F, PTT, SIDE2, SIDE1, VM, BAND, AB = 10, 11, 12, 13, 14, 15, 16, 17, 18, 21, 22, 20
AM, USB, LSB, CW = range(4)
LEAVES = ["leaf_ui", "leaf_ctl", "leaf_list", "leaf_mem", "leaf_tune", "leaf_cal", "leaf_scope", "leaf_cw", "leaf_cwui", "leaf_cwdraw"]
fails = checks = 0


def check(ok, what):
    global fails, checks
    checks += 1
    if not ok:
        fails += 1
        if fails <= 6:
            print("FAIL", what)


def build():
    os.makedirs(OUT, exist_ok=True)
    for n in ("patch_ssb_content.bin", "patch_ssb_cmd15.bin"):
        open(f"{OUT}/{n}", "wb").write(open(f"{APP}/{n}", "rb").read())
    src = open(f"{APP}/gen_assets.py").read().replace("os.path.join(os.path.dirname(__file__), '..')", repr(os.path.dirname(APP)))
    open(f"{OUT}/gen_assets.py", "w").write(src)
    subprocess.run([sys.executable, "gen_assets.py", "hf_assets.bin", "hf_assets.h"], cwd=OUT, check=True, stdout=subprocess.DEVNULL, env=dict(os.environ, HF_LEAF_WIN="0x4B0"))
    fix = lambda s: s.replace('"../app_api.h"', '"app_api.h"').replace("extern uint8_t __mem_buf[];", "extern uint8_t *const mem_buf;\n#define __mem_buf mem_buf\nvoid host_in_leaf(unsigned n);")
    for n in ("hf_app.h", "hf_mem.h", "cw_core.h", *(l + ".c" for l in LEAVES)):
        s = fix(open(f"{APP}/{n}").read())
        for i, l in enumerate(LEAVES):      # each entry point: its leaf is the one in the window
            if n == l + ".c":
                s, k = re.subn(r"(?m)^((?:void|bool|uint8_t) hf_\w+\([^)]*\)\{)", rf"\1host_in_leaf({i});", s)
                assert k
        open(f"{OUT}/{n}", "w").write(s)
    s = open(f"{APP}/hf_app.c").read()      # the I2C driver is the only part replaced
    s, k = re.subn(r"/\* ---- bit-bang I2C.*?\n}\n(?=\n/\* Force the BK4829)", "static uint32_t gb[16];\n#define GB(o) gb[(o)/4]\n#define SCL 1\n#define SDA 2\nstatic void sda_out(bool o){(void)o;}\nbool chip(const uint8_t*,unsigned,uint8_t*,unsigned,uint8_t*);\nbool cmd(const uint8_t *c,unsigned n,uint8_t *r,unsigned rn){return chip(c,n,r,rn,&st);}\n", s, flags=re.S)
    s, m = re.subn(r"(?m)^void \*mem(set|cpy).*\n|^__attribute__\(\(noinline\)\)uint64_t __aeabi.*\n|^uint64_t __aeabi.*\n", "", s)
    assert k == 1 and m == 4, (k, m)
    open(f"{OUT}/hf_app.c", "w").write(s.replace('__attribute__((section(".text.entry"),used))', "").replace("#include \"hf_app.h\"", "#include <string.h>\n#include \"hf_app.h\""))
    font = open(f"{APP}/../../font.c").read()
    with open(f"{OUT}/fonts.h", "w") as f:
        for name, new, w in (("gFontSmallBold", "font_bold", 6), ("gFont3x5", "font3x5", 3)):
            body = re.search(r"uint8_t " + name + r"\[[^=]*=\s*(\{.*?\n\s*\});", font, re.S).group(1)
            f.write(f"static const uint8_t {new}[][{w}] = {body};\n")
    subprocess.run(["cc", "-O1", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined", "-fcommon", "-w", "-D_Static_assert(...)=struct host_unused",
                    "-I", OUT, "-I", os.path.dirname(APP), f"{HERE}/host.c", f"{OUT}/hf_app.c", *(f"{OUT}/{l}.c" for l in LEAVES), "-o", f"{OUT}/host"], check=True)


class Radio:
    def __init__(self, tag, keep=False, audio=None):
        self.tag, self.flash = tag, f"{OUT}/{tag}.flash"
        if not keep and os.path.exists(self.flash):
            os.remove(self.flash)
        self.p = subprocess.Popen([f"{OUT}/host", self.flash, *([audio] if audio else [])], cwd=OUT, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        self.read()

    def read(self):
        out = []
        for l in self.p.stdout:
            if l == ">\n":
                break
            out.append(l)
        else:
            self.p.wait()
        bad = [l for l in out if not l.startswith(("STATE", "SCREEN", "END"))]
        check(not bad, f"{self.tag}: {''.join(bad)[:900]}")
        self.out = "".join(out)

    def do(self, line):
        self.p.stdin.write(line + "\n")
        self.p.stdin.flush()
        self.read()

    def key(self, *keys):
        for k in keys:
            self.do(f"k {k}")
        return self.state()

    def state(self, png=None, scope=False):
        self.do("s")
        self.hex = re.search("SCREEN (.*)", self.out)[1]
        s = json.loads(re.search("STATE (.*)", self.out)[1])
        if png:
            shot(self.hex, png)
        # What the chip plays is what the app shows.
        if not s["err"] and not scope:
            check(s["agc"] == 4 * s["gain"] - 4 if s["gain"] else s["agc"] == -1, f"{self.tag}: gain {s}")
            check(s["tuned"] == s["freq"] and s["vol"] == 63 and s["path"], f"{self.tag}: chip and app disagree {s}")
            want = -s["bfo"] + (s["tone"] if s["ssb"] == CW else 0) + (s["freq"] * s["cal"] >> 14)
            check(s["ssb"] == AM or s["chipbfo"] == want and abs(want) < 16383, f"{self.tag}: BFO {s['chipbfo']}, not {want}")
            check(s["arg1"] >> 6 == [0, 2, 1, 2][s["ssb"]], f"{self.tag}: sideband {s}")
        return s

    def end(self, line="k 13"):
        self.do(line)
        return self.out


def shot(h, name):
    try:
        from PIL import Image
    except ImportError:
        return
    b = bytes.fromhex(h)
    im = Image.new("L", (128, 64), 255)
    for l in range(8):
        for x in range(128):
            for y in range(8):
                if b[l * 128 + x] >> y & 1:
                    im.putpixel((x, l * 8 + y), 0)
    im.resize((512, 256), 0).save(f"{OUT}/{name}.png")


def typed(khz):
    return [STAR, *(int(c) for c in str(khz)), STAR]


def test_memories():
    r = Radio("memories")
    s = r.state("main")
    check((s["ssb"], s["freq"]) == (AM, 9500), f"start {s}")
    r.key(VM); s = r.state("mem-empty")
    check(s["list"] == 1, "VM opens the memories")
    check(r.key(MENU)["list"] == 1, "nothing to recall")
    check(r.key(STAR)["ask"] == 0 and r.state()["log"] == 0, "nothing to delete")
    check(r.key(F)["log"] == 1, "saved in the first one")
    s = r.key(EXIT); check(s["list"] == 0 and s["freq"] == 9500, "closed, the app still runs")
    r.key(0, 0); s = r.key(*typed(7110)); s = r.key(RIGHT, RIGHT, RIGHT)       # LSB, step 10 kHz -> index 0..
    lsb = s; check(s["ssb"] == LSB and s["patches"] == 1, f"LSB {s}")
    r.key(BAND, VM, RIGHT, F); r.state("mem-two")
    s = r.key(F); check(s["ask"] == 1 and s["log"] == 2, "asks before it replaces"); r.state("mem-ask")
    s = r.key(RIGHT); check(s["ask"] == 0 and s["log"] == 2, "another key: not replaced")
    s = r.key(LEFT, LEFT, MENU); check((s["ssb"], s["freq"], s["list"], s["func"]) == (AM, 9500, 0, 0x11), f"back to AM {s}")
    s = r.key(VM, RIGHT, MENU)
    check((s["ssb"], s["freq"], s["bfo"], s["step"], s["bw"]) == (LSB, 7110, lsb["bfo"], lsb["step"], 2) and s["patches"] == 2, f"LSB again {s}")
    r.key(*typed(14200)); s = r.key(VM, F, F); check(s["log"] == 3 and s["ask"] == 0, "F twice replaces")
    s = r.key(MENU); check(s["freq"] == 14200, "the new one")
    s = r.key(VM, STAR); check(s["ask"] == 2, "asks before it deletes")
    s = r.key(STAR, MENU); check(s["log"] == 4 and s["list"] == 1, "deleted")
    s = r.key(LEFT, LEFT); r.state("mem-last"); s = r.key(F, MENU); check(s["freq"] == 14200 and s["log"] == 5, "the last memory")
    out = r.end(); check("path=0" in out and "r33=4" in out and "chip=0" in out, f"exit: {out}")
    r = Radio("memories", keep=True); s = r.key(VM, MENU); check(s["freq"] == 9500, "kept after EXIT")
    s = r.key(VM, LEFT, MENU); check(s["freq"] == 14200, "the last one too")
    for i in range(40):                                      # the log goes round its two sectors
        r.key(VM, F, F, EXIT)
    s = r.key(VM, RIGHT, MENU); check(s["freq"] == 9500, "all still there after 40 more writes")
    r.end("q"); r = Radio("memories", keep=True); s = r.key(VM, MENU); check(s["freq"] == 9500, "kept after a switch-off")
    r.do("u"); s = r.key(VM, F, F); check(s["ask"] in (1, 3), "no log"); s = r.key(RIGHT, RIGHT, F); check(s["ask"] == 3, "says it is not saved")
    r.end("q")


def test_presets():
    sys.path.insert(0, OUT)
    src = open(f"{APP}/gen_assets.py").read()
    ns = {}
    exec(src[src.index("PRESETS = ["):src.index("# Help pages (MENU)")], ns)
    r = Radio("presets")
    r.key(VM, VM)
    for i, (khz, mode, _) in enumerate(ns["PRESETS"]):
        if i % 6 == 0:
            r.state(f"presets-{i // 6 + 1}")
        s = r.key(MENU)
        check((s["freq"], ["AM", "USB", "LSB", "CW"][s["ssb"]], s["bfo"], s["list"], s["err"]) == (khz, mode, 0, 0, 0), f"preset {khz}: {s}")
        r.key(VM, VM, RIGHT)
    s = r.key(MENU); check(s["freq"] == 3760, "round to the first")
    r.key(VM, VM, F, STAR); check(r.state()["log"] == 0, "F and * do nothing in the presets")
    r.end("q")


def test_bands():
    ns = {}
    src = open(f"{APP}/gen_assets.py").read()
    exec(src[src.index("BANDS = ["):src.index("# Help pages (MENU)")], ns)
    ham = [b for b in ns["BANDS"] if b[2].endswith("HAM")]
    bc = [b for b in ns["BANDS"] if b[2].endswith("BC")]
    for mode, bands in ((AM, bc), (USB, ham), (CW, ham)):
        for side, order in ((SIDE1, bands), (SIDE2, bands[::-1])):
            r = Radio(f"bands-{mode}-{side}")
            r.key(*typed(150 if side == SIDE1 else 26100), *[0] * mode)
            if side == SIDE1 and mode == AM:
                order = order[1:] + order[:1]               # 150 kHz is in the first one
            if side == SIDE2 and mode == AM:
                order = order[1:] + order[:1]
            p = r.state()["patches"]
            for lo, hi, n in order + order[:1]:
                s = r.key(side)
                want = lo + 10 if mode == CW else ns["start"](lo, n) & 0x7FFF
                sb = mode if mode != USB else LSB if hi < 10000 and lo != 5351 else USB
                check((s["freq"], s["ssb"], s["patches"], s["bfo"]) == (want, sb, p, 0) and lo <= want <= hi, f"{n}: {s}")
            r.state(f"band-{mode}")
            r.end("q")


def test_calibration():
    r = Radio("cal")
    s = r.key(*typed(9600), 9); check((s["ssb"], s["freq"], s["cal"]) == (USB, 9600, 0), f"from AM {s}")
    s = r.key(RIGHT, RIGHT, RIGHT, RIGHT); r.state("cal"); check(29 <= s["chipbfo"] <= 41, f"40 Hz {s}")
    s = r.key(0); check(s["ssb"] == LSB and s["cal"], "the other sideband")
    c = s["cal"]; s = r.key(MENU); check(s["cal"] == c and s["freq"] == 9600 and not s["bfo"], f"saved {s}"); r.state("after-cal")
    s = r.key(9, STAR); check(s["cal"] == 0, "* back to 0"); s = r.key(EXIT); check(s["cal"] == c, "EXIT cancels")
    r.do("h 12 500"); r.end("q")
    r = Radio("cal", keep=True); s = r.state(); check(s["cal"] == c, "kept after a switch-off")
    for khz in (26100, 150, 3500):                           # the limits, and the largest BFO
        r.key(*typed(khz)); r.key(9)
        for k in (RIGHT, LEFT):
            for _ in range(8):
                r.do(f"h {k} 6000")
            s = r.state(); check(900 < abs(s["cal"]) <= 1000 or khz == 150, f"limit {s}")
        r.key(EXIT)
    r.key(*typed(26000)); r.key(9); r.do(f"h {RIGHT} 9000"); r.do(f"h {RIGHT} 9000"); r.key(MENU, 0, 0)
    check(r.state()["ssb"] in (USB, CW, AM, LSB), "mode")
    r.key(F, F, F, F); r.do(f"h {LEFT} 9000"); r.state(); r.do(f"h {RIGHT} 9000"); r.state()
    # Tuned beside a whole kHz: it starts on the nearest one.
    r.end("q"); r = Radio("cal2"); r.key(0, *typed(7000)); s = r.state()
    while s["step"]:
        s = r.key(F)
    r.key(F, F, F); s = r.key(RIGHT, RIGHT); check(s["bfo"] == 1000, f"{s}"); s = r.key(LEFT); s = r.key(LEFT, LEFT); check(s["bfo"] == -500, f"{s}")
    s = r.key(9); check(s["freq"] == 7000 and s["bfo"] == 0, f"nearest kHz {s}")
    r.end("q")


def test_tuning():
    """The step code moved to a leaf: the frequency goes on by the step, always."""
    r = Radio("tune")
    r.key(0, *typed(14000))
    for i in range(6):
        s0 = r.key(F); st = [10, 50, 100, 500, 1000, 5000][s0["step"]]
        for k, sign in ((RIGHT, 1), (LEFT, -1), (LEFT, -1), (RIGHT, 1)):
            hz = lambda s: s["freq"] * 1000 + s["bfo"]
            a = r.state(); n = 0
            for _ in range(8):
                b = r.key(k); check(hz(b) - hz(a) == sign * st, f"step {st}: {a} {b}"); a = b
    for i in range(3):
        r.key(0)
    check(r.state()["ssb"] == AM, "AM"); a = r.state(); b = r.key(RIGHT); check(b["freq"] - a["freq"] == [1, 5, 10, 25, 50, 100][a["step"]], "AM step")
    r.key(*typed(26100)); check(r.key(RIGHT)["freq"] == 26100, "top"); r.key(*typed(150)); check(r.key(LEFT)["freq"] == 150, "bottom")
    r.key(MENU); r.state("help-1"); r.key(RIGHT); r.state("help-2"); check(r.key(RIGHT)["help"] == 3 and r.key(LEFT)["help"] == 2, "LEFT and RIGHT turn the pages"); r.key(MENU); r.state("help-3"); s = r.key(MENU); check(s["help"] == 0, "3 help pages")
    r.key(VM); r.do("w"); check(r.state()["list"] == 1, "woken in the list"); r.key(PTT); s = r.state(); check(s["list"] == 0, "PTT closes the list")
    out = r.end(); check("END" in out, "EXIT quits")
    # The settings of 2.13 (7 bytes) are read.
    import struct
    open(f"{OUT}/old.flash", "wb").write(struct.pack("<I", 0) + bytes([1, 0x70, 0x17, 2, 1, 2, 0]) + b"\xff" * 9 + bytes(64 * 252))
    r = Radio("old", keep=True); s = r.state(); check((s["ssb"], s["freq"], s["step"], s["cal"]) == (USB, 6000, 2, 0), f"settings of 2.13: {s}")
    r.end("q")


def test_gain():
    r = Radio("gain")
    check(r.state()["gain"] == 0, "automatic at first")
    s = r.key(8); check(s["agc"] == 0, f"8 leaves the AGC, at the most gain {s}")
    s = r.key(8, 8, 8); check(s["agc"] == 12, "less gain"); r.state("gain")
    s = r.key(0); check(s["agc"] == 12, "kept from AM to USB (the chip restarts)")
    s = r.key(*[8] * 12); check(s["agc"] == 36, "the least gain")
    s = r.key(2); check(s["agc"] == 32, "more gain")
    r.end(); r = Radio("gain", keep=True); s = r.state(); check(s["agc"] == 32, "kept after EXIT")
    s = r.key(5); check(s["agc"] == -1, "automatic again")
    s = r.key(2, 2); check(s["agc"] == 0, "2 leaves the AGC too")
    r.key(STAR); s = r.key(2, 5, 8, EXIT); check(s["agc"] == 0, "2 5 8 are digits in a frequency")
    r.end("q")


def test_quiet():
    """A whole-screen blit is heard as a tick: none while listening."""
    r = Radio("quiet")
    for mode in range(4):
        a = r.state(); r.do("n 200"); b = r.state()
        check(b["blits"] == a["blits"] and b["feeds"] - a["feeds"] >= 10, f"mode {mode}: the meter {a} {b}")
        r.do("k 14")
        for k in (7, 1, 0, 5, 10):                      # a frequency typed
            r.do(f"k {k}")
        s = r.state(); check(s["freq"] == 7105 and s["blits"] == b["blits"], f"mode {mode}: typing a frequency {s}")
        for k in (12, 10, 13, 12, 12):                  # keys at any moment of a screen going out
            r.do(f"k {k}"); r.do("n 3")
        r.key(0)
    while r.state()["ssb"] != CW:
        r.key(0)
    r.do("k 4"); r.do("n 20"); a = r.state(scope=True); r.do("n 200"); b = r.state(scope=True)
    check(b["blits"] == a["blits"] and b["feeds"] > a["feeds"], f"the CW decoder {a} {b}")
    r.do("k 13"); r.state(); r.end("q")


def test_scope():
    r = Radio("scope")
    r.do("k 7"); r.do("n 70"); s = r.state("scope", scope=True)
    check(s["vol"] == 0, "silent")
    for _ in range(20):
        r.do("k 12"); r.do("n 4")
    r.state("scope-cursor", scope=True)
    r.do("k 10"); s = r.state(); check((s["freq"], s["ssb"], s["help"]) == (9600, AM, 0), f"MENU tunes to the cursor {s}")
    r.do("k 7"); r.do("n 70"); r.do("k 11"); r.do("n 3"); r.do("k 13"); s = r.state(); check(s["freq"] == 9600, "EXIT goes back")
    r.do("k 7"); r.do("k 15"); r.do("n 70"); r.state("scope-10k", scope=True)
    for _ in range(35):                                       # past the edge
        r.do("k 11"); r.do("n 4")
    r.do("n 66"); r.state("scope-moved", scope=True)
    r.do("k 10"); s = r.state(); check(s["freq"] == 9250, f"past the edge {s}")
    for khz, k in ((150, 11), (26100, 12)):                  # the ends of the range
        r.key(*typed(khz)); r.do("k 7"); r.do("n 70"); r.do(f"k {k}"); r.do("n 70"); r.state(f"scope-{khz}", scope=True)
        r.do("k 10"); check(r.state()["freq"] == khz, "stays in the range")
    r.key(*typed(7100), 0, 0); r.key(RIGHT); a = r.state(); r.do("k 7"); r.do("n 70"); r.do("k 13"); b = r.state()
    check((a["ssb"], a["freq"], a["bfo"]) == (b["ssb"], b["freq"], b["bfo"]) and b["patches"] == a["patches"], f"LSB back as it was {b}")
    r.end("q")


def morse(text, wpm, hz, noise):
    """16-bit samples at 4 kHz: a station and noise, in 1/8 ADC steps as the recordings."""
    import math, random
    code = dict(zip("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789", ".- -... -.-. -.. . ..-. --. .... .. .--- -.- .-.. -- -. --- .--. --.- .-. ... - ..- ...- .-- -..- -.-- --.. ----- .---- ..--- ...-- ....- ..... -.... --... ---.. ----.".split()))
    dot, key, rng = int(4800 / wpm), [0] * 2000, random.Random(1)
    for ch in text:
        if ch == " ":
            key += [0] * 4 * dot
            continue
        for e in code[ch]:
            key += [1] * dot * (3 if e == "-" else 1) + [0] * dot
        key += [0] * 2 * dot
    return b"".join(int(480 * k * math.sin(2 * math.pi * hz * i / 4000) + rng.gauss(0, noise)).to_bytes(2, "little", signed=True) for i, k in enumerate(key + [0] * 4000))


def test_cw():
    text = "CQ TEST DE F4WAT F4WAT 599 27 TU"
    for wpm, hz in ((15, 700), (22, 850), (32, 560)):
        open(f"{OUT}/cw-{wpm}.raw", "wb").write(morse(text, wpm, hz, 150))
        r = Radio(f"cw-{wpm}", audio=f"cw-{wpm}.raw")
        s = r.key(4); check(s["cap"] == 0 and s["ssb"] == AM, "4 does nothing in AM")
        r.key(*typed(14020), 0, 0, 0)
        r.do("k 4"); r.do("n 150"); dots = set()
        for i in range(12):                                   # the tuning dot: fixed at 700 Hz, else it flashes
            r.do("n 7"); r.state(f"cw-{wpm}-{i % 2}", scope=True); x = 9 + (hz - 450) // 7
            dots.add(any(bytes.fromhex(r.hex)[6 * 128 + x - 4:x - 1 + 6 * 128].count(b) for b in (0x38, 0x7C, 0xFE)))
        check(dots == ({True} if hz == 700 else {True, False}), f"dot at {hz} Hz: {dots}")
        r.do("n 700"); s = r.state(f"cw-{wpm}", scope=True)
        check(s["cap"] == 1 and s["vol"] == 63 and s["sm"] == 0, f"listening, with the sound {s}")
        got = s["text"]
        check(text[-15:] in got, f"{wpm} wpm {hz} Hz: {got!r}")
        r.do("k 12"); r.do("n 3"); s = r.state(scope=True); check(s["bfo"] == 20 and s["chipbfo"] == 680, f"RIGHT tunes up {s}")
        r.do("k 14"); r.do("n 3"); check(r.state(scope=True)["text"] == "", "* clears")
        r.do("k 13"); s = r.state(); check(s["cap"] == 0 and s["sm"] == 10 and s["ssb"] == CW and s["bfo"] == 20, f"closed, the soft mute is back {s}")
        check(r.key(*typed(14030))["freq"] == 14030, "the main screen runs"); r.end("q")


def test_pitch():
    """1: the CW pitch, 700 or 950 Hz; the CW bandwidths; the decoder in USB and LSB."""
    r = Radio("pitch"); s = r.key(1); check(s["tone"] == 700, "1 does nothing in AM")
    r.key(0, 0, 0); s = r.key(1); check(s["ssb"] == CW and s["tone"] == 950 and s["chipbfo"] == 950, f"950 {s}")
    r.state("pitch-950")
    seen = []
    for _ in range(4):
        s = r.key(BAND); seen.append((s["bw"], s["mode"] & 15)); r.state(f"pitch-bw{s['bw']}")
    check(sorted(seen) == [(0, 4), (1, 5), (2, 1), (3, 2)], f"the CW filters {seen}")
    r.end(); r = Radio("pitch", keep=True); s = r.state(); check(s["tone"] == 950 and s["ssb"] == CW and s["mode"] >> 12 & 1, f"kept after EXIT {s}")
    s = r.key(1); check(s["tone"] == 700 and s["chipbfo"] == 700, f"and back {s}")
    r.do("k 4"); r.do("n 200"); r.do("k 1"); r.do("n 200"); s = r.state("pitch-dec", scope=True)
    check(s["tone"] == 950 and s["chipbfo"] == 950 and s["cap"], f"in the decoder {s}")
    r.do("k 1"); r.do("n 60"); s = r.state(scope=True); check(s["chipbfo"] == 700, f"in the decoder, back {s}"); r.do("k 13")
    for m in (AM, USB, LSB):
        s = r.key(0)
        if m:
            r.do("k 4"); r.do("n 60"); r.do("k 1"); r.do("n 60"); r.do("k 12"); r.do("n 60"); s = r.state(scope=True)
            check(s["ssb"] == m and s["cap"] and s["bfo"] == -s["chipbfo"] == 20, f"decoder in mode {m} {s}")
            r.do("k 13"); s = r.state(); check(not s["cap"] and s["ssb"] == m, f"closed {s}")
    r.end("q")


def test_pitch_edges():
    """1 while the decoder is on a tone at either end of its range."""
    for hz in (460, 1190):
        open(f"{OUT}/edge-{hz}.raw", "wb").write(morse("CQ CQ CQ TEST CQ CQ", 20, hz, 100))
        r = Radio(f"edge-{hz}", audio=f"edge-{hz}.raw"); r.key(0, 0, 0); r.do("k 4")
        for _ in range(8):
            r.do("n 60"); s = r.state(scope=True); check(s["cap"], f"tone at {hz} Hz {s}"); r.do("k 1")
        r.do("n 60"); r.state(f"edge-{hz}", scope=True); r.do("k 13"); r.state(); r.end("q")


def case(t):
    global fails, checks
    fails = checks = 0
    t()
    return t.__name__, checks, fails


if __name__ == "__main__":
    build()
    with concurrent.futures.ProcessPoolExecutor(4) as pool:
        res = list(pool.map(case, (test_memories, test_presets, test_bands, test_calibration, test_tuning, test_gain, test_quiet, test_scope, test_cw, test_pitch, test_pitch_edges)))
    for n, c, f in res:
        print(f"{n}: {c} checks, {f} failed")
    sys.exit(any(f for _, _, f in res))
