/* Copyright 2026 Johan Denoyer (F4WAT) - https://github.com/jdenoy
 * Licensed under the Apache License, Version 2.0 (Apache-2.0).
 *
 * HF: the memories, for the two leaves of the list (LIST, MEM). One record of the
 * app's log (rec_log), written again at each change: the newest whole record is
 * the current one. Each leaf reads it into the end of the leaf window (mem[],
 * app.ld), so it costs no resident RAM. Updating the app erases its log, and the
 * memories with it.
 */
#ifndef HF_MEM_H
#define HF_MEM_H

typedef struct{uint16_t khz;int16_t bfo;uint8_t mode,step;}mem_t; /* khz 0: free. mode: sideband | bandwidth << 2 */
_Static_assert(sizeof(mem_t)*MEMS==MEM_BYTES,"mem_t is not 6 B: MEM_BYTES, app.ld");
#define mem ((mem_t *)(void *)__mem_buf)

#define PRESET_LEN 20u                /* kHz, mode, name (gen_assets.py) */
#define N_PRESETS ((uint8_t)(PRESETS_LEN/PRESET_LEN))

static int32_t lg(uint8_t op,uint32_t arg,void *rec){return A->rec_log(op,arg,rec);}

/* The newest whole record, or no memory at all. */
static void load(void){
 int32_t n=lg(APP_LOG_OPEN,MEM_BYTES,NULL);
 for(int32_t i=0;i<n;i++)if(lg(APP_LOG_READ,(uint32_t)i,mem)>0)return;
 for(uint8_t i=0;i<MEM_BYTES;i++)__mem_buf[i]=0;
}

#endif /* HF_MEM_H */
