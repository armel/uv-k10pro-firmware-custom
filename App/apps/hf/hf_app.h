/* Copyright 2026 Johan Denoyer (F4WAT) - https://github.com/jdenoy
 * Derived in part from F4WAT's si4732test and Armel F4HWN's UV-K10 paged
 * overlay framework. Licensed under the Apache License, Version 2.0 (Apache-2.0).
 *
 * HF: paged overlay bigapp. A continuous MW / SW receiver on the Si4732 alone,
 * AM + USB / LSB / CW (no FM, no broadcast features). The resident root holds
 * the bit-bang I2C driver, the receiver engine, the key loop and the shared
 * state; code leaves (LEAF_UI screen, LEAF_CTL controls) are
 * swapped into the overlay window. More leaves (memories, bands) are meant to
 * be added later without growing the resident root.
 */
#ifndef HF_APP_H
#define HF_APP_H

#include <stddef.h>
#include "../app_api.h"
#include "hf_assets.h"

/* leaf ids, in the order build.sh links them. LEAF_UI/CTL are CODE leaves;
 * the patch data leaves (PATCH_FIRST_LEAF_ID.. in patch_map.h) are raw bytes
 * the resident loader reads with leaf_load, never executed. */
#define LEAF_UI   0u                  /* screen + dec */
#define LEAF_CTL  1u                  /* BW / soft mute / AVC, direct kHz entry, S-meter, config (2.7). Seek (ex leaf 1) removed in 2.9 */
/* The two arrows of the K10 are LEFT and RIGHT (2.17): RIGHT increases, as nav_dir(). */
#define KEY_LEFT  APP_KEY_UP
#define KEY_RIGHT APP_KEY_DOWN

#define LEAF_LIST 2u                  /* memories and presets: screen (2.14) */
#define LEAF_MEM  3u                  /* memories and presets: keys, storage (2.14) */
#define LEAF_TUNE 4u                  /* tuning step (ex root), band jump, config (2.14) */
#define LEAF_CAL  5u                  /* calibration (2.14) */
#define LEAF_SCOPE 6u                 /* band scope (2.15) */
#define GAIN_MAX  10u                 /* gain: 0 automatic, 1 the most to 10 the least */
#define LEAF_CW   7u                  /* CW decoder: listening (2.19) */
#define LEAF_CWDRAW 9u                /* CW decoder: screen (2.23) */
#define LEAF_CWUI 8u                  /* CW decoder: text, keys (2.19). The patch data leaves follow: PATCH_FIRST_LEAF_ID in gen_assets.py */

/* Overlay window base: where leaf_load drops a leaf. The resident patch loader
 * reads the patch data leaves here. Provided by app.ld (= LEAF_WIN_VMA). */
extern uint8_t __leaf_win[];

/* The memories, while LEAF_LIST or LEAF_MEM runs: the end of the window (app.ld). */
#define MEMS      40u
#define MEM_BYTES 240u
extern uint8_t __mem_buf[];

/* The band table (gen_assets.py), 14 B a band. start: the frequency the band
 * jump goes to, plus BAND_HAM on an amateur band. n: not terminated in the table. */
typedef struct{uint16_t lo,hi,start;char n[9];}band_t;
#define BAND_LEN 14u
#define BAND_HAM 0x8000u

/* CW is USB-based: a BFO offset turns the carrier into an audible tone, with a
 * narrow audio bandwidth. `tone` is its pitch in Hz: CW_LOW or CW_HIGH (1). ssb == 3 selects CW (ssb: 0=AM, 1=USB, 2=LSB, 3=CW). */
#define CW_LOW  700u
#define CW_HIGH 950u                  /* where the CW filters are the loudest (recordings of 2026-12) */

/* SSB/CW fine tuning: the BFO covers +/- BFO_WIN Hz around the VFO before a
 * retune (2.11; was 1 kHz). 13800 (15000 until 2.13, 14000 until 2.22) + CW_HIGH + the largest
 * calibration (CAL_MAX at 26.1 MHz: 1593 Hz) stay under the chip's 16383 Hz BFO
 * limit. A retune lands the BFO BFO_LAND Hz on the other side (2.12), so
 * tuning on in the same direction gets 24 kHz before the next retune and
 * turning back gets 4 kHz. */
#define BFO_WIN  13800
#define BFO_LAND 10000

/* Calibration limit, in the units of cal: 61 ppm. */
#define CAL_MAX 1000

/* full Si4732 AM coverage, continuous (kHz) */
#define AM_LO 150u
#define AM_HI 26100u

/* Help pages in the asset area (gen_assets.py): HELP_LINES lines of 32 B each. */
#define HELP_LINES 6u
#define HELP_PAGES ((uint8_t)(HELP_LEN/(HELP_LINES*32u)))

#define NSTEP 6u
#define STEP_KHZ() ((uint16_t)stepKHz[stepIdx])   /* AM step in kHz (applied as-is) */

/* ---- shared state, resident in the root (persists across leaf swaps) ---- */
extern const app_api_t *A;
extern uint8_t  ssb;                  /* 0 = AM, 1 = USB, 2 = LSB, 3 = CW */
extern uint16_t freq;                 /* tuned frequency in kHz */
extern uint8_t  stepIdx;              /* step index 0..5 -> stepKHz[] */
extern uint8_t  entry;                /* direct-entry mode: 0 off, 1 typing */
extern uint8_t  help;                 /* help screen (MENU): 0 off, else the page shown, 1..HELP_PAGES */
extern uint8_t  list;                 /* the list on screen (VM): 0 none, 1 memories, 2 presets */
extern uint8_t  ask;                  /* its message: 1 replace? 2 delete? 3 not saved */
extern uint8_t  sel[2];               /* its row, memories and presets, kept while the app runs */
extern uint32_t ekhz;                 /* accumulated kHz value during entry */
extern uint8_t  err;                  /* 0 ok, 1 no ACK, 2 CTS timeout, 3 wrong part */
extern uint8_t  st;                   /* last Si4732 status byte */
extern const uint8_t stepKHz[6];
extern int16_t  bfo;                  /* SSB/CW fine-tune offset, Hz (folded into the displayed freq) */
extern uint8_t  gain;                 /* RF gain (GAIN_MAX) */
extern int16_t  cal;                  /* crystal correction, 1/16384 Hz per kHz tuned (leaf_cal.c); SSB/CW only */
extern const uint16_t stepHz[6];      /* SSB/CW tuning steps, Hz */
extern uint8_t  bwIdx;                /* bandwidth index within the current mode's set */
extern uint16_t tone;                 /* CW: the pitch of a station on the frequency shown, Hz */
extern uint8_t  smIdx;                /* soft-mute level: 0 off, 1, 2 */
extern uint8_t  avc;                  /* SSB/CW AVC: 0 off, 1 on (A/B key) */
extern uint16_t amFreq;               /* last tuned frequency in kHz (UI leaf writes it on direct entry) */

/* ---- root services the leaf calls (resident) ---- */
bool      cmd(const uint8_t *c, unsigned n, uint8_t *r, unsigned rn);
void      prop(uint16_t p, uint16_t v);
void      clampf(int32_t f);
void      tune(void);                 /* AM/SSB tune + wait STC (UI leaf direct entry calls it) */
void      setbfo(void);               /* SSB/CW BFO = fine offset + CW tone + calibration */

/* ---- leaf entry points (root calls after leaf_load of the matching leaf) ---- */
void hf_draw(void);                   /* LEAF_UI:   full screen but the S-meter (help / entry / AM / USB / LSB / CW); blits only in help and entry */
void hf_dsp(uint8_t key);             /* LEAF_CTL:  cycle (BAND/SIDE3) or just apply (0) bandwidth + soft mute + AVC */
void hf_entry(uint8_t k);             /* LEAF_CTL:  one fresh keypress of direct kHz entry (no drawing) */
extern bool feeding;                  /* the screen is going out a byte at a time (hf_idle) */
void hf_idle(void);                   /* LEAF_CTL:  the key loop's 30 ms, with the screen's bytes */
void hf_meter(void);                  /* LEAF_CTL:  S-meter (AM_RSQ_STATUS) on lines 3+5 + blit; no-op in entry and help */
void hf_cfg(uint8_t save);            /* LEAF_TUNE: 0 = load the 10 config bytes into the state, 1 = save them if changed */
void hf_show(void);                   /* LEAF_LIST: the screen of the memories or presets */
bool hf_list(uint8_t k);              /* LEAF_MEM:  one key of them; true = tune to the new state */
void hf_step(int32_t dir);            /* LEAF_TUNE: one step up (1) or down (-1), tuned */
void hf_band(bool up);                /* LEAF_TUNE: the state goes to the next / previous band, the root tunes */
void hf_cal(bool run);                /* LEAF_CAL:  false = ready the state, the root tunes, then true = the calibration screen */
void hf_msg(bool patch);              /* LEAF_CAL:  the start-up screen, or the one of the patch load */
void hf_settle(bool show);            /* LEAF_CAL:  500 ms crystal settling (true = HF INIT screen with progress bar) */
void hf_post(void);                   /* LEAF_CAL:  GET_REV (AM) + RX_VOLUME + AM_AVC_MAX_GAIN + GPO2 */
void hf_scope(void);                  /* LEAF_SCOPE: the band scope until closed; the root tunes */
void hf_cwdraw(void *state);          /* LEAF_CWDRAW: the decoder's screen */
#define CW_STATE 256u                 /* bytes of the decoder's state (cw_app_t, cw_core.h) */
void hf_cw(void *state);              /* LEAF_CW:    listens until a character or a key */
uint8_t hf_cwui(void *state);         /* LEAF_CWUI:  deals with it; 0 = closed, the root tunes; 1 = listen; 2 = draw first */

#endif /* HF_APP_H */
