/* Copyright 2026 Johan Denoyer (F4WAT) - https://github.com/jdenoy
 * Licensed under the Apache License, Version 2.0 (Apache-2.0).
 *
 * HF leaf CWUI (2.19): the Morse decoder's text, screen and keys. The listening is
 * in leaf_cw.c. It calls only resident root services, never another leaf (OVERLAY
 * NOCROSSREFS).
 */
#include "hf_app.h"
#define CW_NO_CODE                    /* the types only */
#include "cw_core.h"

#define TUNE_HZ 20
#define SCALE_X(hz) (9u+((hz)-450u)/5u)
#define LINE    (CW_COLS+1u)
#define LAST    ((CW_ROWS-1u)*LINE)

static char *num(char *o,uint32_t v,const char *u){o=A->append_u32(o,v);while(*u)*o++=*u++;return o;}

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

static const uint8_t DOT[7]={0x38,0x7c,0xfe,0xfe,0xfe,0x7c,0x38};

/* False: the decoder closes. */
bool hf_cwui(void *state){
 cw_app_t *const w=state;
 if(!w->on){                                               /* first call */
  w->on=true;w->prev=APP_KEY_4;w->key=APP_KEY_WAKE;        /* WAKE: only draw */
  cw_init(&w->c);
  prop(0x3302,0);                                          /* no soft mute: the root puts it back */
 }
 if(w->c.idle>=CW_STAY)cw_find(&w->c);
 const uint8_t k=w->key;
 if(w->ch){if(!add(w))return true;}
 else if(k==APP_KEY_EXIT||k==APP_KEY_PTT){
  A->af_capture_close();
  while(A->get_key()<APP_KEY_SAVER&&A->get_key()!=APP_KEY_INVALID)A->delay_ms(10u); /* the closing key must not act on the main screen */
  return false;
 }
 else if(k==APP_KEY_STAR){for(uint8_t i=0;i<sizeof w->t;i++)w->t[i]=0;w->col=w->word=0;}
 else if(k==KEY_LEFT||k==KEY_RIGHT){
  const int16_t to=(int16_t)(k==KEY_RIGHT?bfo+TUNE_HZ:bfo-TUNE_HZ);
  if(to<-BFO_WIN||to>BFO_WIN)return true;
  bfo=to;setbfo();
 }
 else if(k!=APP_KEY_WAKE)return true;
 w->dirty=w->out;if(w->out)return true;                    /* not while the last screen is going out */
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
 A->print_tiny(l,54,1,false,true);
 for(uint8_t r=0;r<CW_ROWS;r++)A->print_bold(w->t+r*LINE,0,0,(uint8_t)(r+1u));
 /* Tuning: 5 Hz a pixel, a post at 700 Hz, a dot at the pitch heard: fixed when
  * within 15 Hz, else it flashes. No dot: nothing heard for a second. */
 uint8_t *const p=A->fb[5];
 for(uint8_t x=9;x<120u;x+=5u)p[x]=0x10u;
 p[SCALE_X(700u)]=0xffu;
 w->blink=!w->blink;
 if(w->c.idle<200u&&((hz>=685u&&hz<=715u)||w->blink))
  for(uint8_t x=0;x<7u;x++)p[SCALE_X(hz)-3u+x]|=DOT[x];
 A->print_tiny("< > tune  * clear  EXIT",2,49,false,true);
 A->viewer_update();w->out=A->lcd_feed(0);
 return true;
}
