/* Copyright 2026 Johan Denoyer (F4WAT) - https://github.com/jdenoy
 * Licensed under the Apache License, Version 2.0 (Apache-2.0).
 *
 * HF leaf CWUI (2.19): the Morse decoder's text and keys. The listening is
 * in leaf_cw.c, the screen in leaf_cwdraw.c. It calls only resident root services, never another leaf (OVERLAY
 * NOCROSSREFS).
 */
#include "hf_app.h"
#define CW_NO_CODE                    /* the types only */
#include "cw_core.h"

#define TUNE_HZ 20
#define LINE    (CW_COLS+1u)
#define LAST    ((CW_ROWS-1u)*LINE)

/* A new character in the last row; a full row goes up. True: draw it. */
static bool add(cw_app_t *w){
 char *const r=w->t+LAST;const char ch=cw_char(w->ch);
 if(ch==' '){
  if(!w->col)return false;
  const char l=r[w->col-1u];
  if(w->word==1u&&(l=='E'||l=='T'||l=='I')){r[--w->col]=0;w->word=0;return true;} /* noise: nobody sends these alone */
 }
 if(w->col>=CW_COLS){
  for(uint8_t i=0;i<sizeof w->t;i++)w->t[i]=i<LAST?w->t[i+LINE]:0;
  w->col=0;
 }
 r[w->col++]=ch;w->word=(uint8_t)(ch==' '?0u:w->word+1u);
 return true;
}

uint8_t hf_cwui(void *state){
 cw_app_t *const w=state;
 if(!w->on){                                               /* first call */
  w->on=true;w->prev=APP_KEY_4;w->key=APP_KEY_WAKE;        /* WAKE: only draw */
  cw_init(&w->c);
  prop(0x3302,0);                                          /* no soft mute: the root puts it back */
 }
 if(w->c.idle>=CW_STAY)cw_find(&w->c);
 const uint8_t k=w->key;
 if(w->ch){if(!add(w))return 1;}
 else if(k==APP_KEY_EXIT||k==APP_KEY_PTT){
  A->af_capture_close();
  while(A->get_key()<APP_KEY_SAVER&&A->get_key()!=APP_KEY_INVALID)A->delay_ms(10u); /* the closing key must not act on the main screen */
  return 0;
 }
 else if(k==APP_KEY_STAR){for(uint8_t i=0;i<sizeof w->t;i++)w->t[i]=0;w->col=w->word=0;}
 else if(k==APP_KEY_1){                                    /* the pitch; in CW the station moves with it */
  const uint16_t was=tone;
  tone=(uint16_t)(CW_LOW+CW_HIGH-was);
  if(ssb==3){
   setbfo();
   uint16_t f=(uint16_t)(w->c.m[0].f+(was==CW_LOW?CW_HZ(250):-CW_HZ(250)));
   if(f<CW_HZ(450)||f>CW_HZ(1200))f=CW_HZ(tone);           /* off the decoder's range, and off the screen's scale */
   w->c.m[0].f=f;
  }
 }
 else if(k==KEY_LEFT||k==KEY_RIGHT){
  const int16_t to=(int16_t)(k==KEY_RIGHT?bfo+TUNE_HZ:bfo-TUNE_HZ);
  if(to<-BFO_WIN||to>BFO_WIN)return 1;
  bfo=to;setbfo();
 }
 else if(k!=APP_KEY_WAKE)return 1;
 w->dirty=w->out;if(w->out)return 1;                    /* not while the last screen is going out */
 return 2;
}
