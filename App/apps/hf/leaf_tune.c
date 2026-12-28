/* Copyright 2026 Johan Denoyer (F4WAT) - https://github.com/jdenoy
 * Licensed under the Apache License, Version 2.0 (Apache-2.0).
 *
 * HF leaf TUNE (2.14): the tuning step (UP / DOWN, in the root until 2.13) and the
 * band jump (SIDE1 / SIDE2). It calls only resident root services, never another
 * leaf (OVERLAY NOCROSSREFS).
 */
#include "hf_app.h"

/* One step up (dir 1) or down (-1), tuned at once. */
void hf_step(int32_t dir){
 err=0;
 if(ssb){                                                     /* SSB/CW: fine via BFO (Hz), carry into the 1 kHz VFO */
  int32_t nb=(int32_t)bfo+dir*(int32_t)stepHz[stepIdx],df=0;
  /* The BFO roams +/- BFO_WIN Hz before the VFO is retuned. Each retune makes
   * the SSB AVC swell loud then settle (2.10 diag on air: fewer retunes is what
   * helps). A retune lands the BFO on the far side, about BFO_LAND Hz the other
   * way, so the next retune in the same direction is ~BFO_WIN+BFO_LAND
   * (24 kHz) away, while turning back leaves BFO_WIN-BFO_LAND (4 kHz). */
  if(nb>=BFO_WIN){while(nb>-BFO_LAND){nb-=1000;df++;}}       /* up: land in -11000..-10000 */
  else if(nb<=-BFO_WIN){while(nb<BFO_LAND){nb+=1000;df--;}}  /* down: land in 10000..11000 */
  bfo=(int16_t)nb;
  if(df){                                                     /* VFO moved: retune (rare, see BFO_WIN). The AVC swell after it was isolated on air in 2.5; an AVC max-gain clamp (2.3), an AGC freeze (2.4) and a longer mute (2.10) did not help, fewer retunes did. */
   prop(0x4000,0);                                           /* RX_VOLUME = 0: mute the retune click */
   clampf((int32_t)freq+df);tune();setbfo();                 /* tune() waits for STC; the new BFO goes in before the unmute */
   prop(0x4000,63);                                          /* RX_VOLUME restored */
  }
  setbfo();                                                   /* always refresh the fine offset */
 }else{clampf((int32_t)freq+dir*(int32_t)STEP_KHZ());tune();} /* AM: whole-kHz VFO step */
}

/* The next (up) or previous band of the table: the broadcast ones in AM, the
 * amateur ones in USB / LSB / CW, so that a jump never reloads the SSB patch.
 * It sets the state, the root tunes. */
void hf_band(bool up){
 band_t b,to;bool found=false;
 to.lo=to.start=0;
 for(uint8_t pass=0;pass<2u&&!found;pass++){               /* the second pass wraps */
  for(uint16_t a=BANDS;a<BANDS+BANDS_LEN;a+=BAND_LEN){
   A->asset_read(a,&b,BAND_LEN);
   if(!(b.start&BAND_HAM)!=!ssb)continue;
   if(pass||(up?b.lo>freq:b.hi<freq)){to=b;found=true;if(up)break;}
  }
 }
 uint16_t f=to.start&(uint16_t)~BAND_HAM;
 if(ssb==3u)f=(uint16_t)(to.lo+10u);                       /* CW: near the bottom of the band */
 else if(ssb)ssb=(uint8_t)(f<10000u&&to.lo!=5351u?2u:1u);  /* LSB under 10 MHz but on 60 m */
 bfo=0;clampf(f);
}
