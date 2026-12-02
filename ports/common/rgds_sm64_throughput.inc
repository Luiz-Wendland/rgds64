/* Included after gfx_run in the real Fast3D translation unit. All data
 * referenced by commands stays alive because no game iteration runs here. */
#include <inttypes.h>
#include <SDL2/SDL.h>
#include <GLES3/gl3.h>
#include "rgds_gles_pixel_transfer.h"
#include "rgds_banana_metrics.h"
#include "rgds_sm64_lifecycle.h"
#include "rgds_throughput.h"
extern void rgds_sm64_audio_pause(bool);
extern void rgds_sm64_rumble_output(int);

typedef struct {
    Gfx *commands;
    uint64_t hz,next_temp;
    long start_temp,peak_temp;
    char gpu[384];
    RgdsBananaMetrics initial;
} Sm64Throughput;
static uint64_t sm64_tp_now(void *ctx){(void)ctx;return SDL_GetPerformanceCounter();}
static bool sm64_tp_pose(void *opaque){
    Sm64Throughput *b=opaque;
    gfx_sp_reset();
    if(!gfx_wapi->start_frame())return false;
    gfx_rapi->start_frame();
    gfx_run_dl(b->commands);
    gfx_flush();
    gfx_rapi->end_frame();
    return true;
}
static bool sm64_tp_drain(void *ctx){
    (void)ctx;glFinish();return glGetError()==GL_NO_ERROR;
}
static const char *sm64_tp_stop(void *opaque){
    Sm64Throughput *b=opaque;
    if(rgds_sm64_lifecycle_terminating())return "terminated";
    if(rgds_sm64_lifecycle_resumed())return "suspended";
    uint64_t now=sm64_tp_now(b);
    if(now>=b->next_temp){
        const RgdsBananaMetrics current=rgds_banana_sample(b->gpu);
        if(current.cpu_min_khz!=b->initial.cpu_min_khz||current.cpu_max_khz!=b->initial.cpu_max_khz||
           strcmp(current.cpu_governor,b->initial.cpu_governor)||strcmp(current.gpu_governor,b->initial.gpu_governor))
            return "clock_policy_changed";
        long t=current.temp_mc;
        if(t<0)return "temperature_unavailable";
        if(t>b->peak_temp)b->peak_temp=t;
        if(t>=75000)return "thermal_stop";
        b->next_temp=now+b->hz;
    }
    return NULL;
}
static bool sm64_tp_hash(uint64_t *hash){
    static uint8_t pixels[320u*240u*4u];
    RgdsPixelTransfer transfer=rgds_pixel_transfer_begin(true);
    glReadPixels(0,0,320,240,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
    rgds_pixel_transfer_end(transfer);
    if(glGetError()!=GL_NO_ERROR)return false;
    uint64_t h=UINT64_C(14695981039346656037);
    for(size_t i=0;i<sizeof pixels;i++){h^=pixels[i];h*=UINT64_C(1099511628211);}
    *hash=h;return true;
}
void rgds_sm64_throughput_maybe(Gfx *commands,int level,int area){
    static bool checked;
    static int requested_level,requested_area;
    static unsigned consecutive;
    if(!checked){
        const char *option=SDL_getenv("RGDS_PERF_THROUGHPUT");char extra;
        checked=true;
        if(!option||sscanf(option,"%d %d %c",&requested_level,&requested_area,&extra)!=2||
           requested_level<1||requested_level>255||requested_area<1||requested_area>255){
            requested_level=0;requested_area=0;
            if(option)fputs("[rgds-throughput] invalid target; expected LEVEL AREA\n",stderr);
        }else fprintf(stderr,"[rgds-throughput] armed level=%d area=%d warmup_ticks=150\n",
            requested_level,requested_area);
    }
    if(!requested_level)return;
    if(!commands||level!=requested_level||area!=requested_area){consecutive=0;return;}
    if(++consecutive<150)return;
    /* At end of produce_one_frame, not inside game logic or save code.
     * Exit when the measurement ends; never resume a modified GL state. */
    Sm64Throughput b={.commands=commands,.hz=SDL_GetPerformanceFrequency()};
    rgds_banana_gpu_path(b.gpu,sizeof b.gpu);
    b.initial=rgds_banana_sample(b.gpu);
    b.start_temp=b.initial.temp_mc;
    b.peak_temp=b.start_temp;
    RgdsThroughputResult result={"invalid",0,0};
    uint64_t before_hash=0,after_hash=0;
    RgdsFast3DStats reference={0};
    rgds_sm64_rumble_output(0);
    rgds_sm64_audio_pause(true);
    if(!b.hz)result.status="clock_unavailable";
    else if(b.start_temp<0)result.status="temperature_unavailable";
    else if(b.start_temp>=50000)result.status="too_hot";
    else{
        /* Warm shader/texture caches outside the timed interval. */
        result.status="complete";
        for(unsigned i=0;i<32;i++){
            if(!sm64_tp_pose(&b)){result.status="warmup_failed";break;}
            if(i%8==7){
                if(!sm64_tp_drain(&b)){result.status="warmup_failed";break;}
                const char *stop=sm64_tp_stop(&b);
                if(stop){result.status=stop;break;}
            }
        }
        if(!strcmp(result.status,"complete")){
            /* One measured-reference pose records work and pixel identity,
             * but instrumentation is disabled in the timed loop. */
            profile_fast3d=true;fast3d_stats=(RgdsFast3DStats){0};
            bool ok=sm64_tp_pose(&b)&&sm64_tp_drain(&b)&&sm64_tp_hash(&before_hash);
            reference=fast3d_stats;profile_fast3d=false;
            if(!ok)result.status="reference_failed";
            else {
                RgdsThroughputOps ops={&b,sm64_tp_now,sm64_tp_pose,sm64_tp_drain,sm64_tp_stop};
                result=rgds_throughput_run(&ops,b.hz,30,8);
                if(!strcmp(result.status,"complete")&&!sm64_tp_hash(&after_hash))result.status="readback_failed";
            }
        }
    }
    const double seconds=b.hz?(double)result.ticks/b.hz:0;
    fprintf(stderr,"[rgds-throughput] result status=%s level=%d area=%d seconds=%.6f "
        "poses=%" PRIu64 " poses_per_second=%.3f batch=8 warmup_poses=32 "
        "reference_batches=%" PRIu64 " reference_triangles=%" PRIu64 " reference_vertex_bytes=%" PRIu64
        " reference_hash=%016" PRIx64 " final_hash=%016" PRIx64 " start_temp_mc=%ld peak_temp_mc=%ld "
        "cpu_governor=%s gpu_governor=%s cpu_min_khz=%ld cpu_max_khz=%ld cpu_khz=%ld gpu_hz=%ld\n",
        result.status,level,area,seconds,result.poses,seconds>0?result.poses/seconds:0,
        reference.batches,reference.triangles,reference.vertex_bytes,before_hash,after_hash,b.start_temp,b.peak_temp,
        b.initial.cpu_governor,b.initial.gpu_governor,b.initial.cpu_min_khz,b.initial.cpu_max_khz,
        b.initial.cpu_khz,b.initial.gpu_hz);
    exit(strcmp(result.status,"complete")?1:0);
}
