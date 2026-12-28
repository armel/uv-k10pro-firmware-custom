/* Copyright 2026 Johan Denoyer (F4WAT) - https://github.com/jdenoy
 * Licensed under the Apache License, Version 2.0 (Apache-2.0).
 *
 * Host build (test_rtty.py): the real app code on a stub of the firmware API and of
 * the Si4732, with the firmware's own font. The audio is a file: 16-bit samples, 4 kHz.
 * Commands on stdin: k N (a key pressed, then released), h N MS (held), n N (no key for
 * N reads, 40 ms each), w (wake), s (state and screen). */
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "rtty_app.h"
#include "fonts.h"
#ifndef WIN
#error WIN
#endif
uint8_t __leaf_win[WIN];

static uint16_t props[0x10000], tuned; static uint8_t arg1, func; static bool on; static unsigned blocks, tunes;
bool chip(const uint8_t *c, unsigned n, uint8_t *r, unsigned rn, uint8_t *pst)
{
    static bool stc; uint8_t a[16] = {0x80};
    if (c[0] != 0x01 && !on) printf("CMD %02x while off\n", c[0]);
    if (n > 8 || rn > 8) printf("CMD size\n");
    switch (c[0]) {
    case 0x01: on = true; func = c[1]; blocks = 0; break;
    case 0x11: on = false; break;
    case 0x15: case 0x16: blocks++; break;
    case 0x12: props[c[2] << 8 | c[3]] = (uint16_t)(c[4] << 8 | c[5]); break;
    case 0x40: tuned = (uint16_t)(c[2] << 8 | c[3]); arg1 = c[1]; stc = true; tunes++; if (blocks != 1105) printf("TUNE with a patch of %u blocks\n", blocks); break;
    case 0x14: if (stc) a[0] |= 1; break;
    case 0x42: stc = false; break;
    case 0x80: case 0x81: break;
    default: printf("CMD %02x unknown\n", c[0]);
    }
    *pst = a[0]; if (rn) memcpy(r, a, rn);
    return true;
}

static uint8_t fb[8][128], stat[128], lcd[8][128], assets[8192], saved[16], af, path, key = APP_KEY_INVALID;
static size_t n_assets; static uint32_t now, until; static uint16_t r33 = 0x04, r47 = 0x6040; static unsigned leaf = 99; static const char *cfg_path;
bool host_leaf(uint8_t id)
{
    if (id == leaf) return true;
    leaf = id; memset(__leaf_win, 0xDE, WIN);
    if (id >= 3) { char n[40]; snprintf(n, sizeof n, "patch_leaf%u.bin", id - 3); FILE *f = fopen(n, "rb"); if (!f) { printf("LEAF past the end %u\n", id); exit(4); } fread(__leaf_win, 1, WIN, f); fclose(f); }
    return true;
}
void host_in_leaf(unsigned n) { if (n != leaf) { printf("LEAF %u runs, %u is in\n", n, leaf); exit(5); } }
static void h_tiny(const char *s, uint8_t x0, uint8_t y, bool st, bool fill)
{
    (void)fill; int x = x0;
    for (; *s; s++, x += 4) {
        if (*s < 32 || *s > 126) { printf("GLYPH %d\n", *s); continue; }
        for (int i = 0; i < 3; i++) for (int j = 0; j < 6; j++) if (font3x5[*s - 32][i] >> j & 1) { if (x + i > 127 || y + j > (st ? 7 : 55)) printf("OUTSIDE %s\n", s); else (st ? stat : fb[(y + j) / 8])[x + i] |= 1u << ((y + j) % 8); }
    }
}
static void h_inv(const char *s, uint8_t x, uint8_t l, bool st, bool fill, uint8_t end) { h_tiny(s, x, l * 8 + 1, st, fill); uint8_t *b = st ? stat : fb[l]; b[x - 2] ^= 0x3E; for (int i = x - 1; i < end; i++) b[i] ^= 0x7F; b[end] ^= 0x3E; }
static void h_bold(const char *s, uint8_t a, uint8_t e, uint8_t l) { (void)a; (void)e; h_tiny(s, (uint8_t)(64 - 2 * strlen(s)), l * 8 + 1, false, true); }
static void h_clear(void) { memset(fb, 0, sizeof fb); } static void h_sclear(void) { memset(stat, 0, sizeof stat); } static void nop(void) {}
static int16_t *au; static size_t n_au; static uint64_t cyc, au0; static bool cap;
static uint32_t h_cyc(void) { static uint64_t ms; cyc += 40; now += (uint32_t)(cyc / 48000 - ms); ms = cyc / 48000; return (uint32_t)cyc; }
static void h_open(void) { if (!cap && !au0) au0 = cyc; cap = true; } static void h_close(void) { cap = false; }
static uint16_t h_smp(void) { static uint32_t seed; if (!cap) printf("ADC not open\n"); cyc += 260; size_t i = (cyc - au0) / 12000; return (uint16_t)(2048 + (i < n_au ? au[i] / 8 : (seed = seed * 1103515245u + 12345u, (int)(seed >> 20) % 21 - 10))); }
static unsigned feeds, fpos = 1048;
static void h_blit(void) { memcpy(lcd, fb, sizeof fb); }
static bool h_feed(unsigned n) { if (!n) { fpos = 0; return true; } for (; n && fpos < 1048; n--, fpos++) { unsigned p = fpos / 131, c = fpos % 131; if (p && c > 2) lcd[p - 1][c - 3] = fb[p - 1][c - 3]; } if (fpos == 1048) feeds++; return fpos < 1048; }
static void dump(void)
{
    printf("STATE {\"freq\":%u,\"bfo\":%d,\"baud\":%u,\"shift\":%u,\"step\":%u,\"pre\":%u,\"entry\":%u,\"ekhz\":%u,\"help\":%u,\"err\":%u,\"tuned\":%u,\"arg1\":%u,\"chipbfo\":%d,\"mode\":%u,\"vol\":%u,\"sm\":%u,\"tunes\":%u,\"cap\":%u,\"path\":%u,\"feeds\":%u,\"now\":%u,\"text\":[",
           freq, bfo, baud, SHIFT[shift], STEP[step], pre, entry, ekhz, help, err, tuned, arg1, (int16_t)props[0x100], props[0x101], props[0x4000], props[0x3302], tunes, cap, path, feeds, now);
    for (unsigned i = 0; i < ROWS; i++) { printf("%s\"", i ? "," : ""); for (const uint8_t *t = text[i]; *t; t++) printf(*t == '"' || *t == '\\' ? "\\%c" : "%c", *t); printf("\""); }
    printf("]}\nSCREEN "); for (int x = 0; x < 128; x++) printf("%02x", stat[x]);
    for (int l = 0; l < 7; l++) for (int x = 0; x < 128; x++) printf("%02x", lcd[l][x]);
    printf("\n");
}
static uint8_t h_key(void)
{
    static uint32_t rest; static unsigned idle; char l[80];
    if (idle) { idle--; return APP_KEY_INVALID; }
    if (key != APP_KEY_INVALID) { if (now < until) return key; key = APP_KEY_INVALID; rest = now + 90; return key; }
    if (now < rest) return key;
    for (;;) {
        printf(">\n"); fflush(stdout);
        if (!fgets(l, sizeof l, stdin)) exit(0);
        unsigned k = 0, ms = 60;
        if (l[0] == 's') { dump(); continue; }
        if (l[0] == 'n') { idle = (unsigned)atoi(l + 1); return APP_KEY_INVALID; }
        if (l[0] == 'w') return APP_KEY_WAKE;
        sscanf(l + 1, "%u %u", &k, &ms); key = (uint8_t)k; until = now + ms; return key;
    }
}
static void h_delay(uint32_t ms) { now += ms; cyc += ms * 48000ull; }
static uint16_t h_rd(uint8_t r) { return r == 0x33 ? r33 : r47; } static void h_wr(uint8_t r, uint16_t v) { if (r == 0x33) r33 = v; else r47 = v; }
static void h_af(uint8_t m) { af = m; r47 = m; } static void h_path(bool o) { path = o; }
static void h_load(uint8_t *b, uint8_t n) { memcpy(b, saved, n); } static void h_save(const uint8_t *b, uint8_t n) { if (n > 16) printf("CFG size\n"); memcpy(saved, b, n); }
static uint16_t h_asset(uint16_t o, void *b, uint16_t n) { if (o + n > n_assets) { printf("ASSET past the end %u\n", o); return 0; } memcpy(b, assets + o, n); return n; }
static char *h_u32(char *o, uint32_t v) { return o + sprintf(o, "%u", v); }
static uint64_t h_div(uint32_t n, uint32_t d) { return (uint64_t)(n % d) << 32 | n / d; }
void app_main(const app_api_t *);
int main(int argc, char **argv)
{
    static app_api_t api;       /* every service the app must not use stays NULL */
    FILE *f = fopen("rtty_assets.bin", "rb"); n_assets = fread(assets, 1, sizeof assets, f); fclose(f);
    memset(saved, 0xFF, 16); cfg_path = argv[1];
    if ((f = fopen(cfg_path, "rb"))) { fread(saved, 16, 1, f); fclose(f); }
    if (argc > 2 && (f = fopen(argv[2], "rb"))) { au = malloc(8000000); n_au = fread(au, 2, 4000000, f); fclose(f); }
    api.fb = fb; api.display_clear = h_clear; api.status_clear = h_sclear; api.print_bold = h_bold; api.print_tiny = h_tiny; api.print_inverse = h_inv; api.blit_full = h_blit;
    api.get_key = h_key; api.delay_ms = h_delay; api.bk_read = h_rd; api.bk_write = h_wr; api.set_af = h_af; api.audio_path = h_path; api.cfg_load = h_load; api.cfg_save = h_save;
    api.draw_battery = nop; api.battery_sample = nop; api.backlight_on = nop; api.backlight_update = nop; api.asset_read = h_asset; api.append_u32 = h_u32; api.uidivmod = h_div;
    api.cycles_48mhz = h_cyc; api.af_capture_open = h_open; api.af_capture_close = h_close; api.af_capture_sample = h_smp; api.lcd_feed = h_feed; api.viewer_update = nop; api.leaf_load = host_leaf;
    app_main(&api);
    f = fopen(cfg_path, "wb"); fwrite(saved, 16, 1, f); fclose(f);
    printf("END path=%u r47=%x r33=%u chip=%u cap=%u\n", path, r47, r33, on, cap); return 0;
}
