/* Copyright 2026 Johan Denoyer (F4WAT) - https://github.com/jdenoy
 * Licensed under the Apache License, Version 2.0 (Apache-2.0).
 *
 * RTTY leaf DRAW: the screens, but for the text and spectrum coming in (leaf_rx.c),
 * and what runs once: the power up, the search of the pitch. It calls only resident
 * root services, never another leaf (OVERLAY NOCROSSREFS).
 */
#include "rtty_app.h"

void dr_draw(void){
 char l[34],*o=l;
 A->display_clear();A->status_clear();A->draw_battery();
 A->print_inverse("HF RTTY " APP_VERSION,3,0,true,true,47);
 if(help){
  for(uint8_t i=0;i<HELP_LINES;i++){A->asset_read((uint16_t)(HELP+((help-1u)*HELP_LINES+i)*32u),l,32);A->print_tiny(l,0,(uint8_t)(i*8u+1u),false,true);}
  A->print_tiny("MENU next  EXIT back",0,49,false,true);
  return;
 }
 if(pre){preset_t p;A->asset_read((uint16_t)(PRESETS+(pre-1u)*PRESET_LEN),&p,PRESET_LEN);A->print_tiny(p.name,52,1,true,true);}
 if(entry){if(ekhz)o=A->append_u32(o,ekhz);*o++='_';*o++=' ';*o++='k';*o++='H';*o++='z';*o++=' ';*o++='*';*o=0;}
 else{
  uint32_t f=(uint32_t)freq*100u-2000u+(uint16_t)(bfo+20000)/10u;  /* 10 Hz */
  const uint32_t khz=f/100u;f-=khz*100u;
  o=A->append_u32(o,khz);*o++='.';*o++=(char)('0'+f/10u);*o++=(char)('0'+f%10u);*o++=' ';*o++=' ';
  o=A->append_u32(o,baud);*o++='/';o=A->append_u32(o,SHIFT[shift]);*o++=' ';*o++=' ';*o++='S';o=A->append_u32(o,STEP[step]);*o=0;
 }
 A->print_tiny(l,0,1,false,true);
 for(uint8_t i=0;i<ROWS;i++)A->print_tiny((const char *)text[i],0,(uint8_t)(i*8u+9u),false,true);
 if(err){char e[]="RADIO ERROR 0";e[12]=(char)('0'+err);A->print_bold(e,0,127,3);}
}

void dr_find(rtty_t *r){rt_find(r);}

/* The Si4732 on, as in the HF app: SSB patch mode, analog audio. */
bool dr_power(bool patched){
 static const uint8_t up[]={0x01,0x31,0x05},gctl[]={0x80,0x04},gset[]={0x81,0x04};
 if(!patched){
  A->display_clear();
  A->print_bold("HF RTTY " APP_VERSION,0,127,2);A->print_tiny("LOADING THE SSB PATCH",22,40,false,true);
  A->fb[6][14]=A->fb[6][113]=0x7Fu;
  for(uint8_t x=15u;x<113u;x++)A->fb[6][x]=0x41u;
  A->blit_full();
  if(!cmd(up,3,0,0))return false;                          /* patch, crystal, AM family; analog audio */
  for(uint8_t p=0;p<16u;){                                 /* pierwsze 16 px podczas ~500 ms stabilizacji */
   A->delay_ms(115u);
   for(uint8_t i=0;i<4u;i++)A->fb[6][16u+p++]=0x5Du;
   A->blit_full();
  }
  return true;
 }
 prop(0x3103,0x7800);                                      /* AM_AVC_MAX_GAIN */
 prop(0x3302,0);                                           /* no soft mute */
 cmd(gctl,2,0,0);cmd(gset,2,0,0);                          /* GPO2 high: supplies the AM amplifier */
 prop(0x0101,0x9011);                                      /* SSB_MODE: 2.2 kHz, AVC on, as in the HF app */
 A->audio_path(true);
 return true;
}
