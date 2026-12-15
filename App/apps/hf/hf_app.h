/* Copyright 2026 Johan Denoyer (F4WAT) - https://github.com/jdenoy
 * Derived in part from F4WAT's si4732test and Armel F4HWN's UV-K10 paged
 * overlay framework. Licensed under the Apache License, Version 2.0 (Apache-2.0).
 *
 * HF: paged overlay bigapp. A continuous FM / AM receiver on the Si4732 alone.
 * The resident root holds the bit-bang I2C driver, the receiver engine, the key
 * loop and the shared state; one leaf (LEAF_UI) holds the screen, the RDS poll
 * and the seek, swapped into the overlay window. This is the iso-behaviour
 * paged form of the former single-blob HF: more leaves (SSB, memories, bands)
 * are meant to be added later without growing the resident root.
 */
#ifndef HF_APP_H
#define HF_APP_H

#include <stddef.h>
#include "../app_api.h"
#include "hf_assets.h"

/* leaf ids, in the order build.sh links them. LEAF_UI is the only CODE leaf;
 * the patch data leaves (PATCH_FIRST_LEAF_ID.. in patch_map.h) are raw bytes
 * the resident loader reads with leaf_load, never executed. */
#define LEAF_UI  0u                   /* screen + seek + dec */
#define LEAF_RDS 1u                   /* RDS FIFO drain */

/* Overlay window base: where leaf_load drops a leaf. The resident patch loader
 * reads the patch data leaves here. Provided by app.ld (= LEAF_WIN_VMA). */
extern uint8_t __leaf_win[];

/* full Si4732 coverage, continuous */
#define FM_LO 6400u                   /* 10 kHz units: 64.00 MHz  */
#define FM_HI 10800u                  /* 10 kHz units: 108.00 MHz */
#define AM_LO 150u                    /* kHz                      */
#define AM_HI 26100u                  /* kHz                      */

#define NSTEP 6u
/* active step in kHz: AM applies it as-is, FM shows stepNative()*10 */
#define STEP_KHZ() ((uint16_t)(band?stepKHz[stepIdx]:(uint16_t)(stepNative()*10u)))

/* ---- shared state, resident in the root (persists across leaf swaps) ---- */
extern const app_api_t *A;
extern uint8_t  band;                 /* 0 = FM, 1 = AM family (AM/USB/LSB) */
extern uint8_t  ssb;                  /* 0 = AM, 1 = USB, 2 = LSB (only when band == 1) */
extern uint16_t freq;                 /* FM: 10 kHz units; AM: kHz */
extern uint8_t  stepIdx;              /* step index 0..5 -> stepKHz[] */
extern uint8_t  entry;                /* direct-entry mode: 0 off, 1 typing */
extern uint32_t ekhz;                 /* accumulated kHz value during entry */
extern uint8_t  err;                  /* 0 ok, 1 no ACK, 2 CTS timeout, 3 wrong part */
extern uint8_t  st;                   /* last Si4732 status byte (STC bit polled by seek) */
extern char     rt[65];               /* RDS RadioText (FM group 2A) */
extern uint8_t  rtAB;                 /* RadioText A/B flag */
extern const uint8_t stepKHz[6];

/* ---- root services the leaf calls (resident) ---- */
bool      cmd(const uint8_t *c, unsigned n, uint8_t *r, unsigned rn);
void      prop(uint16_t p, uint16_t v);
void      clampf(int32_t f);
void      rtclr(void);
uint16_t  stepNative(void);

/* ---- leaf entry points (root calls after leaf_load(LEAF_UI)) ---- */
void hf_draw(void);                   /* full screen (entry / AM / FM + RDS) */
void hf_rds(void);                    /* drain the RDS FIFO into rt[] */
void hf_seek(int up);                 /* automatic seek, live frequency shown */

#endif /* HF_APP_H */
