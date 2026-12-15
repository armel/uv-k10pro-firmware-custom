/* Copyright 2026 Johan Denoyer (F4WAT) - https://github.com/jdenoy
 * Derived in part from F4WAT's si4732test and Armel F4HWN's UV-K10 paged
 * overlay framework. Licensed under the Apache License, Version 2.0 (Apache-2.0).
 *
 * HF leaf UI: the full screen (direct entry / AM / FM with RadioText), the RDS
 * FIFO drain, and the automatic seek with the swept frequency shown live. These
 * are swapped into the overlay window; they call only resident root services
 * (never another leaf), and seek calls hf_draw in this same leaf.
 */
#include "hf_app.h"

void hf_draw(void){
 A->display_clear();A->status_clear();A->draw_battery();
 A->print_tiny("HF",2,1,true,true);                            /* label in the status bar */
 if(entry){                                                    /* direct kHz entry: show the typed value + hint */
  char e[]="kHz 000000";dec(e+4,ekhz,6);
  A->print_bold(e,0,127,1);
  A->print_tiny("* OK  EXIT ANN",2,48,false,true);
  A->blit_status();A->blit_full();return;
 }
 if(band){
  char f[]="AM 00000 kHz";dec(f+3,freq,5);
  A->print_bold(f,0,127,1);
 }else{
  char f[]="FM 000.00 MHz";dec(f+3,freq/100,3);dec(f+7,freq%100,2); /* 10 kHz units -> MHz.xx */
  A->print_bold(f,0,127,1);
  char t[33];t[32]=0;                                           /* RadioText under the frequency, two lines */
  for(int i=0;i<32;i++)t[i]=rt[i];
  A->print_tiny(t,0,16,false,true);
  for(int i=0;i<32;i++)t[i]=rt[32+i];
  A->print_tiny(t,0,24,false,true);
 }
 {char sp[]="STEP 000 kHz";dec(sp+5,STEP_KHZ(),3);A->print_tiny(sp,2,40,false,true);} /* active step */
 if(err){char m[]="ERR 0";m[4]='0'+err;A->print_tiny(m,80,40,false,true);}
 A->print_tiny("MENU AM/FM  F STEP  SIDE SEEK",2,48,false,true);
 A->blit_status();A->blit_full();
}

/* Drain the RDS FIFO (FM_RDS_STATUS 0x24) for RadioText (group 2A). */
void hf_rds(void){
 uint8_t c[]={0x24,0x01},r[13];
 for(int guard=0;guard<24;guard++){
  if(!cmd(c,2,r,13))return;
  uint8_t used=r[3];
  if(!used)break;
  uint16_t b=(r[6]<<8)|r[7];
  uint8_t ble=r[12];
  if((b>>12)==2&&!(b&0x0800)&&((ble>>4)&3)<=1){
   uint8_t ab=(b>>4)&1,ad=(b&0x0f)*4;
   if(ab!=rtAB){rtAB=ab;for(int i=0;i<64;i++)rt[i]=' ';}
   if(((ble>>2)&3)<=1){rt[ad]  =(r[8]>=32&&r[8]<127)?r[8]:' ';  rt[ad+1]=(r[9]>=32&&r[9]<127)?r[9]:' ';}
   if((ble&3)<=1)     {rt[ad+2]=(r[10]>=32&&r[10]<127)?r[10]:' ';rt[ad+3]=(r[11]>=32&&r[11]<127)?r[11]:' ';}
  }
  if(used<=1)break;
 }
}

/* Automatic seek with the swept frequency shown live; spacing = the selected
 * step (AM in kHz, FM in 10 kHz units), range = the whole band, with wrap. */
void hf_seek(int up){
 uint8_t r[8];
 uint8_t ts=(uint8_t)(band?0x42:0x22);
 uint16_t sp=stepNative();
 if(band){
  prop(0x3400,AM_LO);prop(0x3401,AM_HI);prop(0x3402,sp);         /* AM seek 150..26100 kHz */
  uint8_t c[]={0x41,(uint8_t)(up?0x0c:0x04),0,0,0,0};cmd(c,6,r,0); /* AM_SEEK_START, WRAP */
 }else{
  prop(0x1400,FM_LO);prop(0x1401,FM_HI);prop(0x1402,sp);         /* FM seek 64..108 MHz */
  rtclr();
  uint8_t c[]={0x21,(uint8_t)(up?0x0c:0x04)};cmd(c,2,r,0);        /* FM_SEEK_START, WRAP */
 }
 for(unsigned t=0;t<2000;t++){
  uint8_t s[]={ts,0x00};
  if(!cmd(s,2,r,8))break;
  freq=(uint16_t)((r[2]<<8)|r[3]);hf_draw();
  if(st&0x01)break;
  A->delay_ms(10);
 }
 uint8_t s[]={ts,0x01};
 if(cmd(s,2,r,8))clampf((uint16_t)((r[2]<<8)|r[3]));
}
