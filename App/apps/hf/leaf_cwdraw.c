/* Copyright 2026 Johan Denoyer (F4WAT) - https://github.com/jdenoy
 * Licensed under the Apache License, Version 2.0 (Apache-2.0).
 *
 * HF leaf CWDRAW (2.23): the Morse decoder's screen, split out of leaf_cwui.c. It
 * calls only resident root services, never another leaf (OVERLAY NOCROSSREFS).
 */
#include "hf_app.h"
#define CW_NO_CODE                    /* the types only */
#include "cw_core.h"

#define SCALE_X(hz) (9u+((hz)-450u)/7u)
#define LINE    (CW_COLS+1u)

static char *num(char *o,uint32_t v,const char *u){o=A->append_u32(o,v);while(*u)*o++=*u++;return o;}

static const uint8_t DOT[7]={0x38,0x7c,0xfe,0xfe,0xfe,0x7c,0x38};

void hf_cwdraw(void *state){
 cw_app_t *const w=state;
 char l[24],*o;
 A->display_clear();A->status_clear();A->draw_battery();
 A->print_tiny("HF",2,1,true,true);
 A->print_inverse("CW DECODER",16,0,true,true,56);
 uint32_t f=(uint32_t)freq*100u-2000u+(uint16_t)(bfo+20000)/10u; /* 10 Hz, as in hf_draw */
 const uint32_t khz=f/100u;f-=khz*100u;
 o=num(l,khz,".");*o++=(char)('0'+f/10u);*o++=(char)('0'+f%10u);*o=0;
 A->print_tiny(l,2,1,false,true);
 const uint16_t hz=(uint16_t)(((uint32_t)w->c.m[0].f*1000u)>>14);
 l[0]='T';l[1]='O';l[2]='N';l[3]='E';l[4]=' ';o=num(l+5,hz," Hz ");*num(o,3840u/w->c.dot," WPM")=0;
 A->print_tiny(l,50,1,false,true);
 for(uint8_t r=0;r<CW_ROWS;r++)A->print_bold(w->t+r*LINE,0,0,(uint8_t)(r+1u));
 /* Tuning: 7 Hz a pixel, a post at the CW pitch, a dot at the pitch heard: fixed when
  * within 15 Hz, else it flashes. No dot: nothing heard for a second. */
 uint8_t *const p=A->fb[5];
 for(uint8_t x=9;x<120u;x+=7u)p[x]=0x10u;
 p[SCALE_X(tone)]=0xffu;
 w->blink=!w->blink;
 if(w->c.idle<200u&&((uint16_t)(hz+15u-tone)<=30u||w->blink))
  for(uint8_t x=0;x<7u;x++)p[SCALE_X(hz)-3u+x]|=DOT[x];
 A->print_tiny("< > tune  1 700/950  * clear",2,49,false,true);
 A->viewer_update();w->out=A->lcd_feed(0);
}
