#include "rgds_perf.h"
#include <SDL2/SDL.h>
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
static Uint64 clock_now=100;
Uint64 __wrap_SDL_GetPerformanceFrequency(void){return 60000;}
Uint64 __wrap_SDL_GetPerformanceCounter(void){return clock_now;}
int main(void){
    SDL_setenv("RGDS_PERF","0",1);
    rgds_perf_init();
    assert(!rgds_perf_now());
    assert(rgds_perf_set_hud(true));
    assert(!rgds_perf_set_hud(true)&&!rgds_perf_trace_active());
    assert(rgds_perf_now()==100&&!rgds_perf_snapshot()->valid);
    rgds_perf_mode(60,30,1024,1536,1,0,0);
    for(unsigned i=0;i<60;i++){
        if(i%2==0)rgds_perf_tick();
        uint64_t start=clock_now;
        clock_now+=1000;
        rgds_perf_audio(528);
        rgds_perf_present(start,start+120,start+240,start+300,clock_now);
    }
    const RgdsPerfSnapshot *s=rgds_perf_snapshot();
    assert(s->valid&&fabs(s->swap_fps-60)<0.001&&fabs(s->tick_hz-30)<0.001);
    assert(fabs(s->p95_ms-1000.0/60)<0.001&&s->history_count==48&&s->audio_frames==528);
    assert(fabs(s->work_ms-2)<0.001&&fabs(s->pace_ms-2)<0.001&&fabs(s->setup_ms-1)<0.001);
    assert(s->interval_count==59&&s->late_intervals==0);
    char lines[RGDS_PERF_HUD_LINES][RGDS_PERF_HUD_COLS];
    rgds_perf_hud_text(lines,60,30);
    assert(strstr(lines[0],"SWAPS 60.0/60")&&strstr(lines[0],"TICKS 30.0/30"));
    uint64_t serial=s->serial;
    rgds_perf_reset_window();
    assert(!s->valid&&s->serial!=serial);
    clock_now+=600000;
    rgds_perf_mode(30,30,1024,1536,1,0,0);
    rgds_perf_scene(6,1);
    for(unsigned i=0;i<30;i++){
        rgds_perf_tick();
        uint64_t start=clock_now;clock_now+=2000;
        rgds_perf_present(start,start+100,start+200,start+300,clock_now);
    }
    assert(s->valid&&fabs(s->swap_fps-30)<0.001&&fabs(s->tick_hz-30)<0.001&&s->max_ms<34);
    assert(s->late_intervals==0&&s->interval_count==29);
    serial=s->serial;
    rgds_perf_scene(6,2);assert(!s->valid&&s->serial!=serial);
    uint64_t old=clock_now-100;
    clock_now+=2000;rgds_perf_present(old,old+100,old+200,old+300,clock_now);
    for(unsigned i=0;i<29;i++){
        rgds_perf_tick();uint64_t start=clock_now;clock_now+=2000;
        rgds_perf_present(start,start+100,start+200,start+300,clock_now);
    }
    assert(!s->valid);
    uint64_t start=clock_now;clock_now+=4000;
    rgds_perf_present(start,start+100,start+200,start+300,clock_now);
    assert(s->valid&&s->late_intervals==1&&s->interval_count==30);
    rgds_perf_set_hud(false);
    assert(!rgds_perf_now()&&!s->valid);
    SDL_setenv("RGDS_PERF","summary",1);rgds_perf_init();
    assert(rgds_perf_now()==clock_now&&!rgds_perf_trace_active());
    SDL_setenv("RGDS_PERF","1",1);
    SDL_setenv("RGDS_PERF_GPU","0",1);
    SDL_setenv("RGDS_PERF_EFFICIENCY","16 1",1);
    rgds_perf_init();
    rgds_perf_mode(60,30,1024,1536,1,0,0);
    rgds_perf_scene(16,1);
    assert(!rgds_perf_benchmark_done());
    for(unsigned w=0;w<65;w++){
        for(unsigned i=0;i<60;i++){
            if(i%2==0)rgds_perf_tick();
            uint64_t t=clock_now;clock_now+=1001;
            rgds_perf_present(t,t+100,t+200,t+300,clock_now);
        }
        assert(rgds_perf_benchmark_done()==(w==64));
    }
    puts("Perf: independent tick/swap counters, percentiles, history, reset and timed efficiency passed");
}
