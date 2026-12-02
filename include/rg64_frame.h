#ifndef RG64_FRAME_H
#define RG64_FRAME_H
#include "rgds64.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Optional shared resident frame lifecycle, for one context-owner thread.
 * Zero-initialize before open, close before renderer destruction. No swap,
 * UI, game simulation, or implicit readback. Do not interleave independent
 * GL consumers or change the active target during an open drawing phase. */
enum { RG64_FRAME_EMPTY, RG64_FRAME_DRAWING, RG64_FRAME_READY };
typedef struct {
    rg64 *renderer;
    uint32_t color,depth;
    int width,height,active;
} rg64_frame;
int rg64_frame_open(rg64_frame *f,rg64 *renderer,int width,int height);
void rg64_frame_close(rg64_frame *f);
int rg64_frame_begin(rg64_frame *f,const float rgba[4]);
int rg64_frame_clip_scissor(int target_width,int target_height,int x,int y,int width,int height,int out[4]);
int rg64_frame_scissor(rg64_frame *f,int x,int y,int width,int height);
int rg64_frame_end(rg64_frame *f);
int rg64_frame_blit(rg64_frame *f,int x,int y,int width,int height,int linear);
/* Compose the second display region without clearing the first. */
int rg64_frame_layer(rg64_frame *f,int x,int y,int width,int height,int linear);
#ifdef __cplusplus
}
#endif
#endif
