#include "rgds_display.h"
#include "rgds_layout.h"
#include "rgds_present_clock.h"
#include "rgds_fi_clock.h"
#include "rg64_oot_guest.h"
#include "rg64_oot_local.h"
#include "rg64_oot_native.h"
#include "rg64_oot_zc_wire.h"
#include "rgds_owner.h"
#include "rgds_menu_draw.h"
#include "rgds_hud.h"
#include "rgds_menu.h"
#include "rg64_timing.h"
#ifdef RG64_HAVE_DOBRA
#include "dobra.h"
#include "dobra_profile.h"
#endif
#include <time.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

enum { TASK,SYNC,INVALIDATE,DEPTH,STATS,PRESENT };
typedef struct {
    uint64_t tasks,canonical,intermediate,drop_canonical,drop_intermediate,groups,late_canonical,superseded,no_batch;
    uint64_t intervals,interval_ns,max_ns;
} FrameMode;
static unsigned mode_index(unsigned fps){return fps==60?2u:fps==30?1u:0u;}
typedef struct {
    int op;
    uintptr_t addr;
    uint32_t bytes,*commands,*words;
    unsigned count;
    const int (*xy)[2];
    rg64_oot_local_stats *stats;
    unsigned fi_mode;
    const void *pose1,*pose2;
    size_t pose_bytes;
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
    atomic_uint_least64_t touch_action; /* one complete tap, tagged with displayed UI */
    uint32_t vi_seen,pending_addr,last_addr,drawn_ui;
    int pending,last_valid,ui_valid;
    unsigned char *menu_pixels,*hud_pixels;
    RgdsTelemetry *telemetry;
    RgdsTelemetrySample sensors;
    uint64_t hud_uploads;
    int telemetry_on,telemetry_tried;
    uint64_t swaps,depth_queries,color_syncs,menu_redraws,menu_swaps;
    RgdsPresentClock clock;
    RgdsSwapWindow swap_window;
    RgdsSwapSample sample;
    int pace,sample_valid,hud_dirty,visual_trace;
    unsigned visual_swaps;
    int profiling;
    uint64_t last_game_swap;
    rg64_timing operation[DEPTH+1],compose_time,swap_time,game_interval;
    char error[512];
    Rg64NativeFiBatch fi[3];
    uint64_t task_serial,fi_start,fi_dropped,fi_swaps,fi_draws;
    uint64_t fi_cancel_generation,fi_late,fi_no_batch;
    unsigned fi_slot,fi_active;
    int delivery,phase_lock,frame_log;
    uint64_t fi_anchor,phase_locked,phase_resync,vi_coalesced;
    FrameMode frame_mode[3];
    uint64_t mode_last_swap,window_canonical,window_intermediate,window_drop;
    unsigned window_target;
#ifdef RG64_HAVE_DOBRA
    DobraOutput dobra;
    int dobra_enabled;
    DobraProfile touch_profile;
    uint32_t touch_view,pressed_view;
    SDL_TouchID pressed_touch;
    SDL_FingerID pressed_finger;
    unsigned pressed_action;
    int touch_valid;
    uint64_t touch_accepted,touch_rejected;
#endif
};
enum { MENU_W=512,MENU_H=384 };
#define NATIVE_VIEW (UINT32_C(1)<<31)
#define VIEW_PAGE(v) ((v)&3u)
#define VIEW_ROW(v) (((v)>>2)&7u)
#define VIEW_HUD(v) (((v)>>5)&1u)
static unsigned view_fps(uint32_t v){return (v&NATIVE_VIEW)?(((v>>6)&3u)==2?60:((v>>6)&3u)==1?30:20):20;}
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
#ifdef RG64_HAVE_DOBRA
static uint64_t dobra_clock(void *user){(void)user;return now_ns();}
#endif
static int error(rg64_oot_local *s,const char *msg){
    snprintf(s->error,sizeof s->error,"%s",msg);
    fprintf(stderr,"[rgds-local] %s\n",s->error);
    atomic_store(&s->fatal,1);return 0;
}
static int init(void *p){
    rg64_oot_local *s=p;rg64_oot_local_config *c=&s->config;
    s->width=(int)c->width;s->height=(int)c->height;
    rgds_telemetry_empty(&s->sensors);
    const char *delivery=getenv("RGDS_NATIVE_FI_DELIVERY");
    s->delivery=!delivery||strcmp(delivery,"0");
    const char *phase=getenv("RGDS_NATIVE_FI_PHASE_LOCK"),*frame_log=getenv("RGDS_NATIVE_FRAME_LOG");
    s->phase_lock=s->delivery&&(!phase||strcmp(phase,"0"));
    s->frame_log=frame_log&&!strcmp(frame_log,"1");
    const char *pace=getenv("RGDS_NATIVE_PACE");
    s->pace=c->window&&!c->swap_interval&&pace&&!strcmp(pace,"1");
    const char *trace=getenv("RGDS_NATIVE_VISUAL_TRACE");
    s->visual_trace=trace&&!strcmp(trace,"1");
    const char *prof=getenv("RGDS_NATIVE_PROFILE");
    s->profiling=prof&&!strcmp(prof,"1");
#ifdef RG64_HAVE_DOBRA
    const char *dobra=getenv("RGDS_NATIVE_DOBRA");
    s->dobra_enabled=dobra&&!strcmp(dobra,"1");
    if(s->profiling)s->dobra.clock_ns=dobra_clock;
    if(s->dobra_enabled)fprintf(stderr,"[native-dobra] requested=1; stacked panels only\n");
#else
    const char *dobra=getenv("RGDS_NATIVE_DOBRA");
    if(dobra&&!strcmp(dobra,"1"))return error(s,"Dobra requested but not compiled");
#endif
    if(c->window&&(!rgds_display_open(&s->display,"RGDS64 native",s->width,s->height,c->swap_interval)||
                   !rgds_display_size(&s->display,&s->width,&s->height)))return error(s,SDL_GetError());
    if(s->width<=0||s->height<=0||c->top_width>(unsigned)s->width||c->top_height>(unsigned)s->height)
        return error(s,"invalid actual drawable/top region");
    s->native=rg64_oot_native_open(c->guest_end,s->width,s->height,c->window,s->error,sizeof s->error);
    if(!s->native){fprintf(stderr,"[rgds-local] %s\n",s->error);atomic_store(&s->fatal,1);return 0;}
    return 1;
}
static int tick(void *p);
static FrameMode *active_mode(rg64_oot_local *s){return &s->frame_mode[mode_index(s->fi[s->fi_slot].mode)];}
static void drop_fi(rg64_oot_local *s,unsigned mask){
    FrameMode *m=active_mode(s);
    for(unsigned i=0;i<3;i++)if(mask&(1u<<i)){
        s->fi_dropped++;
        if(i==2)m->drop_canonical++;else m->drop_intermediate++;
    }
}
static void cancel_fi(rg64_oot_local *s){
    if(s->fi_active)drop_fi(s,s->fi_active);
    s->fi_active=0;rg64_oot_native_fi_cancel(s->native);
}
static int read_stats(rg64_oot_local *s,rg64_oot_local_stats *out){
    if(!out||!rg64_oot_native_stats(s->native,&out->gpu,&out->tasks,&out->submitted_presents))return 0;
    out->swaps=s->swaps;out->depth_queries=s->depth_queries;out->color_syncs=s->color_syncs;
    out->menu_redraws=s->menu_redraws;out->menu_swaps=s->menu_swaps;return 1;
}
static int dispatch(void *p,void *request){
    rg64_oot_local *s=p;Request *r=request;
    if(atomic_load(&s->fatal))return 0;
    uint64_t started=s->profiling&&r->op>=TASK&&r->op<=DEPTH?rg64_now_ns():0;
    int ok=0;
    switch(r->op){
    case TASK:{
        /* Let due resident subframes submit before a new synchronous task
         * occupies the graphics owner. Never wait for a future deadline. */
        uint32_t latest=(uint32_t)(atomic_load_explicit(&s->vi,memory_order_acquire)>>32);
        if((s->fi_active||(s->delivery&&(s->pending||latest!=s->vi_seen)))&&!tick(s))return 0;
        unsigned slot=(unsigned)((s->task_serial+1)%3u);
        if(s->fi_active&&s->fi_slot==slot)cancel_fi(s);
        Rg64NativeFiBatch *b=&s->fi[slot];b->mask=0;
        uint32_t ui=atomic_load_explicit(&s->ui,memory_order_acquire);
        if(r->fi_mode>20&&!menu_open(ui)&&view_fps(ui)==r->fi_mode)
            ok=rg64_oot_native_task_fi(s->native,r->addr,r->commands,r->fi_mode,r->pose1,r->pose2,r->pose_bytes,b);
        else ok=rg64_oot_native_task(s->native,r->addr,r->commands);
        if(ok){s->task_serial++;if(!menu_open(ui))s->frame_mode[mode_index(view_fps(ui))].tasks++;
            if(r->stats)ok=read_stats(s,r->stats);}
        break;}
    case SYNC:
        ok=rg64_oot_native_sync(s->native,r->addr,r->bytes);
        if(ok)s->color_syncs++;
        break;
    case INVALIDATE:
        if(s->fi_active&&r->bytes&&r->addr<(uint64_t)s->fi[s->fi_slot].addr+RG64_OOT_COLOR_BYTES&&
           (uint64_t)r->addr+r->bytes>s->fi[s->fi_slot].addr)cancel_fi(s);
        ok=rg64_oot_native_invalidate(s->native,r->addr,r->bytes);break;
    case DEPTH:
        ok=rg64_oot_native_depth(s->native,r->addr,r->xy,r->count,r->words);
        if(ok)s->depth_queries+=r->count;
        break;
    case STATS:ok=read_stats(s,r->stats);break;
    case PRESENT:
        if(!rg64_oot_local_vi(s,r->addr)||!tick(s))return 0;
        return !s->pending&&s->last_valid&&s->last_addr==r->addr;
    }
    if(ok&&started)rg64_timing_add(&s->operation[r->op],started);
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
        unsigned char *out=pixels+4*((RGDS_HUD_H-1-j)*RGDS_HUD_W+i);
        out[0]=(unsigned char)(rgb>>16);out[1]=(unsigned char)(rgb>>8);out[2]=(unsigned char)rgb;out[3]=255;
    }
}
static void hud_enable(rg64_oot_local *s,int enabled){
    if(enabled==s->telemetry_on)return;
    s->telemetry_on=enabled;rgds_telemetry_empty(&s->sensors);s->hud_dirty=1;
    if(enabled&&!s->telemetry&&!s->telemetry_tried){
        s->telemetry_tried=1;
        const char *p=getenv("RGDS_NATIVE_PANFROST_PROFILE"),*l=getenv("RGDS_NATIVE_HUD_LOG");
        s->telemetry=rgds_telemetry_start(p&&!strcmp(p,"1"),l&&!strcmp(l,"1"));
        if(!s->telemetry)fprintf(stderr,"[native-hud] sampler unavailable; sensors N/A\n");
    }else rgds_telemetry_enable(s->telemetry,enabled);
}
static int prepare_menu(rg64_oot_local *s,uint32_t ui,const void **pixels){
    int open=menu_open(ui),hud=hud_on(ui);
    *pixels=NULL;
    if(!open&&!hud)return 1;
    int dirty=!s->ui_valid||ui!=s->drawn_ui||(!open&&s->hud_dirty);
    if(!open){
        if(!s->hud_pixels){s->hud_pixels=malloc(RGDS_HUD_W*RGDS_HUD_H*4u);dirty=1;}
        if(!s->hud_pixels)return 0;
        if(dirty){
            (void)rgds_telemetry_get(s->telemetry,&s->sensors);
            uint64_t now=now_ns();
            if(s->sensors.ns&&now>s->sensors.ns&&now-s->sensors.ns>3000000000ull)
                rgds_telemetry_empty(&s->sensors);
            rgds_hud_draw(hud_rect,s->hud_pixels,&s->sensors,s->sample_valid?s->sample.swaps_per_second:-1,view_fps(ui));
            s->hud_dirty=0;s->hud_uploads++;*pixels=s->hud_pixels;
        }
        return 1;
    }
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
            const char *fps=view_fps(ui)==60?"60 FPS (EXPERIMENTAL)":view_fps(ui)==30?"30 FPS (INTERPOLATED)":"20 FPS (ORIGINAL)";
            const char *rows[]={"RESUME",fps,hud?"HUD: ON":"HUD: OFF","CONTROLS","EXIT GAME"};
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
    *pixels=dirty?s->menu_pixels:NULL;
    return 1;
}
static int draw_menu(rg64_oot_local *s,uint32_t ui,int rw,int rh){
    int open=menu_open(ui),hud=hud_on(ui);
    if(!open&&!hud)return 1;
    const void *pixels=NULL;
    if(!prepare_menu(s,ui,&pixels))return 0;
    RgdsRect region={0,0,rw,rh},fit;
    if(s->config.menu_bottom&&s->height>rh)region=(RgdsRect){0,rh,s->width,s->height-rh};
    else if(open)region=(RgdsRect){rw/10,rh/10,rw*4/5,rh*4/5};
    else region=(RgdsRect){0,0,rw/2,rh/2};
    int sw=open?MENU_W:RGDS_HUD_W,sh=open?MENU_H:RGDS_HUD_H;
    if(!rgds_layout_fit(region,sw,sh,&fit))return 0;
    return rg64_oot_native_overlay(s->native,pixels,sw,sh,fit.x,fit.y,fit.w,fit.h);
}
/* One synchronous compose/submit transaction on the owner. Dobra is
 * responsible for layout and ordering, not VI selection or the FI clock. */
typedef struct {
    rg64_oot_local *s;
    int rw,rh,menu,overlay_w,overlay_h;
    const void *pixels;
    uint64_t compose_start,swap_start,done;
} Compose;
static int submit_composed(void *user){
    Compose *c=user;rg64_oot_local *s=c->s;
    if(s->profiling)rg64_timing_add(&s->compose_time,c->compose_start);
    if(!s->display.window)return 1; /* headless composition, not a host swap */
    if(!rg64_oot_native_before_swap(s->native,c->rw,c->rh,s->vi_seen,c->menu,now_ns()))return 0;
    c->swap_start=(s->visual_trace||s->profiling)?now_ns():0;
    if(!rgds_display_swap(&s->display))return 0;
    c->done=now_ns();return 1;
}
#ifdef RG64_HAVE_DOBRA
/* IDs 1/2 are private callback tokens, not GL texture names or guest
 * addresses. Prepared resident image and cached menu are borrowed only
 * during this transaction, with no owner request in between. */
static int dobra_draw(void *user,const DobraLayer *layer,DobraRect d,int clear){
    Compose *c=user;
    if(clear&&layer->image==1)
        return rg64_oot_native_draw_prepared(c->s->native,d.x,d.y,d.w,d.h);
    if(!clear&&layer->image==2)
        return rg64_oot_native_overlay(c->s->native,c->pixels,c->overlay_w,c->overlay_h,d.x,d.y,d.w,d.h);
    return 0;
}
static int dobra_compose(Compose *c,uint32_t ui){
    static const DobraBackend backend={dobra_draw,submit_composed};
    int open=menu_open(ui);
    c->overlay_w=open?MENU_W:RGDS_HUD_W;c->overlay_h=open?MENU_H:RGDS_HUD_H;
    const DobraLayer upper={1,4,3,0},lower={2,c->overlay_w,c->overlay_h,0};
    int show=open||hud_on(ui);
    if(show&&!prepare_menu(c->s,ui,&c->pixels))return 0;
    DobraResult result=dobra_present(&c->s->dobra,c->s->width,c->s->height,c->rw,c->rh,
        &upper,show?&lower:NULL,&backend,c);
    if(result!=DOBRA_OK)fprintf(stderr,"[native-dobra] failed result=%d\n",(int)result);
    if(result==DOBRA_OK){
        DobraProfile profile=dobra_profile_rgds_plus_0536();
        if(!dobra_profile_matches(&profile,c->s->width,c->s->height)||
           profile.top_width!=c->rw||profile.top_height!=c->rh)
            profile=(DobraProfile){c->s->width,c->s->height,c->rw,c->rh,DOBRA_TOUCH_STACK,0};
        const char *space=getenv("RGDS_NATIVE_TOUCH_SPACE");
        if(space&&!strcmp(space,"lower"))profile.touch_space=DOBRA_TOUCH_LOWER;
        c->s->touch_profile=profile;
        c->s->touch_view=ui;
        c->s->touch_valid=dobra_profile_valid(&profile)&&!!(ui&NATIVE_VIEW);
    }
    return result==DOBRA_OK;
}
/* Coordinates are mapped from the last accepted composition, never from a
 * guessed physical window size. Blank lower panel can open the native menu;
 * HUD is not a second gameplay input surface. Only a complete tap activates. */
static unsigned touch_hit(rg64_oot_local *s,float u,float v){
    const DobraLayer upper={1,4,3,0},lower={2,MENU_W,MENU_H,0};
    int x,y;
    if(!s->touch_valid||!dobra_profile_touch(&s->touch_profile,&upper,&lower,u,v,MENU_W,MENU_H,&x,&y))return 0;
    unsigned page=VIEW_PAGE(s->touch_view);
    if(page==RGDS_CLOSED)return RG64_LOCAL_TOUCH_OPEN;
    int rows=page==RGDS_MAIN?RGDS_ROWS:page==RGDS_CONFIRM_EXIT?2:5;
    int hit=rgds_menu_hit(MENU_W,MENU_H,rows,VIEW_ROW(s->touch_view),x,y);
    if(hit==-2)return RG64_LOCAL_TOUCH_BACK;
    if(hit<0||page==RGDS_CONTROLS)return 0;
    return RG64_LOCAL_TOUCH_ROW0+(unsigned)hit;
}
static void touch_event(rg64_oot_local *s,const SDL_TouchFingerEvent *e){
    unsigned hit=touch_hit(s,e->x,e->y);
    if(e->type==SDL_FINGERDOWN){
        if(s->pressed_action)return; /* one finger at a time */
        s->pressed_action=hit;s->pressed_view=s->touch_view;
        s->pressed_touch=e->touchId;s->pressed_finger=e->fingerId;
        if(!hit)s->touch_rejected++;
        return;
    }
    if(!s->pressed_action||e->touchId!=s->pressed_touch||e->fingerId!=s->pressed_finger)return;
    if(hit!=s->pressed_action||s->pressed_view!=s->touch_view){
        s->pressed_action=0;s->touch_rejected++;return;
    }
    if(e->type==SDL_FINGERUP){
        uint64_t expected=0,value=((uint64_t)s->pressed_view<<32)|hit;
        if(atomic_compare_exchange_strong(&s->touch_action,&expected,value))s->touch_accepted++;
        else s->touch_rejected++;
        s->pressed_action=0;
    }
}
#endif
static void poll_events(rg64_oot_local *s){
    if(!s->display.window)return;
    SDL_Event e;
    while(SDL_PollEvent(&e)){
        if(e.type==SDL_QUIT||(e.type==SDL_WINDOWEVENT&&e.window.event==SDL_WINDOWEVENT_CLOSE&&
           e.window.windowID==SDL_GetWindowID(s->display.window)))atomic_store(&s->quit,1);
#ifdef RG64_HAVE_DOBRA
        if(e.type==SDL_WINDOWEVENT&&e.window.event==SDL_WINDOWEVENT_FOCUS_LOST)s->pressed_action=0;
        if(e.type==SDL_FINGERDOWN||e.type==SDL_FINGERMOTION||e.type==SDL_FINGERUP)touch_event(s,&e.tfinger);
#endif
    }
}
static int tick(void *p){
    rg64_oot_local *s=p;
    if(atomic_load(&s->fatal))return 0;
    poll_events(s);
    uint64_t vi=atomic_load_explicit(&s->vi,memory_order_acquire);
    uint32_t seq=(uint32_t)(vi>>32);
    if(seq&&seq!=s->vi_seen){
        if(s->vi_seen){uint32_t delta=seq-s->vi_seen;if(delta>1&&delta<0x80000000u)s->vi_coalesced+=delta-1;}
        s->vi_seen=seq;s->pending_addr=(uint32_t)vi;s->pending=1;
    }
    uint32_t ui=atomic_load_explicit(&s->ui,memory_order_acquire);
    int ui_changed=ui!=s->drawn_ui;
    int open=menu_open(ui);
    if(ui_changed){
        hud_enable(s,!open&&hud_on(ui)&&s->display.window!=NULL);
#ifdef RG64_HAVE_DOBRA
        s->pressed_action=0;
#endif
        cancel_fi(s);for(unsigned i=0;i<3;i++)s->fi[i].mask=0;
        s->clock=(RgdsPresentClock){0};s->swap_window=(RgdsSwapWindow){0};s->sample_valid=0;s->hud_dirty=1;s->last_game_swap=0;
        s->mode_last_swap=0;s->window_target=0;s->fi_anchor=0;
    }
    int old_w=s->width,old_h=s->height;
    if(s->display.window&&!rgds_display_size(&s->display,&s->width,&s->height))return error(s,"invalid drawable");
    int resize=old_w!=s->width||old_h!=s->height;
    if(resize){cancel_fi(s);s->fi_anchor=0;
#ifdef RG64_HAVE_DOBRA
        s->touch_valid=0;s->pressed_action=0;
#endif
    }
    if(!s->pending&&!s->fi_active&&!ui_changed&&!(resize&&s->last_valid))return 1;
    RgdsRect top,bottom,fit;
    if(!rgds_layout_panels(s->width,s->height,s->config.top_width,s->config.top_height,&top,&bottom)||
       !rgds_layout_fit(top,4,3,&fit))return error(s,"drawable resize outside top region");
    int rw=top.w,rh=top.h,w=fit.w,h=fit.h;
    /* VI is already paced by the game. Optional pacing only prevents
     * burst swaps with interval=0, never sleeps or changes the game clock.
     * Preview the next deadline and commit only a genuine presentation. */
    RgdsPresentClock candidate=s->clock;
    uint64_t now=now_ns();
    if(s->pace&&view_fps(ui)==20&&s->pending&&!open&&!ui_changed&&!resize){
        if(candidate.deadline&&now>candidate.deadline&&now-candidate.deadline>50000000u)
            candidate=(RgdsPresentClock){0};
        if(rgds_present_wait(&candidate,now,1000000000u,20))return 1;
    }
    int fi_index=-1,force=ui_changed||resize;
    uint32_t addr=s->pending?s->pending_addr:(s->last_valid?s->last_addr:0);
    if(!open&&!ui_changed&&!resize&&view_fps(ui)>20){
        if(s->pending){
            /* Duplicate VI publications must not cancel subframes. */
            if(s->fi_active&&rg64_oot_native_fi_matches(s->native,addr,&s->fi[s->fi_slot])){
                s->pending=0;
            }else{
                if(s->fi_active)active_mode(s)->superseded++;
                cancel_fi(s);
                for(unsigned i=0;i<3;i++){
                    Rg64NativeFiBatch *b=&s->fi[i];
                    if(b->mode==view_fps(ui)&&rg64_oot_native_fi_select(s->native,addr,b)){
                        s->fi_slot=i;s->fi_active=b->mask;
                        uint64_t start=s->phase_lock?rgds_fi_anchor(s->fi_anchor,now):now;
                        if(s->fi_anchor&&start!=now)s->phase_locked++;
                        else s->phase_resync++;
                        s->fi_anchor=s->fi_start=start;
                        s->pending=0;active_mode(s)->groups++;break;
                    }
                }
                if(!s->fi_active){s->fi_anchor=0;s->fi_no_batch++;s->frame_mode[mode_index(view_fps(ui))].no_batch++;}
            }
        }
        if(s->fi_active){
            Rg64NativeFiBatch *b=&s->fi[s->fi_slot];addr=b->addr;
            int current=rg64_oot_native_fi_matches(s->native,addr,b);
            int selected=s->delivery?rg64_oot_native_fi_selected(s->native,b):current;
            if(!selected){s->fi_cancel_generation++;s->fi_anchor=0;cancel_fi(s);if(!current)return 1;force=1;}
            else{
                uint64_t age=now>=s->fi_start?now-s->fi_start:0;
                fi_index=rgds_fi_due_at(s->fi_active,s->fi_start,now,s->delivery);
                if(fi_index==-2){
                    s->fi_late++;s->fi_anchor=0;cancel_fi(s);
                    /* 30 B has no canonical snapshot by design. Only use
                     * the live framebuffer if the original VI still matches. */
                    if(!current)return 1;
                    force=1;fi_index=-1;
                }else if(fi_index<0)return 1;
                else{
                    if(age>=50000000u&&fi_index==2){s->fi_late++;s->fi_anchor=0;active_mode(s)->late_canonical++;}
                    drop_fi(s,s->fi_active&((1u<<(unsigned)fi_index)-1u));
                    s->fi_active&=~((2u<<(unsigned)fi_index)-1u);
                }
            }
        }else if(!s->pending&&!force)return 1;
    }
    int use_dobra=0;
#ifdef RG64_HAVE_DOBRA
    use_dobra=s->dobra_enabled&&s->config.menu_bottom&&bottom.h>0;
#endif
    uint64_t compose_start=(s->profiling||s->delivery)?now_ns():0;
    int result;
    if(use_dobra)result=fi_index>=0?(s->delivery?rg64_oot_native_prepare_selected_fi(s->native,&s->fi[s->fi_slot],(unsigned)fi_index):rg64_oot_native_prepare_fi(s->native,&s->fi[s->fi_slot],(unsigned)fi_index)):
        rg64_oot_native_prepare_present(s->native,addr,force);
    else result=fi_index>=0?(s->delivery?rg64_oot_native_present_selected_fi(s->native,&s->fi[s->fi_slot],(unsigned)fi_index,
        (rw-w)/2,(rh-h)/2,w,h):rg64_oot_native_present_fi(s->native,&s->fi[s->fi_slot],(unsigned)fi_index,
        (rw-w)/2,(rh-h)/2,w,h)):rg64_oot_native_present(s->native,addr,(rw-w)/2,(rh-h)/2,w,h,force);
    if(!result)return error(s,"native VI presentation failed");
    if(result==RG64_NATIVE_DEFERRED){
        if(!ui_changed&&!resize)return 1;
        /* Menu changes must remain visible before the next valid VI frame. */
        addr=s->last_valid?s->last_addr:0;
        result=use_dobra?rg64_oot_native_prepare_present(s->native,addr,1):
            rg64_oot_native_present(s->native,addr,(rw-w)/2,(rh-h)/2,w,h,1);
        if(result==RG64_NATIVE_DEFERRED){
            addr=0;result=use_dobra?rg64_oot_native_prepare_present(s->native,0,1):
                rg64_oot_native_present(s->native,0,(rw-w)/2,(rh-h)/2,w,h,1);
        }
        if(result!=RG64_NATIVE_PRESENTED)return error(s,"native menu fallback failed");
    }else s->pending=0;
    if(result==RG64_NATIVE_PRESENTED){
        int menu=open||ui_changed;
        Compose composed={.s=s,.rw=rw,.rh=rh,.menu=menu,.compose_start=compose_start};
#ifdef RG64_HAVE_DOBRA
        if(use_dobra){
            if(!dobra_compose(&composed,ui))return error(s,"Dobra compose/submit failed");
        }else
#endif
        {
            
#ifdef RG64_HAVE_DOBRA
            s->touch_valid=0;s->pressed_action=0;
#endif
            if(!draw_menu(s,ui,rw,rh))return error(s,"native shared menu draw failed");
            if(!submit_composed(&composed))return error(s,"native compose/submit failed");
        }
        if(menu)s->menu_redraws++;
        if(fi_index>=0&&fi_index<2)s->fi_draws++;
        if(s->display.window){
            uint64_t swap_start=composed.swap_start,done=composed.done;
            s->swaps++;if(menu)s->menu_swaps++;
            if(s->delivery&&!menu&&done>=compose_start)rg64_oot_native_fi_present_cost(s->native,(done-compose_start)/1e6);
            if(fi_index>=0&&fi_index<2)s->fi_swaps++;
            if(s->profiling){
                rg64_timing_add(&s->swap_time,swap_start);
                if(!menu){
                    if(s->last_game_swap)rg64_timing_add(&s->game_interval,s->last_game_swap);
                    s->last_game_swap=done;
                }else s->last_game_swap=0;
            }
            if(s->visual_trace&&s->visual_swaps<16384){
                fprintf(stderr,"[native-swap] ns=%llu vi=%u swap=%llu addr=%08x host_ms=%.3f menu=%d fi=%d\n",
                    (unsigned long long)now_ns(),s->vi_seen,(unsigned long long)s->swaps,
                    addr,(now_ns()-swap_start)/1e6,menu,fi_index>=0&&fi_index<2);
                s->visual_swaps++;
            }
            /* A trace is an observer, not a scheduler. Menu redraws
             * must never commit the gameplay clock or enter its sample. */
            if(!menu) {
                s->clock=candidate;
                unsigned fps=view_fps(ui);FrameMode *m=&s->frame_mode[mode_index(fps)];
                if(fi_index>=0&&fi_index<2)m->intermediate++;else m->canonical++;
                if(s->mode_last_swap&&done>s->mode_last_swap){
                    uint64_t interval=done-s->mode_last_swap;
                    m->intervals++;m->interval_ns+=interval;
                    if(interval>m->max_ns)m->max_ns=interval;
                }
                s->mode_last_swap=done;
                if(s->window_target!=fps){
                    s->window_target=fps;s->window_canonical=m->canonical;
                    s->window_intermediate=m->intermediate;
                    s->window_drop=m->drop_canonical+m->drop_intermediate;
                }
                if(rgds_swap_window_record(&s->swap_window,done,1000000000u,&s->sample)){
                    s->sample_valid=1;s->hud_dirty=1;
                    if(s->profiling||s->frame_log)fprintf(stderr,"[native-frame-window] target=%u host_fps=%.2f canonical=%llu interpolated=%llu dropped=%llu max_ms=%.2f\n",
                        fps,s->sample.swaps_per_second,(unsigned long long)(m->canonical-s->window_canonical),
                        (unsigned long long)(m->intermediate-s->window_intermediate),
                        (unsigned long long)(m->drop_canonical+m->drop_intermediate-s->window_drop),s->sample.max_interval_ms);
                    s->window_canonical=m->canonical;s->window_intermediate=m->intermediate;s->window_drop=m->drop_canonical+m->drop_intermediate;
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
    if(s->native)cancel_fi(s);
    static const unsigned modes[]={20,30,60};
    for(unsigned i=0;i<3;i++){
        const FrameMode *m=&s->frame_mode[i];
        if(!m->tasks&&!m->canonical&&!m->intermediate)continue;
        fprintf(stderr,"[native-frame-mode] target=%u tasks=%llu canonical_swaps=%llu intermediate_swaps=%llu dropped_canonical=%llu dropped_intermediate=%llu groups=%llu late_canonical=%llu superseded=%llu no_batch=%llu host_fps=%.2f max_ms=%.2f\n",
            modes[i],(unsigned long long)m->tasks,(unsigned long long)m->canonical,(unsigned long long)m->intermediate,
            (unsigned long long)m->drop_canonical,(unsigned long long)m->drop_intermediate,(unsigned long long)m->groups,
            (unsigned long long)m->late_canonical,(unsigned long long)m->superseded,(unsigned long long)m->no_batch,
            m->interval_ns?1e9*(double)m->intervals/m->interval_ns:-1.0,m->max_ns/1e6);
    }
    if(s->profiling){
        static const char *const names[]={"task","color_sync","invalidate","depth"};
        fprintf(stderr,"[native-profile] swaps=%llu game_swaps=%llu menu_swaps=%llu depth_queries=%llu color_syncs=%llu\n",
                (unsigned long long)s->swaps,(unsigned long long)(s->swaps-s->menu_swaps),
                (unsigned long long)s->menu_swaps,(unsigned long long)s->depth_queries,
                (unsigned long long)s->color_syncs);
        for(unsigned i=0;i<=DEPTH;i++)rg64_timing_log("native",names[i],&s->operation[i]);
        rg64_timing_log("native","compose",&s->compose_time);
        rg64_timing_log("native","swap",&s->swap_time);
        rg64_timing_log("native","host_game_interval",&s->game_interval);
    }
    if(s->task_serial)fprintf(stderr,"[native-fi-phase] locked=%llu resync=%llu coalesced_vi_notifications=%llu phase_lock=%d\n",
        (unsigned long long)s->phase_locked,(unsigned long long)s->phase_resync,(unsigned long long)s->vi_coalesced,s->phase_lock);
    if(s->task_serial)fprintf(stderr,"[native-fi-schedule] canonical_tasks=%llu intermediate_swaps=%llu dropped=%llu host_swaps=%llu menu_swaps=%llu intermediate_draws=%llu generation_cancels=%llu late_groups=%llu no_batch=%llu\n",
        (unsigned long long)s->task_serial,(unsigned long long)s->fi_swaps,
        (unsigned long long)s->fi_dropped,(unsigned long long)s->swaps,(unsigned long long)s->menu_swaps,
        (unsigned long long)s->fi_draws,(unsigned long long)s->fi_cancel_generation,
        (unsigned long long)s->fi_late,(unsigned long long)s->fi_no_batch);
#ifdef RG64_HAVE_DOBRA
    if(s->dobra_enabled)fprintf(stderr,"[native-touch] accepted=%llu rejected=%llu\n",(unsigned long long)s->touch_accepted,(unsigned long long)s->touch_rejected);
    if(s->dobra_enabled)fprintf(stderr,"[native-dobra] submitted=%llu bad=%llu compose_failed=%llu swap_failed=%llu blocked=%llu last_draw_ns=%llu last_swap_ns=%llu\n",
        (unsigned long long)s->dobra.submitted,(unsigned long long)s->dobra.metrics.results[DOBRA_BAD_FRAME],
        (unsigned long long)s->dobra.metrics.results[DOBRA_COMPOSE_FAILED],(unsigned long long)s->dobra.metrics.results[DOBRA_SWAP_FAILED],
        (unsigned long long)s->dobra.metrics.results[DOBRA_OUTPUT_BLOCKED],(unsigned long long)s->dobra.metrics.last_draw_ns,
        (unsigned long long)s->dobra.metrics.last_swap_ns);
#endif
    rgds_telemetry_stop(s->telemetry);s->telemetry=NULL;
    if(s->hud_uploads)fprintf(stderr,"[native-hud] uploads=%llu bytes_per_upload=%u\n",(unsigned long long)s->hud_uploads,RGDS_HUD_W*RGDS_HUD_H*4u);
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
    atomic_init(&s->stopping,0);atomic_init(&s->quit,0);atomic_init(&s->touch_action,0);
    if(!atomic_is_lock_free(&s->vi)){
        if(e&&n)snprintf(e,n,"local VI requires lock-free 64-bit atomics");free(s);return NULL;
    }
    const RgdsOwnerOps ops={init,dispatch,tick,close_owner};
    s->owner=rgds_owner_start(&ops,s,2);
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
int rg64_oot_local_task_fi(rg64_oot_local *s,uintptr_t dl,uint32_t *commands,unsigned fps,
                           const void *step1,const void *step2,size_t bytes){
    Request r={.op=TASK,.addr=dl,.commands=commands,.fi_mode=fps,.pose1=step1,.pose2=step2,.pose_bytes=bytes};
    return call(s,&r);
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
int rg64_oot_local_menu_fps(rg64_oot_local *s,unsigned page,unsigned row,unsigned hud,unsigned fps){
    if(!s||atomic_load(&s->stopping)||atomic_load(&s->fatal)||hud>1||(fps!=20&&fps!=30&&fps!=60)||
       page>RGDS_CONFIRM_EXIT||(page==RGDS_MAIN&&row>=RGDS_ROWS)||
       (page==RGDS_CONFIRM_EXIT&&row>=2)||row>=RGDS_ROWS)return 0;
    uint32_t view=NATIVE_VIEW|page|(row<<2)|(hud<<5)|((fps==60?2u:fps==30?1u:0u)<<6);
    atomic_store_explicit(&s->ui,view,memory_order_release);
    rgds_owner_notify(s->owner);return 1;
}
unsigned rg64_oot_local_touch_action(rg64_oot_local *s,unsigned page,unsigned row,unsigned hud,unsigned fps){
    if(!s||atomic_load(&s->stopping)||atomic_load(&s->fatal))return 0;
    uint64_t event=atomic_exchange(&s->touch_action,0);
    uint32_t view=NATIVE_VIEW|page|(row<<2)|(hud<<5)|((fps==60?2u:fps==30?1u:0u)<<6);
    return (uint32_t)(event>>32)==view?(unsigned)(uint32_t)event:0;
}
int rg64_oot_local_menu(rg64_oot_local *s,unsigned page,unsigned row,unsigned hud){return rg64_oot_local_menu_fps(s,page,row,hud,20);}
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
