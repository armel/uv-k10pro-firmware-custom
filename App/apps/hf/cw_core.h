/* Copyright 2026 Johan Denoyer (F4WAT) - https://github.com/jdenoy
 * Licensed under the Apache License, Version 2.0 (Apache-2.0).
 *
 * HF: the CW decoder, without any hardware (leaf_cw.c, test/cw_host.c). 4000 samples
 * a second go in, characters come out.
 *
 *  1. Five mixers bring five pitches down to 0 Hz, with two one-pole filters each,
 *     faster for faster Morse. Mixer 0 is on the station; the others go through 12
 *     pitches, 450 to 1000 Hz, 40 ms each.
 *  2. Every 5 ms the level of the station is compared with the noise, the level of the
 *     others: the receiver's AVC moves both, so it does not matter.
 *  3. The station's pitch is followed: the filtered tone turns when it is off. After a
 *     second without a mark, the strongest of the 12 pitches is tried, else 700 Hz.
 *  4. Marks and spaces are timed; the length of a dot is learnt from the marks.
 */
#ifndef CW_CORE_H
#define CW_CORE_H
#include <stdint.h>
#include <stdbool.h>

#define CW_HZ(f)  ((uint16_t)((f)*16384ul/1000u))   /* Hz to phase step at 4000 samples/s */
#define CW_HOP    20u                 /* samples: 5 ms */
#define CW_BINS   12u                 /* 450 Hz and up, by 50 Hz */
#define CW_BIN(i) ((uint16_t)(CW_HZ(450)+(i)*CW_HZ(50)))
#ifndef CW_ON
#define CW_ON     42u                 /* mark: over the noise, 1/16 */
#define CW_OPEN   51u                 /* squelch: the peak over the noise, 1/16 */
#define CW_FRAC   6u                  /* mark: over this share of the peak, 1/16 */
#define CW_SPEED  130u                /* filter speed: CW_SPEED / dot (hops), 1/256 */
#define CW_AFC    6u                  /* the pitch follows by 0.4 Hz a hop */
#define CW_TOP    4               /* another station counts at most as this many times the noise */
#define CW_NSH    4                   /* noise: speed */
#define CW_STAY   900u                /* hops on a silent pitch: 4.5 s */
#define CW_FIND   48u                 /* a pitch worth trying: over the noise, 1/16 */
#endif

typedef struct{int32_t z[4];uint16_t ph,f;}cw_mix_t;      /* sine and cosine after filter 1, then after filter 2 */
typedef struct{
 cw_mix_t m[5];                       /* m[0].f: the pitch followed, phase step */
 int32_t dc,noise,ip,qp;              /* noise 1/128 */
 uint16_t lev[CW_BINS];               /* level of each pitch, falling */
 uint16_t peak,run,dot;               /* run in hops, dot in 1/16 hop */
 uint8_t cnt,other,sym;               /* sym: 1, then a bit per element (dah 1) */
 uint8_t scan;
 uint16_t idle;                       /* hops since the last mark */
 bool tone,gap;
}cw_t;

/* The whole state of the decoder screen, on the root's stack: two leaves work on it. */
#define CW_COLS 18u
#define CW_ROWS 4u
typedef struct{
 cw_t c;
 char t[CW_ROWS*(CW_COLS+1u)];
 uint8_t col,word,prev,wait,key,ch;      /* ch: from cw_hop() */
 bool on,blink,out,dirty;             /* out: the screen is going out; dirty: draw it again after */
}cw_app_t;

/* c: all zeros. */
static inline void cw_init(cw_t *c){c->m[0].f=CW_HZ(700);c->dc=32768l<<8;c->dot=9u*16u;c->sym=1;c->idle=CW_STAY-200u;}

/* What cw_hop() returned, as a character. '_': no such character. */
static inline char cw_char(uint8_t s){
 static const char t[]=" ETIANMSURWDKGOHVF_L_PJBXCYZQ__54_3___2__+____16=/_____7___8_90";
 return s<64u?t[s-1u]:'_';
}

/* When idle reaches CW_STAY: look elsewhere, then again every second. */
static inline void cw_find(cw_t *c){
 uint8_t b=0;
 for(uint8_t n=1;n<CW_BINS;n++)if(c->lev[n]>c->lev[b])b=n;
 c->m[0].f=((uint32_t)c->lev[b]<<11)>(uint32_t)c->noise*CW_FIND?CW_BIN(b):CW_HZ(700);
 c->peak=0;c->idle=CW_STAY-200u;
}

#ifndef CW_NO_CODE
static uint16_t cw_mag(const cw_mix_t *m){
 int32_t a=m->z[2],b=m->z[3];
 if(a<0)a=-a;
 if(b<0)b=-b;
 if(a<b){int32_t t=a;a=b;b=t;}
 a+=((b*3)>>3)-(a>>4);
 return (uint16_t)(a>65535?65535:a);
}

/* x: a sample, 0 to 65535. Returns true every CW_HOP: then call cw_hop(). */
static bool cw_sample(cw_t *c,uint16_t x){
 c->dc+=((((int32_t)x<<8)-c->dc)>>8);
 const int32_t v=(int32_t)x-(c->dc>>8);
 uint32_t k=(CW_SPEED*16u)/c->dot;if(k<4u)k=4u;else if(k>14u)k=14u;
 for(cw_mix_t *m=c->m;m<c->m+5;m++){
  m->ph=(uint16_t)(m->ph+m->f);
  for(uint8_t j=0;j<2u;j++){                                /* sine, then cosine: two parabolas, close enough */
   const int32_t p=(int8_t)((m->ph>>8)+(j<<6)),s=(p*(128-(p<0?-p:p)))>>5;
   int32_t *z=&m->z[j];
   z[0]+=((((v*s)>>6)-z[0])*(int32_t)k)>>8;
   z[2]+=((z[0]-z[2])*(int32_t)k)>>8;
  }
 }
 if(++c->cnt<CW_HOP)return false;
 c->cnt=0;return true;
}

/* Every 5 ms. Returns 0, or for cw_char(): 1 a space between words, else a character. */
static uint8_t cw_hop(cw_t *c){
 cw_mix_t *const m=c->m;
 if((++c->scan&7u)==0){                                     /* the four others: read, then to their next pitch */
  if(c->scan>=24u)c->scan=0;
  for(uint8_t n=0;n<4u;n++){
   uint8_t b=(uint8_t)(n*3u+(c->scan>>3));                  /* the next one */
   uint16_t *const l=&c->lev[b%3u?b-1u:b+2u];               /* the one that was on */
   const uint16_t a=cw_mag(&m[n+1u]);
   *l=(uint16_t)(*l-(*l>>2));
   if(a>*l)*l=a;
   int32_t d=(int32_t)m[n+1u].f-m[0].f;if(d<0)d=-d;
   if(d>CW_HZ(110)){                                        /* the station itself is not noise, another one counts for little */
    int32_t q=(int32_t)a<<7;const int32_t top=c->noise*CW_TOP+1024;
    if(q>top)q=top;
    c->noise+=(q-c->noise)>>CW_NSH;
   }
   m[n+1u].f=CW_BIN(b);
  }
 }
 const uint16_t a=cw_mag(m);
 const uint32_t ns=(uint32_t)c->noise>>7;
 c->peak=(uint16_t)(c->peak-(c->peak>>8)-(c->peak>>10));
 if(a>c->peak)c->peak=a;
 uint32_t th=(ns*CW_ON)>>4,t2=((uint32_t)c->peak*CW_FRAC)>>4;
 if(t2>th)th=t2;
 if(c->tone)th-=th>>3;
 const bool now=a>th&&((uint32_t)c->peak<<4)>ns*CW_OPEN;
 const int32_t i=m->z[2]>>4,q=m->z[3]>>4;
 if(now&&c->tone){                                          /* follow the pitch: which way did the tone turn? */
  c->idle=0;
  const int32_t x=i*c->qp-q*c->ip;
  if(x<0&&m->f<CW_HZ(1000))m->f=(uint16_t)(m->f+CW_AFC);else if(x>0&&m->f>CW_HZ(450))m->f=(uint16_t)(m->f-CW_AFC);
 }else c->idle++;
 c->ip=i;c->qp=q;
 if(now==c->tone){c->run=(uint16_t)(c->run+c->other+1u);c->other=0;}
 else if(++c->other>=2u&&c->other*53u>=c->dot){              /* 0.3 dot: not a glitch, the run has ended */
  if(c->tone){
   const uint16_t r=(uint16_t)(c->run<<4);
   const bool dah=r>2u*c->dot;
   const uint32_t ref=dah?(r*85u)>>8:r;
   c->sym=(uint8_t)(c->sym<64u?c->sym*2u+dah:127u);         /* 64 on: too long for the table */
   if(ref>=80u&&ref<=640u)c->dot=(uint16_t)(c->dot+((((int32_t)ref-c->dot)*43)>>8)); /* a sixth of the way */
  }
  c->tone=now;c->run=c->other;c->other=0;
 }
 if(c->run>4000u)c->run=4000u;
 if(!c->tone&&!c->other){
  const uint32_t r=(uint32_t)c->run<<4;
  if(c->sym>1u&&r>=2u*c->dot){
   const uint8_t s=c->sym;c->sym=1;c->gap=true;
   return s;
  }
  if(c->gap&&r>=5u*c->dot){c->gap=false;return 1;}
 }
 return 0;
}
#endif /* CW_NO_CODE */

#endif /* CW_CORE_H */
