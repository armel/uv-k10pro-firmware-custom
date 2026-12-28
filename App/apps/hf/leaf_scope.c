/* Copyright 2026 Johan Denoyer (F4WAT) - https://github.com/jdenoy
 * Licensed under the Apache License, Version 2.0 (Apache-2.0).
 *
 * HF leaf SCOPE (2.15): the band scope (7). The Si4732 has one receiver: it is
 * tuned to 63 frequencies in turn and its signal level read on each, so the audio
 * is off meanwhile. It keeps the keys until it closes. It calls only resident root
 * services, never another leaf (OVERLAY NOCROSSREFS).
 */
#include "hf_app.h"

#define PTS 63u                       /* 2 px each */
#define MID 31
#define SETTLE_MS 10u                 /* tuned to level read */

static bool in(int32_t f){return f>=(int32_t)AM_LO&&f<=(int32_t)AM_HI;}

/* v: the levels, 0 = not read yet. 1 px per dB above the lowest one. */
static void show(const uint8_t *v,int32_t mid,uint8_t cur,uint8_t st){
 A->display_clear();A->status_clear();A->draw_battery();
 A->print_tiny("HF",2,1,true,true);
 A->print_inverse("SCOPE",16,0,true,true,36);
 char l[12],*o=A->append_u32(l,st);*o++=' ';*o++='k';*o++='H';*o++='z';*o=0;
 A->print_tiny(l,42,1,true,true);
 *A->append_u32(l,(uint32_t)(mid+((int32_t)cur-MID)*st))=0;
 A->print_bold(l,0,127,0);
 uint8_t low=255;
 for(uint8_t i=0;i<PTS;i++)if(v[i]&&v[i]<low)low=v[i];
 for(uint8_t i=0;i<PTS;i++){
  const uint8_t x=(uint8_t)(1u+2u*i);
  uint8_t h=(uint8_t)(v[i]?v[i]-low+1u:0u);if(h>36u)h=36u;
  const uint8_t top=(uint8_t)(46u-h);                      /* 2 px over the bar */
  while(h--){uint8_t *p=&A->fb[5u-(h>>3)][x],m=(uint8_t)(0x80u>>(h&7u));p[0]|=m;p[1]|=m;}
  if(i==cur){                                              /* a small arrow over the bars, and a dotted line down to this one */
   static const uint8_t a[6]={1,3,7,7,3,1};
   for(uint8_t n=0;n<6u;n++){const uint8_t c=(uint8_t)(x+n-2u);if(c<128u)A->fb[1][c]|=a[n];}
   for(uint8_t y=12;y<top;y+=2u){uint8_t *p=&A->fb[y>>3][x],m=(uint8_t)(1u<<(y&7u));p[0]|=m;p[1]|=m;}
  }
 }
 A->print_tiny("MENU tune  F width  EXIT",2,49,false,true);
 A->blit_status();A->blit_full();
}

void hf_scope(void){
 const uint16_t home=freq;
 int32_t mid=home;
 uint8_t v[PTS],i=0,cur=MID,st=5,prev=APP_KEY_7;uint32_t rep=0;bool clear=true;
 prop(0x4000,0);                                           /* RX_VOLUME */
 while(!err){
  if(clear){for(i=0;i<PTS;i++)v[i]=0;i=0;clear=false;}
  const int32_t f=mid+((int32_t)i-MID)*st;
  if(in(f)){
   uint8_t q[]={0x43,0x00},r[6]={0};
   freq=(uint16_t)f;tune();A->delay_ms(SETTLE_MS);cmd(q,2,r,6);
   v[i]=(uint8_t)(r[4]?r[4]:1u);
  }
  if(++i>=PTS)i=0;
  show(v,mid,cur,st);
  A->backlight_update();
  const uint8_t k=A->get_key();const uint32_t now=A->ticks_ms();
  const int32_t at=mid+((int32_t)cur-MID)*st;
  if(k!=prev){prev=k;rep=now+400u;}
  else if((k!=APP_KEY_UP&&k!=APP_KEY_DOWN)||(int32_t)(now-rep)<0)continue;
  if(k==APP_KEY_EXIT||k==APP_KEY_PTT)break;
  if(k==APP_KEY_MENU){freq=home;bfo=0;clampf(at);break;}
  if(k==APP_KEY_F){st=(uint8_t)(st==1u?5u:st==5u?10u:1u);mid=at;cur=MID;clear=true;}
  else if(k==APP_KEY_UP||k==APP_KEY_DOWN){
   const int32_t to=k==APP_KEY_UP?at+st:at-st;
   if(!in(to))continue;
   cur=(uint8_t)(k==APP_KEY_UP?cur+1u:cur-1u);
   if(cur>=PTS){mid=to;cur=MID;clear=true;}                /* past an edge: the scope moves on */
  }
 }
 if(prev!=APP_KEY_MENU)freq=home;
 prop(0x4000,63);
 while(A->get_key()<APP_KEY_SAVER&&A->get_key()!=APP_KEY_INVALID)A->delay_ms(10u); /* the closing key must not act on the main screen */
}
