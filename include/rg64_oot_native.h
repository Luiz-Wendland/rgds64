#ifndef RG64_OOT_NATIVE_H
#define RG64_OOT_NATIVE_H
#include <stdint.h>
#include "rgds64.h"

/* Experimental in-process adapter. Trusted game data only.
 * The caller already owns and maps its guest memory at 0x80000000, with all
 * referenced display lists, textures and buffers accessible below guest_end.
 * No allocation/remapping of guest memory, subprocess, memfd, or IPC.
 * Linux mapping snapshot validates public call ranges; keep mappings stable.
 * Nested display-list pointers remain trusted donor input, not sandboxed.
 * Every call (including close) belongs to ONE graphics-owner thread.
 * Do not concurrently use a second donor interpreter, or access guest
 * buffers from game threads while a graphics operation owns them.
 * One successful session per process for now: donor state has globals.
 * Attach uses a fresh current caller-owned GLES3 EGL context, not GLX.
 * Optional read-only pose replay does not remap guest RAM. Unsupported
 * feedback/special framebuffer operations drop the intermediate.
 */
typedef struct rg64_oot_native rg64_oot_native;
enum { RG64_NATIVE_ERROR=0, RG64_NATIVE_PRESENTED=1,
       RG64_NATIVE_DEFERRED=2, RG64_NATIVE_UNCHANGED=3 };
rg64_oot_native *rg64_oot_native_open(uint32_t guest_end,int width,int height,
                                    int attach,char *error,size_t error_size);
int rg64_oot_native_task(rg64_oot_native *n,uintptr_t dl,uint32_t *commands);
/* Owner-thread-only presentation snapshots. No guest pointers retained.
 * 30 Hz A: step1 + canonical; B: step2 only; 60 Hz: both + canonical.
 * Always execute the canonical task exactly once. */
typedef struct {
    uint32_t ids[3],addr,mask,mode;
    uint64_t task,generation;
} Rg64NativeFiBatch;
int rg64_oot_native_task_fi(rg64_oot_native *n,uintptr_t dl,uint32_t *commands,
                            unsigned mode,const void *p1,const void *p2,size_t bytes,Rg64NativeFiBatch *b);
int rg64_oot_native_fi_matches(rg64_oot_native *n,uintptr_t addr,const Rg64NativeFiBatch *b);
int rg64_oot_native_fi_select(rg64_oot_native *n,uintptr_t addr,const Rg64NativeFiBatch *b);
/* Private owner-only delivery token. Select against current VI, then use
 * immutable resident snapshots until cancellation or slot reuse. */
int rg64_oot_native_fi_selected(rg64_oot_native *n,const Rg64NativeFiBatch *b);
void rg64_oot_native_fi_cancel(rg64_oot_native *n);
void rg64_oot_native_fi_present_cost(rg64_oot_native *n,double ms);
int rg64_oot_native_prepare_selected_fi(rg64_oot_native *n,const Rg64NativeFiBatch *b,unsigned index);
int rg64_oot_native_present_selected_fi(rg64_oot_native *n,const Rg64NativeFiBatch *b,unsigned index,int x,int y,int w,int h);
int rg64_oot_native_present_fi(rg64_oot_native *n,const Rg64NativeFiBatch *b,
                               unsigned index,int x,int y,int w,int h);
/* Private two-phase composition on the owner thread. No task, resize,
 * invalidation or other prepare may intervene between prepare and draw.
 * Select a resident image without drawing; consume exactly once. */
int rg64_oot_native_prepare_present(rg64_oot_native *n,uintptr_t addr,int force);
int rg64_oot_native_prepare_fi(rg64_oot_native *n,const Rg64NativeFiBatch *b,unsigned index);
int rg64_oot_native_draw_prepared(rg64_oot_native *n,int x,int y,int w,int h);
int rg64_oot_native_sync(rg64_oot_native *n,uintptr_t addr,uint32_t bytes);
int rg64_oot_native_invalidate(rg64_oot_native *n,uintptr_t addr,uint32_t bytes);
int rg64_oot_native_depth(rg64_oot_native *n,uintptr_t addr,const int xy[][2],
                          unsigned count,uint32_t *words);
/* Select an actual completed VI generation, never infer it from the last
 * decoded list. 0 is black. A pending unknown target is DEFERRED. A
 * repeated generation is UNCHANGED. force redraws for a menu/drawable update.
 * Top-left destination rectangle fits inside the current drawable.
 * Caller owns swapping/pacing; PRESENTED means a draw was submitted.
 */
int rg64_oot_native_present(rg64_oot_native *n,uintptr_t addr,
                            int x,int y,int width,int height,int force);
/* Opaque cached RGBA8 layer, GL row order. Pass pixels only when dirty;
 * NULL reuses the existing texture. Up to two fixed source extents per session. */
/* Opt-in capture pair, VI trace and wait-idle diagnostic before host swap. */
int rg64_oot_native_before_swap(rg64_oot_native *n,int width,int height,uint32_t vi_seq,
                               int menu,uint64_t now_ns);
int rg64_oot_native_overlay(rg64_oot_native *n,const void *pixels,int sw,int sh,
                            int x,int y,int width,int height);
int rg64_oot_native_stats(rg64_oot_native *n,rg64_stats *stats,uint64_t *tasks,
                          uint64_t *submitted_presents);
int rg64_oot_native_close(rg64_oot_native *n);
#endif
