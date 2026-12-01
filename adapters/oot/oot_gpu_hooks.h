#ifndef OOT_GPU_HOOKS_H
#define OOT_GPU_HOOKS_H
#include "gfx_priv.h"
#include "rgds64.h"

/* The patched donor sources call these instead of the CPU pixel loops.
 * Single frame, single thread, 320x240 preview. No CPU raster fallback. */
int oot_gpu_start(rg64 *renderer);
typedef struct {
    double flush_ms, wait_ms, readback_ms, write_ms;
} oot_gpu_timing;
double oot_gpu_now_ms(void);
int oot_gpu_set_probe(int x,int y);
int oot_gpu_finish(const char *ppm_path,oot_gpu_timing *timing);
void oot_gpu_stop(void);
void oot_gpu_tri(const GxVtx *a,const GxVtx *b,const GxVtx *c);
void oot_gpu_fill(uint32_t w0,uint32_t w1);
void oot_gpu_rect(uint32_t w0,uint32_t w1,uint32_t h1,uint32_t h2,int flip);
void oot_gpu_bg(uint32_t w1,int copy);
void oot_gpu_reading(const void *p);
#endif
