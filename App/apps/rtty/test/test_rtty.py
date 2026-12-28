#!/usr/bin/env python3
# Copyright 2026 Johan Denoyer (F4WAT) - https://github.com/jdenoy
# Licensed under the Apache License, Version 2.0 (Apache-2.0).
"""Runs the real RTTY code on this computer, with made-up RTTY as the audio. Needs a
first build (the SSB patch). Screens: test/out/*.png (with Pillow)."""
import concurrent.futures, json, math, os, random, re, struct, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
APP, OUT = os.path.dirname(HERE), os.path.join(HERE, "out")
MENU, LEFT, RIGHT, EXIT, STAR, F, PTT, SIDE2, SIDE1, VM = 10, 11, 12, 13, 14, 15, 16, 17, 18, 21
LEAVES = ["leaf_rx", "leaf_ui", "leaf_draw"]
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
    win = re.search(r"(?m)^LEAF_WIN_SIZE=(\w+)", open(f"{APP}/build.sh").read()).group(1)
    for n in ("patch_ssb_content.bin", "patch_ssb_cmd15.bin"):
        open(f"{OUT}/{n}", "wb").write(open(f"{APP}/{n}", "rb").read())
    src = open(f"{APP}/gen_assets.py").read().replace("os.path.join(os.path.dirname(__file__), '..')", repr(os.path.dirname(APP)))
    open(f"{OUT}/gen_assets.py", "w").write(src)
    subprocess.run([sys.executable, "gen_assets.py", "rtty_assets.bin", "rtty_assets.h"], cwd=OUT, check=True, stdout=subprocess.DEVNULL, env=dict(os.environ, RTTY_LEAF_WIN=win))
    for n in ("rtty_app.h", "rtty_core.h", *(l + ".c" for l in LEAVES)):
        s = open(f"{APP}/{n}").read().replace('"../app_api.h"', '"app_api.h"')
        if n == "rtty_app.h":
            s = s.replace("extern uint8_t __leaf_win[];", "extern uint8_t __leaf_win[];\nvoid host_in_leaf(unsigned n);")
        for i, l in enumerate(LEAVES):      # each entry point: its leaf is the one in the window
            if n == l + ".c":
                s, k = re.subn(r"(?m)^((?:void|bool|uint8_t) (?:rx|ui|dr)_\w+\([^)]*\)\{)", rf"\1host_in_leaf({i});", s)
                assert k
        open(f"{OUT}/{n}", "w").write(s)
    s = open(f"{APP}/rtty_app.c").read()    # the I2C driver is the only part replaced
    s, k = re.subn(r"/\* ---- bit-bang I2C.*?\n}\n(?=\n*void prop\()", "static uint32_t gb[16];\n#define GB(o) gb[(o)/4]\n#define SCL 1\n#define SDA 2\nstatic void sda_out(bool o){(void)o;}\nbool chip(const uint8_t*,unsigned,uint8_t*,unsigned,uint8_t*);\nbool cmd(const uint8_t *c,unsigned n,uint8_t *r,unsigned rn){return chip(c,n,r,rn,&st);}\n", s, flags=re.S)
    s, m = re.subn(r"(?m)^void \*mem(set|cpy).*\n|^__attribute__\(\(noinline\)\)uint64_t __aeabi.*\n|^uint64_t __aeabi.*\n", "", s)
    assert k == 1 and m == 4, (k, m)
    open(f"{OUT}/rtty_app.c", "w").write("#include <string.h>\n" + s.replace('__attribute__((section(".text.entry"),used))', ""))
    font = re.search(r"uint8_t gFont3x5\[[^=]*=\s*(\{.*?\n\s*\});", open(f"{APP}/../../font.c").read(), re.S).group(1)
    open(f"{OUT}/fonts.h", "w").write(f"static const uint8_t font3x5[][3] = {font};\n")
    subprocess.run(["cc", "-O1", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined", "-w", f"-DWIN={win}", '-DAPP_VERSION="0.0"', "-fcommon", "-D_Static_assert(...)=struct host_unused",   # those check a 32-bit layout
                    "-I", OUT, "-I", os.path.dirname(APP), f"{HERE}/host.c", f"{OUT}/rtty_app.c", *(f"{OUT}/{l}.c" for l in LEAVES), "-o", f"{OUT}/host"], check=True)


LTRS, FIGS = "\0E\nA SIU\rDRJNFCKTZLWHYPQOBG\1MXV\2", "\0003\n- '87\r\5" "4\7,!:(5+)2#6019?&\1./=\2"


def rtty(name, text, baud=50, shift=450, mid=1000, rev=False, noise=40, amp=800):
    """Audio of text, in a file: ITA2, 1.5 stop bits, a second of mark first."""
    rng, codes, fig = random.Random(1), [31, 31], False
    for c in text:
        want = fig if c in LTRS and c in FIGS else c not in LTRS
        if want != fig:
            codes.append(27 if want else 31); fig = want
        codes.append((FIGS if fig else LTRS).index(c))
        if baud < 50 and c == " ": fig = False                # amateur way
    bits = [(1, 1.0)] + [x for c in codes for x in [(0, 1 / baud)] + [(c >> i & 1, 1 / baud) for i in range(5)] + [(1, 1.5 / baud)]] + [(None, 4.0)]                  # then only noise
    out, ph, t, end = [], 0.0, 0, 0.0
    for b, d in bits:
        end += d
        while t < end * 4000:
            ph += 2 * math.pi * (mid + (shift / 2 if b != rev else -shift / 2)) / 4000; t += 1
            out.append(round(max(-32768, min(32767, rng.gauss(0, 300) if b is None else amp * math.sin(ph) + rng.gauss(0, noise)))))
    open(f"{OUT}/{name}.raw", "wb").write(struct.pack(f"<{len(out)}h", *out))
    return math.ceil(t / 160) - 98                           # the end of the text, in key reads, 40 ms


class Radio:
    def __init__(self, tag, keep=False, audio=None):
        self.tag, cfg = tag, f"{OUT}/{tag}.cfg"
        if not keep and os.path.exists(cfg):
            os.remove(cfg)
        self.p = subprocess.Popen([f"{OUT}/host", cfg, *([f"{audio}.raw"] if audio else [])], cwd=OUT, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        self.read()

    def read(self):
        out = []
        for l in self.p.stdout:
            if l == ">\n":
                break
            out.append(l)
        bad = [l for l in out if not l.startswith(("STATE", "SCREEN", "END"))]
        check(not bad, f"{self.tag}: {''.join(bad)[:900]}")
        self.out = "".join(out)

    def do(self, line):
        self.p.stdin.write(line + "\n"); self.p.stdin.flush(); self.read()

    def state(self, png=None):
        self.do("s"); s = json.loads(re.search(r"STATE (.*)", self.out).group(1)); self.hex = bytes.fromhex(re.search(r"SCREEN (\w+)", self.out).group(1))
        check(s["err"] == 0 and s["tuned"] == s["freq"] and s["chipbfo"] == 1000 - s["bfo"] and s["arg1"] == 0x81 and s["vol"] == 63 and s["sm"] == 0 and s["cap"] and s["path"], f"{self.tag}: chip {s}")
        if png:
            try:
                from PIL import Image
            except ImportError:
                return s
            im = Image.new("1", (128, 64), 1)
            for i, b in enumerate(self.hex):
                for j in range(8):
                    if b >> j & 1: im.putpixel((i % 128, i // 128 * 8 + j), 0)
            im.resize((512, 256)).save(f"{OUT}/{png}.png")
        return s

    def key(self, *keys, png=None):
        for k in keys:
            self.do(f"k {k}"); self.do("n 5")
        return self.state(png)

    def end(self, key=EXIT):
        self.do(f"k {key}"); self.p.stdin.close(); self.p.wait()
        check("END path=0 r47=6040 r33=4 chip=0 cap=0" in self.out, f"{self.tag}: left as found: {self.out!r}")


WX = "CQ CQ CQ DE DDK2 DDH7 DDK9\r\nFREQUENCIES 4583 KHZ 7646 KHZ 10100.8 KHZ\r\n"
BULLETIN = "54321 99062 30458 10112\r\nWETTER- UND SEEWETTERBERICHT FUER DIE DEUTSCHE BUCHT (987/12)\r\nWIND: SW 5=\r\n"


def test_decode():
    for tag, kw in (("dwd", {}), ("rev", dict(rev=True)), ("off", dict(mid=1130)), ("noisy", dict(noise=500))):
        n = rtty(tag, WX * 2 + BULLETIN, **kw); r = Radio(tag, audio=tag); s = r.state(); check(s["freq"] == 4583 and s["baud"] == 50 and s["shift"] == 450, f"first start {s}")
        r.do(f"n {n}"); s = r.state(tag)
        check(s["text"] == ["54321 99062 30458 10112", "WETTER- UND SEEWETTERBERICHT FUE", "R DIE DEUTSCHE BUCHT (987/12)", "WIND: SW 5=", ""], f"{tag}: {s['text']}")
        r.end()


def test_ham():
    """45 baud: a space brings the letters back; American figures."""
    n = rtty("ham", "RYRYRYRY RYRYRY CQ CQ CQ DE F4WAT F4WAT K\r\nQTH: 599 73", baud=45.45, shift=170, mid=920); r = Radio("ham", audio="ham")
    s = r.key(*[VM] * 5); check(s["baud"] == 45 and s["shift"] == 170 and s["freq"] == 3585, f"preset {s}")
    r.do(f"n {n}"); s = r.state("ham"); check("DE F4WAT F4WAT K" in "".join(s["text"]) and s["text"][4].startswith("QTH: 599 73") and len(s["text"][4]) < 22, f"ham {s['text']}")
    s = r.key(0); check(s["text"] == [""] * 5, "0 clears"); r.end(PTT)


def test_screens():
    """Text goes on coming in behind the help and while a frequency is typed."""
    n = rtty("scr", WX * 3 + BULLETIN); r = Radio("scr", audio="scr"); r.do("n 200"); s = r.key(MENU, png="help1"); check(s["help"] == 1, "help"); h = r.hex
    r.do("n 60"); check(r.state()["text"] != s["text"], "text comes in behind"); check(r.hex == h, "the help stays as it is")
    s = r.key(MENU, png="help2"); check(s["help"] == 2, "page 2"); s = r.key(LEFT); check(s["help"] == 1, "back"); s = r.key(MENU, MENU); check(s["help"] == 0, "closed")
    s = r.key(STAR, 7, 0, png="entry"); check(s["entry"] == 1 and s["ekhz"] == 70, "typing"); s = r.key(EXIT); check(not s["entry"] and s["freq"] == 4583, "cancelled")
    r.do(f"n {n}"); s = r.state(); check("WIND: SW 5=" in s["text"][2:], f"{s['text']}")
    r.do("n 200"); a = r.state("text"); a = r.hex; r.do("w"); r.do("n 12"); r.state(); check(a[128 * 2:128 * 7] == r.hex[128 * 2:128 * 7], "the text drawn again is the same"); r.end()


def test_tuning():
    r = Radio("tune"); s = r.state(); check(s["step"] == 100, "step")
    s = r.key(RIGHT); check(s["bfo"] == 100 and s["tunes"] == 1, f"RIGHT, by the BFO alone {s}"); s = r.key(F, RIGHT); check(s["step"] == 1000 and s["bfo"] == 1100, f"{s}"); s = r.key(F); check(s["step"] == 10, "10 Hz")
    s = r.key(LEFT); check(s["bfo"] == 1090, "LEFT"); r.do(f"h {LEFT} 1500"); r.do("n 5"); s = r.state(); check(s["bfo"] < 1000, f"held {s['bfo']}")
    r.key(F, F); at = lambda s: s["freq"] * 1000 + s["bfo"]; was = at(r.state()); seen = set()
    for i in range(1, 31):
        s = r.key(RIGHT); check(at(s) == was + 1000 * i, f"each step {s}"); seen.add(s["freq"])
    check(1 < len(seen) <= 4, f"few retunes {seen}")
    for i in range(29, -31, -1):
        s = r.key(LEFT); check(at(s) == was + 1000 * i, f"down {s}")
    for f, ok in ((14467, 1), (149, 0), (150, 1), (26100, 1), (26101, 0), (99999, 0), (0, 0)):
        a = r.state()["freq"]; s = r.key(STAR, *map(int, str(f)), STAR); check(s["freq"] == (f if ok else a) and not s["entry"], f"typed {f} {s}")
        if ok: check(s["pre"] == 0 and s["bfo"] == 0, "no preset")
    for _ in range(20): s = r.key(RIGHT)
    check(s["freq"] == 26100, f"top {s}"); r.key(STAR, 1, 5, 0, STAR)
    for _ in range(20): s = r.key(LEFT)
    check(s["freq"] == 150, f"bottom {s}"); r.end()


def test_edges():
    """The widest shift, tuned to either end: the posts leave the screen."""
    for k in (LEFT, RIGHT):
        r = Radio(f"edge{k}"); s = r.key(1); check(s["shift"] == 850, f"{s}")
        for _ in range(6):
            r.do(f"k {k}"); r.do("n 14"); r.state(f"edge{k}")
        r.end()


def test_settings():
    r = Radio("set"); seen = []
    for _ in range(10): s = r.key(VM); seen.append((s["pre"], s["freq"], s["bfo"], s["baud"], s["shift"]))
    check(seen[1] == (3, 10100, 800, 50, 450) and seen[3] == (5, 14467, 300, 50, 450) and seen[4] == (6, 3585, 0, 45, 170) and seen[-1][0] == 1, f"presets {seen}")
    s = r.key(SIDE2); check(s["pre"] == 10, "previous wraps"); s = r.key(SIDE1); check(s["pre"] == 1, "next wraps")
    s = r.key(1); check(s["shift"] == 850, "shift"); s = r.key(1); check(s["shift"] == 85, "wraps"); s = r.key(2, SIDE2 + 100); check(s["baud"] == 45, "speed"); r.key(F, RIGHT, png="settings"); r.end()
    r = Radio("set", keep=True); s = r.state(); check((s["freq"], s["bfo"], s["baud"], s["shift"], s["step"], s["pre"]) == (4583, 1000, 45, 85, 1000, 1), f"kept {s}"); r.end()


def case(t):
    global fails, checks
    fails = checks = 0
    t()
    return t.__name__, checks, fails


if __name__ == "__main__":
    build()
    with concurrent.futures.ProcessPoolExecutor(5) as pool:
        res = list(pool.map(case, (test_decode, test_ham, test_screens, test_tuning, test_settings, test_edges)))
    for n, c, f in res:
        print(f"{n}: {c} checks, {f} failed")
    sys.exit(any(f for _, _, f in res))
