/* Copyright 2026 Johan Denoyer (F4WAT) - https://github.com/jdenoy
 * Licensed under the Apache License, Version 2.0 (Apache-2.0).
 *
 * HF leaf LIST (2.14): the screen of the memories and of the presets (VM). The
 * keys are in leaf_mem.c. It calls only resident root services, never another
 * leaf (OVERLAY NOCROSSREFS).
 */
#include "hf_app.h"
#include "hf_mem.h"

#define ROWS 6u

static char *put(char *o,const char *s){while(*s)*o++=*s++;return o;}

/* "14300.00 USB " at o, right-justified */
static char *what(char *o,uint32_t khz,int16_t bfo,uint8_t m){
 static const char md[4][5]={"AM  ","USB ","LSB ","CW  "};
 uint32_t t=khz*100u-2000u+(uint16_t)(bfo+20000)/10u;      /* 10 Hz units, as in hf_draw */
 for(uint8_t d=8;d--;){if(d==5u){o[d]='.';continue;}o[d]=(char)(t||d>3u?'0'+t%10u:' ');t/=10u;}
 o[8]=' ';return put(o+9,md[m&3u]);
}

void hf_show(void){
 const uint8_t pr=list-1u,n=pr?N_PRESETS:MEMS;
 load();
 A->display_clear();A->status_clear();A->draw_battery();
 A->print_tiny("HF",2,1,true,true);
 A->print_inverse(pr?"PRESETS":"MEMORIES",16,0,true,true,pr?44:48);
 uint8_t s=sel[pr],top=(uint8_t)(s-s%ROWS);
 for(uint8_t i=0;i<ROWS&&top+i<n;i++){
  char l[40],*o=l;uint8_t r=(uint8_t)(top+i);
  if(pr){
   struct{uint16_t khz;uint8_t mode;char n[17];}p;
   A->asset_read((uint16_t)(PRESETS+r*PRESET_LEN),&p,PRESET_LEN);
   o=put(what(o,p.khz,0,p.mode),p.n);
  }else{
   *o++=(char)('0'+(r+1u)/10u);*o++=(char)('0'+(r+1u)%10u);*o++=' ';
   if(!mem[r].khz)o=put(o,"   -");
   else{
    band_t b;o=what(o,mem[r].khz,mem[r].bfo,mem[r].mode);
    for(uint16_t a=BANDS;a<BANDS+BANDS_LEN;a+=BAND_LEN){
     A->asset_read(a,&b,BAND_LEN);
     if(mem[r].khz>=b.lo&&mem[r].khz<=b.hi){b.n[8]=0;o=put(o,b.n);break;}
    }
   }
  }
  *o=0;
  if(r==s)A->print_inverse(l,2,i,false,true,126);
  else A->print_tiny(l,2,(uint8_t)(8u*i+1u),false,true);
 }
 char h[32];                                               /* the keys, or the question of leaf_mem */
 A->asset_read((uint16_t)(HINTS+(ask?ask+1u:pr)*32u),h,32u);
 A->print_tiny(h,2,49,false,true);
 A->blit_status();A->blit_full();
}
