#include "rgds_display.h"
#include "rgds_layout.h"
#include "rgds_present_clock.h"
#include "rg64_oot_guest.h"
#include "rg64_oot_local.h"
#include "rg64_oot_native.h"
#include "rg64_oot_zc_wire.h"
#include "rgds_owner.h"
#include "rgds_menu_draw.h"
#include "rgds_menu.h"
#include "rgds_metrics.h"
#include <time.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

enum { TASK,SYNC,INVALIDATE,DEPTH,STATS,PRESENT };
typedef struct {
    int op;
    uintptr_t addr;
    uint32_t bytes,*commands,*words;
    unsigned count;
    const int (*xy)[2];
    rg64_oot_local_stats *stats;
} Request;
struct rg64_oot_local {
    rg64_oot_local_config config;
    RgdsOwner *owner;
    rg64_oot_native *native;
    RgdsDisplay display;
    int width,height;
    atomic_int fatal,stopping,quit;
    atomic_uint_least64_t vi;
    atomic_uint_least32_t ui;
    uint32_t vi_seen,pending_addr,last_addr,drawn_ui;
    int pending,last_valid,ui_valid;
    unsigned char *menu_pixels,*hud_pixels;
    RgdsMetrics metrics;
    uint64_t hud_ns,hud_tasks,hud_swaps,hud_reads,hud_previous;
    uint64_t hud_intervals[240];unsigned hud_count;
    double hud_p95,hud_max;
    uint64_t swaps,depth_queries,color_syncs,menu_redraws,menu_swaps;
    RgdsPresentClock clock;
    RgdsSwapWindow swap_window;
    RgdsSwapSample sample;
    int pace,sample_valid,hud_dirty;
    char error[512];
};
enum { MENU_W=512,MENU_H=384,HUD_W=432,HUD_H=128 };
#define NATIVE_VIEW (UINT32_C(1)<<31)
#define VIEW_PAGE(v) ((v)&3u)
#define VIEW_ROW(v) (((v)>>2)&7u)
#define VIEW_HUD(v) (((v)>>5)&1u)
_Static_assert((int)RGDS_CLOSED==(int)RG64_LOCAL_MENU_CLOSED &&
               (int)RGDS_MAIN==(int)RG64_LOCAL_MENU_MAIN &&
               (int)RGDS_CONTROLS==(int)RG64_LOCAL_MENU_CONTROLS &&
               (int)RGDS_CONFIRM_EXIT==(int)RG64_LOCAL_MENU_CONFIRM,"menu ABI pages");
static int menu_open(uint32_t v){
    return v&NATIVE_VIEW?VIEW_PAGE(v)!=RGDS_CLOSED:!!(v&RG64_ZC_UI_OPEN);
}
static int hud_on(uint32_t v){return !!((v&NATIVE_VIEW)&&VIEW_HUD(v));}
static uint64_t now_ns(void){
    struct timespec t;
    if(clock_gettime(CLOCK_MONOTONIC,&t))return 0;
    return (uint64_t)t.tv_sec*1000000000u+(uint64_t)t.tv_nsec;
}
static int error(rg64_oot_local *s,const char *msg){
    snprintf(s->error,sizeof s->error,"%s",msg);
    fprintf(stderr,"[rgds-local] %s\n",s->error);
    atomic_store(&s->fatal,1);return 0;
}
static int init(void *p){
    rg64_oot_local *s=p;rg64_oot_local_config *c=&s->config;
    s->width=(int)c->width;s->height=(int)c->height;
    const char *pace=getenv("RGDS_NATIVE_PACE");
    s->pace=c->window&&!c->swap_interval&&pace&&!strcmp(pace,"1");
    if(c->window&&(!rgds_display_open(&s->display,"RGDS64 native",s->width,s->height,c->swap_interval)||
                   !rgds_display_size(&s->display,&s->width,&s->height)))return error(s,SDL_GetError());
    if(s->width<=0||s->height<=0||c->top_width>(unsigned)s->width||c->top_height>(unsigned)s->height)
        return error(s,"invalid actual drawable/top region");
    s->native=rg64_oot_native_open(c->guest_end,s->width,s->height,c->window,s->error,sizeof s->error);
    if(!s->native){fprintf(stderr,"[rgds-local] %s\n",s->error);atomic_store(&s->fatal,1);return 0;}
    return 1;
}
static int tick(void *p);
static int read_stats(rg64_oot_local *s,rg64_oot_local_stats *out){
    if(!out||!rg64_oot_native_stats(s->native,&out->gpu,&out->tasks,&out->submitted_presents))return 0;
    out->swaps=s->swaps;out->depth_queries=s->depth_queries;out->color_syncs=s->color_syncs;
    out->menu_redraws=s->menu_redraws;out->menu_swaps=s->menu_swaps;return 1;
}
static int dispatch(void *p,void *request){
    rg64_oot_local *s=p;Request *r=request;
    if(atomic_load(&s->fatal))return 0;
    int ok=0;
    switch(r->op){
    case TASK:
        ok=rg64_oot_native_task(s->native,r->addr,r->commands);
        if(ok&&r->stats)ok=read_stats(s,r->stats);
        break;
    case SYNC:
        ok=rg64_oot_native_sync(s->native,r->addr,r->bytes);
        if(ok)s->color_syncs++;
        break;
    case INVALIDATE:ok=rg64_oot_native_invalidate(s->native,r->addr,r->bytes);break;
    case DEPTH:
        ok=rg64_oot_native_depth(s->native,r->addr,r->xy,r->count,r->words);
        if(ok)s->depth_queries+=r->count;
        break;
    case STATS:ok=read_stats(s,r->stats);break;
    case PRESENT:
        if(!rg64_oot_local_vi(s,r->addr)||!tick(s))return 0;
        return !s->pending&&s->last_valid&&s->last_addr==r->addr;
    }
    return ok?1:error(s,"native graphics ownership request failed");
}
static void menu_rect(void *p,int x,int y,int w,int h,unsigned rgb){
    unsigned char *pixels=p;
    for(int j=y;j<y+h;j++)for(int i=x;i<x+w;i++){
        unsigned char *out=pixels+4*((MENU_H-1-j)*MENU_W+i);
        out[0]=(unsigned char)(rgb>>16);out[1]=(unsigned char)(rgb>>8);
        out[2]=(unsigned char)rgb;out[3]=255;
    }
}
static void hud_rect(void *p,int x,int y,int w,int h,unsigned rgb){
    unsigned char *pixels=p;
    for(int j=y;j<y+h;j++)for(int i=x;i<x+w;i++){
        unsigned char *out=pixels+4*((HUD_H-1-j)*HUD_W+i);
        out[0]=(unsigned char)(rgb>>16);out[1]=(unsigned char)(rgb>>8);out[2]=(unsigned char)rgb;out[3]=255;
    }
}
static const char *metric(char b[16],double v,const char *suffix){
    if(v<0)snprintf(b,16,"--");else snprintf(b,16,"%.0f%s",v,suffix);return b;
}
static int compare_ns(const void *a,const void *b){
    uint64_t x=*(const uint64_t*)a,y=*(const uint64_t*)b;return x<y?-1:x>y;
}
static void hud_reset(rg64_oot_local *s){
    s->hud_ns=s->hud_previous=0;s->hud_count=0;s->hud_p95=s->hud_max=-1;
    s->metrics=(RgdsMetrics){0};s->hud_dirty=1;
}
static void hud_swap(rg64_oot_local *s,uint64_t now){
    if(s->hud_previous&&now>s->hud_previous){
        uint64_t dt=now-s->hud_previous;
        if(s->hud_count<240)s->hud_intervals[s->hud_count++]=dt;
    }
    s->hud_previous=now;
}
static int draw_hud(rg64_oot_local *s,int rw,int rh){
    uint64_t now=now_ns();
    int dirty=!s->hud_pixels||!s->hud_ns||now-s->hud_ns>=1000000000u;
    if(!s->hud_pixels)s->hud_pixels=malloc(HUD_W*HUD_H*4u);
    if(!s->hud_pixels)return 0;
    if(dirty){
        rg64_oot_local_stats stats;if(!read_stats(s,&stats))return 0;
        RgdsMetricSample m;rgds_metrics_sample(&s->metrics,now,&m);
        double dt=s->hud_ns&&now>s->hud_ns?(now-s->hud_ns)/1e9:0;
        double fps=dt?(s->swaps-s->menu_swaps-s->hud_swaps)/dt:-1;
        double tasks=dt?(stats.tasks-s->hud_tasks)/dt:-1;
        double reads=dt?(stats.gpu.readbacks-s->hud_reads)/dt:-1;
        if(s->hud_count){
            qsort(s->hud_intervals,s->hud_count,sizeof(uint64_t),compare_ns);
            s->hud_p95=s->hud_intervals[(s->hud_count*95+99)/100-1]/1e6;
            s->hud_max=s->hud_intervals[s->hud_count-1]/1e6;
        }else s->hud_p95=s->hud_max=-1;
        char rows[6][80],a[16],b[16],c[16],d[16];
        snprintf(rows[0],80,"SWAP FPS %s/20  TASK/S %s",metric(a,fps,""),metric(b,tasks,""));
        snprintf(rows[1],80,"320X240  P95 %s MS  MAX %s",metric(a,s->hud_p95,""),metric(b,s->hud_max,""));
        snprintf(rows[2],80,"CPU %s  %s MHZ  %s C",metric(a,m.cpu,"%"),metric(b,m.cpu_mhz,""),metric(c,m.temp,""));
        snprintf(rows[3],80,"C0 %s C1 %s C2 %s C3 %s",metric(a,m.core[0],"%"),metric(b,m.core[1],"%"),metric(c,m.core[2],"%"),metric(d,m.core[3],"%"));
        snprintf(rows[4],80,"GPU%s %s  %s MHZ",m.gpu_source==2?" ENG":"",metric(a,m.gpu,"%"),metric(b,m.gpu_mhz,""));
        snprintf(rows[5],80,"RSS %s M  RAM %s  READ/S %s",metric(a,m.rss_mib,""),metric(b,m.ram,"%"),metric(c,reads,""));
        const char *labels[6];for(unsigned i=0;i<6;i++)labels[i]=rows[i];
        rgds_menu_metrics(hud_rect,s->hud_pixels,HUD_W,HUD_H,labels,6);
        s->hud_ns=now;s->hud_tasks=stats.tasks;s->hud_swaps=s->swaps-s->menu_swaps;
        s->hud_reads=stats.gpu.readbacks;s->hud_count=0;s->hud_dirty=0;
    }
    int w=rw*42/100;if(w<1)return 0;if(w>HUD_W)w=HUD_W;
    int h=w*HUD_H/HUD_W;if(h<1||h>rh)return 0;
    /* Keep the upper panel independent of the companion-panel menu. */
    return rg64_oot_native_hud(s->native,dirty?s->hud_pixels:NULL,HUD_W,HUD_H,
                               rw-w-4>=0?rw-w-4:0,4,h+4<=rh?w:0,h);
}
static int draw_menu(rg64_oot_local *s,uint32_t ui,int rw,int rh){
    int open=menu_open(ui),hud=hud_on(ui);
    if(!open)return !hud||draw_hud(s,rw,rh);
    int dirty=!s->ui_valid||ui!=s->drawn_ui;
    if(!s->menu_pixels){s->menu_pixels=malloc(MENU_W*MENU_H*4u);dirty=1;}
    if(!s->menu_pixels)return 0;
    if(dirty){
        menu_rect(s->menu_pixels,0,0,MENU_W,MENU_H,0x070b12);
        if(!(ui&NATIVE_VIEW)){
            const char *rows[]={"20 FPS (ORIGINAL)",
                ui&RG64_ZC_UI_CONFIRM?"A AGAIN TO QUIT":"EXIT GAME"};
            rgds_menu_draw(menu_rect,s->menu_pixels,MENU_W,MENU_H,"OCARINA OF TIME",rows,2,
                !!(ui&RG64_ZC_UI_EXIT_ROW),"D-PAD / A SELECT / B BACK");
        }else if(VIEW_PAGE(ui)==RGDS_MAIN){
            const char *rows[]={"RESUME","20 FPS (ORIGINAL)",hud?"HUD: ON":"HUD: OFF","CONTROLS","EXIT GAME"};
            rgds_menu_draw(menu_rect,s->menu_pixels,MENU_W,MENU_H,"OCARINA OF TIME",rows,RGDS_ROWS,
                VIEW_ROW(ui),"D-PAD / A SELECT / B BACK");
        }else if(VIEW_PAGE(ui)==RGDS_CONFIRM_EXIT){
            const char *rows[]={"NO / RETURN","YES / EXIT GAME"};
            rgds_menu_draw(menu_rect,s->menu_pixels,MENU_W,MENU_H,"EXIT GAME?",rows,2,VIEW_ROW(ui),"A CONFIRM / B BACK");
        }else if(VIEW_PAGE(ui)==RGDS_CONTROLS){
            const char *rows[]={"F + START: MENU","D-PAD: SELECT","A: CONFIRM","B: BACK","20 HZ ORIGINAL GAME LOGIC"};
            rgds_menu_draw(menu_rect,s->menu_pixels,MENU_W,MENU_H,"CONTROLS",rows,5,-1,"B BACK");

        }
    }
    RgdsRect region={0,0,rw,rh},fit;
    if(s->config.menu_bottom&&s->height>rh)region=(RgdsRect){0,rh,s->width,s->height-rh};
    else region=(RgdsRect){rw/10,rh/10,rw*4/5,rh*4/5};
    if(!rgds_layout_fit(region,MENU_W,MENU_H,&fit))return 0;
    return rg64_oot_native_overlay(s->native,dirty?s->menu_pixels:NULL,MENU_W,MENU_H,fit.x,fit.y,fit.w,fit.h);
}
static int tick(void *p){
    rg64_oot_local *s=p;
    if(atomic_load(&s->fatal))return 0;
    if(rgds_display_quit_requested(&s->display))atomic_store(&s->quit,1);
    uint64_t vi=atomic_load_explicit(&s->vi,memory_order_acquire);
    uint32_t seq=(uint32_t)(vi>>32);
    if(seq&&seq!=s->vi_seen){s->vi_seen=seq;s->pending_addr=(uint32_t)vi;s->pending=1;}
    uint32_t ui=atomic_load_explicit(&s->ui,memory_order_acquire);
    int ui_changed=ui!=s->drawn_ui;
    int open=menu_open(ui);
    if(ui_changed){s->clock=(RgdsPresentClock){0};s->swap_window=(RgdsSwapWindow){0};s->sample_valid=0;hud_reset(s);}
    int old_w=s->width,old_h=s->height;
    if(s->display.window&&!rgds_display_size(&s->display,&s->width,&s->height))return error(s,"invalid drawable");
    int resize=old_w!=s->width||old_h!=s->height;
    if(!s->pending&&!ui_changed&&!(resize&&s->last_valid))return 1;
    RgdsRect top,bottom,fit;
    if(!rgds_layout_panels(s->width,s->height,s->config.top_width,s->config.top_height,&top,&bottom)||
       !rgds_layout_fit(top,4,3,&fit))return error(s,"drawable resize outside top region");
    int rw=top.w,rh=top.h,w=fit.w,h=fit.h;
    /* VI is already paced by the game. Optional pacing only prevents
     * burst swaps with interval=0, never sleeps or changes the game clock.
     * Preview the next deadline and commit only a genuine presentation. */
    RgdsPresentClock candidate=s->clock;
    uint64_t now=now_ns();
    if(s->pace&&s->pending&&!open&&!ui_changed&&!resize){
        if(candidate.deadline&&now>candidate.deadline&&now-candidate.deadline>50000000u)
            candidate=(RgdsPresentClock){0};
        if(rgds_present_wait(&candidate,now,1000000000u,20))return 1;
    }
    uint32_t addr=s->pending?s->pending_addr:(s->last_valid?s->last_addr:0);
    int result=rg64_oot_native_present(s->native,addr,(rw-w)/2,(rh-h)/2,w,h,ui_changed||resize);
    if(!result)return error(s,"native VI presentation failed");
    if(result==RG64_NATIVE_DEFERRED){
        if(!ui_changed&&!resize)return 1;
        /* Menu changes must remain visible before the next valid VI frame. */
        addr=s->last_valid?s->last_addr:0;
        result=rg64_oot_native_present(s->native,addr,(rw-w)/2,(rh-h)/2,w,h,1);
        if(result==RG64_NATIVE_DEFERRED){
            addr=0;result=rg64_oot_native_present(s->native,0,(rw-w)/2,(rh-h)/2,w,h,1);
        }
        if(result!=RG64_NATIVE_PRESENTED)return error(s,"native menu fallback failed");
    }else s->pending=0;
    if(result==RG64_NATIVE_PRESENTED){
        if(!draw_menu(s,ui,rw,rh))return error(s,"native shared menu draw failed");
        int menu=open||ui_changed;
        if(menu)s->menu_redraws++;
        if(s->display.window){
            if(!rgds_display_swap(&s->display))return error(s,"SDL video error during native swap");
            s->swaps++;if(menu)s->menu_swaps++;
            else {
                s->clock=candidate;
                if(hud_on(ui))hud_swap(s,now_ns());
                if(rgds_swap_window_record(&s->swap_window,now_ns(),1000000000u,&s->sample)){
                    s->sample_valid=1;s->hud_dirty=1;
                }
            }
        }
        s->last_addr=addr;s->last_valid=1;
        s->drawn_ui=ui;s->ui_valid=open||hud_on(ui);
    }
    return 1;
}
static void close_owner(void *p){
    rg64_oot_local *s=p;
    if(s->native)rg64_oot_native_close(s->native);
    rgds_display_close(&s->display);
    free(s->menu_pixels);s->menu_pixels=NULL;
    free(s->hud_pixels);s->hud_pixels=NULL;
    s->native=NULL;
}
rg64_oot_local *rg64_oot_local_start(const rg64_oot_local_config *c,char *e,size_t n){
    if(!c||c->abi!=RG64_OOT_LOCAL_ABI||c->guest_end<=RG64_OOT_GUEST_BASE||
       c->guest_end>RG64_OOT_GUEST_BASE+RG64_OOT_GUEST_SPAN||!c->width||!c->height||
       c->width>8192||c->height>8192||c->window>1||c->swap_interval>1||c->menu_bottom>1||
       (!!c->top_width!=!!c->top_height)||c->top_width>8192||c->top_height>8192){
        if(e&&n)snprintf(e,n,"invalid local backend configuration");return NULL;
    }
    rg64_oot_local *s=calloc(1,sizeof *s);
    if(!s){if(e&&n)snprintf(e,n,"local backend allocation failed");return NULL;}
    s->config=*c;atomic_init(&s->vi,0);atomic_init(&s->ui,0);atomic_init(&s->fatal,0);
    atomic_init(&s->stopping,0);atomic_init(&s->quit,0);
    if(!atomic_is_lock_free(&s->vi)){
        if(e&&n)snprintf(e,n,"local VI requires lock-free 64-bit atomics");free(s);return NULL;
    }
    const RgdsOwnerOps ops={init,dispatch,tick,close_owner};
    s->owner=rgds_owner_start(&ops,s,4);
    if(!s->owner){
        if(e&&n)snprintf(e,n,"%s",s->error[0]?s->error:"owner startup failed");
        free(s);return NULL;
    }
    return s;
}
static int call(rg64_oot_local *s,Request *r){
    return s&&!atomic_load(&s->stopping)&&!atomic_load(&s->fatal)&&rgds_owner_call(s->owner,r);
}
int rg64_oot_local_task(rg64_oot_local *s,uintptr_t dl,uint32_t *commands){
    Request r={.op=TASK,.addr=dl,.commands=commands};return call(s,&r);
}
int rg64_oot_local_task_stats(rg64_oot_local *s,uintptr_t dl,uint32_t *commands,
                               rg64_oot_local_stats *out){
    if(!out)return 0;
    Request r={.op=TASK,.addr=dl,.commands=commands,.stats=out};return call(s,&r);
}
int rg64_oot_local_present(rg64_oot_local *s,uintptr_t addr){
    Request r={.op=PRESENT,.addr=addr};return call(s,&r);
}
int rg64_oot_local_sync(rg64_oot_local *s,uintptr_t addr,uint32_t bytes){
    Request r={.op=SYNC,.addr=addr,.bytes=bytes};return call(s,&r);
}
int rg64_oot_local_invalidate(rg64_oot_local *s,uintptr_t addr,uint32_t bytes){
    Request r={.op=INVALIDATE,.addr=addr,.bytes=bytes};return call(s,&r);
}
int rg64_oot_local_depth(rg64_oot_local *s,uintptr_t addr,const int xy[][2],unsigned count,uint32_t *words){
    Request r={.op=DEPTH,.addr=addr,.xy=xy,.count=count,.words=words};return call(s,&r);
}
int rg64_oot_local_vi(rg64_oot_local *s,uintptr_t addr){
    if(!s||atomic_load(&s->stopping)||atomic_load(&s->fatal)||
       (addr&&(addr<RG64_OOT_GUEST_BASE||addr>=s->config.guest_end||
        RG64_OOT_COLOR_BYTES>s->config.guest_end-addr)))return 0;
    uint_least64_t old=atomic_load_explicit(&s->vi,memory_order_relaxed),next;
    do{
        uint32_t seq=(uint32_t)(old>>32)+1;if(!seq)seq=1;
        next=((uint64_t)seq<<32)|(uint32_t)addr;
    }while(!atomic_compare_exchange_weak_explicit(&s->vi,&old,next,memory_order_release,memory_order_relaxed));
    rgds_owner_notify(s->owner);return 1;
}
int rg64_oot_local_ui(rg64_oot_local *s,uint32_t state){
    if(!s||atomic_load(&s->stopping)||atomic_load(&s->fatal)||
       (state&~(RG64_ZC_UI_OPEN|RG64_ZC_UI_EXIT_ROW|RG64_ZC_UI_CONFIRM))||
       ((state&RG64_ZC_UI_CONFIRM)&&!(state&RG64_ZC_UI_EXIT_ROW))||
       (state&&!(state&RG64_ZC_UI_OPEN)))return 0;
    atomic_store_explicit(&s->ui,state,memory_order_release);rgds_owner_notify(s->owner);return 1;
}
int rg64_oot_local_menu(rg64_oot_local *s,unsigned page,unsigned row,unsigned hud){
    if(!s||atomic_load(&s->stopping)||atomic_load(&s->fatal)||hud>1||
       page>RGDS_CONFIRM_EXIT||(page==RGDS_MAIN&&row>=RGDS_ROWS)||
       (page==RGDS_CONFIRM_EXIT&&row>=2)||row>=RGDS_ROWS)return 0;
    uint32_t view=NATIVE_VIEW|page|(row<<2)|(hud<<5);
    atomic_store_explicit(&s->ui,view,memory_order_release);
    rgds_owner_notify(s->owner);return 1;
}
int rg64_oot_local_get_stats(rg64_oot_local *s,rg64_oot_local_stats *out){
    if(!out)return 0;Request r={.op=STATS,.stats=out};return call(s,&r);
}
int rg64_oot_local_failed(rg64_oot_local *s){
    return !s||atomic_load(&s->fatal)||rgds_owner_failed(s->owner);
}
int rg64_oot_local_quit_requested(rg64_oot_local *s){return s&&atomic_load(&s->quit);}
void rg64_oot_local_stop(rg64_oot_local *s){
    if(s){atomic_store(&s->stopping,1);rgds_owner_stop(s->owner);}
}
void rg64_oot_local_destroy(rg64_oot_local *s){
    if(s){rg64_oot_local_stop(s);rgds_owner_destroy(s->owner);free(s);}
}
