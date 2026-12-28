/* Copyright 2026 Johan Denoyer (F4WAT) - https://github.com/jdenoy
 * Licensed under the Apache License, Version 2.0 (Apache-2.0).
 *
 * HF leaf MEM (2.14): the keys of the memories and of the presets, and the
 * writing of the memories. The screen is in leaf_list.c. It calls only resident
 * root services, never another leaf (OVERLAY NOCROSSREFS).
 */
#include "hf_app.h"
#include "hf_mem.h"

/* True once in the flash. The log keeps the queue until the next OPEN: it is
 * opened again without one, as this queue goes with the function. */
static bool store(void){
 void *rec=mem;uint8_t n=1u;app_log_queue_t q={&rec,&n};
 if(lg(APP_LOG_OPEN,MEM_BYTES,&q)>=0)lg(APP_LOG_FLUSH,0,NULL);
 lg(APP_LOG_OPEN,MEM_BYTES,NULL);
 return !n;
}

/* One key of the list (list: 1 memories, 2 presets; 0 = VM opens it). True when
 * the shared state has a new frequency, for the root to tune. */
bool hf_list(uint8_t k){
 if(!list){list=1u;ask=0;return false;}
 const bool pr=list==2u;
 const uint8_t n=pr?N_PRESETS:MEMS,was=ask;
 uint8_t *s=&sel[pr];mem_t *m=&mem[*s];                    /* m: in the memories only */
 ask=0;
 if(k==APP_KEY_UP)*s=(uint8_t)((*s?*s:n)-1u);
 else if(k==APP_KEY_DOWN){if(++*s>=n)*s=0;}
 else if(k==APP_KEY_K10_VM)list^=3u;
 else if(k==APP_KEY_EXIT||k==APP_KEY_PTT)list=0;
 else if(pr){
  if(k!=APP_KEY_MENU)return false;
  uint8_t p[4];A->asset_read((uint16_t)(PRESETS+*s*PRESET_LEN),p,3);
  ssb=p[2];bfo=0;clampf(p[0]|(p[1]<<8));
  list=0;return true;
 }else{
  load();
  if(k==APP_KEY_MENU){
   if(!m->khz)return false;
   ssb=m->mode&3u;bwIdx=(uint8_t)(m->mode>>2);stepIdx=m->step;bfo=m->bfo;clampf(m->khz);
   list=0;return true;
  }
  if(k==APP_KEY_F){
   if(m->khz&&was!=1u){ask=1;return false;}
   m->khz=freq;m->bfo=bfo;m->mode=(uint8_t)(ssb|(bwIdx<<2));m->step=stepIdx;
  }else if(k==APP_KEY_STAR&&m->khz){
   if(was!=2u){ask=2;return false;}
   m->khz=0;
  }else return false;
  if(!store())ask=3;
 }
 return false;
}
