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
 if(err){char m[]="ERR 0";m[4]='0'+err;A->print_tiny(m,80,40,false,true);}
 A->print_tiny("MENU MODE  F STEP  SIDE SEEK",2,48,false,true); /* MENU cycles AM/USB/LSB/CW */
 A->blit_status();A->blit_full();
}
