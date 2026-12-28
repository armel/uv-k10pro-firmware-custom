/* Copyright 2026 Johan Denoyer (F4WAT) - https://github.com/jdenoy
 * Licensed under the Apache License, Version 2.0 (Apache-2.0).
 *
 * HF leaf CW (2.19): the Morse decoder (4, in CW), listening. The Si4732's audio
 * reaches the processor on PA4; cw_core.h does the decoding. It returns when there
 * is something for leaf_cwui.c: a character, a key, or the tuning dot to move. It calls only resident root
 * services, never another leaf (OVERLAY NOCROSSREFS).
 */
#include "hf_app.h"
#include "cw_core.h"
_Static_assert(sizeof(cw_app_t)<=CW_STATE,"CW_STATE is too small");

#define PERIOD 12000u                 /* 48 MHz / 4000 samples a second */

void hf_cw(void *state){
 cw_app_t *const w=state;
 A->af_capture_open();                                     /* stays open until the end: no effect the next times */
 w->ch=0;w->key=APP_KEY_INVALID;
 uint32_t next=A->cycles_48mhz();
 for(uint8_t n=0,m=0;;){
  bool hop;
  do{
   while((int32_t)(A->cycles_48mhz()-next)<0);
   uint16_t x=0;
   for(uint8_t j=0;j<8u;j++)x=(uint16_t)(x+A->af_capture_sample());
   hop=cw_sample(&w->c,(uint16_t)(x<<1));next+=PERIOD;
   if(w->out)w->out=A->lcd_feed(2);                       /* the screen between the samples: a blit at once is heard as a tick */
  }while(!hop);
  w->ch=cw_hop(&w->c);
  if(w->ch)return;
  if(w->dirty&&!w->out){w->key=APP_KEY_WAKE;return;}
  if(++n<8u)continue;                                      /* the keys, every 40 ms */
  n=0;A->backlight_update();
  const uint8_t k=A->get_key();
  bool act=k!=w->prev;
  if(act){w->prev=k;w->wait=10;}
  else if(k==KEY_LEFT||k==KEY_RIGHT){if(w->wait)w->wait--;act=!w->wait;} /* held: repeats */
  if(act&&k!=APP_KEY_INVALID){w->key=k;return;}
  if((++m>=6u&&w->c.idle<250u)||w->c.idle>=CW_STAY){w->key=APP_KEY_WAKE;return;} /* the tuning dot, 4 times a second while a tone is heard; another pitch to try */
  next=A->cycles_48mhz();
 }
}
