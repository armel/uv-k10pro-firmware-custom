/* Copyright 2026 Johan Denoyer (F4WAT) - https://github.com/jdenoy
 * Licensed under the Apache License, Version 2.0 (Apache-2.0).
 *
 * RTTY leaf UI: the keys, the presets and the settings. It calls only resident root
 * services, never another leaf (OVERLAY NOCROSSREFS).
 */
#include "rtty_app.h"

static void setbfo(void){prop(0x0100,(uint16_t)(TONE-bfo));}

static bool stc(void){
 uint8_t r;static const uint8_t gis[]={0x14};
 for(unsigned t=0;;t++){if(!cmd(gis,1,&r,1))return false;if(st&0x01)return true;if(t>=2000){err=2;return false;}A->delay_ms(2);}
}

/* The frequency (150 to 26100 kHz), then the BFO: a higher BFO lowers the pitch. */
static void tune(void){
 uint8_t r[8];
 uint8_t c[]={0x40,0x81,freq>>8,freq&0xff,0,freq>1799};     /* AM_TUNE_FREQ: USB, fast; ANTCAP forced on SW */
 prop(0x4000,0);                                           /* muted meanwhile */
 if(!cmd(c,6,r,0)||!stc())return;
 uint8_t s[]={0x42,0x01};cmd(s,2,r,8);                     /* AM_TUNE_STATUS, INTACK clears STC */
 setbfo();
 prop(0x4000,63);
}

static void again(rtty_t *r){rt_set(r,baud,SHIFT[shift]);figs=false;}   /* the decoder starts over */

static void go(uint8_t n){                                 /* preset n, 1 to NPRESET */
 preset_t p;A->asset_read((uint16_t)(PRESETS+(n-1u)*PRESET_LEN),&p,PRESET_LEN);
 pre=n;freq=p.khz;bfo=(int16_t)(p.hz10*10);baud=p.baud;shift=p.shift;
}

/* Settings, 7 bytes: kHz, BFO, preset, baud | shift << 6, step. */
static void cfg(bool save){
 uint8_t o[7];A->cfg_load(o,7);
 if(!save){
  const uint16_t f=(uint16_t)(o[0]|(o[1]<<8));const int16_t b=(int16_t)(o[2]|(o[3]<<8));
  if(f<AM_LO||f>AM_HI||b<-BFO_WIN||b>BFO_WIN||o[4]>NPRESET||o[6]>2u){go(1);step=1;return;}
  freq=f;bfo=b;pre=o[4];baud=(o[5]&63u)==45u?45u:50u;shift=o[5]>>6;step=o[6];
  return;
 }
 const uint8_t c[7]={(uint8_t)freq,(uint8_t)(freq>>8),(uint8_t)bfo,(uint8_t)((uint16_t)bfo>>8),pre,(uint8_t)(baud|(shift<<6)),step};
 for(uint8_t i=0;i<7u;i++)if(c[i]!=o[i]){A->cfg_save(c,7);break;}
}

void ui_start(rtty_t *r){cfg(false);again(r);A->backlight_on();A->battery_sample();}

static void nudge(rtty_t *r,int16_t d){                              /* fine tuning, Hz */
 int32_t b=(int32_t)bfo+d;uint16_t f=freq;
 if(b>BFO_WIN)while(b>-1000){b-=1000;f++;}
 else if(b<-BFO_WIN)while(b<1000){b+=1000;f--;}
 if(f<AM_LO||f>AM_HI)return;
 bfo=(int16_t)b;
 if(f!=freq){freq=f;tune();}else setbfo();
 const int32_t m=(int32_t)r->mid-((int32_t)d*16384)/1000;   /* the station moves the other way: the decoder goes with it */
 if(m<(int32_t)RT_HZ(600)||m>(int32_t)RT_HZ(1400))again(r);
 else{r->mid=(uint16_t)m;rt_tones(r);}
}

bool ui_key(rtty_t *r,uint8_t k){
 bool retune=k==KEY_FIND;                                   /* the first call */
 if(help&&k!=APP_KEY_WAKE){
  if(k==APP_KEY_EXIT||k==APP_KEY_PTT)help=0;
  else if(k==APP_KEY_MENU||k==KEY_RIGHT){if(++help>HELP_PAGES)help=0;}
  else if(k==KEY_LEFT&&help>1u)help--;
 }else if(entry&&k!=APP_KEY_WAKE){
  if(k<=APP_KEY_9){if(ekhz<10000u)ekhz=ekhz*10u+k;}
  else{
   entry=false;
   if((k==APP_KEY_STAR||k==APP_KEY_MENU)&&ekhz>=AM_LO&&ekhz<=AM_HI){freq=(uint16_t)ekhz;bfo=0;pre=0;retune=true;}
  }
 }else switch(k){
 case APP_KEY_EXIT:case APP_KEY_PTT:
  A->af_capture_close();cfg(true);
  while(A->get_key()<APP_KEY_SAVER&&A->get_key()!=APP_KEY_INVALID)A->delay_ms(10); /* the key must not act on the menu */
  return false;
 case APP_KEY_MENU:help=1;break;
 case APP_KEY_STAR:entry=true;ekhz=0;break;
 case KEY_RIGHT:nudge(r,(int16_t)STEP[step]);break;
 case KEY_LEFT:nudge(r,(int16_t)-STEP[step]);break;
 case APP_KEY_F:if(++step>2u)step=0;break;
 case APP_KEY_K10_VM:case APP_KEY_SIDE1:go(pre>=NPRESET?1u:(uint8_t)(pre+1u));retune=true;break;
 case APP_KEY_SIDE2:go(pre<2u?NPRESET:(uint8_t)(pre-1u));retune=true;break;
 case APP_KEY_1:shift=(shift+1u)&3u;again(r);break;
 case APP_KEY_2:baud=(uint8_t)(95u-baud);again(r);break;
 case APP_KEY_0:{uint8_t *t=&text[0][0];for(uint8_t i=0;i<sizeof text;i++)t[i]=0;}col=0;break;
 default:break;
 }
 if(retune){tune();again(r);}
 return true;
}
