/* Copyright 2026 Johan Denoyer (F4WAT) - https://github.com/jdenoy
 * Derived in part from Armel F4HWN's UV-K10 paged overlay framework.
 * Licensed under the Apache License, Version 2.0 (Apache-2.0).
 *
 * RTTY: what the root (rtty_app.c) and the leaves share.
 */
#ifndef RTTY_APP_H
#define RTTY_APP_H

#include <stddef.h>
#include "../app_api.h"
#include "rtty_assets.h"
#ifndef RTTY_RX_LEAF
#define RT_NO_CODE                    /* the types only */
#endif
#include "rtty_core.h"

#define LEAF_RX 0u                    /* listening */
#define LEAF_UI 1u                    /* keys, settings */
#define LEAF_DRAW 2u                  /* screens, power up, search of the pitch. The patch data leaves follow: PATCH_FIRST_LEAF_ID in gen_assets.py */

/* The two arrows of the K10 are LEFT and RIGHT: RIGHT increases, as in the HF app. */
#define KEY_LEFT  APP_KEY_UP
#define KEY_RIGHT APP_KEY_DOWN

#define AM_LO 150u
#define AM_HI 26100u
#define TONE  1000                    /* Hz: the middle of the two tones of a station on the frequency shown */
#define BFO_WIN 13800                 /* the BFO covers this much either way, then the chip is retuned */

#define ROWS 5u                       /* the text: lines 1 to 5 of the screen */
#define COLS 32u
#define SYNC_X 107u                   /* fb[0]: the state of the decoder, from this column */

/* A preset (gen_assets.py), 20 B. hz10: over khz, 10 Hz. name: ends with a 0. */
typedef struct{uint16_t khz;uint8_t hz10,baud,shift;char name[15];}preset_t;
#define PRESET_LEN 20u
#define NPRESET ((uint8_t)(PRESETS_LEN/PRESET_LEN))

/* Help pages (gen_assets.py): HELP_LINES lines of 32 B each. */
#define HELP_LINES 6u
#define HELP_PAGES ((uint8_t)(HELP_LEN/(HELP_LINES*32u)))

extern uint8_t __leaf_win[];
extern const app_api_t *A;
#define NSHIFT 4u
#define NSTEP  3u
extern const uint16_t SHIFT[NSHIFT],STEP[NSTEP]; /* Hz */
extern uint8_t  shift,step;           /* their places in SHIFT and STEP */
extern uint8_t  pre;                  /* preset + 1, 0: none */
extern bool     entry;                /* a frequency is being typed: ekhz */
extern uint32_t ekhz;
extern uint16_t freq;
extern int16_t  bfo;
extern uint8_t  err,st;               /* st: the chip's last status byte */
extern uint8_t  text[ROWS][COLS+1u],col; /* the last row is being written, at col */
extern bool     figs;                 /* figures shift */
extern uint8_t  baud;                 /* 45 or 50 */
extern uint8_t  help;                 /* 0, or the help page shown: the text is not drawn meanwhile */

/* root services */
bool cmd(const uint8_t *c,unsigned n,uint8_t *r,unsigned rn);
void prop(uint16_t p,uint16_t v);

/* leaf entry points: the root loads the leaf first */
#define KEY_FIND 0xfcu                /* not a key: time to look for another pitch */
uint8_t rx_run(rtty_t *r);            /* LEAF_RX: decodes until a key, which it returns, or KEY_FIND */
void ui_start(rtty_t *r);             /* LEAF_UI: loads the settings */
bool ui_key(rtty_t *r,uint8_t k);     /* LEAF_UI: one key; KEY_FIND: tunes; false = quit */
void dr_draw(void);                   /* LEAF_DRAW: the whole screen */
void dr_find(rtty_t *r);              /* LEAF_DRAW: rt_find() */
bool dr_power(bool patched);          /* LEAF_DRAW: false: the start-up screen, then the chip on, ready for the patch; true: the rest */

#endif /* RTTY_APP_H */
