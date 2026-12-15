/* Copyright 2026 Johan Denoyer (F4WAT) - https://github.com/jdenoy
 * Derived in part from F4WAT's si4732test and Armel F4HWN's UV-K10 paged
 * overlay framework. Licensed under the Apache License, Version 2.0 (Apache-2.0).
 *
 * HF leaf RDS: drain the Si4732 RDS FIFO (FM group 2A) into the shared rt[]
 * RadioText buffer. Split into its own leaf so the UI leaf (screen + seek)
 * stays within the overlay window once the resident root also carries the SSB
 * patch loader. It calls only resident root services, never another leaf.
 */
#include "hf_app.h"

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
