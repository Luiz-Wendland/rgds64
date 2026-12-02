#ifndef RG64_ZC_OVERLAY_H
#define RG64_ZC_OVERLAY_H
#include "rgds64.h"
#include "rg64_oot_zc_wire.h"
#include "rg64_timing.h"
#include "panfrost_profile.h"
#include <sys/types.h>
enum { ZC_HUD_W=512,ZC_HUD_H=384 };
typedef struct {
    uint64_t total,idle,game,worker,game_start,worker_start,ns;
    int valid,game_valid,worker_valid;
} ZcCpu;
typedef struct {
    int enabled,disabled;
    uint32_t color,last_tasks,last_presents;
    uint64_t next_ns,prev_ns,last_draws,last_reads,last_queries,last_copy;
    unsigned char *pixels,*menu_pixels;
    uint32_t menu_color,menu_state;
    int menu_valid;
    pid_t parent;
    ZcCpu cpu;
    char gpu_dir[512];
    uint64_t engine_ns[4],engine_sample_ns;
    unsigned engine_valid,engine_clients;
    uint64_t engine_ids[64];
    double engine_pct[4];
    int gpu_source;
    Rg64PanfrostProfile panfrost;
} ZcOverlay;
typedef struct {
    uint32_t tasks,presents,queries,batches,fi_presents,fi_dropped,menu_swaps;
    uint64_t known_far,cache_hits,diagnostic_reads,vi_deferred,vi_newer;
    int swap_interval,finish_before_swap;
    const rg64_timing *task,*depth,*swap,*frame;
} ZcHudStats;
void zc_overlay_init(ZcOverlay *h,int enabled);
void zc_overlay_close(ZcOverlay *h);
int zc_overlay_menu(ZcOverlay *h,rg64 *r,uint32_t ui,int w,int height);
int zc_overlay_draw(ZcOverlay *h,rg64 *r,const rg64_zc_control *c,const ZcHudStats *s,
                    int w,int y,int height,uint64_t now);
#endif
