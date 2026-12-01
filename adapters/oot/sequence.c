#define _POSIX_C_SOURCE 200809L
#include "sequence.h"
#include "capture.h"
#include "oot_gpu_hooks.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum { MAX_CASES=16, MAX_FRAMES=10000, W=320,H=240, RGBA_BYTES=W*H*4 };
typedef struct {
    oot_capture capture;
    uint8_t *reference;
    uint32_t address;
} Scene;
typedef struct {
    double reset,submit,present,swap,total;
} Sample;
static int cmp_double(const void *a,const void *b){
    double x=*(const double *)a,y=*(const double *)b;
    return (x>y)-(x<y);
}
static void report_times(const char *name,double *values,unsigned n){
    qsort(values,n,sizeof *values,cmp_double);
    double median=values[n/2];
    if(!(n&1))median=(median+values[n/2-1])*0.5;
    printf("Sequence host ms: stage=%s min=%.3f median=%.3f p95=%.3f max=%.3f\n",
           name,values[0],median,values[(95u*n+99u)/100u-1u],values[n-1]);
}
static void pace(double deadline){
    if(deadline<=0)return;
    struct timespec ts;
    ts.tv_sec=(time_t)(deadline/1000.0);
    ts.tv_nsec=(long)((deadline-(double)ts.tv_sec*1000.0)*1000000.0);
    if(ts.tv_nsec>=1000000000L){ts.tv_sec++;ts.tv_nsec-=1000000000L;}
    if(ts.tv_nsec<0)return;
    int e;
    do{e=clock_nanosleep(CLOCK_MONOTONIC,TIMER_ABSTIME,&ts,NULL);}while(e==EINTR);
}
static int fit(int w,int h,int rect[4]){
    if(w<=0||h<=0)return 0;
    int dw=w,dh=h;
    if((int64_t)w*H>(int64_t)h*W)dw=(int)((int64_t)h*W/H);
    else dh=(int)((int64_t)w*H/W);
    if(dw<=0||dh<=0)return 0;
    rect[0]=(w-dw)/2;rect[1]=(h-dh)/2;rect[2]=dw;rect[3]=dh;
    return 1;
}
static int draw_scene(rg64 *r,void *memory,const GxState *initial,Scene *s,
                      int resident,uint32_t *id,uint32_t *address,Sample *sample){
    double t=oot_gpu_now_ms();
    if(!oot_gpu_release_frame(resident)){
        fprintf(stderr,"Sequence task: resource reset failed\n");return 0;
    }
    if(!resident)gx_tex_flush();
    if(!oot_capture_restore(memory,&s->capture)){
        fprintf(stderr,"Sequence task: guest restore failed\n");return 0;
    }
    gx=*initial;
    gx_ram_end=s->capture.end;
    oot_gpu_reset_cpu_texture_memo();
    gx_cap_load(&s->capture.state);gx_hr_pass_begin();
    if(!oot_gpu_start(r)){fprintf(stderr,"Sequence task: adapter start failed\n");return 0;}
    if(sample){sample->reset=oot_gpu_now_ms()-t;t=oot_gpu_now_ms();}
    int rc=gx_render(s->capture.dl,NULL);
    if(rc||gx.nBad){
        fprintf(stderr,"Sequence task: interpreter rc=%d bad=%u\n",rc,(unsigned)gx.nBad);return 0;
    }
    if(!oot_gpu_complete_task(id,address)){
        fprintf(stderr,"Sequence task: GPU completion failed\n");return 0;
    }
    if(sample)sample->submit=oot_gpu_now_ms()-t;
    return 1;
}
static int verify_scene(rg64 *r,void *memory,const GxState *initial,Scene *s,
                        int resident,int reference,uint8_t *pixels){
    uint32_t id,address;
    if(!draw_scene(r,memory,initial,s,resident,&id,&address,NULL))return 0;
    if(!rg64_read_rgba(r,pixels,RGBA_BYTES)){
        fprintf(stderr,"Sequence task: reference RGBA read failed\n");return 0;
    }
    if(reference){
        memcpy(s->reference,pixels,RGBA_BYTES);s->address=address;
        return 1;
    }
    if(address!=s->address||memcmp(s->reference,pixels,RGBA_BYTES)){
        fprintf(stderr,"sequence reference mismatch (resident resources or restored state)\n");
        return 0;
    }
    return 1;
}
int oot_sequence_run(rg64 *r,int width,int height,unsigned frames,
                     unsigned count,char *const paths[],const oot_sequence_platform *platform){
    Scene *scenes=NULL;
    Sample *samples=NULL;
    double *values=NULL;
    uint8_t *pixels=NULL;
    void *memory=NULL;
    int ok=0,started=0;
    const char *stage="arguments";
    unsigned scene_index=0,completed=0,over_budget=0;
    size_t total_bytes=0;
    if(!r)return 0;
    if(!frames||frames>MAX_FRAMES||!count||count>MAX_CASES||!paths||
       width<=0||height<=0||(platform&&platform->hz>240))goto done;
    stage="adapter start";
    if(!oot_gpu_start(r))goto done;
    started=1;stage="allocate corpus";
    scenes=calloc(count,sizeof *scenes);
    samples=calloc(frames,sizeof *samples);
    values=calloc(frames,sizeof *values);
    pixels=malloc(RGBA_BYTES);
    if(!scenes||!samples||!values||!pixels)goto done;
    stage="load corpus";
    for(unsigned i=0;i<count;i++){
        scene_index=i;
        if(!oot_capture_read(paths[i],&scenes[i].capture))goto done;
        total_bytes+=(size_t)scenes[i].capture.count*sizeof(oot_capture_page)+RGBA_BYTES;
        if(total_bytes>128u*1024u*1024u){
            fprintf(stderr,"sequence corpus exceeds 128 MiB decoded capture budget\n");goto done;
        }
        scenes[i].reference=malloc(RGBA_BYTES);
        if(!scenes[i].reference)goto done;
    }
    stage="map guest memory";
    memory=oot_capture_map();if(!memory)goto done;
    gx_ram_end=OOT_CAPTURE_BASE+OOT_CAPTURE_SPAN;
    gx_hr_max=gx_hr_max_opt=320;gx_hr_fixo=1;
    gx_fast=0;gx_brilho=0;gx_pontilhado=0;gx_rdp_init();
    GxState initial=gx;
    printf("renderer: %s\n",rg64_gpu_name(r));
    printf("Sequence setup: cases=%u frames=%u capture_bytes=%zu paced_hz=%u\n",
        count,frames,total_bytes,platform?platform->hz:0u);
    /* Baseline each scene with cold texture/target caches. Re-run mixed
       scenes with retained resources, including changed TMEM and addresses. */
    stage="cold reference";
    for(unsigned i=0;i<count;i++){
        scene_index=i;
        if(!verify_scene(r,memory,&initial,&scenes[i],0,1,pixels))goto done;
    }
    stage="resident warmup";
    for(unsigned i=0;i<count;i++){
        scene_index=i;
        if(!verify_scene(r,memory,&initial,&scenes[i],1,0,pixels))goto done;
    }
    stage="warmup drain";
    if(!rg64_wait_idle(r))goto done;
    rg64_stats before,after;
    if(!rg64_get_stats(r,&before))goto done;
    unsigned decodes=gx_stN[0];
    double begin=oot_gpu_now_ms(),deadline=begin;
    const unsigned hz=platform?platform->hz:0;
    for(unsigned i=0;i<frames;i++){
        Sample *s=&samples[i];double start=oot_gpu_now_ms(),t;
        scene_index=i%count;stage="poll window";
        if(platform&&platform->poll){
            int w=width,h=height;
            int result=platform->poll(platform->user,&w,&h);
            if(result<0)goto done;
            if(!result)break;
            /* SDL KMSDRM may recreate the EGL surface on a swap even
               when the drawable dimensions have not changed. */
            stage="refresh drawable";
            if(!rg64_refresh_drawable(r,&width,&height))goto done;
        }
        stage="draw measured scene";
        uint32_t id,address;
        Scene *scene=&scenes[i%count];
        if(!draw_scene(r,memory,&initial,scene,1,&id,&address,s)||
           address!=scene->address)goto done;
        stage="fit presentation region";
        int rect[4],rw=width,rh=height,rx=0,ry=0;
        if(platform&&platform->region[2]){
            rx=platform->region[0];ry=platform->region[1];
            rw=platform->region[2];rh=platform->region[3];
            if(rx<0||ry<0||rw<=0||rh<=0||rx>width||ry>height||
               rw>width-rx||rh>height-ry){
                fprintf(stderr,"presentation region outside drawable\n");goto done;
            }
        }
        if(!fit(rw,rh,rect))goto done;
        rect[0]+=rx;rect[1]+=ry;
        t=oot_gpu_now_ms();stage="present to drawable";
        if(!rg64_present_color(r,id,rect[0],rect[1],rect[2],rect[3],0))goto done;
        if(platform&&platform->swap){
            /* The SDL offscreen fallback may read the current framebuffer
               itself. Always hand it the default framebuffer, not the
               game's offscreen FBO. */
            stage="bind default before swap";
            if(!rg64_bind_target(r,0,0))goto done;
        }
        s->present=oot_gpu_now_ms()-t;t=oot_gpu_now_ms();
        if(platform&&platform->swap){
            stage="SDL swap";
            if(!platform->swap(platform->user))goto done;
            stage="refresh after swap";
            if(!rg64_refresh_drawable(r,&width,&height))goto done;
        }
        s->swap=oot_gpu_now_ms()-t;
        s->total=oot_gpu_now_ms()-start;
        completed++;
        if(hz){
            deadline+=1000.0/hz;
            double now=oot_gpu_now_ms();
            if(now>deadline){over_budget++;deadline=now;}
            else pace(deadline);
        }
    }
    double enqueue_end=oot_gpu_now_ms();stage="final drain";
    if(!rg64_wait_idle(r)||!rg64_get_stats(r,&after))goto done;
    double end=oot_gpu_now_ms();
    stage="validate counters";
    if(after.readbacks!=before.readbacks||
       (after.present_blits-before.present_blits)+(after.present_draws-before.present_draws)!=completed){
        fprintf(stderr,"unexpected readback or missing presentation\n");goto done;
    }
    printf("Sequence measured: cases=%u frames=%u elapsed_ms=%.3f enqueue_ms=%.3f "
        "drain_ms=%.3f readbacks=%llu present_blits=%llu present_draws=%llu shader_hits=%llu shader_misses=%llu "
        "draws=%llu upload_bytes=%llu cpu_texture_decodes=%u deadline_misses=%u\n",
        count,completed,end-begin,enqueue_end-begin,end-enqueue_end,
        (unsigned long long)(after.readbacks-before.readbacks),
        (unsigned long long)(after.present_blits-before.present_blits),
        (unsigned long long)(after.present_draws-before.present_draws),
        (unsigned long long)(after.shader_hits-before.shader_hits),
        (unsigned long long)(after.shader_misses-before.shader_misses),
        (unsigned long long)(after.draw_calls-before.draw_calls),
        (unsigned long long)(after.upload_bytes-before.upload_bytes),
        gx_stN[0]-decodes,over_budget);
    if(completed){
#define REPORT(member) do{for(unsigned i=0;i<completed;i++)values[i]=samples[i].member;report_times(#member,values,completed);}while(0)
        REPORT(reset);REPORT(submit);REPORT(present);REPORT(swap);REPORT(total);
#undef REPORT
    }
    /* Verify after draining the measured workload; these readbacks are not
       included above. This samples each scene, not every measured frame. */
    stage="post-run reference";
    for(unsigned i=0;i<count;i++){
        scene_index=i;
        if(!verify_scene(r,memory,&initial,&scenes[i],1,0,pixels))goto done;
    }
    printf("Sequence validation: cases=%u before_after_rgba_match=1 gameplay=0\n",count);
    ok=1;
done:
    if(!ok)fprintf(stderr,"Sequence first failure: stage=%s case=%u completed=%u\n",stage,scene_index+1,completed);
    if(started){gx_tex_flush();oot_gpu_stop();}else rg64_destroy(r);
    oot_capture_unmap(memory);
    if(scenes){for(unsigned i=0;i<count;i++){
        oot_capture_free(&scenes[i].capture);free(scenes[i].reference);
    }}
    free(scenes);free(samples);free(values);free(pixels);
    if(!ok)fprintf(stderr,"sequence failed; no validated throughput result\n");
    return ok;
}
int oot_sequence_cli(int argc,char **argv){
    if(argc<4){fprintf(stderr,"usage: %s --sequence FRAMES capture.cap [...]\n",argv[0]);return 2;}
    char *end;unsigned long n=strtoul(argv[2],&end,10);
    if(end==argv[2]||*end||n<1||n>MAX_FRAMES||argc-3>MAX_CASES)return 2;
    char err[1024];rg64 *r=rg64_create(W,H,err,sizeof err);
    if(!r){fprintf(stderr,"%s\n",err);return 1;}
    return oot_sequence_run(r,W,H,(unsigned)n,(unsigned)(argc-3),argv+3,NULL)?0:1;
}
