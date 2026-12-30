/* Copyright 2026 Johan Denoyer (F4WAT) - https://github.com/jdenoy
 * Host test of KISS BT: the Bluetooth side of ../../kisstnc/kisstnc_app.c with a
 * scripted BLE chip. The modem itself is tested by ../../kisstnc/test.
 *   (cd .. && python3 ../kisstnc/gen_assets.py /tmp/a.bin kissbt_assets.h bt)
 *   clang -std=gnu11 -fsanitize=address,undefined -I. -I.. -o /tmp/t test_kissbt.c && /tmp/t /tmp/a.bin */
#define HOST_TEST
#define BT_HOST
#define KISS_BT
#define _Static_assert(...) struct host_unused      /* 32-bit layout checks */
#define section(x) used
#include <stdio.h>
#include <string.h>
#include "../../kisstnc/kisstnc_app.c"

static uint32_t ra[64], rv[64]; static int rn;
uint32_t *host_regp(uint32_t a)
{
    for (int i = 0; i < rn; i++) if (ra[i] == a) return &rv[i];
    ra[rn] = a; return &rv[rn++];
}
static uint64_t hc; static uint16_t r33;
static uint8_t as[4096]; static size_t nas;
static uint8_t out[8192]; static uint32_t ot[8192]; static int on;
static int step, checks, fails, ntx, r33n, pwr, inj; static uint32_t tstep, tfeed; static bool k10; static char last[40];
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL l.%d: %s\n", __LINE__, #c); } } while (0)

uint32_t host_systval(void) { hc += 1250; return SYST_LOAD - (uint32_t)(hc % (SYST_LOAD + 1u)); }
static uint32_t ticks(void) { return (uint32_t)(hc / 48000u); }
void host_tx(uint8_t b) { CHECK(r33 & 2u); CHECK(on < 8192); ot[on] = ticks(); out[on++] = b; hc += 4167; }
static void feed(const void *v, int n)
{
    const uint8_t *p = v; uint32_t *c = host_regp(0x4002000Cu);
    while (n--) { bt_ring[(BT_RING - *c) % BT_RING] = *p++; *c = *c == 1u ? BT_RING : *c - 1u; }
    tfeed = ticks();
}
static void nop(void) {} static void nopb(bool b) { (void)b; } static void nop8(uint8_t v) { (void)v; }
static void dly(uint32_t m) { hc += (uint64_t)m * 48000u; }
static void pn(const char *s, uint8_t a, uint8_t b, uint8_t l) { (void)a; (void)b; (void)l; strcpy(last, s); }
static void pi(const char *s, uint8_t x, uint8_t l, bool a, bool f, uint8_t e) { (void)s; (void)x; (void)l; (void)a; (void)f; (void)e; }
static uint16_t bkr(uint8_t r) { return r == 0x33 ? r33 : 0; }
static void air(void);
static void bkw(uint8_t r, uint16_t v) { (void)v; if (r == 0x33) r33n++; if (r == 0x71) air(); }
/* BT_EN stays on and PB10 stays with the USART during a transmission. */
static void txset(void) { CHECK(r33 & 2u); CHECK(((*host_regp(0x50000400u) >> 20) & 3u) == 2u); }
static void txtone(uint16_t h) { (void)h; ntx++; }
static uint8_t txst(void) { return 0; }
static uint32_t rnd(void) { return 0; }
static int16_t rssi(void) { return -90; }
static uint32_t rxf(void) { return 14480000u; }
static char *u32(char *d, uint32_t v) { return d + snprintf(d, 11, "%u", v); }
static uint16_t ard(uint16_t o, void *b, uint16_t n) { CHECK(o + n <= nas + TEXT_MAX); memcpy(b, as + o, n); return n; }
static void cfgl(uint8_t *b, uint8_t n) { memset(b, 0xFF, n); }
static void cfgs(const uint8_t *b, uint8_t n) { (void)b; (void)n; }
static void call(char *b, uint8_t n) { (void)n; strcpy(b, "F4WAT"); }
static int32_t ctl(uint8_t op, uint32_t a, void *o) { (void)o; if (!k10 || op != APP_RADIO_BT_POWER || a > 1u) return -1; r33 = (uint16_t)((r33 & ~2u) | (a << 1)); pwr++; return 0; }

static const uint8_t M800[] = "\xAB\xCD\x1A\0\x20\x03\x16\0001.00.12\0\0\0\0\0\0\0\0\0\x4B\3\0\0\0\xC0\x10\x20\xDC\xBA";
static const uint8_t M802[] = "\xAB\xCD\5\0\x22\3\1\0\0\x7F\xC6\xDC\xBA";
static const uint8_t UP[]   = "\xAB\xCD\5\0\x23\3\1\0\1\xB2\xDC\xDC\xBA";
static const uint8_t DOWN[] = "\xAB\xCD\5\0\x23\3\1\0\0\x3B\xCD\xDC\xBA";
static const uint8_t KISS[] = "\xC0\0\x82\xA0\x9A\x96\x62\x40\x60\x8C\x68\xAE\x82\xA8\x40\x61\3\xF0>hi\xC0";
#define F(x) feed(x, sizeof(x) - 1)
static void rx(int i, uint16_t n, uint8_t v)
{
    memset(g.rxq[i].buf, v, n); memcpy(g.rxq[i].buf + 7, "\x8C\x68\xAE\x82\xA8\x40\x60", 7); g.rxq[i].len = n; g.rxn = (uint8_t)(i + 1);
}

/* What the phone does while the radio transmits, at each tone change. */
static uint8_t snap[FRAME_MAX];
static void air(void)
{
    static uint32_t t0; static int n;
    if (!inj || !g.sending) return;
    if (!n) memcpy(snap, g.tx2, sizeof snap);
    CHECK(!memcmp(snap, g.tx2, sizeof snap));               /* the frame on the air is never touched */
    if (n && ticks() - t0 < 10u) return;
    t0 = ticks();
    if (inj == 1 && n < 2) feed(KISS + n * 9, n ? (int)sizeof(KISS) - 10 : 9);
    if (inj == 2) feed("\xC0\0AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA", 60); /* past the ring's size */
    if (inj == 3 && n == 0) F(DOWN);
    if (++n >= 8) { inj = 0; n = 0; }
}

/* One step every 400 ms, driven by the app reading its keys. */
static uint8_t key(void)
{
    static int mark;
    uint8_t k = APP_KEY_INVALID;
    if (ticks() - tstep < 400u) return k;
    tstep = ticks();
    switch (step++) {
    case 0: k = APP_KEY_3;                                  /* TX allowed at launch; RX only for the first steps */
            CHECK((r33 & 2u) && !g.rxOnly && !g.host && on == 0);
            CHECK(*host_regp(0x40020008u) == 0x20A1u && *host_regp(0x40004808u) == 417u && (*host_regp(0x40010008u) & 63u) == 0x0Bu);
            CHECK(((*host_regp(0x50000400u) >> 20) & 15u) == 10u);
            F(M800); break;
    case 1: CHECK(on == 32 && !memcmp(out, "\xAB\xCD\x18\0\x21\3\x14\0K10-KISS\0\0\0\0\0\0\0\0\0\0\0\0", 28));
            { uint16_t c = 0xFFFF; for (int i = 4; i < 28; i++) c = bt_crc(c, out[i]); c = (uint16_t)~c;
              CHECK(out[28] == (c & 255) && out[29] == c >> 8 && out[30] == 0xDC && out[31] == 0xBA); }
            F(M802); rx(0, 40, 0x55); mark = on; break;
    case 2: CHECK(!g.host && on == mark && g.nRx == 1);        /* nobody connected: nothing sent */
            F(UP); break;
    case 3: CHECK(g.host && !g.kIn && !g.txReady);
            mark = on; rx(0, 40, 0x55); F("\xC0\xFF"); kissPoll(); break;  /* a byte from the phone just now */
    case 4: CHECK(on - mark == 43 && out[mark] == 0xC0 && out[mark + 1] == 0 && out[on - 1] == 0xC0 && !memcmp(&out[mark + 2], g.rxq[0].buf, 40));
            CHECK(ot[mark] - tfeed >= QUIET_MS); CHECK(!strcmp(g.call, "F4WAT"));
            mark = on; rx(0, 300, 0xC0); break;                /* all escaped: the worst case */
    case 5: { int run = 1, max = 0, n = 0; for (int i = mark + 1; i <= on; i++) { if (i < on && ot[i] - ot[i - 1] < 50u) run++; else { if (run > max) max = run; run = 1; n++; } }
              CHECK(max < 180 && n >= 4); CHECK(on - mark == 3 + 7 + 293 * 2); }
            mark = on; rx(0, 20, 1); rx(1, 30, 2); break;
    case 6: CHECK(on - mark == 23 + 33 && out[mark + 2] == 1 && out[mark + 25] == 2 && ot[mark + 23] - ot[mark] >= 40u); CHECK(g.rxn == 0);
            F(KISS); break;
    case 7: CHECK(ntx == 0 && g.nLost == 1 && g.host);         /* RX only, by key 3 */
            k = APP_KEY_3; break;
    case 8: CHECK(!g.rxOnly); r33n = pwr = 0; F(KISS); break;
    case 9: CHECK(ntx == 1 && g.nTx == 1); CHECK((r33 & 2u) && g.host && r33n == 0 && pwr == 0);   /* the link stays up */
            F(DOWN); F(M800); F(M802); F(KISS); break;                  /* not connected: ignored */
    case 10: CHECK(ntx == 1 && !g.txReady); F(UP); F(DOWN); F(M800); F(M802); F(UP); F("\xC0\xC0"); break;
    case 11: CHECK(ntx == 1 && !g.txReady && g.host);          /* chip messages never become a frame */
            feed(KISS, 9); break;
    case 12: feed(KISS + 9, sizeof(KISS) - 10); break;         /* a frame in two writes */
    case 13: CHECK(ntx == 2); inj = 1; F(KISS); break;          /* a second frame during the first */
    case 14: case 15: case 16: break;
    case 17: CHECK(!inj && ntx == 4 && g.nTx == 4 && g.host); inj = 2; F(KISS); break;
    case 18: case 19: case 20: case 21: case 22: case 23: case 24: case 25: break;
    case 26: CHECK(!inj && ntx >= 5); mark = ntx; F("\xC0\xC0"); F(KISS); break;    /* a flood does not break the parser */
    case 27: case 28: break;
    case 29: CHECK(ntx > mark); mark = ntx; inj = 3; F(KISS); break;
    case 30: case 31: break;
    case 32: CHECK(!inj && ntx == mark + 1 && !g.host); k = APP_KEY_EXIT; break;    /* the phone left meanwhile */
    default: printf("no exit\n"); fails++; k = APP_KEY_EXIT;
    }
    return k;
}
static void launch(bool b, app_api_t *api) { k10 = b; memset(&g, 0, sizeof g); r33 = 0x8000; step = 0; on = 0; tstep = ticks(); app_main(api); }

int main(int argc, char **argv)
{
    static app_api_t api;
    FILE *f = fopen(argc > 1 ? argv[1] : "", "rb"); if (!f) return 2;
    nas = fread(as, 1, sizeof as, f); fclose(f);
    api.display_clear = api.status_clear = api.blit_full = api.blit_status = api.draw_battery = api.battery_sample = nop;
    api.backlight_on = api.backlight_update = api.tx_end = nop;
    api.get_key = key; api.delay_ms = dly; api.print_normal = pn; api.print_inverse = pi; api.rssi_dbm = rssi;
    api.bk_read = bkr; api.bk_write = bkw; api.set_af = nop8; api.audio_path = nopb; api.rx_freq = rxf; api.cfg_load = cfgl; api.cfg_save = cfgs;
    api.tx_state = txst; api.tx_set_params = txset; api.tx_tone = txtone; api.tx_mute = nopb; api.my_call = call;
    api.ticks_ms = ticks; api.rand32 = rnd; api.asset_read = ard; api.append_u32 = u32; api.radio_ctl = ctl;
    launch(false, &api);
    CHECK(!strcmp(last, "NEW K10 FW ONLY") && r33n == 0 && pwr == 0 && *host_regp(0x50000400u) == 0u);
    *host_regp(0x40021038u) = 1; *host_regp(0x40020008u) = 1; launch(true, &api);
    CHECK(!strcmp(last, "BT PORT IN USE") && r33n == 0 && pwr == 0 && step == 0);
    *host_regp(0x40021038u) = 0; *host_regp(0x40020008u) = 0; *host_regp(0x50000400u) = 0xFFFFFFFFu;
    launch(true, &api);
    CHECK(step == 33 && r33n == 0 && !(r33 & 2u));
    CHECK(*host_regp(0x40020008u) == 0u && *host_regp(0x4000480Cu) == 0u);      /* DMA and USART stopped */
    CHECK(*host_regp(0x50000400u) == 0xFF0FFFFFu && !(*host_regp(0x4002103Cu) & BT_USART3));
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
