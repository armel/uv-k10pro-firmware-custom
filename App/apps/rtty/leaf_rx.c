/* Copyright 2026 Johan Denoyer (F4WAT) - https://github.com/jdenoy
 * Licensed under the Apache License, Version 2.0 (Apache-2.0).
 *
 * RTTY leaf RX: listens until a key. The Si4732's audio reaches the processor on PA4;
 * rtty_core.h decodes it. The text and the spectrum are drawn between two samples and
 * the screen goes out two bytes per sample, so that no sample is lost and no tick is
 * heard. It calls only resident root services, never another leaf (OVERLAY NOCROSSREFS).
 */
#define RTTY_RX_LEAF
#include "rtty_app.h"

#define PERIOD 12000u                 /* 48 MHz / 4000 samples a second */

static void line(void){                                    /* the text goes up one line */
 uint8_t *t=text[0];
 for(uint8_t i=0;i<(ROWS-1u)*(COLS+1u);i++)t[i]=t[i+COLS+1u];
 for(uint8_t i=0;i<=COLS;i++)text[ROWS-1u][i]=0;
 col=0;
 if(help)return;
 uint8_t *p=A->fb[1];
 for(uint16_t i=0;i<ROWS*128u;i++)p[i]=i<(ROWS-1u)*128u?p[i+128u]:0;
}

static void put(char c){
 if(c=='\n'){if(col)line();return;}
 if(col>=COLS)line();
 text[ROWS-1u][col]=(uint8_t)c;
 if(!help){const char s[2]={c,0};A->print_tiny(s,(uint8_t)(col*4u),ROWS*8u+1u,false,true);}
 col++;
}

/* Line 6: the 32 pitches, 4 columns each, against the strongest; the two tones the
 * decoder is on, as two posts. And on line 0 what it has found. */
static void spectrum(const rtty_t *r){
 uint8_t *const p=A->fb[6];
 uint32_t top=64;
 for(uint8_t i=0;i<RT_BINS;i++)if(r->lev[i]>top)top=r->lev[i];
 for(uint8_t i=0;i<RT_BINS;i++){
  const uint8_t v=(uint8_t)(0xff00u>>((r->lev[i]*8u)/top));  /* 0 to 8 dots, from the bottom */
  uint8_t *const q=p+i*4u;q[0]=q[1]=q[2]=v;q[3]=0;
 }
 for(uint8_t j=0;j<2u;j++){                                /* 128 phase steps a column; off the screen: none */
  const uint32_t x=(r->m[j].f-RT_BIN0)>>7;
  if(x<126u){p[x]=p[x+2u]=0;p[x+1u]=0xffu;}
 }
 for(uint8_t x=SYNC_X;x<128u;x++)A->fb[0][x]=0;
 A->print_tiny(r->open?r->open>1u?"RX R":"RX N":" -- ",SYNC_X+4u,1,false,true);
}

uint8_t rx_run(rtty_t *r){
 static uint8_t prev=APP_KEY_INVALID,wait;
 A->af_capture_open();                                     /* no effect the next times */
 bool out=A->lcd_feed(0),dirty=false;A->viewer_update();
 uint32_t next=A->cycles_48mhz();
 for(uint8_t n=0;;){
  do{
   while((int32_t)(A->cycles_48mhz()-next)<0);
   next+=PERIOD;                                           /* a little late: the next samples come closer together */
   uint16_t x=0;
   for(uint8_t j=0;j<8u;j++)x=(uint16_t)(x+A->af_capture_sample());
   if(out)out=A->lcd_feed(2);
   if(rt_sample(r,(uint16_t)(x<<1)))break;
  }while(1);
  rt_hop(r);
  const uint8_t c=rt_code(r);                             /* one a hop at most: those kept come out in 32 ms */
  if(c!=0xffu){const char h=rt_char(c,&figs,baud==45u);if(h){put(h);dirty=true;}}
  if(r->swept&&!help){r->swept=false;spectrum(r);dirty=true;}
  if(dirty&&!out){dirty=false;A->viewer_update();out=A->lcd_feed(0);}
  if(r->wait>=RT_WAIT)return KEY_FIND;
  if(++n<20u)continue;                                     /* the keys, every 40 ms */
  n=0;A->backlight_update();
  const uint8_t k=A->get_key();
  if(k==APP_KEY_WAKE)return k;
  bool act=k!=prev;
  if(act){prev=k;wait=10;}
  else if(k==KEY_LEFT||k==KEY_RIGHT){if(wait)wait--;act=!wait;} /* held: repeats */
  if(act&&k<APP_KEY_SAVER&&k!=APP_KEY_INVALID)return k;
  if((int32_t)(A->cycles_48mhz()-next)>(int32_t)(40u*PERIOD))next=A->cycles_48mhz(); /* 10 ms late: too much to catch up */
 }
}
