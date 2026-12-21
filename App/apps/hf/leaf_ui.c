/* Copyright 2026 Johan Denoyer (F4WAT) - https://github.com/jdenoy
 * Derived in part from F4WAT's si4732test and Armel F4HWN's UV-K10 paged
 * overlay framework. Licensed under the Apache License, Version 2.0 (Apache-2.0).
 *
 * HF leaf UI: the full screen (direct entry / AM / USB / LSB / CW). It is
 * swapped into the overlay window and calls only resident root services, never
 * another leaf. Seek lives in leaf_seek, the CW decoder in leaf_cw.
 */
#include "hf_app.h"

/* Right-justified unsigned decimal into d digits (leaf-local: only the UI
 * prints numbers, so it stays out of the resident root). */
static char *dec(char *p,uint32_t n,unsigned d){while(d){p[--d]='0'+n%10;n/=10;}return p;}

/* ---- bandwidth + soft mute control (lives in the UI leaf, not the root) ----
 * bwIdx indexes a per-mode set, narrow -> wide:
 *   AM  : AM_CHANNEL_FILTER (0x3102) AMCHFLT = 4-bwIdx -> 1/2/3/4 kHz (0..3),
 *         plus AMPLFLT (bit 8) = AM power-line noise-rejection filter, kept on.
 *   SSB : SSB_MODE (0x0101) AUDIOBW = bwIdx   -> 1.2/2.2/3.0 kHz (0..2).
 *   CW  : SSB_MODE AUDIOBW = 4+bwIdx          -> 0.5/1.0 kHz    (0..1).
 * SSB_MODE keeps AVCEN + DSP_AFCDIS + SBCUTFLT=1 (high byte 0x90, low nibble 0x10). */
static uint8_t bwN(void){return ssb?(ssb==3?2u:3u):4u;}
static void apply_bw(void){
 if(ssb)prop(0x0101,(uint16_t)(0x8010u|((uint16_t)avc<<12)|(ssb==3?(uint8_t)(4u+bwIdx):bwIdx))); /* AVCEN (bit 12) follows the A/B toggle; off by default (it swells on every 1 kHz retune) */
 else   prop(0x3102,(uint16_t)(0x0100u|(uint8_t)(4u-bwIdx)));
}
/* Soft mute: 0x3302 max attenuation (0 disables), 0x3303 SNR threshold to
 * engage. Same property numbers in AM and SSB. */
static void apply_sm(void){
 static const uint8_t att[3]={0u,10u,20u};
 prop(0x3302,att[smIdx]);
 if(smIdx)prop(0x3303,(uint16_t)(smIdx*4u));   /* engage below SNR 4 (lvl1) / 8 (lvl2) */
}
void hf_dsp(uint8_t key){
 if(key==APP_KEY_K10_SIDE3){if(++smIdx>=3u)smIdx=0;}       /* blue SIDE3 : cycle soft mute */
 else if(key==APP_KEY_K10_BAND){if(++bwIdx>=bwN())bwIdx=0;} /* BAND : cycle bandwidth */
 if(bwIdx>=bwN())bwIdx=(uint8_t)(bwN()-1u);                /* clamp to the current mode's step count */
 apply_bw();apply_sm();
}

/* Direct kHz entry, one fresh keypress (root guards with entry && fresh). Lives
 * in the UI leaf: it only runs in entry mode, where LEAF_UI is resident. */
void hf_entry(uint8_t k){
 if(k<=APP_KEY_9){if(ekhz<100000u)ekhz=ekhz*10u+k;hf_draw();}
 else if(k==APP_KEY_STAR||k==APP_KEY_MENU){               /* validate the typed kHz */
  entry=0;
  if(ekhz>=AM_LO&&ekhz<=AM_HI){amFreq=freq=(uint16_t)ekhz;tune();} /* patch stays loaded; just retune */
  bfo=0;if(ssb)setbfo();                                  /* a typed frequency recenters the fine offset */
  hf_draw();
 }
 else if(k==APP_KEY_EXIT||k==APP_KEY_PTT){entry=0;hf_draw();}
}

void hf_draw(void){
 A->display_clear();A->status_clear();A->draw_battery();
 A->print_tiny("HF",2,1,true,true);                            /* label in the status bar */
 if(entry){                                                    /* direct kHz entry: show the typed value + hint */
  char e[]="kHz 000000";dec(e+4,ekhz,6);
  A->print_bold(e,0,127,1);
  A->print_tiny("* OK  EXIT ANN",2,48,false,true);
  A->blit_status();A->blit_full();return;
 }
 if(ssb){                                                      /* USB / LSB / CW: kHz with 2 decimals (VFO + BFO) */
  char f[]="LSB 00000.00";
  if(ssb==3){f[0]='C';f[1]='W';f[2]=' ';}
  else f[0]=(ssb==1)?'U':'L';                                  /* base "LSB" -> USB / LSB */
  /* total = freq kHz + bfo Hz, split without a signed /1000 (which -Oz turns
   * into a costly libgcc call): the fraction is just the BFO, /10 for 10 Hz units. */
  uint16_t khz,rem;
  if(bfo>=0){khz=freq;rem=(uint16_t)bfo;}
  else{khz=(uint16_t)(freq-1);rem=(uint16_t)(1000+bfo);}
  dec(f+4,khz,5);dec(f+10,(uint32_t)(rem/10u),2);              /* 2 decimals = 10 Hz units */
  A->print_bold(f,0,127,1);
 }else{                                                        /* AM: whole kHz */
  char f[]="AM  00000 kHz";dec(f+4,freq,5);A->print_bold(f,0,127,1);
 }
 if(ssb){char sp[]="STEP 00000 Hz";dec(sp+5,stepHz[stepIdx],5);A->print_tiny(sp,2,40,false,true);} /* SSB/CW step in Hz */
 else   {char sp[]="STEP 000 kHz"; dec(sp+5,STEP_KHZ(),3);      A->print_tiny(sp,2,40,false,true);} /* AM step in kHz */
 {char b[]="BW 0.0k SM0 AVC0";uint16_t t;                      /* bandwidth + soft-mute + AVC state (BAND / blue SIDE3 / A/B) */
  static const uint8_t v[3]={12u,22u,30u};                    /* SSB voice: 1.2/2.2/3.0 kHz */
  if(ssb==0)t=(uint16_t)(10u*(bwIdx+1u));                      /* AM: 1.0/2.0/3.0/4.0 */
  else if(ssb==3)t=bwIdx?10u:5u;                              /* CW: 0.5/1.0 */
  else t=v[bwIdx];
  b[3]=(char)('0'+t/10u);b[5]=(char)('0'+t%10u);b[10]=(char)('0'+smIdx);
  b[15]+=(char)avc;                                            /* the SSB/CW AVC setting (AM's own AVC is separate, always on) */
  A->print_tiny(b,2,32,false,true);}
 if(err){char m[]="ERR 0";m[4]='0'+err;A->print_tiny(m,80,40,false,true);}
 A->print_tiny("MENU MODE  F STEP  SIDE SEEK",2,48,false,true); /* MENU cycles AM/USB/LSB/CW */
 A->blit_status();A->blit_full();
}
