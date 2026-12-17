/* Copyright 2026 Johan Denoyer (F4WAT) - https://github.com/jdenoy
 * Derived in part from F4WAT's si4732test and Armel F4HWN's UV-K10 paged
 * overlay framework. Licensed under the Apache License, Version 2.0 (Apache-2.0).
 *
 * HF leaf SEEK: the automatic seek with the swept frequency shown live. Split
 * out of leaf_ui so neither code leaf fills the window: a smaller window hands
 * its bytes back to the resident root (Armel's rule: keep the root minimal).
 * It calls only resident root services (cmd, prop, clampf, stepNative)
 * and its own local display: it must never call hf_draw (that lives in another
 * leaf, forbidden by the OVERLAY NOCROSSREFS rule).
 */
#include "hf_app.h"

/* Right-justified unsigned decimal into d digits (leaf-local copy: dec is a
 * static in each leaf, the root carries no number formatter). */
static char *dec(char *p,uint32_t n,unsigned d){while(d){p[--d]='0'+n%10;n/=10;}return p;}

/* The swept frequency, drawn inline during the sweep (no hf_draw call). Light
 * on purpose: frequency + a SEEK marker, no step line, no hints. */
static void seekshow(void){
 A->display_clear();A->status_clear();A->draw_battery();
 A->print_tiny("HF",2,1,true,true);
 char f[]="LSB 00000 kHz";                                     /* AM / USB / LSB / CW, kHz */
 if(ssb==3){f[0]='C';f[1]='W';f[2]=' ';}
 else if(ssb)f[0]=(ssb==1)?'U':'L';
 else{f[0]='A';f[1]='M';f[2]=' ';}
 dec(f+4,freq,5);A->print_bold(f,0,127,1);
 A->print_tiny("SEEK ...",2,40,false,true);
 A->blit_status();A->blit_full();
}

/* Automatic seek with the swept frequency shown live; spacing = the selected
 * step (kHz), range = the whole AM band, with wrap. */
void hf_seek(int up){
 uint8_t r[8];
 uint16_t sp=stepNative();
 prop(0x3400,AM_LO);prop(0x3401,AM_HI);prop(0x3402,sp);         /* AM seek 150..26100 kHz */
 uint8_t c[]={0x41,(uint8_t)(up?0x0c:0x04),0,0,0,0};cmd(c,6,r,0); /* AM_SEEK_START, WRAP */
 for(unsigned t=0;t<2000;t++){
  uint8_t s[]={0x42,0x00};
  if(!cmd(s,2,r,8))break;
  freq=(uint16_t)((r[2]<<8)|r[3]);seekshow();
  if(st&0x01)break;
  A->delay_ms(10);
 }
 uint8_t s[]={0x42,0x01};
 if(cmd(s,2,r,8))clampf((uint16_t)((r[2]<<8)|r[3]));
}
