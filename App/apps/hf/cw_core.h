/* Copyright 2026 Johan Denoyer (F4WAT) - https://github.com/jdenoy
 * Licensed under the Apache License, Version 2.0 (Apache-2.0).
 *
 * HF: the CW decoder, without any hardware (leaf_cw.c, test/cw_host.c). 4000 samples
 * a second go in, characters come out.
 *
 *  1. Five mixers bring the pitch and four frequencies beside it (150 and 220 Hz on
 *     each side) down to 0 Hz; two one-pole filters each, faster for faster Morse.
 *  2. Every 5 ms the level of the pitch is compared with the level beside it, so the
 *     receiver's AVC, which moves both, does not matter.
 *  3. The pitch is followed: the filtered tone turns when it is off.
 *  4. Marks and spaces are timed; the length of a dot is learnt from the marks.
 */
#ifndef CW_CORE_H
#define CW_CORE_H
#include <stdint.h>
#include <stdbool.h>

#define CW_HZ(f)  ((uint16_t)((f)*16384ul/1000u))   /* Hz to phase step at 4000 samples/s */
#define CW_HOP    20u                 /* samples: 5 ms */
#ifndef CW_ON
#define CW_ON     40u                 /* mark: over the noise, 1/16 */
#define CW_OPEN   66u                 /* squelch: the peak over the noise, 1/16 */
#define CW_FRAC   6u                  /* mark: over this share of the peak, 1/16 */
#define CW_SPEED  130u                /* filter speed: CW_SPEED / dot (hops), 1/256 */
#define CW_AFC    6u                  /* the pitch follows by 0.4 Hz a hop */
#endif

typedef struct{
 int32_t i1[5],q1[5],i2[5],q2[5];
 int32_t dc,noise,ip,qp;              /* noise 1/32 */
 uint16_t ph[5];
 uint16_t f;                          /* the pitch followed, phase step */
 uint16_t peak,run,dot;               /* run in hops, dot in 1/16 hop */
 uint8_t cnt,other,sym;               /* sym: 1, then a bit per element (dah 1) */
 bool tone,gap;
}cw_t;

/* The whole state of the decoder screen, on the root's stack: two leaves work on it. */
#define CW_COLS 18u
#define CW_ROWS 4u
typedef struct{
 cw_t c;
 char t[CW_ROWS*(CW_COLS+1u)];
 uint8_t col,word,prev,wait,key;char ch;
 bool on;
}cw_app_t;

/* c: all zeros. */
static inline void cw_init(cw_t *c){c->f=CW_HZ(700);c->dc=32768l<<8;c->dot=9u*16u;c->sym=1;}

#ifndef CW_NO_CODE
/* Indexed by sym. '_': no such character. */
static const char CW_CHAR[]="__ETIANMSURWDKGOHVF_L_PJBXCYZQ__54_3___2__+____16=/_____7___8_90";

static inline uint16_t cw_mag(int32_t a,int32_t b){
 if(a<0)a=-a;
 if(b<0)b=-b;
 if(a<b){int32_t t=a;a=b;b=t;}
 a+=((b*3)>>3)-(a>>4);
 return (uint16_t)(a>65535?65535:a);
}

/* x: a sample, 0 to 65535. Returns true every CW_HOP: then call cw_hop(). */
static bool cw_sample(cw_t *c,uint16_t x){
 static const int8_t sn[16]={0,12,25,37,49,60,71,81,90,98,106,112,117,122,125,126};  /* first quarter, 64 points a turn */
 static const int16_t off[5]={0,(int16_t)CW_HZ(150),-(int16_t)CW_HZ(150),(int16_t)CW_HZ(220),-(int16_t)CW_HZ(220)};
 c->dc+=((((int32_t)x<<8)-c->dc)>>8);
 const int32_t v=(int32_t)x-(c->dc>>8);
 uint32_t k=(CW_SPEED*16u)/c->dot;if(k<4u)k=4u;else if(k>14u)k=14u;
 for(uint8_t n=0;n<5u;n++){
  c->ph[n]=(uint16_t)(c->ph[n]+c->f+off[n]);
  int32_t m[2];
  for(uint8_t j=0;j<2u;j++){                                /* sine, then cosine */
   const uint8_t p=(uint8_t)((c->ph[n]>>10)+(j?16u:0u))&63u,q=p&15u;
   int32_t s=sn[q];
   if(p&16u)s=q?sn[16u-q]:127;
   if(p&32u)s=-s;
   m[j]=(v*s)>>6;
  }
  c->i1[n]+=((m[0]-c->i1[n])*(int32_t)k)>>8; c->i2[n]+=((c->i1[n]-c->i2[n])*(int32_t)k)>>8;
  c->q1[n]+=((m[1]-c->q1[n])*(int32_t)k)>>8; c->q2[n]+=((c->q1[n]-c->q2[n])*(int32_t)k)>>8;
 }
 if(++c->cnt<CW_HOP)return false;
 c->cnt=0;return true;
}

/* Every 5 ms. Returns a character, a space between words, or 0. */
static char cw_hop(cw_t *c){
 uint32_t side=0;
 for(uint8_t n=1;n<5u;n++)side+=cw_mag(c->i2[n],c->q2[n]);
 const uint16_t a=cw_mag(c->i2[0],c->q2[0]);
 c->noise+=(int32_t)(side<<3)-(c->noise>>5);                /* 32 hops; side<<3: a quarter of the sum, 1/32 */
 const uint32_t ns=(uint32_t)c->noise>>10;
 c->peak=(uint16_t)(c->peak-(c->peak>>8)-(c->peak>>10));
 if(a>c->peak)c->peak=a;
 uint32_t th=(ns*CW_ON)>>4,t2=((uint32_t)c->peak*CW_FRAC)>>4;
 if(t2>th)th=t2;
 if(c->tone)th-=th>>3;
 const bool now=a>th&&((uint32_t)c->peak<<4)>ns*CW_OPEN;
 if(now&&c->tone){                                          /* follow the pitch: which way did the tone turn? */
  const int32_t i=c->i2[0]>>4,q=c->q2[0]>>4,x=i*c->qp-q*c->ip;
  if(x<0&&c->f<CW_HZ(1000))c->f=(uint16_t)(c->f+CW_AFC);else if(x>0&&c->f>CW_HZ(450))c->f=(uint16_t)(c->f-CW_AFC);
 }
 c->ip=c->i2[0]>>4;c->qp=c->q2[0]>>4;
 if(now==c->tone){c->run=(uint16_t)(c->run+c->other+1u);c->other=0;}
 else if(++c->other>=2u&&c->other*53u>=c->dot){              /* 0.3 dot: not a glitch, the run has ended */
  if(c->tone){
   const uint16_t r=(uint16_t)(c->run<<4);
   const bool dah=r>2u*c->dot;
   const uint32_t ref=dah?(r*85u)>>8:r;
   c->sym=(uint8_t)(c->sym<64u?c->sym*2u+dah:127u);       /* 64 on: too long for the table */
   if(ref>=80u&&ref<=640u)c->dot=(uint16_t)(c->dot+((((int32_t)ref-c->dot)*43)>>8)); /* a sixth of the way */
  }
  c->tone=now;c->run=c->other;c->other=0;
 }
 if(c->run>60000u)c->run=60000u;
 if(!c->tone&&!c->other){
  const uint32_t r=(uint32_t)c->run<<4;
  if(c->sym>1u&&r>=2u*c->dot){
   const uint8_t s=c->sym;c->sym=1;c->gap=true;
   return s<64u?CW_CHAR[s]:'_';
  }
  if(c->gap&&r>=5u*c->dot){c->gap=false;return ' ';}
 }
 return 0;
}

#endif /* CW_NO_CODE */
#endif /* CW_CORE_H */
