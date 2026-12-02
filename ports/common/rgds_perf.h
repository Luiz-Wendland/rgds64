#ifndef RGDS_PERF_H
#define RGDS_PERF_H
#include <stdint.h>
#include <stdbool.h>
enum { RGDS_PERF_HISTORY=48, RGDS_PERF_HUD_LINES=6, RGDS_PERF_HUD_COLS=64 };
typedef struct {
    uint64_t serial;
    bool valid, gpu_valid;
    const char *gpu_status; /* static diagnostic token */
    unsigned history_count, late_intervals, interval_count;
    long cpu_khz,gpu_hz,temp_mc;
    double between_ms;
    double swap_fps, tick_hz, p95_ms, max_ms, cpu_pct_one_core, rss_mib;
    double work_ms, pace_ms, setup_ms, swap_ms, fragment_pct, tiler_pct;
    int audio_frames;
    float history_ms[RGDS_PERF_HISTORY];
} RgdsPerfSnapshot;
typedef struct {
    uint64_t batches,triangles,vertex_bytes,texture_hits,texture_misses,
             texture_reuses,texture_evictions,host_ticks;
} RgdsFast3DStats;
bool rgds_perf_set_hud(bool on);
bool rgds_perf_trace_active(void);
/* Dedicated timed efficiency capture may request clean exit at tick boundary. */
bool rgds_perf_benchmark_done(void);
void rgds_perf_fast3d_frame(const RgdsFast3DStats *stats);
void rgds_perf_tick(void);
const RgdsPerfSnapshot *rgds_perf_snapshot(void);
void rgds_perf_hud_text(char out[RGDS_PERF_HUD_LINES][RGDS_PERF_HUD_COLS],
                        unsigned swap_target, unsigned tick_target);

void rgds_perf_init(void);
uint64_t rgds_perf_now(void);
void rgds_perf_reset_window(void);
void rgds_perf_scene(int level, int area);
void rgds_perf_mode(unsigned swap_target,unsigned tick_target,int width,int height,
    unsigned flags,unsigned filter,unsigned strength);
void rgds_perf_audio(int frames);
void rgds_perf_present(uint64_t start, uint64_t drawn,
    uint64_t paced, uint64_t swap_start, uint64_t swap_done);

#endif
