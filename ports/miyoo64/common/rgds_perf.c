#define _POSIX_C_SOURCE 200809L
#include "rgds_perf.h"
#include <SDL2/SDL.h>
#include <dirent.h>
#include <inttypes.h>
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

struct gpu_sample {
    uint64_t client, fragment, tiler;
    int valid;
};
static struct gpu_sample gpu_previous;

static struct gpu_sample parse_gpu_fd(FILE *fd)
{
    struct gpu_sample s = {0};
    unsigned seen = 0;
    char line[256], value[32], unit[8];
    while (fgets(line, sizeof line, fd)) {
        if (sscanf(line, "drm-driver: %31s", value) == 1 && !strcmp(value, "panfrost"))
            seen |= 1;
        if (sscanf(line, "drm-client-id: %" SCNu64, &s.client) == 1)
            seen |= 2;
        if (sscanf(line, "drm-engine-fragment: %" SCNu64 " %7s", &s.fragment, unit) == 2 &&
            !strcmp(unit, "ns"))
            seen |= 4;
        if (sscanf(line, "drm-engine-vertex-tiler: %" SCNu64 " %7s", &s.tiler, unit) == 2 &&
            !strcmp(unit, "ns"))
            seen |= 8;
    }
    s.valid = seen == 15;
    return s;
}

static struct gpu_sample sample_gpu(void)
{
    struct gpu_sample current = {0};
    DIR *dir = opendir("/proc/self/fdinfo");
    if (!dir)
        return current;
    struct dirent *entry;
    while ((entry = readdir(dir))) {
        if (strspn(entry->d_name, "0123456789") != strlen(entry->d_name))
            continue;
        char path[64];
        int n = snprintf(path, sizeof path, "/proc/self/fdinfo/%s", entry->d_name);
        if (n < 0 || (size_t)n >= sizeof path)
            continue;
        FILE *fd = fopen(path, "r");
        if (!fd)
            continue;
        const struct gpu_sample s = parse_gpu_fd(fd);
        fclose(fd);
        if (!s.valid)
            continue;
        if (!current.valid)
            current = s;
        else if (current.client != s.client) {
            /* Do not attribute multiple DRM clients to one engine sample. */
            current.valid = 0;
            break;
        } else {
            /* Duplicated file descriptors represent the same DRM client. */
            if (s.fragment > current.fragment) current.fragment = s.fragment;
            if (s.tiler > current.tiler) current.tiler = s.tiler;
        }
    }
    closedir(dir);
    return current;
}

static void gpu_metric(char out[64], double elapsed)
{
    const struct gpu_sample next = sample_gpu();
    snprintf(out, 64, "gpu=N/D");
    if (next.valid && gpu_previous.valid && next.client == gpu_previous.client &&
        next.fragment >= gpu_previous.fragment && next.tiler >= gpu_previous.tiler) {
        const double fragment = (next.fragment - gpu_previous.fragment) / (elapsed * 1.0e7);
        const double tiler = (next.tiler - gpu_previous.tiler) / (elapsed * 1.0e7);
        /* Zero on both can mean profiling is off; never turn that into
           a claim of 0% usage or infer utilization from GPU frequency. */
        if ((fragment > 0 || tiler > 0) && fragment <= 100.0 && tiler <= 100.0)
            snprintf(out, 64, "gpu_fragment_pct=%.2f gpu_vertex_tiler_pct=%.2f", fragment, tiler);
    }
    gpu_previous = next;
}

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
        gpu_previous = sample_gpu();
        fputs("[rgds-perf] sampling completed SDL swaps, not panel flips or GPU time\n", stderr);
    }
}

void rgds_perf_reset_window(void)
{
    if (!enabled)
        return;
    frames = count = 0;
    draw_sum = pace_sum = blit_sum = swap_sum = max_interval = last_frame = 0;
    wall_start = SDL_GetPerformanceCounter();
    cpu_start = process_ns();
    gpu_previous = sample_gpu();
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
    char gpu[64];
    gpu_metric(gpu, elapsed);
    fprintf(stderr, "[rgds-perf] level=%d area=%d swaps=%u swap_fps=%.2f interval_p95_ms=%.2f "
        "interval_max_ms=%.2f fast3d_submit_ms=%.2f pace_ms=%.2f present_setup_ms=%.2f "
        "swap_ms=%.2f cpu_pct_one_core=%.1f pcm_frames=%d %s\n",
        level_id, area_id, frames, frames/elapsed, p95, max_interval*scale,
        draw_sum*scale/frames, pace_sum*scale/frames, blit_sum*scale/frames,
        swap_sum*scale/frames, cpu, audio_frames, gpu);
    frames = count = 0;
    draw_sum = pace_sum = blit_sum = swap_sum = max_interval = 0;
    wall_start = done;
    cpu_start = cpu_now;
}
