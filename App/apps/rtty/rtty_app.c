/* Copyright 2026 Johan Denoyer (F4WAT) - https://github.com/jdenoy
 * Derived in part from F4WAT's si4732test and Armel F4HWN's UV-K10 paged
 * overlay framework. Licensed under the Apache License, Version 2.0 (Apache-2.0).
 *
 * RTTY: receives and decodes radioteletype (Baudot, 45.45 or 50 Bd) on the Si4732,
 * 150 - 26100 kHz. The chip runs in USB with the SSB patch, its BFO placed so that a
 * station on the frequency shown is heard with its two tones around TONE; rtty_core.h
 * decodes the audio that reaches the processor on PA4.
 *
 * Paged form: this file is the resident root (I2C driver and patch loader, from the HF
 * app, receiver, shared state). leaf_rx.c listens, writes the text and draws the
 * spectrum; leaf_ui.c has the keys and the settings, leaf_draw.c the screens.
 */
#include "rtty_app.h"
#include "patch_map.h"   /* generated: patch split (asset + data leaves) + cmd_0x15 */

void *memset(void *p,int c,size_t n){uint8_t *b=p;while(n--)*b++=(uint8_t)c;return p;}
void *memcpy(void *p,const void *q,size_t n){uint8_t *d=p;const uint8_t *s=q;while(n--)*d++=*s++;return p;}

const app_api_t *A;
const uint16_t SHIFT[NSHIFT]={85,170,450,850},STEP[NSTEP]={10,100,1000};
uint8_t shift=2,step,pre,baud=50,help;
bool entry;
uint32_t ekhz;
uint16_t freq;                        /* tuned frequency in kHz */
int16_t bfo;                          /* fine tuning, Hz */
uint8_t err;                          /* 0 ok, 1 no ACK, 2 CTS timeout, 3 wrong part */
uint8_t text[ROWS][COLS+1u],col;
bool figs;
uint8_t st;                           /* last status byte */

__attribute__((noinline))uint64_t __aeabi_uidivmod(uint32_t n,uint32_t d){return A->uidivmod(n,d);}
uint64_t __aeabi_uidiv(uint32_t n,uint32_t d)__attribute__((alias("__aeabi_uidivmod")));

/* ---- bit-bang I2C on GPIOB (PY32: MODER +0x00, IDR +0x10, BSRR +0x18, BRR +0x28) ---- */
#define GB(o)   (*(volatile uint32_t *)(0x50000400u+(o)))
#define SCL     (1u<<8)
#define SDA     (1u<<9)
static void dly(void){for(volatile unsigned i=0;i<40;i++);   /* ~5 us half period, like the stock */}
/* SCL as open-drain so the Si4732 can clock-stretch while it computes RSSI/SNR
 * and fetches RDS blocks; PB8 MODER bits 17:16 (00 input, 01 output). */
static void scl(bool h){
 if(h){
  GB(0)&=~(3u<<16);                                  /* PB8 -> input, pull-up raises SCL */
  dly();
  for(unsigned t=0;t<4000u && !(GB(0x10)&SCL);t++);  /* honor clock stretching (bounded) */
 }else{
  GB(0x28)=SCL;                                      /* ODR low */
  GB(0)=(GB(0)&~(3u<<16))|(1u<<16);                  /* PB8 -> output, drives SCL low */
  dly();
 }
}
static void sda(bool h){if(h)GB(0x18)=SDA;else GB(0x28)=SDA;dly();}
static void sda_out(bool o){uint32_t m=GB(0)&~(3u<<18);GB(0)=o?m|(1u<<18):m;}
static void start(void){sda(1);scl(1);sda(0);scl(0);}
static void stop(void){sda(0);scl(1);sda(1);}
static bool wr(uint8_t b){
 for(unsigned i=0;i<8;i++){sda(b&0x80);scl(1);scl(0);b<<=1;}
 sda_out(false);scl(1);bool ack=false;
 for(unsigned t=0;t<255&&!ack;t++)ack=!(GB(0x10)&SDA);  /* stock polls the ACK up to 255 times */
 scl(0);sda_out(true);return ack;
}
static uint8_t rd(bool more){
 uint8_t b=0;sda_out(false);
 for(unsigned i=0;i<8;i++){scl(1);b=(b<<1)|((GB(0x10)&SDA)?1:0);scl(0);}
 sda_out(true);sda(!more);scl(1);scl(0);return b;
}
static bool rx(uint8_t *r,unsigned n){
 start();if(!wr(0x23)){stop();err=1;return false;}
 for(unsigned i=0;i<n;i++)r[i]=rd(i+1<n);
 stop();st=r[0];return true;
}
static bool wait(uint8_t mask,unsigned ms){
 uint8_t s;
 while(ms--){if(!rx(&s,1))return false;if(s&mask)return true;A->delay_ms(1);}
 err=2;return false;
}
bool cmd(const uint8_t *c,unsigned n,uint8_t *r,unsigned rn){
 if(!wait(0x80,300))return false;
 start();if(!wr(0x22)){stop();err=1;return false;}
 for(unsigned i=0;i<n;i++)if(!wr(c[i])){stop();err=1;return false;}
 stop();
 if(!wait(0x80,1000))return false;
 return rn?rx(r,rn):true;
}

void prop(uint16_t p,uint16_t v){uint8_t c[]={0x12,0,p>>8,p&0xff,v>>8,v&0xff},r;cmd(c,6,&r,0);}

/* The Si4732 SSB patch, into the chip's RAM: PATCH_BLOCKS lines of 8 bytes, from the
 * asset area then from the data leaves (HF app). Resident: a data leaf replaces the
 * leaf in the window. */
static void stream_patch(void){
 uint8_t line[8],p=16u,cnt=0;
 uint16_t ci=0,next15=0xffff,lf=0,in=PATCH_MAX_LEAF_BLK;
 if(CMD_0X15_SIZE)A->asset_read(CMD15,&next15,2);        /* cmd_0x15 lives in the asset area */
 for(uint16_t b=0;b<PATCH_BLOCKS;b++){
  if(ci<CMD_0X15_SIZE&&b==next15){line[0]=0x15;if(++ci<CMD_0X15_SIZE)A->asset_read((uint16_t)(CMD15+ci*2u),&next15,2);}
  else line[0]=0x16;
  if(b<PATCH_ASSET_BLOCKS){
   A->asset_read((uint16_t)(PATCH_ASSET+b*PATCH_BLOCK_BYTES),&line[1],PATCH_BLOCK_BYTES);
  }else{
   if(in>=PATCH_MAX_LEAF_BLK){in=0;A->leaf_load((uint8_t)(PATCH_FIRST_LEAF_ID+lf++));}
   memcpy(&line[1],__leaf_win+in++*PATCH_BLOCK_BYTES,PATCH_BLOCK_BYTES);
  }
  cmd(line,8,0,0);
  if(err)return;
  if(++cnt==PATCH_BLOCKS/20u&&p<96u){
   cnt=0;
   for(uint8_t i=0;i<4u;i++)A->fb[6][16u+p++]=0x5Du;
   A->blit_full();
  }
 }
}

__attribute__((section(".text.entry"),used))
void app_main(const app_api_t *api){
 A=api;
 rtty_t R;                                                 /* on the stack: the root is full */
 memset(&R,0,sizeof R);
 A->leaf_load(LEAF_UI);ui_start(&R);
 const uint16_t r47=A->bk_read(0x47),r33=A->bk_read(0x33);
 A->set_af(APP_AF_MUTE);                                   /* the BK4829 is silent while the Si4732 plays */
 A->bk_write(0x33,(uint16_t)(r33&~0x04u));                 /* its VHF LNA off: it would disturb the AM antenna path */
 GB(0x18)=SCL|SDA;sda_out(true);A->delay_ms(10);           /* bus idle high */
 A->leaf_load(LEAF_DRAW);
 if(dr_power(false)){
  stream_patch();
  if(!err){A->leaf_load(LEAF_DRAW);dr_power(true);}
 }
 for(uint8_t k=KEY_FIND;;){                                /* first: tunes */
  A->leaf_load(LEAF_UI);if(!ui_key(&R,k))break;
  A->leaf_load(LEAF_DRAW);dr_draw();
  for(;;){
   A->leaf_load(LEAF_RX);k=rx_run(&R);
   if(k!=KEY_FIND)break;
   A->leaf_load(LEAF_DRAW);dr_find(&R);
  }
 }
 static const uint8_t down[]={0x11};uint8_t r;
 if(err!=1)cmd(down,1,&r,0);
 A->audio_path(false);A->bk_write(0x47,r47);A->bk_write(0x33,r33);
}
