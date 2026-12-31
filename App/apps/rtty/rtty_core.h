/* Copyright 2026 Johan Denoyer (F4WAT) - https://github.com/jdenoy
 * Licensed under the Apache License, Version 2.0 (Apache-2.0).
 *
 * RTTY: the decoder, without any hardware (leaf_rx.c, test/rtty_host.c). 4000 samples
 * a second go in, 5-bit codes come out.
 *
 *  1. Two mixers bring the two tones down to 0 Hz. Every 2 ms (a hop) their sums go
 *     into a window of exactly one bit: 11 hops at 45.45 Bd, 10 at 50 Bd.
 *  2. The two levels are compared, each against its own recent peak, so that a tone
 *     that fades alone does not matter.
 *  3. Two receivers read the start, data and stop bits, one per polarity. The one whose
 *     stop bits are right is the good one, and noise satisfies neither: that is the
 *     squelch too. The codes read meanwhile are kept, and given once it opens.
 *  4. The two tones are followed together. Four more mixers go through 32 pitches,
 *     516 to 1484 Hz, for the spectrum; without text, the best pair in it is tried.
 */
#ifndef RTTY_CORE_H
#define RTTY_CORE_H
#include <stdint.h>
#include <stdbool.h>

#define RT_HZ(f)   ((uint16_t)((f)*16384ul/1000u))   /* Hz to phase step at 4000 samples/s */
#define RT_HOP     8u                 /* samples: 2 ms */
#define RT_BINS    32u
#define RT_BIN0    8448u              /* 515.6 Hz, phase step */
#define RT_BINW    512u               /* 31.25 Hz: one turn in a dwell of 16 hops */
#define RT_MID     RT_HZ(1000)
#define RT_KEEP    16u                /* characters judged, and kept until the squelch opens */
#ifndef RT_OPEN
#define RT_OPEN    15u                /* stop bits right among them: opens */
#define RT_SHUT    13u                /* under this: closes */
#define RT_AFC     1                  /* phase step a hop: 30 Hz/s at most */
#define RT_PAIR    40u                /* a pair worth trying: over the mean level, 1/16 */
#define RT_WAIT    14u                /* sweeps (256 ms) before another pair is tried */
#endif

typedef struct{int32_t z[2];uint16_t ph,f;}rt_mix_t;       /* z: the sums, sine and cosine */
typedef struct{uint8_t t,n,sr,put,give;uint16_t good;bool was;uint8_t code[RT_KEEP];}rt_uart_t; /* t: hops left, n: bit, give: the next code to give */
typedef struct{                       /* small fields first: the shortest code */
 uint8_t bit,at,cnt,scan,wait;        /* bit: hops per bit, 10 or 11; wait: sweeps without text */
 uint8_t open;                        /* 0, or 1 + the polarity */
 bool last,swept;                     /* last: the tone heard; swept: the spectrum is new (the reader clears it) */
 uint16_t mid,shift;                  /* phase steps: between the tones, and their distance */
 int32_t dc,ip,qp,pk[2],sum[4];
 rt_mix_t m[6];                       /* 0 the lower tone, 1 the upper one, 2 to 5 the spectrum */
 rt_uart_t u[2];                      /* 0: the upper tone is the mark, 1: the lower one */
 int16_t win[4][11];
 uint16_t lev[RT_BINS];               /* the spectrum, falling */
}rtty_t;

/* The tones from mid and shift. */
static inline void rt_tones(rtty_t *r){
 r->m[0].f=(uint16_t)(r->mid-r->shift/2u);
 r->m[1].f=(uint16_t)(r->mid+r->shift/2u);
}

/* r: all zeros the first time. baud: 45 or 50. shift: Hz. */
static inline void rt_set(rtty_t *r,uint8_t baud,uint16_t shift){
 r->bit=baud==50u?10u:11u;r->shift=RT_HZ(shift);r->mid=RT_MID;r->at=r->open=0;r->wait=RT_WAIT-4u;
 for(uint8_t j=0;j<4u;j++){r->sum[j]=0;for(uint8_t i=0;i<11u;i++)r->win[j][i]=0;}
 for(uint8_t p=0;p<2u;p++)r->u[p].n=r->u[p].good=0,r->u[p].give=r->u[p].put;
 if(!r->dc)r->dc=32768l<<8;
 for(uint8_t j=0;j<4u;j++)r->m[j+2u].f=(uint16_t)(RT_BIN0+j*8u*RT_BINW);
 rt_tones(r);
}

/* When wait reaches RT_WAIT. The best pair of pitches in the spectrum becomes the tones, when it stands out. */
static inline void rt_find(rtty_t *r){
 uint32_t mean=0,best=0;uint16_t at=0;
 const uint8_t d=(uint8_t)(r->shift/RT_BINW);
 for(uint8_t i=0;i<RT_BINS;i++)mean+=r->lev[i];
 for(uint8_t i=1;i+d+2u<RT_BINS;i++)for(uint8_t e=d;e<=d+1u;e++){
  const uint16_t *a=&r->lev[i],*b=a+e;
  if(a[0]<a[-1]||a[0]<a[1]||b[0]<b[-1]||(i+e+1u<RT_BINS&&b[0]<b[1]))continue;  /* two peaks */
  const uint32_t l=*a<*b?*a:*b;
  if(l>best){best=l;
   /* each peak's place between its neighbours, 1/64 of a pitch */
   int32_t o=0;
   for(uint8_t k=0;k<2u;k++){const uint16_t *q=k?b:a;const uint32_t n=i+(k?e:0u)+1u<RT_BINS?q[1]:0u;o+=(((int32_t)n-q[-1])*64)/(int32_t)((uint32_t)q[-1]+q[0]+n);}
   at=(uint16_t)(RT_BIN0+i*RT_BINW+e*(RT_BINW/2u)+o*4);
  }
 }
 r->wait=RT_WAIT-4u;                                       /* nothing found, or already on it: again in a second */
 const uint16_t off=(uint16_t)(at-r->mid+RT_HZ(15));
 if(best*RT_BINS*16u<=mean*RT_PAIR||off<=2u*RT_HZ(15))return;
 r->mid=at;rt_tones(r);r->wait=0;
 r->u[0].good=r->u[1].good=0;
}

#ifndef RT_NO_CODE
static uint32_t rt_mag(int32_t a,int32_t b){
 if(a<0)a=-a;
 if(b<0)b=-b;
 if(a<b){int32_t t=a;a=b;b=t;}
 return (uint32_t)(a-(a>>4)+((b*3)>>3));
}

/* x: a sample, 0 to 65535. True every RT_HOP: then call rt_hop(). */
static bool rt_sample(rtty_t *r,uint16_t x){
 r->dc+=((((int32_t)x<<8)-r->dc)>>8);
 const int32_t v=(int32_t)x-(r->dc>>8);
 for(rt_mix_t *m=r->m;m<r->m+6;m++){
  m->ph=(uint16_t)(m->ph+m->f);
  for(uint8_t j=0;j<2u;j++){                               /* two parabolas, close enough */
   const int32_t p=(int8_t)((m->ph>>8)+(j<<6));
   m->z[j]+=(v*((p*(128-(p<0?-p:p)))>>5))>>6;
  }
 }
 if(++r->cnt<RT_HOP)return false;
 r->cnt=0;return true;
}

/* One hop of a receiver. mark: what it hears. */
static void rt_uart(rt_uart_t *u,bool mark,uint8_t bit){
 if(!u->n){                                                /* waits for a start bit; the window is half full of it now */
  if(u->was&&!mark){u->n=1;u->t=(uint8_t)(bit/2u);}
 }else if(--u->t==0){
  u->t=bit;
  if(u->n==1u&&mark)u->n=0;                                /* not a start bit */
  else if(u->n<7u){u->sr=(uint8_t)((u->sr>>1)|(mark?0x20u:0u));u->n++;} /* the start bit leaves by the right */
  else{
   u->good=(uint16_t)((u->good<<1)|mark);
   u->code[u->put++&(RT_KEEP-1u)]=(uint8_t)(mark?u->sr>>1:0xffu);
   if((uint8_t)(u->put-u->give)>RT_KEEP)u->give++;          /* the oldest is lost; one already given is never given again */
   u->n=0;
  }
 }
 u->was=mark;
}

/* Every 2 ms. */
static void rt_hop(rtty_t *r){
 for(uint8_t j=0;j<4u;j++){                                /* the window of one bit */
  int32_t *const a=&r->m[j>>1].z[j&1u];
  const int16_t n=(int16_t)(*a>>4);*a=0;
  r->sum[j]+=n-r->win[j][r->at];r->win[j][r->at]=n;
 }
 if(++r->at>=r->bit)r->at=0;
 int32_t l[2];
 for(uint8_t j=0;j<2u;j++){
  l[j]=(int32_t)rt_mag(r->sum[j*2u],r->sum[j*2u+1u]);
  int32_t *const p=&r->pk[j];
  *p+=(l[j]-*p)>>(l[j]>*p?2:7);
 }
 const int32_t d=2*(l[1]-l[0])-(r->pk[1]-r->pk[0]);
 const bool hi=d>0;
 rt_uart(&r->u[0],hi,r->bit);rt_uart(&r->u[1],!hi,r->bit);
 /* follow the tones: which way did the one heard turn? */
 const int32_t i=r->sum[hi*2u]>>4,q=r->sum[hi*2u+1u]>>4;
 if(hi==r->last&&(d<0?-d:d)>(r->pk[0]+r->pk[1])>>2){
  const int32_t x=i*r->qp-q*r->ip;
  if(x<0&&r->mid<RT_HZ(1400))r->mid+=RT_AFC;else if(x>0&&r->mid>RT_HZ(600))r->mid-=RT_AFC;
  rt_tones(r);
 }
 r->last=hi;r->ip=i;r->qp=q;
 /* the squelch, and which receiver */
 uint8_t g[2];
 for(uint8_t p=0;p<2u;p++){g[p]=0;for(uint16_t v=r->u[p].good;v;v&=(uint16_t)(v-1u))g[p]++;}
 if(r->open){if(g[r->open-1u]<RT_SHUT)r->open=0;}
 else{
  const uint8_t p=g[1]>g[0];
  if(g[p]>=RT_OPEN&&g[0]!=g[1])r->open=(uint8_t)(p+1u);
 }
 /* the spectrum: 16 hops on a pitch, then the next */
 if((++r->scan&15u)==0){
  const uint8_t b=(uint8_t)((r->scan>>4)-1u)&7u;
  for(uint8_t j=0;j<4u;j++){
   rt_mix_t *const m=&r->m[j+2u];
   uint32_t a=rt_mag(m->z[0]>>4,m->z[1]>>4)>>2;if(a>65535u)a=65535u;
   uint16_t *const e=&r->lev[j*8u+b];
   *e=(uint16_t)(*e-(*e>>2));if(a>*e)*e=(uint16_t)a;
   m->z[0]=m->z[1]=0;
   m->f=(uint16_t)(RT_BIN0+(j*8u+((b+1u)&7u))*RT_BINW);
  }
  if(b==7u){r->scan=0;r->swept=true;
   if(r->open)r->wait=0;else r->wait++;
  }
 }
}

/* The next code read, 0 to 31, or 0xff: none. Call it until none. */
static uint8_t rt_code(rtty_t *r){
 if(!r->open)return 0xffu;
 rt_uart_t *const u=&r->u[r->open-1u];
 while(u->give!=u->put){
  const uint8_t c=u->code[u->give++&(RT_KEEP-1u)];
  if(c<32u)return c;
 }
 return 0xffu;
}

/* A code as a character: 0 nothing to print, '\n'. figs: the shift, kept by the caller.
 * ham: the American figures, and a space brings the letters back. */
static char rt_char(uint8_t c,bool *figs,bool ham){
 static const char t[]="\0E\nA SIU\0DRJNFCKTZLWHYPQOBG\0MXV\0" "\0003\n- '87\0$4\0,!:(5+)2#6019?&\0./=\0";
 if(c==27u){*figs=true;return 0;}
 if(c==31u||(c==4u&&ham)){*figs=false;}
 if(ham&&*figs){if(c==5u)return 0;if(c==11u)return '\'';if(c==17u)return '"';if(c==30u)return ';';}
 return t[c+(*figs?32u:0u)];
}
#endif /* RT_NO_CODE */

#endif /* RTTY_CORE_H */
