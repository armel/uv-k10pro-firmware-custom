/* Copyright 2026 Johan Denoyer (F4WAT) - https://github.com/jdenoy
 * Derived in part from F4WAT's si4732test and Armel F4HWN's UV-K10 overlay
 * framework. Licensed under the Apache License, Version 2.0 (Apache-2.0).
 *
 * HF: a continuous FM / AM receiver on the Si4732 alone (never the BK1080),
 * covering the whole range the chip tunes: FM 64.00 - 108.00 MHz and AM
 * 150 - 26100 kHz in one block (no broadcast sub-bands, no gaps). The tuning
 * and seek step is user-selectable: 1 / 5 / 10 kHz in AM, 10 / 50 / 100 kHz in
 * FM (the Si4732 FM tuner has a 10 kHz grain, so the same 1/5/10 selector is
 * scaled x10 in FM). MENU toggles AM/FM, UP/DOWN tunes by the step, F cycles
 * the step, * types a frequency, SIDE1/SIDE2 seek, EXIT/PTT quit. The last
 * AM and FM frequency, the mode and the step are remembered across restarts.
 *
 * FM via the Si4732 is only possible because its FMI pin (pin 6), left unwired
 * by Quansheng, was patched by hand to the BK1080 FMIN node (C248 / Q14
 * collector, the VHF RX preamp). So in FM this app also enables the BK4829 VHF
 * LNA (REG_33 bit 0x04, UHF bit 0x08 off); AM keeps its own antenna path.
 * In FM the Si4732 decodes RDS on its own: the RadioText is shown.
 */
#include <stddef.h>
#include "../app_api.h"
#include "hf_assets.h"

void *memset(void *p,int c,size_t n){uint8_t *b=p;while(n--)*b++=c;return p;}
void *memcpy(void *p,const void *q,size_t n){uint8_t *d=p;const uint8_t *s=q;while(n--)*d++=*s++;return p;}

/* full Si4732 coverage, continuous */
#define FM_LO 6400u                   /* 10 kHz units: 64.00 MHz  */
#define FM_HI 10800u                  /* 10 kHz units: 108.00 MHz */
#define AM_LO 150u                    /* kHz                      */
#define AM_HI 26100u                  /* kHz                      */

static const app_api_t *A;
static uint8_t band;                  /* 0 = FM, 1 = AM */
static uint8_t gpo2;                  /* Si4732 GPO2 level */
static uint16_t freq;                 /* FM: 10 kHz units; AM: kHz */
static uint16_t amFreq=9500,fmFreq=10000; /* per-band last tuned (AM kHz, FM 10 kHz units) */
static uint8_t stepIdx;               /* step index 0..5 -> stepKHz[] */
static uint8_t entry;                 /* direct-entry mode: 0 off, 1 typing a kHz value */
static uint32_t ekhz;                 /* accumulated kHz value during direct entry */
static uint16_t r33save;              /* BK4829 REG_33 saved on entry (VHF/UHF LNA state) */
static char rt[65];                   /* RDS RadioText (FM, group 2A, up to 64 chars) */
static uint8_t rtAB=0xff;             /* RadioText A/B flag; a toggle means a new message -> clear */
static uint8_t st,err;                /* st: last status byte; err: 0 ok, 1 no ACK, 2 CTS timeout, 3 wrong part */

/* Tuning / seek step, chosen in kHz: 1 / 5 / 10 / 25 / 50 / 100. In AM it is
 * applied as-is (kHz grain). The Si4732 FM tuner has a 10 kHz grain, so in FM
 * the value is rounded to the nearest 10 kHz (minimum 10): 1/5 -> 10, 25 -> 30.
 * The display always shows the step actually applied. */
static const uint8_t stepKHz[6]={1u,5u,10u,25u,50u,100u};
#define NSTEP 6u
static uint16_t stepNative(void){      /* native units: AM kHz, FM 10 kHz units (>=1) */
 if(band) return stepKHz[stepIdx];
 uint16_t u=(uint16_t)((stepKHz[stepIdx]+5u)/10u); return u?u:1u;
}
#define STEP_KHZ() ((uint16_t)(band?stepKHz[stepIdx]:(uint16_t)(stepNative()*10u)))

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
static bool cmd(const uint8_t *c,unsigned n,uint8_t *r,unsigned rn){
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

static void prop(uint16_t p,uint16_t v){uint8_t c[]={0x12,0,p>>8,p&0xff,v>>8,v&0xff},r;cmd(c,6,&r,0);}

static bool stc(void){
 uint8_t r;static const uint8_t gis[]={0x14};
 for(unsigned t=0;;t++){if(!cmd(gis,1,&r,1))return false;if(st&0x01)return true;if(t>=2000){err=2;return false;}A->delay_ms(2);}
}

static void rtclr(void){for(int i=0;i<64;i++)rt[i]=' ';rt[64]=0;rtAB=0xff;}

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

/* Drain the RDS FIFO (FM_RDS_STATUS 0x24) for RadioText (group 2A). */
static void rds_poll(void){
 uint8_t c[]={0x24,0x01},r[13];
 for(int guard=0;guard<24;guard++){
  if(!cmd(c,2,r,13))return;
  uint8_t used=r[3];
  if(!used)break;
  uint16_t b=(r[6]<<8)|r[7];
  uint8_t ble=r[12];
  if((b>>12)==2&&!(b&0x0800)&&((ble>>4)&3)<=1){
   uint8_t ab=(b>>4)&1,ad=(b&0x0f)*4;
   if(ab!=rtAB){rtAB=ab;for(int i=0;i<64;i++)rt[i]=' ';}
   if(((ble>>2)&3)<=1){rt[ad]  =(r[8]>=32&&r[8]<127)?r[8]:' ';  rt[ad+1]=(r[9]>=32&&r[9]<127)?r[9]:' ';}
   if((ble&3)<=1)     {rt[ad+2]=(r[10]>=32&&r[10]<127)?r[10]:' ';rt[ad+3]=(r[11]>=32&&r[11]<127)?r[11]:' ';}
  }
  if(used<=1)break;
 }
}

static void power_up(void){
 GB(0x18)=SCL|SDA;sda_out(true);A->delay_ms(10);       /* bus idle high */
 uint8_t up[]={0x01,band?0x11:0x10,0x05};              /* FUNC: AM=1 / FM=0, XOSCEN, analog out */
 static const uint8_t rev[]={0x10};
 uint8_t r[9];
 if(!cmd(up,3,r,0))return;
 A->delay_ms(500);                                     /* 32.768 kHz crystal settling */
 if(!cmd(rev,1,r,9))return;
 if(r[1]!=0x20){err=3;return;}                         /* GET_REV PN must be 0x20 (Si4732) */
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

/* ---- display ---- */
static char *dec(char *p,uint32_t n,unsigned d){while(d){p[--d]='0'+n%10;n/=10;}return p;}
static void draw(void){
 A->display_clear();A->status_clear();A->draw_battery();
 A->print_tiny("HF",2,1,true,true);                            /* label in the status bar */
 if(entry){                                                    /* direct kHz entry: show the typed value + hint */
  char e[]="kHz 000000";dec(e+4,ekhz,6);
  A->print_bold(e,0,127,1);
  A->print_tiny("* OK  EXIT ANN",2,48,false,true);
  A->blit_status();A->blit_full();return;
 }
 if(band){
  char f[]="SW 00000 kHz";dec(f+3,freq,5);
  if(freq<520)f[0]='L';else if(freq<1800)f[0]='M';            /* LW / MW / SW hint by range */
  A->print_bold(f,0,127,1);
 }else{
  char f[]="FM 000.00 MHz";dec(f+3,freq/100,3);dec(f+7,freq%100,2); /* 10 kHz units -> MHz.xx */
  A->print_bold(f,0,127,1);
  char t[33];t[32]=0;                                           /* RadioText under the frequency, two lines */
  for(int i=0;i<32;i++)t[i]=rt[i];
  A->print_tiny(t,0,16,false,true);
  for(int i=0;i<32;i++)t[i]=rt[32+i];
  A->print_tiny(t,0,24,false,true);
 }
 {char sp[]="STEP 000 kHz";dec(sp+5,STEP_KHZ(),3);A->print_tiny(sp,2,40,false,true);} /* active step */
 if(err){char m[]="ERR 0";m[4]='0'+err;A->print_tiny(m,80,40,false,true);}
 A->print_tiny("MENU AM/FM  F STEP  SIDE SEEK",2,48,false,true);
 A->blit_status();A->blit_full();
}

static void clampf(int32_t f){
 if(band){
  if(f<(int32_t)AM_LO)f=AM_LO;else if(f>(int32_t)AM_HI)f=AM_HI;  /* continuous, no gaps */
  amFreq=freq=(uint16_t)f;
 }else{
  if(f<(int32_t)FM_LO)f=FM_LO;else if(f>(int32_t)FM_HI)f=FM_HI;
  fmFreq=freq=(uint16_t)f;
 }
}

/* Automatic seek with the swept frequency shown live; spacing = the selected
 * step (AM in kHz, FM in 10 kHz units), range = the whole band, with wrap. */
static void seek(int up){
 uint8_t r[8];
 uint8_t ts=(uint8_t)(band?0x42:0x22);
 uint16_t sp=stepNative();
 if(band){
  prop(0x3400,AM_LO);prop(0x3401,AM_HI);prop(0x3402,sp);         /* AM seek 150..26100 kHz */
  uint8_t c[]={0x41,(uint8_t)(up?0x0c:0x04),0,0,0,0};cmd(c,6,r,0); /* AM_SEEK_START, WRAP */
 }else{
  prop(0x1400,FM_LO);prop(0x1401,FM_HI);prop(0x1402,sp);         /* FM seek 64..108 MHz */
  rtclr();
  uint8_t c[]={0x21,(uint8_t)(up?0x0c:0x04)};cmd(c,2,r,0);        /* FM_SEEK_START, WRAP */
 }
 for(unsigned t=0;t<2000;t++){
  uint8_t s[]={ts,0x00};
  if(!cmd(s,2,r,8))break;
  freq=(uint16_t)((r[2]<<8)|r[3]);draw();
  if(st&0x01)break;
  A->delay_ms(10);
 }
 uint8_t s[]={ts,0x01};
 if(cmd(s,2,r,8))clampf((uint16_t)((r[2]<<8)|r[3]));
}

__attribute__((section(".text.entry"),used))
void app_main(const app_api_t *api){
 A=api;err=0;st=0;
 uint8_t c[6];A->cfg_load(c,6);
 if(c[0]==0||c[0]==1){band=c[0];amFreq=c[1]|(c[2]<<8);fmFreq=c[3]|(c[4]<<8);if(c[5]<NSTEP)stepIdx=c[5];}
 if(amFreq<AM_LO||amFreq>AM_HI)amFreq=9500;                /* default AM: 9.5 MHz (31 m) */
 if(fmFreq<FM_LO||fmFreq>FM_HI)fmFreq=10000;               /* default FM: 100.00 MHz */
 freq=band?amFreq:fmFreq;
 uint8_t sb=band,ss=stepIdx;uint16_t sa=amFreq,sf=fmFreq;
 A->backlight_on();A->battery_sample();
 A->display_clear();A->print_bold("HF INIT",0,127,3);A->blit_full();
 uint16_t r47=A->bk_read(0x47);A->set_af(APP_AF_MUTE);     /* mute the BK4829 AF while the Si4732 plays */
 r33save=A->bk_read(0x33);
 vhf_lna(band==0);
 power_up();draw();
 uint8_t prev=A->get_key();uint32_t rep=A->ticks_ms()+300,last=A->ticks_ms();
 for(;;){
  A->delay_ms(30);uint32_t now=A->ticks_ms();uint8_t k=A->get_key();
  if(k==APP_KEY_SAVER){prev=APP_KEY_INVALID;A->backlight_update();continue;}
  if(k==APP_KEY_WAKE){prev=APP_KEY_INVALID;draw();continue;}
  bool fresh=k!=prev;prev=k;
  if(fresh)rep=now+300;
  if(entry){                                             /* ---- direct kHz entry ---- */
   if(fresh){
    if(k<=APP_KEY_9){if(ekhz<100000u)ekhz=ekhz*10u+k;draw();}
    else if(k==APP_KEY_STAR||k==APP_KEY_MENU){           /* validate: pick the band by range */
     entry=0;
     if(ekhz>=64000u&&ekhz<=108000u){uint16_t nf=(uint16_t)((ekhz+5u)/10u);fmFreq=nf;if(band){band=0;freq=nf;reband();}else{freq=nf;tune();}}
     else if(ekhz>=AM_LO&&ekhz<=AM_HI){amFreq=(uint16_t)ekhz;if(!band){band=1;freq=(uint16_t)ekhz;reband();}else{freq=(uint16_t)ekhz;tune();}}
     draw();
    }
    else if(k==APP_KEY_EXIT||k==APP_KEY_PTT){entry=0;draw();}
   }
   A->backlight_update();continue;
  }
  bool step=(k==APP_KEY_UP||k==APP_KEY_DOWN)&&(fresh||(int32_t)(now-rep)>=0);
  if(step&&!fresh)rep=now+150;
  if(fresh&&(k==APP_KEY_EXIT||k==APP_KEY_PTT))break;
  if(fresh&&k==APP_KEY_STAR){entry=1;ekhz=0;draw();continue;}          /* '*' : direct kHz entry */
  if(fresh&&k==APP_KEY_F){stepIdx=(uint8_t)((stepIdx+1)%NSTEP);draw();continue;} /* F : cycle the step */
  if(fresh&&k==APP_KEY_SIDE1){err=0;seek(1);draw();continue;}          /* side 1 : seek up */
  if(fresh&&k==APP_KEY_SIDE2){err=0;seek(0);draw();continue;}          /* side 2 : seek down */
  if(fresh&&k==APP_KEY_MENU){band^=1;freq=band?amFreq:fmFreq;reband();draw();continue;} /* AM <-> FM */
  int32_t d=0;
  if(step)d=(k==APP_KEY_UP?1:-1)*(int32_t)stepNative();          /* UP/DOWN by the selected step */
  if(d){err=0;clampf((int32_t)freq+d);tune();draw();}
  if(err==0&&!band)rds_poll();                          /* drain RDS while parked on FM */
  if(err==0&&now-last>=500){last=now;draw();}
  A->backlight_update();
 }
 static const uint8_t down[]={0x11};uint8_t r;
 if(err!=1)cmd(down,1,&r,0);
 A->audio_path(false);A->bk_write(0x47,r47);A->bk_write(0x33,r33save);
 if(band!=sb||amFreq!=sa||fmFreq!=sf||stepIdx!=ss){
  c[0]=band;c[1]=amFreq;c[2]=amFreq>>8;c[3]=fmFreq;c[4]=fmFreq>>8;c[5]=stepIdx;A->cfg_save(c,6);
 }
 for(unsigned n=0;n<3;){n=A->get_key()==APP_KEY_INVALID?n+1:0;A->backlight_update();A->delay_ms(10);}
}
