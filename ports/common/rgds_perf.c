#define _POSIX_C_SOURCE 200809L
#include "rgds_perf.h"
#include "rgds_banana_metrics.h"
#include "rgds_panfrost_profile.inc"
#include <SDL2/SDL.h>
#include <dirent.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

enum { SAMPLE_MAX=240 };
static bool enabled, trace, record, hud;
static unsigned target_swap,target_tick,mode_flags,mode_filter,mode_strength;
static int mode_width,mode_height;
static uint64_t epoch,window_id,between_sum;
static unsigned late_intervals,between_count,total_intervals;
static char gpu_path[384];
static Rg64PanfrostProfile profile;
static bool profile_cleanup_registered;
static void close_profile(void){
    if(!rg64_panfrost_profile_close(&profile))
        fputs("[rgds-perf] warning gpu_profile_restore_failed\n",stderr);
}
static uint64_t serial;
static RgdsPerfSnapshot snapshot;
static uint64_t frequency, wall_start, last_frame, cpu_start;
static uint64_t draw_sum, pace_sum, blit_sum, swap_sum, max_interval;
static uint64_t intervals[SAMPLE_MAX];
static unsigned frames, count, ticks;
static int level_id = -1, area_id = -1, audio_frames = -1;
static RgdsFast3DStats fast3d;
static uint64_t render_calls,gpu_retry_after;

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

static void gpu_metric(char out[64], double elapsed,uint64_t now,RgdsPerfSnapshot *sample)
{
    snprintf(out, 64, "gpu=N/D");
    /* A normal HUD with no exposed Panfrost counters need not walk /proc
     * once per second. Trace mode keeps the original full sampling cadence. */
    if(!trace&&!gpu_previous.valid&&now<gpu_retry_after)return;
    const struct gpu_sample next = sample_gpu();
    if(!next.valid&&!trace)gpu_retry_after=now+5*frequency;
    if (next.valid && gpu_previous.valid && next.client == gpu_previous.client &&
        next.fragment >= gpu_previous.fragment && next.tiler >= gpu_previous.tiler) {
        const double fragment = (next.fragment - gpu_previous.fragment) / (elapsed * 1.0e7);
        const double tiler = (next.tiler - gpu_previous.tiler) / (elapsed * 1.0e7);
        /* Zero on both can mean profiling is off; never turn that into
           a claim of 0% usage or infer utilization from GPU frequency. */
        if ((fragment > 0 || tiler > 0) && fragment <= 100.0 && tiler <= 100.0) {
            sample->gpu_valid=true;
            sample->fragment_pct=fragment;
            sample->tiler_pct=tiler;
            snprintf(out, 64, "gpu_fragment_pct=%.2f gpu_vertex_tiler_pct=%.2f", fragment, tiler);
        }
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

void rgds_perf_reset_window(void)
{
    snapshot=(RgdsPerfSnapshot){.serial=++serial,.cpu_pct_one_core=-1,.rss_mib=-1,.audio_frames=-1};
    frames = count = ticks = 0;
    late_intervals=between_count=total_intervals=0;between_sum=0;
    ++epoch;window_id=0;
    fast3d=(RgdsFast3DStats){0};render_calls=0;
    audio_frames=-1;
    draw_sum = pace_sum = blit_sum = swap_sum = max_interval = last_frame = 0;
    if(!enabled)return;
    if(record)fprintf(stderr,"[rgds-perf] reset epoch=%" PRIu64 "\n",epoch);
    wall_start = SDL_GetPerformanceCounter();
    cpu_start = process_ns();
    gpu_previous = sample_gpu();
    gpu_retry_after=gpu_previous.valid?0:wall_start+5*frequency;
}

void rgds_perf_init(void)
{
    const char *env = SDL_getenv("RGDS_PERF");
    trace=env&&!strcmp(env,"1");
    record=trace||(env&&!strcmp(env,"summary"));
    frequency=SDL_GetPerformanceFrequency();
    enabled=frequency&&(record||hud);
    target_swap=target_tick=0;mode_width=mode_height=0;
    rgds_banana_gpu_path(gpu_path,sizeof gpu_path);
    const char *gpu=SDL_getenv("RGDS_PERF_GPU");
    if(trace&&gpu&&!strcmp(gpu,"1")){
        if(!profile_cleanup_registered)profile_cleanup_registered=atexit(close_profile)==0;
        if(profile_cleanup_registered&&!profile.active)rg64_panfrost_profile_discover(&profile);
    }
    if(record){
        const char *binary=SDL_getenv("RGDS_PERF_BINARY_SHA256");
        if(!binary||strlen(binary)!=64||strspn(binary,"0123456789abcdef")!=64)binary="N/D";
        const char *stream=SDL_getenv("RGDS_SM64_VERTEX_STREAM"),*keep=SDL_getenv("RGDS_SM64_KEEP_DEPTH");
        char firmware[48],board[48],thermal[48];
        rgds_metric_token("/etc/banana/version",firmware,sizeof firmware);
        rgds_metric_token("/etc/banana/board",board,sizeof board);
        rgds_metric_token("/sys/class/thermal/thermal_zone0/type",thermal,sizeof thermal);
        fprintf(stderr,"[rgds-perf] session schema=2 firmware=%s board=%s thermal_zone=%s trace=%s gpu_profile=%s "
            "binary_sha256=%s internal=320x240 vertex_stream=%u keep_depth=%u readback_requested=%u temp_start_mc=%ld\n",
            firmware,board,thermal,trace?"full":"summary",profile.active?"enabled":"unchanged",binary,
            (unsigned)(stream&&!strcmp(stream,"1")),(unsigned)(keep&&!strcmp(keep,"1")),
            (unsigned)(SDL_getenv("SDL_BANANA_READBACK")!=NULL),
            rgds_metric_number("/sys/class/thermal/thermal_zone0/temp"));
    }
    rgds_perf_reset_window();
}

bool rgds_perf_set_hud(bool on)
{
    if(hud==on)return false;
    hud=on;
    enabled=frequency&&(record||hud);
    rgds_perf_reset_window();
    return true;
}
bool rgds_perf_trace_active(void){return enabled&&trace;}
void rgds_perf_fast3d_frame(const RgdsFast3DStats *s)
{
    if(!rgds_perf_trace_active()||!s)return;
    ++render_calls;
    fast3d.batches+=s->batches;fast3d.triangles+=s->triangles;
    fast3d.vertex_bytes+=s->vertex_bytes;fast3d.texture_hits+=s->texture_hits;
    fast3d.texture_misses+=s->texture_misses;fast3d.texture_reuses+=s->texture_reuses;
    fast3d.texture_evictions+=s->texture_evictions;
    fast3d.host_ticks+=s->host_ticks;
}
void rgds_perf_tick(void){if(enabled)++ticks;}
const RgdsPerfSnapshot *rgds_perf_snapshot(void){return &snapshot;}

static double rss_mib(void)
{
    FILE *f=fopen("/proc/self/statm","r");
    if(!f)return -1;
    unsigned long total=0,pages=0;
    const bool ok=fscanf(f,"%lu %lu",&total,&pages)==2;
    fclose(f);
    const long page=sysconf(_SC_PAGESIZE);
    return ok&&page>0?(double)pages*page/(1024.0*1024.0):-1;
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
    if(record)fprintf(stderr, "[rgds-perf] scene level=%d area=%d\n", level, area);
    rgds_perf_reset_window();
}
void rgds_perf_mode(unsigned swap_target,unsigned tick_target,int width,int height,
    unsigned flags,unsigned filter,unsigned strength)
{
    if(!enabled)return;
    if(target_swap==swap_target&&target_tick==tick_target&&mode_width==width&&mode_height==height&&
       mode_flags==flags&&mode_filter==filter&&mode_strength==strength)return;
    target_swap=swap_target;target_tick=tick_target;mode_width=width;mode_height=height;
    mode_flags=flags;mode_filter=filter;mode_strength=strength;
    if(record)fprintf(stderr,"[rgds-perf] mode swap_target=%u tick_target=%u drawable=%dx%d flags=%u filter=%u strength=%u\n",
        swap_target,tick_target,width,height,flags,filter,strength);
    rgds_perf_reset_window();
}

void rgds_perf_audio(int n)
{
    if(enabled)audio_frames = n;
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
    /* Exclude a frame straddling a scene/mode reset. The next complete
     * interval starts at its completion, not at the reset inside it. */
    if(start<wall_start){
        frames=count=ticks=late_intervals=between_count=total_intervals=0;
        fast3d=(RgdsFast3DStats){0};render_calls=0;
        draw_sum=pace_sum=blit_sum=swap_sum=max_interval=between_sum=0;
        wall_start=last_frame=done;cpu_start=process_ns();
        gpu_previous=sample_gpu();return;
    }
    if (last_frame > 0 && done > last_frame) {
        const uint64_t delta = done - last_frame;
        ++total_intervals;
        if (count < SAMPLE_MAX)
            intervals[count++] = delta;
        if(target_swap&&(double)delta*target_swap>(double)frequency*1.5)++late_intervals;
        if(start>=last_frame){between_sum+=start-last_frame;++between_count;}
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
    const RgdsBananaMetrics device=rgds_banana_sample(gpu_path);
    RgdsPerfSnapshot sample={.serial=++serial,.valid=true,
        .late_intervals=late_intervals,.interval_count=total_intervals,
        .cpu_khz=device.cpu_khz,.gpu_hz=device.gpu_hz,.temp_mc=device.temp_mc,
        .between_ms=between_count?between_sum*scale/between_count:-1,
        .swap_fps=frames/elapsed,.tick_hz=ticks/elapsed,
        .max_ms=max_interval*scale,.cpu_pct_one_core=cpu,.rss_mib=rss_mib(),
        .work_ms=draw_sum*scale/frames,.pace_ms=pace_sum*scale/frames,
        .setup_ms=blit_sum*scale/frames,.swap_ms=swap_sum*scale/frames,
        .audio_frames=audio_frames,
        .history_count=count<RGDS_PERF_HISTORY?count:RGDS_PERF_HISTORY};
    for(unsigned i=0;i<sample.history_count;i++)
        sample.history_ms[i]=(float)(intervals[count-sample.history_count+i]*scale);
    qsort(intervals,count,sizeof intervals[0],compare);
    sample.p95_ms=count&&count==total_intervals?intervals[(count*95+99)/100-1]*scale:-1;
    char gpu[64];
    gpu_metric(gpu,elapsed,done,&sample);
    snapshot=sample;
    if(record)fprintf(stderr, "[rgds-perf] level=%d area=%d swaps=%u swap_fps=%.2f ticks=%u tick_hz=%.2f interval_p95_ms=%.2f "
        "interval_max_ms=%.2f fast3d_submit_ms=%.2f pace_ms=%.2f present_setup_ms=%.2f "
        "swap_ms=%.2f cpu_pct_one_core=%.1f rss_mib=%.1f pcm_frames=%d "
        "render_calls=%" PRIu64 " draw_batches=%" PRIu64 " triangles=%" PRIu64
        " vertex_bytes=%" PRIu64 " texture_hits=%" PRIu64 " texture_misses=%" PRIu64
        " texture_reuses=%" PRIu64 " texture_evictions=%" PRIu64 " %s "
        "schema=2 epoch=%" PRIu64 " window=%" PRIu64 " elapsed_s=%.6f swap_target=%u tick_target=%u "
        "drawable=%dx%d flags=%u filter=%u strength=%u trace=%s intervals=%u late_intervals=%u between_ms=%.3f "
        "host_work_ms=%.3f fast3d_host_ms=%.3f "
        "cpu_khz=%ld cpu_min_khz=%ld cpu_max_khz=%ld cpu_governor=%s gpu_hz=%ld gpu_governor=%s temp_mc=%ld\n",
        level_id,area_id,frames,sample.swap_fps,ticks,sample.tick_hz,sample.p95_ms,sample.max_ms,
        sample.work_ms,sample.pace_ms,sample.setup_ms,sample.swap_ms,cpu,sample.rss_mib,audio_frames,
        render_calls,fast3d.batches,fast3d.triangles,fast3d.vertex_bytes,fast3d.texture_hits,
        fast3d.texture_misses,fast3d.texture_reuses,fast3d.texture_evictions,gpu,
        epoch,++window_id,elapsed,target_swap,target_tick,mode_width,mode_height,mode_flags,
        mode_filter,mode_strength,trace?"full":"summary",total_intervals,late_intervals,sample.between_ms,
        sample.work_ms,render_calls?fast3d.host_ticks*scale/render_calls:-1.0,
        device.cpu_khz,device.cpu_min_khz,device.cpu_max_khz,device.cpu_governor,device.gpu_hz,device.gpu_governor,device.temp_mc);
    frames = count = ticks = 0;
    late_intervals=between_count=total_intervals=0;between_sum=0;
    fast3d=(RgdsFast3DStats){0};render_calls=0;
    draw_sum = pace_sum = blit_sum = swap_sum = max_interval = 0;
    wall_start = done;
    cpu_start = cpu_now;
}

void rgds_perf_hud_text(char out[RGDS_PERF_HUD_LINES][RGDS_PERF_HUD_COLS],
                       unsigned swap_target,unsigned tick_target)
{
    const RgdsPerfSnapshot *s=&snapshot;
    if(!s->valid){
        snprintf(out[0],RGDS_PERF_HUD_COLS,"SWAPS --/%u   TICKS --/%u",swap_target,tick_target);
        snprintf(out[1],RGDS_PERF_HUD_COLS,"COLLECTING 1S WINDOW...");
        for(unsigned i=2;i<RGDS_PERF_HUD_LINES;i++)out[i][0]=0;
        return;
    }
    snprintf(out[0],RGDS_PERF_HUD_COLS,"SWAPS %.1f/%u   TICKS %.1f/%u",s->swap_fps,swap_target,s->tick_hz,tick_target);
    if(s->p95_ms>=0)
        snprintf(out[1],RGDS_PERF_HUD_COLS,"P95 %.1f MAX %.1f MS LATE %u",s->p95_ms,s->max_ms,s->late_intervals);
    else snprintf(out[1],RGDS_PERF_HUD_COLS,"P95 N/D   MAX N/D");
    char cpu[20],rss[20];
    if(s->cpu_pct_one_core>=0)snprintf(cpu,sizeof cpu,"%.1f%%",s->cpu_pct_one_core);
    else snprintf(cpu,sizeof cpu,"N/D");
    if(s->rss_mib>=0)snprintf(rss,sizeof rss,"%.1f MIB",s->rss_mib);
    else snprintf(rss,sizeof rss,"N/D");
    char cpu_clock[24]="N/D",gpu_clock[24]="N/D",temp[24]="N/D";
    if(s->cpu_khz>=0)snprintf(cpu_clock,sizeof cpu_clock,"%ld MHZ",s->cpu_khz/1000);
    if(s->gpu_hz>=0)snprintf(gpu_clock,sizeof gpu_clock,"%ld MHZ",s->gpu_hz/1000000);
    if(s->temp_mc>=0)snprintf(temp,sizeof temp,"%.1f C",s->temp_mc/1000.0);
    snprintf(out[2],RGDS_PERF_HUD_COLS,"CPU/CORE %.10s  %.12s  %.10s",cpu,cpu_clock,temp);
    if(s->gpu_valid)
        snprintf(out[3],RGDS_PERF_HUD_COLS,"GPU F %.1f%% V %.1f%%  %.12s",s->fragment_pct,s->tiler_pct,gpu_clock);
    else snprintf(out[3],RGDS_PERF_HUD_COLS,"GPU USE N/D  CLOCK %.12s",gpu_clock);
    snprintf(out[4],RGDS_PERF_HUD_COLS,"WORK %.1f COMP %.1f SWAP %.1f MS",s->work_ms,s->setup_ms,s->swap_ms);
    if(s->audio_frames>=0)
        snprintf(out[5],RGDS_PERF_HUD_COLS,"WAIT %.1f PCM %d RSS %.12s",s->pace_ms,s->audio_frames,rss);
    else snprintf(out[5],RGDS_PERF_HUD_COLS,"WAIT %.1f PCM N/D RSS %.12s",s->pace_ms,rss);
}
