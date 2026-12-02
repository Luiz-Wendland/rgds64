#define _POSIX_C_SOURCE 200809L
#include "rgds_perf.h"
#include <SDL2/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum { SAMPLE_MAX=240 };
static unsigned enabled;
static uint64_t frequency, wall_start, last_frame, cpu_start;
static uint64_t draw_sum, pace_sum, blit_sum, swap_sum, max_interval;
static uint64_t intervals[SAMPLE_MAX];
static unsigned frames, count;
static int level_id = -1, area_id = -1, audio_frames;

static uint64_t process_ns(void)
{
    struct timespec t;
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t) != 0)
        return 0;
    return (uint64_t)t.tv_sec * UINT64_C(1000000000) + (uint64_t)t.tv_nsec;
}

void rgds_perf_init(void)
{
    const char *env = SDL_getenv("RGDS_PERF");
    if (!env || strcmp(env, "1"))
        return;
    frequency = SDL_GetPerformanceFrequency();
    enabled = frequency != 0;
    if (enabled) {
        wall_start = SDL_GetPerformanceCounter();
        cpu_start = process_ns();
        fputs("[rgds-perf] sampling completed SDL swaps, not panel flips or GPU time\n", stderr);
    }
}

uint64_t rgds_perf_now(void)
{
    return enabled ? SDL_GetPerformanceCounter() : 0;
}

void rgds_perf_scene(int level, int area)
{
    if (!enabled || (level == level_id && area == area_id))
        return;
    level_id = level;
    area_id = area;
    fprintf(stderr, "[rgds-perf] scene level=%d area=%d\n", level, area);
}

void rgds_perf_audio(int n)
{
    audio_frames = n;
}

static int compare(const void *a, const void *b)
{
    const uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return x > y ? 1 : x < y ? -1 : 0;
}

void rgds_perf_present(uint64_t start, uint64_t drawn,
    uint64_t paced, uint64_t swap_start, uint64_t done)
{
    if (!enabled || !(start <= drawn && drawn <= paced && paced <= swap_start && swap_start <= done))
        return;
    if (last_frame > 0 && done > last_frame) {
        const uint64_t delta = done - last_frame;
        if (count < SAMPLE_MAX)
            intervals[count++] = delta;
        if (delta > max_interval)
            max_interval = delta;
    }
    last_frame = done;
    ++frames;
    draw_sum += drawn - start;
    pace_sum += paced - drawn;
    blit_sum += swap_start - paced;
    swap_sum += done - swap_start;
    if (done - wall_start < frequency)
        return;

    const double scale = 1000.0 / (double)frequency;
    const double elapsed = (done-wall_start)/(double)frequency;
    const uint64_t cpu_now = process_ns();
    const double cpu = cpu_start && cpu_now >= cpu_start ? (cpu_now-cpu_start) / (elapsed * 1.0e7) : -1.0;
    qsort(intervals, count, sizeof intervals[0], compare);
    const double p95 = count ? intervals[(count*95+99)/100-1]*scale : 0.0;
    fprintf(stderr, "[rgds-perf] level=%d area=%d swaps=%u swap_fps=%.2f interval_p95_ms=%.2f "
        "interval_max_ms=%.2f fast3d_submit_ms=%.2f pace_ms=%.2f present_setup_ms=%.2f "
        "swap_ms=%.2f cpu_pct_one_core=%.1f pcm_frames=%d gpu=N/D\n",
        level_id, area_id, frames, frames/elapsed, p95, max_interval*scale,
        draw_sum*scale/frames, pace_sum*scale/frames, blit_sum*scale/frames,
        swap_sum*scale/frames, cpu, audio_frames);
    frames = count = 0;
    draw_sum = pace_sum = blit_sum = swap_sum = max_interval = 0;
    wall_start = done;
    cpu_start = cpu_now;
}
