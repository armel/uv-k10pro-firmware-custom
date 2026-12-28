/* Copyright 2026 Johan Denoyer (F4WAT) - https://github.com/jdenoy
 * Derived in part from F4WAT's si4732test and Armel F4HWN's UV-K10 paged
 * overlay framework. Licensed under the Apache License, Version 2.0 (Apache-2.0).
 *
 * HF leaf CTL (2.7): the leaf resident while the receiver idles. It holds the
 * controls that run on a key press or at power up (bandwidth, soft mute, AVC
 * bit, gain, direct kHz entry) and the S-meter refreshed every 300 ms. Split out of leaf_ui so the screen leaf has room for the
 * big-digit VFO, and out of the root to keep it under its budget. It calls only
 * resident root services, never another leaf (OVERLAY NOCROSSREFS).
 */
#include "hf_app.h"

/* ---- bandwidth + soft mute ----
 * bwIdx indexes a per-mode set, narrow -> wide:
 *   AM  : AM_CHANNEL_FILTER (0x3102) AMCHFLT = 4-bwIdx -> 1/2/3/4 kHz (0..3),
 *         plus AMPLFLT (bit 8) = AM power-line noise-rejection filter, kept on.
 *   SSB : SSB_MODE (0x0101) AUDIOBW = bwIdx   -> 1.2/2.2/3.0 kHz (0..2).
 *   CW  : SSB_MODE AUDIOBW = 4/5/1/2           -> 0.5/1.0/2.2/3.0 kHz (0..3).
 * SSB_MODE keeps DSP_AFCDIS + SBCUTFLT=1 (0x8010) and AVCEN (bit 12) from the A/B toggle. */
static uint8_t bwN(void){return ssb?(ssb==3?4u:3u):4u;}
static void apply_bw(void){
 if(ssb)prop(0x0101,(uint16_t)(0x8010u|((uint16_t)avc<<12)|(ssb==3?(0x2154u>>(4u*bwIdx))&15u:bwIdx))); /* AVCEN (bit 12) from the A/B toggle, on by default since 2.11 */
 else   prop(0x3102,(uint16_t)(0x0100u|(uint8_t)(4u-bwIdx)));
}
/* Soft mute: 0x3302 max attenuation (0 disables), 0x3303 SNR threshold to
 * engage. Same property numbers in AM and SSB. */
static void apply_sm(void){
 static const uint8_t att[3]={0u,10u,20u};
 prop(0x3302,att[smIdx]);
 if(smIdx)prop(0x3303,(uint16_t)(smIdx*4u));   /* engage below SNR 4 (lvl1) / 8 (lvl2) */
}
/* RF gain (2.15): AM_AGC_OVERRIDE, the same command in AM and SSB. gain 0: the
 * chip's AGC; else AGC off and a fixed index of 4*(gain-1), 0 = the most gain.
 * It is an attenuator: the AGC already gives a weak signal the most gain. Nothing is
 * left to raise: RX_VOLUME and AM_AVC_MAX_GAIN are at their maximum (power_up), and
 * the AM amplifier before the chip is on or off (GPO2). */
static void apply_gain(void){
 uint8_t q[]={0x48,gain!=0,(uint8_t)(gain?4u*(gain-1u):0u)},r;cmd(q,3,&r,0);
}
void hf_dsp(uint8_t key){
 if(key==APP_KEY_K10_SIDE3){if(++smIdx>=3u)smIdx=0;}       /* blue SIDE3 : cycle soft mute */
 else if(key==APP_KEY_K10_BAND){if(++bwIdx>=bwN())bwIdx=0;} /* BAND : cycle bandwidth */
 else if(key==APP_KEY_5)gain=0;                            /* 5 : automatic; 2 less attenuation, 8 more (both start from none) */
 else if(key==APP_KEY_2){if(gain!=1u)gain=(uint8_t)(gain?gain-1u:1u);}
 else if(key==APP_KEY_8){if(gain<GAIN_MAX)gain++;}
 else if(key==APP_KEY_1&&ssb==3){tone=(uint16_t)(CW_LOW+CW_HIGH-tone);setbfo();} /* 1 : CW pitch */
 if(bwIdx>=bwN())bwIdx=(uint8_t)(bwN()-1u);                /* clamp to the current mode's step count */
 apply_bw();apply_sm();apply_gain();
}

/* Direct kHz entry, one fresh keypress (root guards with entry && fresh and
 * redraws after). */
void hf_entry(uint8_t k){
 if(k<=APP_KEY_9){if(ekhz<100000u)ekhz=ekhz*10u+k;}
 else if(k==APP_KEY_STAR||k==APP_KEY_MENU){               /* validate the typed kHz */
  entry=0;
  if(ekhz>=AM_LO&&ekhz<=AM_HI){amFreq=freq=(uint16_t)ekhz;tune();} /* patch stays loaded; just retune */
  bfo=0;if(ssb)setbfo();                                  /* a typed frequency recenters the fine offset */
 }
 else if(k==APP_KEY_EXIT||k==APP_KEY_PTT)entry=0;
}

/* Right-justified unsigned decimal into d chars, space padded. */
static void decs(char *p,uint32_t n,unsigned d){do{p[--d]=(char)('0'+n%10u);n/=10u;}while(n&&d);while(d)p[--d]=' ';}

/* S-meter, redrawn alone every 300 ms (and after each hf_draw): line 3 except
 * bit 0 (hf_draw's step underline) and line 5, then the blit. AM_RSQ_STATUS is
 * valid in AM and SSB: RESP4 RSSI dBuV, RESP5 SNR dB. Bar: 38 segments of
 * 3 px from x=7, 3/4 segment per dB up to S9 (34 dBuV = segment 25; S5 =
 * 10 dBuV, S7 = 22, 6 dB per S unit), then 0.3 segment per dB (+20 = 31),
 * matching the scale hf_draw prints on line 4.
 * On the K10 the Si4732 sees the signal after the radio's own RF gain.
 * Measured with a tinySA (2026-12-21): -73 dBm at the
 * antenna reads 83 dBuV, flat 3.5-14.2 MHz, so HF_RSSI_OFS = 49 dB brings it back
 * to antenna level (S9 = 34 dBuV). The chip reading saturates at 99 dBuV, so
 * the meter tops out near S9+16. */
#define HF_RSSI_OFS 49u
/* A whole-screen blit is an 11 ms burst on the LCD bus, heard as a tick: the
 * screen goes out one byte every 125 us instead, 131 ms in all (2.21 the meter,
 * 2.22 all the screens drawn while the receiver plays). */
void hf_idle(void){
 if(!feeding){A->delay_ms(30u);return;}
 uint32_t t=A->cycles_48mhz();
 for(uint8_t n=240u;n;n--){
  while((int32_t)(A->cycles_48mhz()-t)<0);
  t+=6000u;
  if(feeding){feeding=A->lcd_feed(1);if(!feeding)A->viewer_update();}
 }
}

static void meter(void){
 uint8_t q[]={0x43,0x00},r[6]={0};cmd(q,2,r,6);
 uint8_t rs=(uint8_t)(r[4]>HF_RSSI_OFS?r[4]-HF_RSSI_OFS:0u),L=(uint8_t)(rs<34u?(rs*3u)>>2:25u+(uint8_t)(((rs-34u)*3u)/10u));
 if(L>38u)L=38u;
 for(uint8_t x=0;x<128u;x++){A->fb[3][x]&=0x01u;A->fb[5][x]=0;}
 A->print_tiny("S",1,26,false,true);
 A->print_tiny("5      7      9    +20",28,33,false,true);
 for(uint8_t i=0;i<38u;i++){
  uint8_t *p=&A->fb[3][7u+3u*i];
  if(i<L){uint8_t v=(uint8_t)(i>=25u?0xFCu:0xF8u);p[0]|=v;p[1]|=v;} /* taller above S9 */
  else p[0]|=0x80u;                                                  /* unlit: baseline dot */
 }
 char m[]="000 dBuV   SNR 00 dB";decs(m,rs,3);decs(m+15,r[5],2);
 A->print_tiny(m,2,41,false,true);
 if(err){char e[]="ERR 0";e[4]=(char)('0'+err);A->print_tiny(e,106,41,false,true);}
 else if(gain){char g[]="ATT 00";decs(g+4,4u*(gain-1u),2);A->print_tiny(g,102,41,false,true);}
 else A->print_tiny("AGC",114,41,false,true);
}

void hf_meter(void){
 if(!(entry|help))meter();                                 /* the entry and help screens have none */
 feeding=A->lcd_feed(0);
}
