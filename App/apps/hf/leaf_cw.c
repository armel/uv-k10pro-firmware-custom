/* Copyright 2026 Johan Denoyer (F4WAT) - https://github.com/jdenoy
 * Derived in part from F4WAT's si4732test and Armel F4HWN's UV-K10 paged
 * overlay framework. Licensed under the Apache License, Version 2.0 (Apache-2.0).
 *
 * HF leaf CW: a Morse (CW) decoder on the PA4 audio. Chain, per 10 ms block:
 *
 *  1. SAMPLE    the raw ADC free-runs ~128 kHz; average 8 samples -> ~16 kHz
 *               (a cheap boxcar anti-alias; the ~700 Hz tone passes untouched).
 *  2. GOERTZEL  N=160 decimated samples at bin k=7 = 7*16000/160 = 700 Hz, a
 *               ~100 Hz detector far narrower than the chip's 500 Hz filter.
 *               On air the tone G lifts ~5x off its noise floor (measured).
 *  3. ENVELOPE  an adaptive threshold (tracked noise floor + signal peak, with
 *               hysteresis) turns G into a tone on/off bit.
 *  4. TIMING    runs of on (marks) and off (spaces) are measured in 10 ms
 *               blocks; an adaptive dit length classifies dit vs dah (> 2 dit)
 *               and element- / char- / word-gaps (>= 2 dit / >= 5 dit).
 *  5. DECODE    dits/dahs walk a binary tree (dit: 2n, dah: 2n+1) into MORSE[],
 *               emitting a character on a char-gap and a space on a word-gap.
 *
 * To keep the capture open/close rate (a faint audio tick) low while sampling
 * the envelope with few gaps, each call processes a batch of CW_BATCH blocks
 * under one open/close; the screen is redrawn every CW_REDRAW calls. The main
 * loop runs with no idle delay in CW so the blocks pace it.
 *
 * Fixed point: each decimated sample is reduced to +-256 (a 12-bit value is
 * hard-capped there by the >>3), so the resonator stays <= A*N/2 = 20480 and
 * every Goertzel product fits in int32: no 64-bit multiply (libgcc) is pulled
 * into the resident root. The only divisions are unsigned (cheap on this core).
 *
 * Like the other code leaves it calls only resident root services and the API,
 * draws its own screen, never hf_draw (another leaf: OVERLAY NOCROSSREFS). The
 * capture is opened and closed within this call; the loader also closes a
 * capture an app leaves open. Decoder state is static and persists across calls
 * (leaf .bss lives in the root region).
 */
#include "hf_app.h"

#define CW_N      160u    /* Goertzel block: 160 samples at 16 kHz = 10 ms */
#define CW_COEFF  31538   /* round(2*cos(2*pi*7/160) * 2^14), Q14 (bin = 700 Hz) */
#define CW_SH     14
#define CW_BATCH  4u      /* 10 ms blocks processed per call (40 ms) */
#define CW_REDRAW 3u      /* redraw the screen every N calls (~120 ms) */
#define CW_W      24u     /* decoded-text columns on screen */

/* Morse tree, indexed by the walk (start n=1; dit: n=2n, dah: n=2n+1); the
 * letter/digit sits at the final n (2..63). '#' marks an unused node. */
static const char MORSE[64]=
 "##ETIANMSURWDKGOHVF#L#PJBXCYZQ##" "54#3###2#######1" "6#######7###8#90";

/* ---- persistent decoder state (leaf .bss, kept across calls) ---- */
static uint8_t  inited;
static uint16_t fl,pk;            /* adaptive G noise floor / signal peak */
static uint8_t  tone;             /* current envelope state (0/1) */
static uint16_t runlen;           /* 10 ms blocks in the current run */
static uint8_t  dit;              /* dit length estimate, in blocks */
static uint16_t code;             /* Morse tree accumulator (1 = empty) */
static uint8_t  fch,fwd;          /* char / word already flushed in this space */
static uint16_t lastg;            /* last G, for display */
static char     text[CW_W+1];     /* scrolling decoded text (NUL-terminated) */
static uint8_t  tlen;
static uint8_t  drawctr;

static char *dec(char *p,uint32_t n,unsigned d){while(d){p[--d]='0'+n%10;n/=10;}return p;}

static uint32_t isqrt32(uint32_t v){
 uint32_t r=0,b=1ul<<30;
 while(b>v)b>>=2;
 while(b){if(v>=r+b){v-=r+b;r=(r>>1)+b;}else r>>=1;b>>=2;}
 return r;
}

static void push(char ch){                               /* append, scrolling left when full */
 if(tlen>=CW_W){for(uint8_t i=0;i+1u<CW_W;i++)text[i]=text[i+1];tlen=(uint8_t)(CW_W-1u);}
 text[tlen++]=ch;text[tlen]=0;
}

static void emitchar(void){                              /* decode the accumulated tree and reset it */
 if(code>1u){
  char ch=(code<64u)?MORSE[code]:'#';
  if(ch!='#')push(ch);
  code=1u;
 }
}

/* One 10 ms block of G folded into the envelope + Morse timing. */
static void decode(uint16_t g){
 lastg=g;
 /* adaptive threshold with hysteresis */
 uint16_t thr=(uint16_t)((fl+pk)>>1);
 uint16_t marg=(pk>fl)?(uint16_t)((pk-fl)>>3):1u;
 uint8_t nt=tone?(g>(uint16_t)(thr-marg)):(g>(uint16_t)(thr+marg));
 /* track floor (in silence) and peak (on tone) */
 if(nt){ if(g>pk)pk=g; else pk=(uint16_t)(pk-((pk-g)>>5)); }
 else  { fl=(uint16_t)(fl+(((int32_t)g-(int32_t)fl)>>5)); }
 if(pk<(uint16_t)(fl+30u))pk=(uint16_t)(fl+30u);         /* keep a usable spread */

 if(nt!=tone){
  if(tone){                                              /* a MARK just ended: dit or dah */
   uint8_t isdah=runlen>(uint16_t)(dit*2u);
   code=(uint16_t)(code*2u+(isdah?1u:0u));
   uint16_t ref=isdah?(uint16_t)(runlen/3u):runlen;      /* observed dit length (unsigned /3) */
   if(ref<2u)ref=2u;else if(ref>40u)ref=40u;
   dit=(uint8_t)(((dit*3u)+ref)>>2);                     /* smooth the dit estimate */
   if(dit<2u)dit=2u;
  }
  tone=nt;runlen=0;
  if(nt){fch=0;fwd=0;}                                   /* new mark: re-arm the gap flushes */
 }
 if(runlen<0xffffu)runlen++;
 if(!tone){                                              /* long silence flushes the char, then a word space */
  if(!fch&&code>1u&&runlen>=(uint16_t)(dit*2u)){emitchar();fch=1;}
  if(!fwd&&runlen>=(uint16_t)(dit*5u)){if(tlen&&text[tlen-1]!=' ')push(' ');fwd=1;}
 }
}

void hf_cw(void){
 if(!inited){inited=1;code=1u;dit=6u;fl=30u;pk=140u;text[0]=0;}

 A->af_capture_open();
 for(uint8_t blk=0;blk<CW_BATCH;blk++){                  /* a batch of 10 ms Goertzel blocks, one open/close */
  int32_t s1=0,s2=0;
  for(unsigned i=0;i<CW_N;i++){
   int32_t acc=0;
   for(unsigned j=0;j<8;j++)acc+=A->af_capture_sample(); /* decimate /8 */
   int32_t x=((int32_t)(acc>>3)-2048)>>3;                /* remove DC, scale to +-256 */
   int32_t s0=x+((CW_COEFF*s1)>>CW_SH)-s2;               /* Goertzel recurrence */
   s2=s1;s1=s0;
  }
  int32_t pwr=s1*s1+s2*s2-((CW_COEFF*s1)>>CW_SH)*s2;     /* |X_k|^2, all terms fit int32 */
  if(pwr<0)pwr=0;
  decode((uint16_t)isqrt32((uint32_t)pwr));
 }
 A->af_capture_close();

 if(++drawctr<CW_REDRAW)return;                          /* throttle the redraw */
 drawctr=0;

 A->display_clear();A->status_clear();A->draw_battery();
 A->print_tiny("HF",2,1,true,true);

 char f[]="CW 00000.00";                                /* frequency, BFO folded (as leaf_ui) */
 uint16_t khz,rem;
 if(bfo>=0){khz=freq;rem=(uint16_t)bfo;}
 else{khz=(uint16_t)(freq-1);rem=(uint16_t)(1000+bfo);}
 dec(f+3,khz,5);dec(f+9,(uint32_t)(rem/10u),2);
 A->print_tiny(f,2,10,false,true);

 A->print_normal(text,0,127,2);                          /* the decoded text, larger font */

 char b[20],*o=b;                                        /* "<on> G<g> <wpm>W": G and speed, with a tone flag */
 *o++=tone?'*':' ';*o++='G';o=A->append_i32(o,(int32_t)lastg);
 *o++=' ';o=A->append_i32(o,(int32_t)(120u/(dit?dit:1u)));*o++='W';*o=0;
 A->print_tiny(b,2,48,false,true);

 A->blit_status();A->blit_full();
}
