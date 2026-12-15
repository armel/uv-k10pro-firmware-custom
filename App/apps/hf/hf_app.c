/* Copyright 2026 Johan Denoyer (F4WAT) - https://github.com/jdenoy
 * Derived in part from F4WAT's si4732test and Armel F4HWN's UV-K10 paged
 * overlay framework. Licensed under the Apache License, Version 2.0 (Apache-2.0).
 *
 * HF: a continuous FM / AM receiver on the Si4732 alone (never the BK1080),
 * covering the whole range the chip tunes: FM 64.00 - 108.00 MHz and AM
 * 150 - 26100 kHz in one block (no broadcast sub-bands, no gaps). The tuning
 * and seek step is user-selectable: 1 / 5 / 10 / 25 / 50 / 100 kHz (scaled to
 * the Si4732 FM 10 kHz grain in FM). MENU toggles AM/FM, UP/DOWN tunes by the
 * step, F cycles the step, * types a frequency, SIDE1/SIDE2 seek, EXIT/PTT
 * quit. The last AM and FM frequency, the mode and the step are remembered.
 *
 * Paged form: this file is the resident root (bit-bang I2C driver, receiver
 * engine, key loop, shared state). The screen, the RDS poll and the seek live
 * in leaf_ui.c, swapped into the overlay window. Behaviour is identical to the
 * former single-blob HF; the split only makes room for later leaves (SSB,
 * memories, bands) without growing the resident root past the 4 KiB overlay.
 *
 * FM via the Si4732 is only possible because its FMI pin (pin 6), left unwired
 * by Quansheng, was patched by hand to the BK1080 FMIN node (C248 / Q14
 * collector, the VHF RX preamp). So in FM this app also enables the BK4829 VHF
 * LNA (REG_33 bit 0x04, UHF bit 0x08 off); AM keeps its own antenna path.
 * In FM the Si4732 decodes RDS on its own: the RadioText is shown.
 */
#include "hf_app.h"
#include "patch_map.h"   /* generated: patch split (asset + data leaves) + cmd_0x15 */

void *memset(void *p,int c,size_t n){uint8_t *b=p;while(n--)*b++=c;return p;}
void *memcpy(void *p,const void *q,size_t n){uint8_t *d=p;const uint8_t *s=q;while(n--)*d++=*s++;return p;}

/* ---- shared state, resident (declared extern in hf_app.h) ---- */
const app_api_t *A;
uint8_t band;                         /* 0 = FM, 1 = AM family (AM/USB/LSB) */
uint8_t ssb;                          /* 0 = AM, 1 = USB, 2 = LSB (only when band == 1) */
uint16_t freq;                        /* FM: 10 kHz units; AM: kHz */
uint8_t stepIdx;                      /* step index 0..5 -> stepKHz[] */
uint8_t entry;                        /* direct-entry mode: 0 off, 1 typing a kHz value */
uint32_t ekhz;                        /* accumulated kHz value during direct entry */
uint8_t err;                          /* 0 ok, 1 no ACK, 2 CTS timeout, 3 wrong part */
uint8_t st;                           /* last status byte */
char rt[65];                          /* RDS RadioText (FM, group 2A, up to 64 chars) */
uint8_t rtAB=0xff;                    /* RadioText A/B flag; a toggle means a new message -> clear */
const uint8_t stepKHz[6]={1u,5u,10u,25u,50u,100u};

/* ---- root-only state ---- */
static uint8_t gpo2;                  /* Si4732 GPO2 level */
static uint16_t amFreq=9500,fmFreq=10000; /* per-band last tuned (AM kHz, FM 10 kHz units) */
static uint16_t r33save;              /* BK4829 REG_33 saved on entry (VHF/UHF LNA state) */

/* Tuning / seek step, chosen in kHz. In AM it is applied as-is (kHz grain). The
 * Si4732 FM tuner has a 10 kHz grain, so in FM the value is rounded to the
 * nearest 10 kHz (minimum 10). The display always shows the applied step. */
uint16_t stepNative(void){            /* native units: AM kHz, FM 10 kHz units (>=1) */
 if(band) return stepKHz[stepIdx];
 uint16_t u=(uint16_t)((stepKHz[stepIdx]+5u)/10u); return u?u:1u;
}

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

/* ---- BK4829 VHF RX preamp (REG_33 bits: VHF LNA 0x04, UHF LNA 0x08) ----
 * FM reaches the Si4732 FMI pin only through the hand-wire to the BK1080 FMIN
 * node, fed by Q14 (VHF preamp), powered only with the BK4829 VHF LNA on. */
static void vhf_lna(bool on){
 uint16_t r=A->bk_read(0x33);
 if(on){r|=0x04u;r&=~0x08u;}       /* VHF LNA on, UHF LNA off */
 else   r&=~0x04u;                 /* VHF LNA off (AM) */
 A->bk_write(0x33,r);
}

void prop(uint16_t p,uint16_t v){uint8_t c[]={0x12,0,p>>8,p&0xff,v>>8,v&0xff},r;cmd(c,6,&r,0);}

/* Load the Si4732 SSB patch into chip RAM: PATCH_BLOCKS lines of 8 bytes, each
 * [0x15|0x16][7 payload]. The 7 payload bytes of block b come from the asset
 * area (b < PATCH_ASSET_BLOCKS, read by asset_read) or from a data leaf
 * (leaf_load into the window, then copy). cmd_0x15 lists, sorted, the blocks
 * whose command byte is 0x15 (the rest 0x16). Resident in the root so a
 * leaf_load of a patch leaf never overwrites the running loader.
 * NOTE (project ASM-for-size rule): left in C until a build shows the root
 * overflowing its budget; if so the inner line loop is rewritten in assembly
 * with this C kept as the reference comment and the byte win measured. */
static void hf_stream_patch(void){
 uint8_t line[8];
 uint16_t ci=0,next15=0xffff,loaded=0xffff;
 if(CMD_0X15_SIZE)A->asset_read(CMD15,&next15,2);        /* cmd_0x15 lives in the asset area */
 for(uint16_t b=0;b<PATCH_BLOCKS;b++){
  if(ci<CMD_0X15_SIZE&&b==next15){line[0]=0x15;if(++ci<CMD_0X15_SIZE)A->asset_read((uint16_t)(CMD15+ci*2u),&next15,2);}
  else line[0]=0x16;
  if(b<PATCH_ASSET_BLOCKS){
   A->asset_read((uint16_t)(PATCH_ASSET+b*PATCH_BLOCK_BYTES),&line[1],PATCH_BLOCK_BYTES);
  }else{
   uint16_t rb=(uint16_t)(b-PATCH_ASSET_BLOCKS);
   uint16_t lf=(uint16_t)(rb/PATCH_MAX_LEAF_BLK),in=(uint16_t)(rb%PATCH_MAX_LEAF_BLK);
   if(loaded!=lf){A->leaf_load((uint8_t)(PATCH_FIRST_LEAF_ID+lf));loaded=lf;}
   memcpy(&line[1],__leaf_win+in*PATCH_BLOCK_BYTES,PATCH_BLOCK_BYTES);
  }
  cmd(line,8,0,0);
  if(err)return;
 }
}

static bool stc(void){
 uint8_t r;static const uint8_t gis[]={0x14};
 for(unsigned t=0;;t++){if(!cmd(gis,1,&r,1))return false;if(st&0x01)return true;if(t>=2000){err=2;return false;}A->delay_ms(2);}
}

void rtclr(void){for(int i=0;i<64;i++)rt[i]=' ';rt[64]=0;rtAB=0xff;}

static void tune(void){
 uint8_t r[8];
 if(band){
  uint8_t c[]={0x40,0x00,freq>>8,freq&0xff,0,freq>1799};  /* AM_TUNE_FREQ, ANTCAP forced on SW */
  if(!cmd(c,6,r,0))return;
  if(!stc())return;
  uint8_t s[]={0x42,0x01};cmd(s,2,r,8);                    /* AM_TUNE_STATUS, INTACK clears STC */
 }else{
  rtclr();
  uint8_t c[]={0x20,0x00,freq>>8,freq&0xff,0x00};          /* FM_TUNE_FREQ, ANTCAP auto */
  if(!cmd(c,5,r,0))return;
  if(!stc())return;
  uint8_t s[]={0x22,0x01};cmd(s,2,r,8);
 }
}

static void power_up(void){
 GB(0x18)=SCL|SDA;sda_out(true);A->delay_ms(10);       /* bus idle high */
 /* ssb: PATCH(0x20)|XOSCEN(0x10)|FUNC AM-family(1) = 0x31; AM 0x11; FM 0x10 */
 uint8_t up[]={0x01,ssb?0x31:(band?0x11:0x10),0x05};   /* ARG2: analog audio out */
 static const uint8_t rev[]={0x10};
 uint8_t r[9];
 if(!cmd(up,3,r,0))return;
 A->delay_ms(500);                                     /* 32.768 kHz crystal settling */
 if(ssb){
  hf_stream_patch();                                   /* load the SSB patch into chip RAM */
  if(err)return;                                       /* TODO step 4: SSB_MODE 0x0100 + SSB_BFO 0x0101 */
 }else{
  if(!cmd(rev,1,r,9))return;
  if(r[1]!=0x20){err=3;return;}                        /* GET_REV PN must be 0x20 (Si4732) */
 }
 prop(0x4000,63);                                      /* RX_VOLUME = 63 */
 if(band){
  prop(0x3302,0);                                      /* AM_SOFT_MUTE_MAX_ATTENUATION = 0 */
  prop(0x3103,0x7800);                                 /* AM_AVC_MAX_GAIN */
  gpo2=1;                                              /* AM amp fed by GPO2/AM_EN */
 }else{
  prop(0x1100,1);                                      /* FM_DEEMPHASIS = 50 us (Europe) */
  prop(0x1502,0xAA01);                                 /* FM_RDS_CONFIG: RDSEN=1 */
  gpo2=0;
 }
 uint8_t gctl[]={0x80,0x04},gset[]={0x81,gpo2?0x04:0}; /* GPO2 as output, driven per band */
 cmd(gctl,2,r,0);cmd(gset,2,r,0);
 tune();
 A->audio_path(true);
}

static void reband(void){
 static const uint8_t down[]={0x11};uint8_t r;
 cmd(down,1,&r,0);A->delay_ms(10);
 err=0;st=0;
 vhf_lna(band==0);
 power_up();
}

void clampf(int32_t f){
 if(band){
  if(f<(int32_t)AM_LO)f=AM_LO;else if(f>(int32_t)AM_HI)f=AM_HI;  /* continuous, no gaps */
  amFreq=freq=(uint16_t)f;
 }else{
  if(f<(int32_t)FM_LO)f=FM_LO;else if(f>(int32_t)FM_HI)f=FM_HI;
  fmFreq=freq=(uint16_t)f;
 }
}

__attribute__((section(".text.entry"),used))
void app_main(const app_api_t *api){
 A=api;err=0;st=0;
 uint8_t c[6];A->cfg_load(c,6);                            /* c[0] = band | ssb<<1 */
 if(c[0]!=0xff){band=c[0]&1u;ssb=(uint8_t)((c[0]>>1)&3u);if(ssb>2||!band)ssb=0;
  amFreq=c[1]|(c[2]<<8);fmFreq=c[3]|(c[4]<<8);if(c[5]<NSTEP)stepIdx=c[5];}
 if(amFreq<AM_LO||amFreq>AM_HI)amFreq=9500;                /* default AM: 9.5 MHz (31 m) */
 if(fmFreq<FM_LO||fmFreq>FM_HI)fmFreq=10000;               /* default FM: 100.00 MHz */
 freq=band?amFreq:fmFreq;
 uint8_t sb=band,sq=ssb,ss=stepIdx;uint16_t sa=amFreq,sf=fmFreq;
 A->backlight_on();A->battery_sample();
 A->display_clear();A->print_bold("HF INIT",0,127,3);A->blit_full();
 uint16_t r47=A->bk_read(0x47);A->set_af(APP_AF_MUTE);     /* mute the BK4829 AF while the Si4732 plays */
 r33save=A->bk_read(0x33);
 vhf_lna(band==0);
 power_up();
 A->leaf_load(LEAF_UI);hf_draw();
 uint8_t prev=A->get_key();uint32_t rep=A->ticks_ms()+300,last=A->ticks_ms();
 for(;;){
  A->leaf_load(LEAF_UI);                                 /* keep the UI leaf resident (single leaf today) */
  A->delay_ms(30);uint32_t now=A->ticks_ms();uint8_t k=A->get_key();
  if(k==APP_KEY_SAVER){prev=APP_KEY_INVALID;A->backlight_update();continue;}
  if(k==APP_KEY_WAKE){prev=APP_KEY_INVALID;hf_draw();continue;}
  bool fresh=k!=prev;prev=k;
  if(fresh)rep=now+300;
  if(entry){                                             /* ---- direct kHz entry ---- */
   if(fresh){
    if(k<=APP_KEY_9){if(ekhz<100000u)ekhz=ekhz*10u+k;hf_draw();}
    else if(k==APP_KEY_STAR||k==APP_KEY_MENU){           /* validate: pick the band by range */
     entry=0;
     if(ekhz>=64000u&&ekhz<=108000u){uint16_t nf=(uint16_t)((ekhz+5u)/10u);fmFreq=nf;if(band){band=0;ssb=0;freq=nf;reband();}else{freq=nf;tune();}}
     else if(ekhz>=AM_LO&&ekhz<=AM_HI){amFreq=(uint16_t)ekhz;if(!band){band=1;freq=(uint16_t)ekhz;reband();}else{freq=(uint16_t)ekhz;tune();}}
     hf_draw();
    }
    else if(k==APP_KEY_EXIT||k==APP_KEY_PTT){entry=0;hf_draw();}
   }
   A->backlight_update();continue;
  }
  bool step=(k==APP_KEY_UP||k==APP_KEY_DOWN)&&(fresh||(int32_t)(now-rep)>=0);
  if(step&&!fresh)rep=now+150;
  if(fresh&&(k==APP_KEY_EXIT||k==APP_KEY_PTT))break;
  if(fresh&&k==APP_KEY_STAR){entry=1;ekhz=0;hf_draw();continue;}          /* '*' : direct kHz entry */
  if(fresh&&k==APP_KEY_F){stepIdx=(uint8_t)((stepIdx+1)%NSTEP);hf_draw();continue;} /* F : cycle the step */
  if(fresh&&k==APP_KEY_SIDE1){err=0;hf_seek(1);hf_draw();continue;}          /* side 1 : seek up */
  if(fresh&&k==APP_KEY_SIDE2){err=0;hf_seek(0);hf_draw();continue;}          /* side 2 : seek down */
  if(fresh&&k==APP_KEY_MENU){                             /* cycle FM -> AM -> USB -> LSB -> FM */
   if(!band){band=1;ssb=0;}else if(ssb<2)ssb++;else{band=0;ssb=0;}
   freq=band?amFreq:fmFreq;reband();hf_draw();continue;}
  int32_t d=0;
  if(step)d=(k==APP_KEY_UP?1:-1)*(int32_t)stepNative();          /* UP/DOWN by the selected step */
  if(d){err=0;clampf((int32_t)freq+d);tune();hf_draw();}
  if(err==0&&!band){A->leaf_load(LEAF_RDS);hf_rds();A->leaf_load(LEAF_UI);} /* RDS leaf, then restore UI */
  if(err==0&&now-last>=500){last=now;hf_draw();}
  A->backlight_update();
 }
 static const uint8_t down[]={0x11};uint8_t r;
 if(err!=1)cmd(down,1,&r,0);
 A->audio_path(false);A->bk_write(0x47,r47);A->bk_write(0x33,r33save);
 if(band!=sb||ssb!=sq||amFreq!=sa||fmFreq!=sf||stepIdx!=ss){
  c[0]=(uint8_t)(band|(ssb<<1));c[1]=amFreq;c[2]=amFreq>>8;c[3]=fmFreq;c[4]=fmFreq>>8;c[5]=stepIdx;A->cfg_save(c,6);
 }
 for(unsigned n=0;n<3;){n=A->get_key()==APP_KEY_INVALID?n+1:0;A->backlight_update();A->delay_ms(10);}
}
