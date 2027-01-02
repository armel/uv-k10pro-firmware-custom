/* Copyright 2026 Johan Denoyer (F4WAT) - https://github.com/jdenoy
 * Licensed under the Apache License, Version 2.0 (Apache-2.0).
 *
 * HF leaf CAL (2.14): the calibration (9), and the screens shown at start-up. It keeps the keys until it closes. It
 * calls only resident root services, never another leaf (OVERLAY NOCROSSREFS).
 */
#include "hf_app.h"

typedef struct{uint8_t prev;uint32_t rep;}hf_keys_t;       /* the key held, when it repeats */

/* Waits for a key: each press once, UP and DOWN again while held.
 * APP_KEY_WAKE is given too: the screen must be drawn again. */
static uint8_t hf_key(hf_keys_t *s){
 for(;;){
  A->delay_ms(30u);A->backlight_update();
  uint8_t k=A->get_key();uint32_t now=A->ticks_ms();
  if(k==APP_KEY_WAKE){s->prev=APP_KEY_INVALID;return k;}
  if(k==APP_KEY_SAVER){s->prev=APP_KEY_INVALID;continue;}
  if(k!=s->prev){s->prev=k;s->rep=now+400u;if(k!=APP_KEY_INVALID)return k;}
  else if((k==KEY_RIGHT||k==KEY_LEFT)&&(int32_t)(now-s->rep)>=0){s->rep=now+120u;return k;}
 }
}

/* The key that closes a screen must not act on the next one. */
static void hf_release(void){
 while(A->get_key()<APP_KEY_SAVER&&A->get_key()!=APP_KEY_INVALID)A->delay_ms(10u);
}

/* Calibration. cal is in 1/16384 Hz per kHz tuned (0.06 ppm): setbfo() adds
 * freq * cal / 16384 Hz, as an error of the chip's crystal grows with the
 * frequency. hf_cal(false) gets ready, on a whole kHz in a sideband; the root
 * then tunes; hf_cal(true) runs the screen. The user sets a station known to be
 * on that kHz to sound the same in USB and in LSB. */
void hf_cal(bool run){
 if(!run){
  int32_t f=freq,h=bfo;
  while(h>=500){h-=1000;f++;}
  while(h<-500){h+=1000;f--;}
  bfo=0;clampf(f);
  if(ssb!=2u)ssb=1u;
  return;
 }
 hf_keys_t ks={APP_KEY_9,0};
 const int16_t was=cal;
 const int16_t d=(int16_t)((163840u+freq/2u)/freq);        /* 10 Hz here */
 for(;;){
  A->display_clear();A->status_clear();A->draw_battery();
  A->print_tiny("HF",2,1,true,true);
  A->print_inverse("CALIBRATION",16,0,true,true,60);
  char l[24],*o;
  o=A->append_u32(l,freq);*o++=' ';*o++='k';*o++='H';*o++='z';*o++=' ';*o++=ssb==1u?'U':'L';*o++='S';*o++='B';*o=0;
  A->print_bold(l,0,127,0);
  int32_t hz=((int32_t)freq*cal)>>14;
  o=l;*o++=hz<0?'-':'+';o=A->append_u32(o,(uint32_t)(hz<0?-hz:hz));*o++=' ';*o++='H';*o++='z';*o=0;
  A->print_bold(l,0,127,2);
  if(freq<4000u)A->print_tiny("BETTER ABOVE 4 MHz",2,25,false,true);
  A->print_tiny("0 USB/LSB: make both the same",2,33,false,true);
  A->print_tiny("LEFT/RIGHT adjust  * back to 0",2,41,false,true);
  A->print_tiny("MENU save  EXIT cancel",2,49,false,true);
  A->blit_status();A->blit_full();
  uint8_t k=hf_key(&ks);
  int16_t c=cal;
  if(k==KEY_RIGHT)c=(int16_t)(c+d);
  else if(k==KEY_LEFT)c=(int16_t)(c-d);
  else if(k==APP_KEY_STAR)c=0;
  else if(k==APP_KEY_0){ssb^=3u;tune();}                   /* USB <-> LSB */
  else if(k==APP_KEY_MENU)break;
  else if(k==APP_KEY_EXIT||k==APP_KEY_PTT){cal=was;setbfo();break;}
  if(c>=-CAL_MAX&&c<=CAL_MAX)cal=c;
  setbfo();
 }
 hf_release();
}

void hf_msg(bool patch){
 A->display_clear();
 A->print_bold(patch?"SSB INIT":"HF INIT",0,127,2);
 if(patch)A->print_tiny("LOADING PATCH",39,40,false,true);
 A->fb[6][14]=A->fb[6][113]=0x7Fu;
 for(uint8_t x=15u;x<113u;x++)A->fb[6][x]=0x41u;
 A->blit_full();
}

void hf_settle(bool show){
 if(!show){A->delay_ms(500u);return;}                 /* reband(): no HF INIT screen */
 hf_msg(false);
 for(uint8_t p=0;p<96u;){
  A->delay_ms(35u);                                   /* 12 x (35 ms + ~11 ms blit) ≈ 550 ms */
  for(uint8_t i=0;i<8u;i++)A->fb[6][16u+p++]=0x5Du;
  A->blit_full();
 }
}

void hf_post(void){
 if(!ssb){
  static const uint8_t rev[]={0x10};
  uint8_t r[9];
  if(!cmd(rev,1,r,9))return;
  if(r[1]!=0x20){err=3;return;}                        /* GET_REV PN must be 0x20 (Si4732) */
 }
 prop(0x4000,63);                                      /* RX_VOLUME = 63 */
 prop(0x3103,0x7800);                                  /* AM_AVC_MAX_GAIN */
 static const uint8_t gctl[]={0x80,0x04},gset[]={0x81,0x04};
 cmd(gctl,2,0,0);cmd(gset,2,0,0);                      /* GPO2 output, driven high */
}
