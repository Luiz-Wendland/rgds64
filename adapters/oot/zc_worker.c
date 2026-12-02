#define _GNU_SOURCE
#define SDL_MAIN_HANDLED
#include <SDL.h>
#include "oot_gpu_hooks.h"
#include "rg64_oot_zc_wire.h"
#include "rg64_timing.h"
#include "zc_capture.h"
#include "zc_overlay.h"
#include "capture.h"
#include "rg64_fi_wire.h"
#include "fi_replay.h"
#include <fcntl.h>
#include <limits.h>
#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif
typedef struct {
    uint32_t task,address,mode,mask,ids[3]; /* step 1, step 2, canonical */
    uint64_t generation;
} FiBatch;
typedef struct {
    rg64 *r;SDL_Window *window;SDL_GLContext context;
    SDL_LogOutputFunction old_log;void *old_log_data;
    int logging,in_swap,swap_error;
    int width,height,region_w,region_h;
    int finish_before_swap,swap_interval;
    ZcCapture capture;
    ZcOverlay overlay;
    const rg64_zc_control *control;
    uint32_t tasks,presents,depth_queries,color_syncs,depth_batches;
    uint64_t vi_notifications,vi_coalesced,vi_unchanged,last_generation;
    uint32_t last_address;
    uint32_t pending_addr,pending_seq,pending_task,retry_task;
    uint64_t vi_deferred,vi_newer;
    int last_valid,profile,pending,trace;
    struct {uint64_t ns,generation,ready_task;uint32_t seq,requested_task,tasks,addr,presents;const char *kind;} history[256];
    unsigned history_next,history_count,trace_lines;
    rg64_timing task_time,decode_time,flush_time,present_time,swap_time,depth_time,sync_time,frame_time;
    uint64_t last_swap_ns;
    FiBatch fi[3];unsigned active_slot,active_mask;
    uint64_t active_start;
    uint32_t ui,fi_presents,fi_dropped,menu_swaps;
    int fi_enabled;
} Worker;
static void log_sdl(void *user,int category,SDL_LogPriority priority,const char *message){
    Worker *w=user;
    if(category==SDL_LOG_CATEGORY_VIDEO&&priority>=SDL_LOG_PRIORITY_ERROR&&w->in_swap)w->swap_error=1;
    if(w->old_log)w->old_log(w->old_log_data,category,priority,message);
}
static int number(const char *s,int min,int max){
    if(!s)return -1;
    char *end;long n=strtol(s,&end,10);return end!=s&&!*end&&n>=min&&n<=max?(int)n:-1;
}
/* Match the game recorder's two exclusive sidecars to this exact task.
 * Read-only inspection of guest RAM; never restore or render into the live state. */
static int fi_sidecar_matches(int dirfd,const char *name,uint32_t dl,uint32_t end,uint32_t step){
    int fd=openat(dirfd,name,O_RDONLY|O_NONBLOCK|O_NOFOLLOW|O_CLOEXEC);
    if(fd<0)return 0;
    struct stat st;
    int ok=0;
    if(fstat(fd,&st)==0&&S_ISREG(st.st_mode)&&st.st_uid==geteuid()&&
       !(st.st_mode&077)&&st.st_size==(off_t)sizeof(rg64_fi_packet)){
        rg64_fi_packet *p=malloc(sizeof *p);
        if(p){
            size_t n=0;
            while(n<sizeof *p){
                ssize_t k=read(fd,(uint8_t*)p+n,sizeof *p-n);
                if(k<0&&errno==EINTR)continue;
                if(k<=0)break;
                n+=(size_t)k;
            }
            ok=n==sizeof *p&&rg64_fi_validate(p)&&p->dl==dl&&p->end==end&&p->step==step;
            free(p);
        }
    }
    close(fd);return ok;
}
static void fi_snapshot(Worker *w,const void *ram,uint32_t dl,uint32_t end){
    const char *value=getenv("RGDS_ZC_FI_TASK"),*dir=getenv("RGDS_ZC_FI_DIR");
    if(!value||!dir||number(value,1,INT_MAX)!=(int)(w->tasks+1))return;
    int fd=open(dir,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
    struct stat st;
    int ok=0;
    if(fd>=0&&fstat(fd,&st)==0&&st.st_uid==geteuid()&&!(st.st_mode&077)&&
       fi_sidecar_matches(fd,"step1.fi",dl,end,1)&&fi_sidecar_matches(fd,"step2.fi",dl,end,2)){
        GxCapState state;
        memset(&state,0,sizeof state);
        gx_cap_save(&state);
        ok=oot_capture_snapshot_at(fd,ram,dl,end,&state);
    }
    if(fd>=0)close(fd);
    fprintf(stderr,"[zc-fi] task=%u snapshot=%s (private guest data; no GPU target state)\n",w->tasks+1,ok?"ok":"skipped");
}
static int setup(Worker *w,int window){
    char error[1024]={0};
    if(!window){
        setenv("EGL_PLATFORM","surfaceless",1);w->width=320;w->height=240;
        w->r=rg64_create(320,240,error,sizeof error);
    }else{
        unsetenv("EGL_PLATFORM");
        SDL_SetMainReady();
        if(SDL_Init(SDL_INIT_VIDEO)!=0){fprintf(stderr,"zero-copy SDL init: %s\n",SDL_GetError());return 0;}
        SDL_LogGetOutputFunction(&w->old_log,&w->old_log_data);SDL_LogSetOutputFunction(log_sdl,w);w->logging=1;
        if(SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK,SDL_GL_CONTEXT_PROFILE_ES)<0||
           SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION,3)<0||
           SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION,0)<0||
           SDL_GL_SetAttribute(SDL_GL_RED_SIZE,8)<0||SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE,8)<0||
           SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE,8)<0||SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE,8)<0||
           SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER,1)<0||SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS,0)<0)
            return 0;
        int width=number(getenv("RG64_ZC_WINDOW_WIDTH"),1,8192),height=number(getenv("RG64_ZC_WINDOW_HEIGHT"),1,8192);
        if(width<0)width=640;if(height<0)height=480;
        w->window=SDL_CreateWindow("RGDS64 live GPU",SDL_WINDOWPOS_CENTERED,SDL_WINDOWPOS_CENTERED,
            width,height,SDL_WINDOW_OPENGL|SDL_WINDOW_ALLOW_HIGHDPI);
        if(!w->window){fprintf(stderr,"zero-copy SDL window: %s\n",SDL_GetError());return 0;}
        w->context=SDL_GL_CreateContext(w->window);
        if(!w->context||SDL_GL_MakeCurrent(w->window,w->context)!=0)return 0;
        SDL_GL_GetDrawableSize(w->window,&w->width,&w->height);
        if(w->width<=0||w->height<=0)return 0;
        int interval=number(getenv("RG64_ZC_SWAP_INTERVAL"),0,1);
        if(interval<0)interval=0;
        w->swap_interval=interval;
        if(SDL_GL_SetSwapInterval(interval)!=0)fprintf(stderr,"zero-copy SDL swap interval: %s\n",SDL_GetError());
        fprintf(stderr,"[zc-display] swap_interval_requested=%d reported=%d banana_readback=%d finish_before_swap=%d\n",
            interval,SDL_GL_GetSwapInterval(),getenv("SDL_BANANA_READBACK")!=NULL,w->finish_before_swap);
        w->r=rg64_attach_current(w->width,w->height,error,sizeof error);
        w->region_w=number(getenv("RG64_ZC_TOP_WIDTH"),1,8192);
        w->region_h=number(getenv("RG64_ZC_TOP_HEIGHT"),1,8192);
        if((w->region_w>0)!=(w->region_h>0))return 0;
        if(w->r&&!rg64_refresh_drawable(w->r,&w->width,&w->height))return 0;
        fprintf(stderr,"zero-copy SDL: driver=%s drawable=%dx%d region=%dx%d\n",
            SDL_GetCurrentVideoDriver(),w->width,w->height,w->region_w,w->region_h);
    }
    if(!w->r){fprintf(stderr,"zero-copy renderer: %s\n",error);return 0;}
    return rg64_set_present_mode(w->r,RG64_PRESENT_TEXTURE)&&oot_gpu_live_start(w->r);
}
static void cleanup(Worker *w){
    zc_capture_close(&w->capture);
    zc_overlay_close(&w->overlay);
    gx_tex_flush();
    if(w->r)oot_gpu_stop();
    if(w->context)SDL_GL_DeleteContext(w->context);
    if(w->window)SDL_DestroyWindow(w->window);
    if(w->logging)SDL_LogSetOutputFunction(w->old_log,w->old_log_data);
    SDL_Quit();
}
static void trace_event(Worker *w,const char *kind,uint32_t addr,uint64_t generation,uint64_t ready_task){
    unsigned i=w->history_next++&255u;
    if(w->history_count<256)w->history_count++;
    w->history[i].ns=rg64_now_ns();w->history[i].kind=kind;
    w->history[i].seq=w->pending_seq;w->history[i].requested_task=w->pending_task;
    w->history[i].tasks=w->tasks;w->history[i].addr=addr;w->history[i].generation=generation;
    w->history[i].ready_task=ready_task;w->history[i].presents=w->presents;
    if(w->trace&&w->trace_lines++<4096)
        fprintf(stderr,"[zc-vi] ns=%llu event=%s vi_seq=%u requested_task=%u tasks=%u addr=%08x gen=%llu ready_task=%llu presents=%u\n",
            (unsigned long long)w->history[i].ns,kind,w->pending_seq,w->pending_task,w->tasks,addr,
            (unsigned long long)generation,(unsigned long long)ready_task,w->presents);
}
static void trace_history(Worker *w){
    unsigned start=w->history_next-w->history_count;
    for(unsigned j=0;j<w->history_count;j++){
        unsigned i=(start+j)&255u;
        fprintf(stderr,"[zc-history] ns=%llu event=%s vi_seq=%u requested_task=%u tasks=%u addr=%08x gen=%llu ready_task=%llu presents=%u\n",
            (unsigned long long)w->history[i].ns,w->history[i].kind,w->history[i].seq,
            w->history[i].requested_task,w->history[i].tasks,w->history[i].addr,
            (unsigned long long)w->history[i].generation,(unsigned long long)w->history[i].ready_task,w->history[i].presents);
    }
}
/* A display-only pass, never changes logical framebuffer generations. */
static int present_id(Worker *w,uint32_t id,uint32_t address,uint64_t generation,uint64_t ready_task,int kind){
    uint64_t started=w->profile?rg64_now_ns():0;
    if(w->window&&!rg64_refresh_drawable(w->r,&w->width,&w->height))return 0;
    int rw=w->region_w>0?w->region_w:w->width,rh=w->region_h>0?w->region_h:w->height;
    if(rw>w->width||rh>w->height||rw<=0||rh<=0)return 0;
    if(address){
        int dw=rw,dh=rh;
        if((int64_t)rw*3>(int64_t)rh*4)dw=(int)((int64_t)rh*4/3);
        else dh=(int)((int64_t)rw*3/4);
        if(!rg64_present_color(w->r,id,(rw-dw)/2,(rh-dh)/2,dw,dh,0))return 0;
    }
    if(!oot_gpu_live_default_target())return 0;
    if(!address){
        static const float black[4]={0,0,0,1};
        if(!rg64_begin(w->r,black))return 0;
    }
    if(w->window&&rh<w->height&&w->overlay.enabled){
        const ZcHudStats s={.tasks=w->tasks,.presents=w->presents,.queries=w->depth_queries,
            .batches=w->depth_batches,.fi_presents=w->fi_presents,.fi_dropped=w->fi_dropped,.menu_swaps=w->menu_swaps,.known_far=oot_gpu_depth_far_hits(),.cache_hits=oot_gpu_depth_cache_hits(),
            .diagnostic_reads=w->capture.reads,.vi_deferred=w->vi_deferred,.vi_newer=w->vi_newer,
            .swap_interval=w->swap_interval,.finish_before_swap=w->finish_before_swap,
            .task=&w->task_time,.depth=&w->depth_time,.swap=&w->swap_time,.frame=&w->frame_time};
        if(!zc_overlay_draw(&w->overlay,w->r,w->control,&s,rw,rh,w->height-rh,rg64_now_ns()))return 0;
    }
    if(w->window&&!zc_overlay_menu(&w->overlay,w->r,w->ui,rw,rh))return 0;
    if(kind==0&&address&&zc_capture_wanted(&w->capture,w->presents+1,rg64_now_ns()))
        zc_capture_pair(&w->capture,w->r,id,rw,rh,w->presents+1,w->tasks,generation,rg64_now_ns());
    if(w->window){
        uint64_t swap=w->profile?rg64_now_ns():0;
        if(w->finish_before_swap&&!rg64_wait_idle(w->r))return 0;
        w->swap_error=0;w->in_swap=1;SDL_ClearError();SDL_GL_SwapWindow(w->window);w->in_swap=0;
        if(w->profile)rg64_timing_add(&w->swap_time,swap);
        const char *err=SDL_GetError();
        if(w->swap_error||(err&&*err)){fprintf(stderr,"zero-copy SDL swap: %s\n",err);return 0;}
        if(!rg64_refresh_drawable(w->r,&w->width,&w->height))return 0;
    }
    if(w->profile){
        if(w->last_swap_ns)rg64_timing_add(&w->frame_time,w->last_swap_ns);
        w->last_swap_ns=rg64_now_ns();
    }
    w->presents++;
    if(kind==1)w->fi_presents++;
    if(kind==2)w->menu_swaps++;
    trace_event(w,kind==1?"intermediate-swap":kind==2?"menu-swap":"swap",address,generation,ready_task);
    if(w->profile)rg64_timing_add(&w->present_time,started);
    return 1;
}
/* Original donor cadence: A at tick 0 draws 1/3 + canonical at +2/60;
 * B at the next tick draws only 2/3 at +1/60. 60 uses all three.
 * These are host submission targets, not scanout feedback. */
static void fi_cancel(Worker *w){
    if(w->active_mask)for(unsigned i=0;i<3;i++)if(w->active_mask&(1u<<i))w->fi_dropped++;
    w->active_mask=0;
}
static int fi_due(Worker *w){
    if(!w->active_mask)return 1;
    FiBatch *b=&w->fi[w->active_slot];uint64_t now=rg64_now_ns();
    /* On a late wake, discard earlier due frames rather than burst swaps. */
    int newest=-1;
    for(unsigned i=0;i<3;i++)if((w->active_mask&(1u<<i))&&now>=w->active_start+i*16666667ull){newest=(int)i;if(!w->window)break;}
    if(newest<0)return 1;
    for(int i=0;i<newest;i++)if(w->active_mask&(1u<<i))w->fi_dropped++;
    w->active_mask&=~((2u<<(unsigned)newest)-1u);
    return present_id(w,b->ids[newest],b->address,b->generation,b->task,newest<2?1:0);
}
/* 1=presented/scheduled/unchanged, 2=not yet rendered, 0=fatal. */
static int present(Worker *w,uint32_t address,int mailbox){
    uint64_t gen=0,ready_task=0;uint32_t id=0;
    if(address){
        if(mailbox){
            if(!oot_gpu_live_completed_color(address,&id,&gen,&ready_task)){
                w->vi_deferred++;trace_event(w,"defer",address,0,0);return 2;
            }
        }else if(!oot_gpu_live_color_generation(address,&id,&gen))return 0;
    }
    if(mailbox&&w->last_valid&&w->last_address==address&&w->last_generation==gen){
        w->vi_unchanged++;trace_event(w,"unchanged",address,gen,ready_task);return 1;
    }
    fi_cancel(w);
    w->last_valid=1;w->last_address=address;w->last_generation=gen;
    if(mailbox&&ready_task>w->pending_task)w->vi_newer++;
    if(mailbox&&address&&ready_task&&ready_task<=UINT32_MAX&&!(w->ui&RG64_ZC_UI_OPEN)){
        unsigned slot=(unsigned)ready_task%3u;
        FiBatch *b=&w->fi[slot];
        if(b->task==ready_task&&b->address==address&&b->generation==gen&&b->mask&&
           b->mode==(w->ui&RG64_ZC_UI_MODE_MASK)){
            w->active_slot=slot;w->active_mask=b->mask;w->active_start=rg64_now_ns();
            b->mask=0; /* consume once, even if the VI target is exposed again */
            return fi_due(w);
        }
    }
    return present_id(w,id,address,gen,ready_task,0);
}
static int ui_pending(Worker *w,const rg64_zc_control *c){
    uint32_t ui=__atomic_load_n(&c->ui_state,__ATOMIC_ACQUIRE);
    if((ui&~RG64_ZC_UI_MASK)||(ui&RG64_ZC_UI_MODE_MASK)>2)return 0;
    if(ui==w->ui)return 1;
    uint32_t old=w->ui;w->ui=ui;fi_cancel(w);
    for(unsigned i=0;i<3;i++)w->fi[i].mask=0;
    fprintf(stderr,"[zc-ui] target=%u menu=%u\n",(ui&3u)==2?60:(ui&3u)==1?30:20,!!(ui&RG64_ZC_UI_OPEN));
    if(w->window&&((ui|old)&RG64_ZC_UI_OPEN)){
        uint32_t id=0;uint64_t gen=0,task=0;uint32_t addr=w->last_address;
        if(addr&&!oot_gpu_live_completed_color(addr,&id,&gen,&task))addr=0;
        return present_id(w,id,addr,gen,task,2);
    }
    return 1;
}
/* Extra rendering is opt-in and happens before the canonical task while the
 * parent owns the RPC. A temporary MAP_PRIVATE view at the same guest
 * address prevents even unanticipated donor writes from reaching the game.
 * Remap the original shared view before allowing any canonical operation. */
static int fi_render(Worker *w,int mem,void *ram,const rg64_zc_control *c,
                     const rg64_zc_request *q,const uint8_t *packets){
    unsigned slot=(w->tasks+1)%3u;
    FiBatch *b=&w->fi[slot];b->mask=0;
    if(w->active_mask&&w->active_slot==slot)fi_cancel(w);
    if(!w->fi_enabled||!q->x||q->x!=(w->ui&RG64_ZC_UI_MODE_MASK)||(w->ui&RG64_ZC_UI_OPEN)||
       !((q->x==1&&(q->y==1||q->y==2))||(q->x==2&&q->y==3)))return 1;
    uint64_t start=rg64_now_ns();
    /* Avoid worsening an already overloaded scene. No claim of 60 FPS
       when the actual renderer cannot meet the extra-frame budget. */
    if(w->window&&w->task_time.n>=8&&(double)w->task_time.sum/w->task_time.n>40000000.0){
        w->fi_dropped+=(q->y==3?2:1);return 1;
    }
    uint32_t common=0,mask=0;
    for(unsigned i=0;i<2;i++)if(q->y&(1u<<i)){
        const rg64_fi_packet *p=(const rg64_fi_packet*)(packets+i*RG64_ZC_FI_STRIDE);
        if(p->step!=i+1||!oot_fi_bind(p,q->address,c->end)){
            w->fi_dropped++;continue;
        }
        void *mapped=mmap(ram,RG64_ZC_SPAN,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_FIXED,mem,0);
        if(mapped!=ram){oot_fi_replay_close();return 0;}
        uint32_t addr=0;
        int rc=oot_gpu_live_intermediate(q->address,&b->ids[i],&addr);
        oot_fi_replay_close();
        mapped=mmap(ram,RG64_ZC_SPAN,PROT_READ|PROT_WRITE,MAP_SHARED|MAP_FIXED,mem,0);
        if(mapped!=ram||rc<0)return 0;
        if(rc==1&&(!common||common==addr)){common=addr;mask|=1u<<i;}
        else w->fi_dropped++;
        if(w->window&&rg64_now_ns()-start>33000000ull&&i==0&&(q->y&2u)){w->fi_dropped++;break;}
    }
    /* If the exact cadence cannot be rendered, prefer the canonical image. */
    if(mask!=q->y||!common)return 1;
    b->task=w->tasks+1;b->address=common;b->mode=q->x;b->mask=mask;
    return 1;
}
static void fi_complete(Worker *w){
    FiBatch *b=&w->fi[w->tasks%3u];
    if(!b->mask||b->task!=w->tasks)return;
    uint32_t id=0;uint64_t gen=0,task=0;
    if(!oot_gpu_live_completed_color(b->address,&id,&gen,&task)||task!=w->tasks){
        b->mask=0;w->fi_dropped++;return;
    }
    b->generation=gen;
    /* 30 B presents only its 2/3 geometry, preserving canonical state
       internally. Other cadences retain a stable canonical display image. */
    if(b->mode==1&&b->mask==2)return;
    if(!b->ids[2])b->ids[2]=rg64_color_create(w->r,320,240);
    if(!b->ids[2]||!rg64_copy_color(w->r,b->ids[2],id)){
        b->mask=0;w->fi_dropped++;return;
    }
    b->mask|=4;
}
static int events(Worker *w){
    if(!w->window)return 1;
    SDL_Event e;while(SDL_PollEvent(&e)){
        if(e.type==SDL_QUIT||(e.type==SDL_WINDOWEVENT&&e.window.event==SDL_WINDOWEVENT_CLOSE))return 0;
        if(e.type==SDL_WINDOWEVENT&&(e.window.event==SDL_WINDOWEVENT_EXPOSED||
           e.window.event==SDL_WINDOWEVENT_SIZE_CHANGED))w->last_valid=0;
    }
    return 1;
}
static int valid(uint32_t addr,uint32_t bytes,uint32_t end){
    return bytes&&addr>=RG64_ZC_BASE&&addr<end&&bytes<=end-addr;
}
static int send_reply(int sock,Worker *w,rg64_zc_reply *r){
    rg64_stats stats={0};
    if(w->r&&!rg64_get_stats(w->r,&stats))return 0;
    r->tasks=w->tasks;r->presents=w->presents;r->readbacks=(uint32_t)stats.readbacks;
    r->depth_queries=w->depth_queries;r->color_syncs=w->color_syncs;r->draws=(uint32_t)stats.draw_calls;
    ssize_t n;do{n=send(sock,r,sizeof *r,MSG_NOSIGNAL);}while(n<0&&errno==EINTR);
    return n==(ssize_t)sizeof *r;
}
static int vi_pending(Worker *w,rg64_zc_control *c,uint32_t *seen){
    uint32_t seq=__atomic_load_n(&c->vi_seq,__ATOMIC_SEQ_CST);
    if(seq!=*seen&&!(seq&1)){
        uint32_t addr=__atomic_load_n(&c->vi_addr,__ATOMIC_SEQ_CST);
        uint32_t task=__atomic_load_n(&c->vi_task,__ATOMIC_SEQ_CST);
        if(__atomic_load_n(&c->vi_seq,__ATOMIC_SEQ_CST)!=seq)return 1;
        if(addr&&!valid(addr,RG64_ZC_COLOR_BYTES,c->end))return 0;
        uint32_t delta=(seq-*seen)/2u;
        w->vi_notifications+=delta;
        if(delta>1)w->vi_coalesced+=delta-1u;
        if(w->pending)w->vi_coalesced++;
        w->pending=1;w->pending_addr=addr;w->pending_seq=seq;w->pending_task=task;
        w->retry_task=UINT32_MAX;*seen=seq;
        trace_event(w,"request",addr,0,0);
    }
    /* No spin or RAM upload for a not-yet-rendered target. Retry at most
       once per completed task, or when a new mailbox request replaces it. */
    if(w->pending&&w->retry_task!=w->tasks){
        w->retry_task=w->tasks;
        int rc=present(w,w->pending_addr,1);
        if(!rc)return 0;
        if(rc==1)w->pending=0;
    }
    return 1;
}
int main(int argc,char **argv){
    if(argc!=5||strcmp(argv[1],"--serve")||(strcmp(argv[4],"--window")&&strcmp(argv[4],"--headless"))){
        fprintf(stderr,"usage: %s --serve socket-fd memfd --window|--headless\n",argv[0]);return 2;
    }
    setvbuf(stdout,NULL,_IONBF,0);
    int sock=number(argv[2],3,65535),mem=number(argv[3],3,65535),type=0;
    socklen_t len=sizeof type;struct stat st;
    if(sock<0||mem<0||sock==mem||getsockopt(sock,SOL_SOCKET,SO_TYPE,&type,&len)<0||
       type!=SOCK_SEQPACKET||fstat(mem,&st)<0||!S_ISREG(st.st_mode)||st.st_size!=RG64_ZC_FILE_BYTES)return 2;
    void *ram=mmap((void*)(uintptr_t)RG64_ZC_BASE,RG64_ZC_SPAN,PROT_READ|PROT_WRITE,
                   MAP_SHARED|MAP_FIXED_NOREPLACE,mem,0);
    if(ram==MAP_FAILED||(uintptr_t)ram!=RG64_ZC_BASE){
        if(ram!=MAP_FAILED)munmap(ram,RG64_ZC_SPAN);
        return 1;
    }
    rg64_zc_control *c=mmap(NULL,RG64_ZC_CONTROL_BYTES,PROT_READ|PROT_WRITE,MAP_SHARED,mem,RG64_ZC_SPAN);
    const uint8_t *packets=mmap(NULL,2u*RG64_ZC_FI_STRIDE,PROT_READ,MAP_SHARED,mem,RG64_ZC_FI_OFFSET);
    if(c==MAP_FAILED||packets==MAP_FAILED){
        if(c!=MAP_FAILED)munmap(c,RG64_ZC_CONTROL_BYTES);
        if(packets!=MAP_FAILED)munmap((void*)packets,2u*RG64_ZC_FI_STRIDE);
        munmap(ram,RG64_ZC_SPAN);close(mem);return 1;
    }
    Worker w={0};int ok=0,ready=0;
    w.capture.fd=-1;
    w.fi_enabled=1;
    const char *fi_disable=getenv("RG64_ZC_DISABLE_FI");
    if(fi_disable&&!strcmp(fi_disable,"1"))w.fi_enabled=0;
    const char *finish=getenv("RG64_ZC_FINISH_BEFORE_SWAP");w.finish_before_swap=finish&&!strcmp(finish,"1");
    w.profile=getenv("RG64_ZC_PROFILE")&&strcmp(getenv("RG64_ZC_PROFILE"),"0");
    w.trace=getenv("RG64_ZC_TRACE")&&strcmp(getenv("RG64_ZC_TRACE"),"0");
    if(c->magic!=RG64_ZC_MAGIC||c->version!=RG64_ZC_VERSION||!c->shared_bytes||
       c->shared_bytes>RG64_ZC_SPAN||c->end<RG64_ZC_BASE+c->shared_bytes||
       c->end>RG64_ZC_BASE+RG64_ZC_SPAN)goto done;
    gx_ram_end=c->end;gx_hr_max=gx_hr_max_opt=320;gx_hr_fixo=1;gx_fast=0;gx_brilho=0;gx_pontilhado=0;
    gx_rdp_init();
    if(!setup(&w,!strcmp(argv[4],"--window")))goto done;
    zc_capture_init(&w.capture);
    w.control=c;
    const char *hud=getenv("RG64_ZC_OVERLAY");
    zc_overlay_init(&w.overlay,w.window&&w.region_h>0&&w.region_h<w.height&&hud&&!strcmp(hud,"1"));
    if(w.overlay.enabled)w.profile=1;
    fprintf(stderr,"zero-copy renderer: %s\n",rg64_gpu_name(w.r));
    rg64_zc_reply hello={.magic=RG64_ZC_MAGIC,.version=RG64_ZC_VERSION,.op=RG64_ZC_HELLO};
    if(!send_reply(sock,&w,&hello))goto done;
    ready=1;ok=1;uint32_t seq=0,vi_seen=0;
    while(!__atomic_load_n(&c->stop,__ATOMIC_ACQUIRE)){
        if(!events(&w)||!ui_pending(&w,c)||!fi_due(&w)){ok=0;break;}
        if(!vi_pending(&w,c,&vi_seen)){fprintf(stderr,"zero-copy VI presentation failed\n");ok=0;break;}
        struct pollfd p={.fd=sock,.events=POLLIN};int rc;
        do{rc=poll(&p,1,4);}while(rc<0&&errno==EINTR);
        if(rc==0)continue;
        if(rc<0){ok=0;break;}
        if(!(p.revents&POLLIN))break;
        rg64_zc_request q;ssize_t n;do{n=recv(sock,&q,sizeof q,MSG_TRUNC);}while(n<0&&errno==EINTR);
        if(n==0)break;
        if(n!=(ssize_t)sizeof q){ok=0;break;}
        rg64_zc_reply r={.magic=RG64_ZC_MAGIC,.version=RG64_ZC_VERSION,.sequence=q.sequence,.op=q.op};
        if(q.magic!=RG64_ZC_MAGIC||q.version!=RG64_ZC_VERSION||seq==UINT32_MAX||q.sequence!=seq+1)r.status=RG64_ZC_BAD_REQUEST;
        else{
            seq=q.sequence;int success=0;
            uint64_t started=w.profile?rg64_now_ns():0;
            switch(q.op){
            case RG64_ZC_TASK:
                if(!valid(q.address,8,c->end)||(q.address&7u))break;
                fi_snapshot(&w,ram,q.address,c->end);
                if(!fi_render(&w,mem,ram,c,&q,packets))break;
                if(!oot_gpu_live_begin_task())break;
                /* Preserve the actual RDP/TMEM state. The guest RAM is
                   already mapped; do not restore captures or clear it. */
                {
                    uint64_t decode=w.profile?rg64_now_ns():0;
                    gx_hr_pass_begin();
                    rc=gx_render(q.address,NULL);r.commands=gx.nCmd;
                    if(w.profile)rg64_timing_add(&w.decode_time,decode);
                    uint64_t flush=w.profile?rg64_now_ns():0;
                    success=!rc&&!gx.nBad&&oot_gpu_live_end_task();
                    if(w.profile){rg64_timing_add(&w.flush_time,flush);rg64_timing_add(&w.task_time,started);}
                    if(success){w.tasks++;fi_complete(&w);trace_event(&w,"task-complete",(uint32_t)(uintptr_t)gx.cimgRaw,0,0);}
                }
                break;
            case RG64_ZC_SYNC_COLOR:
                if(valid(q.address,q.bytes,c->end)){
                    success=oot_gpu_live_sync(q.address,q.bytes,r.colors,RG64_ZC_MAX_COLORS,&r.count);
                    if(success)w.color_syncs++;
                    if(w.profile)rg64_timing_add(&w.sync_time,started);
                }
                break;
            case RG64_ZC_INVALIDATE:
                success=valid(q.address,q.bytes,c->end)&&oot_gpu_live_invalidate(q.address,q.bytes);
                if(success)trace_event(&w,"invalidate",q.address,0,0);break;
            case RG64_ZC_DEPTH:
                if(q.x<320&&q.y<240&&valid(q.address,RG64_ZC_COLOR_BYTES,c->end)){
                    success=oot_gpu_live_depth(q.address,(int)q.x,(int)q.y,&r.value);
                    if(success)w.depth_queries++;
                    if(w.profile)rg64_timing_add(&w.depth_time,started);
                }
                break;
            case RG64_ZC_DEPTH_MANY:
                if(q.bytes&&q.bytes<=RG64_ZC_DEPTH_MAX&&valid(q.address,RG64_ZC_COLOR_BYTES,c->end)){
                    int xy[RG64_ZC_DEPTH_MAX][2];uint32_t words[RG64_ZC_DEPTH_MAX];
                    for(unsigned i=0;i<q.bytes;i++){
                        xy[i][0]=(int)__atomic_load_n(&c->depth_xy[i][0],__ATOMIC_ACQUIRE);
                        xy[i][1]=(int)__atomic_load_n(&c->depth_xy[i][1],__ATOMIC_ACQUIRE);
                    }
                    success=oot_gpu_live_depth_many(q.address,(const int (*)[2])xy,q.bytes,words);
                    if(success){
                        for(unsigned i=0;i<q.bytes;i++)__atomic_store_n(&c->depth_words[i],words[i],__ATOMIC_RELEASE);
                        r.value=q.bytes;w.depth_queries+=q.bytes;w.depth_batches++;
                    }
                    if(w.profile)rg64_timing_add(&w.depth_time,started);
                }
                break;
            case RG64_ZC_PRESENT:
                success=(!q.address||valid(q.address,RG64_ZC_COLOR_BYTES,c->end))&&present(&w,q.address,0);break;
            case RG64_ZC_STATS:success=1;break;
            default:r.status=RG64_ZC_BAD_REQUEST;break;
            }
            if(!success&&!r.status)r.status=RG64_ZC_RENDER_FAILED;
        }
        if(!send_reply(sock,&w,&r)||r.status){
            if(__atomic_load_n(&c->stop,__ATOMIC_ACQUIRE))break;
            fprintf(stderr,"zero-copy worker: failed op=%u seq=%u status=%u\n",q.op,q.sequence,r.status);ok=0;break;
        }
    }
done:
    if(!ok)__atomic_store_n(&c->failed,1,__ATOMIC_RELEASE);
    if(ready){
        rg64_stats stats={0};rg64_get_stats(w.r,&stats);
        fprintf(stderr,"zero-copy summary: tasks=%u presents=%u readbacks=%llu color_syncs=%u depth_queries=%u\n",
            w.tasks,w.presents,(unsigned long long)stats.readbacks,w.color_syncs,w.depth_queries);
    }
    if(ready){
        uint64_t bg[4],preview[2];oot_gpu_background_stats(bg);oot_gpu_preview_stats(preview);
        fprintf(stderr,"[zc-preview] draws=%llu exports=%llu vi_deferred_attempts=%llu vi_newer_than_request=%llu\n",
            (unsigned long long)preview[0],(unsigned long long)preview[1],
            (unsigned long long)w.vi_deferred,(unsigned long long)w.vi_newer);
        if(!ok||w.trace)trace_history(&w);
        fprintf(stderr,"[zc-resident] vi_notifications=%llu vi_coalesced=%llu vi_unchanged=%llu actual_swap_or_headless_present=%u bg_draws=%llu bg_uploads=%llu bg_cache_hits=%llu bg_resident=%llu depth_cache_hits=%llu\n",
            (unsigned long long)w.vi_notifications,(unsigned long long)w.vi_coalesced,
            (unsigned long long)w.vi_unchanged,w.presents,(unsigned long long)bg[0],
            (unsigned long long)bg[1],(unsigned long long)bg[2],(unsigned long long)bg[3],
            (unsigned long long)oot_gpu_depth_cache_hits());
        fprintf(stderr,"[zc-resident] explicit_gpu_copies=%llu depth_known_far_hits=%llu\n",
            (unsigned long long)oot_gpu_resident_copies(),(unsigned long long)oot_gpu_depth_far_hits());
        rg64_timing_log("worker","task",&w.task_time);rg64_timing_log("worker","interpret",&w.decode_time);
        rg64_timing_log("worker","flush",&w.flush_time);rg64_timing_log("worker","present",&w.present_time);
        rg64_timing_log("worker","swap",&w.swap_time);rg64_timing_log("worker","host_present_interval",&w.frame_time);rg64_timing_log("worker","depth",&w.depth_time);
        rg64_timing_log("worker","color_sync",&w.sync_time);
        fprintf(stderr,"[zc-fi-live] extra_swaps=%u dropped=%u menu_swaps=%u\n",w.fi_presents,w.fi_dropped,w.menu_swaps);
        fprintf(stderr,"[zc-depth] batch_requests=%u samples=%u\n",w.depth_batches,w.depth_queries);
        fprintf(stderr,"[zc-capture-summary] pairs=%u diagnostic_reads=%llu\n",w.capture.done,(unsigned long long)w.capture.reads);
    }
    cleanup(&w);munmap((void*)packets,2u*RG64_ZC_FI_STRIDE);munmap(c,RG64_ZC_CONTROL_BYTES);munmap(ram,RG64_ZC_SPAN);close(mem);close(sock);
    return ok?0:1;
}
