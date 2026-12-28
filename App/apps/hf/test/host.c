/* Copyright 2026 Johan Denoyer (F4WAT) - https://github.com/jdenoy
 * Licensed under the Apache License, Version 2.0 (Apache-2.0).
 *
 * Host build (test_hf.py): the real app code on a stub of the firmware API and
 * of the Si4732, with the firmware's own fonts. The commands of the test come on
 * stdin: k N (a key pressed, then released), h N MS (held), s (state and screen),
 * u (memory writes fail), q (switch-off: no exit). */
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "app_api.h"
#include "fonts.h"

#define WIN 0x4B0
uint8_t __leaf_win[WIN];
uint8_t *const mem_buf = __leaf_win + WIN - 240;

/* ---- the Si4732: what the app has set in it ---- */
static uint16_t props[0x10000], tuned; static uint8_t arg1, func; static bool on; static int agc = -2; static unsigned blocks, tunes, patches;
bool chip(const uint8_t *c, unsigned n, uint8_t *r, unsigned rn, uint8_t *st)
{
    static bool stc; uint8_t a[16] = {0x80};
    if (c[0] != 0x01 && !on) { printf("CMD %02x while off\n", c[0]); }
    if (n > 8 || rn > 16) printf("CMD size\n");
    switch (c[0]) {
    case 0x01: on = true; agc = -2; func = c[1]; blocks = 0; memset(props, 0, sizeof props); break;
    case 0x11: on = false; break;
    case 0x15: case 0x16: if (!(func & 0x20)) printf("PATCH without patch mode\n"); if (++blocks == 1105) patches++; break;
    case 0x10: a[1] = 0x20; break;
    case 0x12: props[c[2] << 8 | c[3]] = (uint16_t)(c[4] << 8 | c[5]); break;
    case 0x40: tuned = (uint16_t)(c[2] << 8 | c[3]); arg1 = c[1]; stc = true; tunes++;
        if ((func & 0x20) && blocks != 1105) printf("TUNE with a patch of %u blocks\n", blocks);
        if (!!(func & 0x20) != !!(arg1 & 0xC0)) printf("TUNE in the wrong family\n");
        break;
    case 0x14: if (stc) a[0] |= 1; break;
    case 0x42: stc = false; break;
    case 0x43: a[4] = tuned == 9500 ? 83 : tuned == 9600 ? 95 : tuned == 9400 ? 70 : tuned == 9450 ? 62 : 52 + tuned % 7; a[5] = 20; break;   /* a few stations over the noise */
    case 0x48: if (n != 3 || c[1] > 1 || c[2] > 37) printf("AGC bad\n"); agc = c[1] ? c[2] : -1; break;
    case 0x80: case 0x81: break;
    default: printf("CMD %02x unknown\n", c[0]);
    }
    *st = a[0]; if (rn) memcpy(r, a, rn);
    return true;
}

/* ---- the firmware ---- */
static uint8_t fb[8][128], stat[128], assets[8192], saved[16], af, path; static size_t n_assets; static uint32_t now; static uint16_t r33 = 0x04;
static uint8_t key = APP_KEY_INVALID, lcd[8][128]; static uint32_t until; static bool nolog;
static uint8_t logrec[64][252]; static unsigned nlog; static unsigned log_size; static const app_log_queue_t *queue; static app_log_queue_t qcopy;
extern uint8_t ssb, bwIdx, stepIdx, smIdx, avc, gain, list, ask, entry, help, err; extern uint16_t freq; extern int16_t bfo, cal;
static unsigned leaf = 99; static const char *log_path;

bool host_leaf(uint8_t id)
{
    if (id == leaf) return true;
    leaf = id; memset(__leaf_win, 0xDE, WIN);
    if (id >= 10) { char n[40]; snprintf(n, sizeof n, "patch_leaf%u.bin", id - 10); FILE *f = fopen(n, "rb"); if (!f) { printf("LEAF past the end %u\n", id); exit(4); } fread(__leaf_win, 1, WIN, f); fclose(f); }
    return true;
}
void host_in_leaf(unsigned n) { if (n != leaf) { printf("LEAF %u runs, %u is in\n", n, leaf); exit(5); } }
static void px(bool st, int x, int y) { if (x < 0 || x > 127 || y < 0 || y > (st ? 7 : 55)) { printf("OUTSIDE %d %d\n", x, y); return; } if (st) stat[x] |= 1u << y; else fb[y / 8][x] |= 1u << (y % 8); }
static void h_tiny(const char *s, uint8_t x, uint8_t y, bool st, bool fill) { (void)fill; for (; *s; s++, x += 4) for (int i = 0; i < 3; i++) for (int j = 0; j < 6; j++) if (font3x5[*s - 32][i] >> j & 1) px(st, x + i, y + j); }
static void h_inv(const char *s, uint8_t x, uint8_t l, bool st, bool fill, uint8_t end) { h_tiny(s, x, l * 8 + 1, st, fill); uint8_t *b = st ? stat : fb[l]; b[x - 2] ^= 0x3E; for (int i = x - 1; i < end; i++) b[i] ^= 0x7F; b[end] ^= 0x3E; }
static char bold[8][20];
static void h_bold(const char *s, uint8_t a, uint8_t e, uint8_t l) { snprintf(bold[l], 20, "%s", s); int n = (int)strlen(s), x = a; if (e > a) x += ((e - a) - n * 7) / 2; if (x < 0) printf("OUTSIDE %s\n", s); for (; *s; s++, x += 7) if (*s > ' ') for (int i = 0; i < 6; i++) if (x + i + 1 > 127) printf("OUTSIDE %s\n", s); else fb[l][x + i + 1] |= font_bold[*s - 33][i]; }
static void digits(uint32_t f, uint8_t x, uint8_t l) { char t[20]; snprintf(t, sizeof t, "%u.%03u %02u", f / 100000, f / 100 % 1000, f % 100); h_bold(t, x, 0, l); }
static void h_dfreq(const char *s, uint8_t x, uint8_t y, bool st) { (void)st; h_bold(s, x, 0, y); }
static void h_clear(void) { memset(fb, 0, sizeof fb); memset(bold, 0, sizeof bold); } static void h_sclear(void) { memset(stat, 0, sizeof stat); }
static void nop(void) {}
/* The audio on PA4: 16-bit samples at 4 kHz (the file given), then silence. */
static int16_t *au; static size_t n_au; static uint64_t cyc; static bool cap;
static uint32_t h_cyc(void) { static uint64_t ms; cyc += 40; now += (uint32_t)(cyc / 48000 - ms); ms = cyc / 48000; return (uint32_t)cyc; }
static uint64_t au0;                            /* the audio starts when the ADC is first opened */
static void h_open(void) { if (!cap && !au0) au0 = cyc; cap = true; } static void h_close(void) { cap = false; }
static uint16_t h_smp(void) { if (!cap) printf("ADC not open\n"); cyc += 260; size_t i = (cyc - au0) / 12000; return (uint16_t)(2048 + (i < n_au ? au[i] / 8 : (int)(i % 3) - 1)); }
static unsigned blits, feeds, fpos = 1048;      /* whole-screen bursts, whole screens sent byte by byte */
static void h_blit(void) { memcpy(lcd, fb, sizeof fb); blits++; fpos = 9999; }
static bool h_feed(unsigned n)
{
    static uint8_t snap[1024];
    if (!n) { fpos = 0; memcpy(snap, fb, sizeof fb); return true; }
    if (fpos == 9999) printf("FEED after a blit\n");
    for (; n && fpos < 1048; n--, fpos++) { unsigned p = fpos / 131, c = fpos % 131; if (p && c > 2) lcd[p - 1][c - 3] = fb[p - 1][c - 3]; }
    if (fpos == 1048) { feeds++; if (memcmp(snap, fb, sizeof fb)) printf("FEED torn\n"); }
    return fpos < 1048;
}
extern uint16_t tone;
static void dump(void)
{
    printf("STATE {\"ssb\":%u,\"freq\":%u,\"bfo\":%d,\"cal\":%d,\"bw\":%u,\"step\":%u,\"list\":%u,\"ask\":%u,\"entry\":%u,\"help\":%u,\"err\":%u,"
           "\"tuned\":%u,\"arg1\":%u,\"func\":%u,\"chipbfo\":%d,\"mode\":%u,\"vol\":%u,\"tunes\":%u,\"patches\":%u,\"log\":%u,\"path\":%u,\"blits\":%u,\"feeds\":%u,\"cap\":%u,\"sm\":%u,\"tone\":%u,\"text\":\"%s%s%s%s\",\"gain\":%u,\"agc\":%d,\"now\":%u}\nSCREEN ",
           ssb, freq, bfo, cal, bwIdx, stepIdx, list, ask, entry, help, err, tuned, arg1, func, (int16_t)props[0x100], props[0x101], props[0x4000], tunes, patches, nlog, path, blits, feeds, cap, props[0x3302], tone, bold[1], bold[2], bold[3], bold[4], gain, agc, now);
    for (int x = 0; x < 128; x++) printf("%02x", stat[x]);
    for (int l = 0; l < 7; l++) for (int x = 0; x < 128; x++) printf("%02x", lcd[l][x]);
    printf("\n");
}
static void finish(void)
{
    FILE *f = fopen(log_path, "wb"); fwrite(&nlog, sizeof nlog, 1, f); fwrite(saved, 16, 1, f); fwrite(logrec, sizeof logrec, 1, f); fclose(f);
    printf("END path=%u af=%u r33=%u chip=%u cfg=", path, af, r33, on); for (int i = 0; i < 16; i++) printf("%02x", saved[i]); printf("\n"); fflush(stdout);
}
static uint8_t h_key(void)
{
    static uint32_t rest; static bool started; static unsigned idle;
    if (idle) { idle--; return APP_KEY_INVALID; }
    if (!started) { started = true; return key; }       /* the key held at launch: none */
    if (key != APP_KEY_INVALID) { if (now < until) return key; key = APP_KEY_INVALID; rest = now + 90; return key; }
    if (now < rest) return key;
    char l[80];
    for (;;) {
        printf(">\n"); fflush(stdout);
        if (!fgets(l, sizeof l, stdin)) { exit(0); }
        unsigned k = 0, ms = 60;
        if (l[0] == 's') { dump(); continue; }
        if (l[0] == 'u') { nolog = true; continue; }
        if (l[0] == 'q') { finish(); exit(0); }
        if (l[0] == 'n') { idle = (unsigned)atoi(l + 1); return APP_KEY_INVALID; }     /* no key for that many reads */
        if (l[0] == 'w') { return APP_KEY_WAKE; }
        sscanf(l + 1, "%u %u", &k, &ms); key = (uint8_t)k; until = now + ms; return key;
    }
}
static void h_delay(uint32_t ms) { now += ms; } static uint32_t h_ticks(void) { return now; }
static uint16_t h_rd(uint8_t r) { return r == 0x33 ? r33 : 0x6000; } static void h_wr(uint8_t r, uint16_t v) { if (r == 0x33) r33 = v; }
static void h_af(uint8_t m) { af = m; } static void h_path(bool o) { path = o; }
static void h_load(uint8_t *b, uint8_t n) { memcpy(b, saved, n); } static void h_save(const uint8_t *b, uint8_t n) { if (n > 16) printf("CFG size\n"); memcpy(saved, b, n); }
static uint16_t h_asset(uint16_t o, void *b, uint16_t n) { if (o + n > n_assets) { printf("ASSET past the end %u\n", o); return 0; } memcpy(b, assets + o, n); return n; }
static char *h_u32(char *o, uint32_t v) { return o + sprintf(o, "%u", v); }
static uint64_t h_div(uint32_t n, uint32_t d) { return (uint64_t)(n % d) << 32 | n / d; }
static int32_t h_log(uint8_t op, uint32_t arg, void *rec)
{
    const unsigned q = queue ? *queue->count : 0;
    if (op == APP_LOG_OPEN) {
        if (arg > APP_LOG_REC_MAX || arg % 4) printf("LOG size\n");
        log_size = arg; queue = NULL; if (rec) { qcopy = *(app_log_queue_t *)rec; queue = &qcopy; }
        if (nolog) return APP_LOG_NO_AREA;
    } else if (op == APP_LOG_READ) {
        if (!log_size) printf("LOG not open\n");
        if (arg >= nlog) return APP_LOG_BAD_ARG;
        memcpy(rec, logrec[nlog - 1 - arg], log_size); return (int32_t)log_size;
    } else if (op == APP_LOG_FLUSH) {
        while (queue && *queue->count) {
            if (nlog == 32) { memmove(logrec, logrec[16], sizeof logrec / 4); nlog = 16; }     /* a sector is erased */
            memcpy(logrec[nlog++], queue->rec[*queue->count - 1], log_size); (*queue->count)--;
        }
        return (int32_t)nlog;
    } else printf("LOG op\n");
    return (int32_t)(q + nlog);
}
void app_main(const app_api_t *);
int main(int argc, char **argv)
{
    static app_api_t api;       /* every service the app must not use stays NULL */
    FILE *f = fopen("hf_assets.bin", "rb"); n_assets = fread(assets, 1, sizeof assets, f); fclose(f);
    memset(saved, 0xFF, 16); log_path = argv[1]; (void)argc;
    if ((f = fopen(log_path, "rb"))) { fread(&nlog, sizeof nlog, 1, f); fread(saved, 16, 1, f); fread(logrec, sizeof logrec, 1, f); fclose(f); }
    api.fb = fb; api.display_clear = h_clear; api.status_clear = h_sclear; api.print_bold = h_bold; api.print_tiny = h_tiny; api.print_inverse = h_inv;
    api.blit_full = h_blit; api.blit_status = nop; api.get_key = h_key; api.delay_ms = h_delay; api.ticks_ms = h_ticks; api.display_freq = h_dfreq; api.draw_frequency = digits;
    api.bk_read = h_rd; api.bk_write = h_wr; api.set_af = h_af; api.audio_path = h_path; api.cfg_load = h_load; api.cfg_save = h_save; api.draw_battery = nop;
    api.battery_sample = nop; api.backlight_on = nop; api.backlight_update = nop; api.asset_read = h_asset; api.append_u32 = h_u32; api.uidivmod = h_div;
    if (argc > 2 && (f = fopen(argv[2], "rb"))) { au = malloc(4000000); n_au = fread(au, 2, 2000000, f); fclose(f); }
    api.cycles_48mhz = h_cyc; api.af_capture_open = h_open; api.af_capture_close = h_close; api.af_capture_sample = h_smp;
    api.lcd_feed = h_feed; api.viewer_update = nop;
    api.leaf_load = host_leaf; api.rec_log = h_log;
    app_main(&api); finish(); return 0;
}
