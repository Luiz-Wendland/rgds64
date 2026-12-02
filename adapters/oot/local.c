#define SDL_MAIN_HANDLED
#include <SDL2/SDL.h>
#include "rg64_oot_local.h"
#include "rg64_oot_native.h"
#include "rg64_oot_zc_wire.h"
#include "rgds_owner.h"
#include "rgds_menu_draw.h"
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
    SDL_Window *window;
    SDL_GLContext context;
    SDL_LogOutputFunction log;
    void *log_data;
    int video,logging,width,height;
    atomic_int in_swap,swap_error;
    atomic_int fatal,stopping,quit;
    atomic_uint_least64_t vi;
    atomic_uint_least32_t ui;
    uint32_t vi_seen,pending_addr,last_addr,drawn_ui;
    int pending,last_valid,ui_valid;
    unsigned char *menu_pixels;
    uint64_t swaps,depth_queries,color_syncs,menu_redraws,menu_swaps;
    char error[512];
};
enum { MENU_W=512,MENU_H=384 };
static int error(rg64_oot_local *s,const char *msg){
    snprintf(s->error,sizeof s->error,"%s",msg);
    fprintf(stderr,"[rgds-local] %s\n",s->error);
    atomic_store(&s->fatal,1);return 0;
}
static void log_sdl(void *p,int category,SDL_LogPriority priority,const char *msg){
    rg64_oot_local *s=p;
    if(atomic_load(&s->in_swap)&&category==SDL_LOG_CATEGORY_VIDEO&&priority>=SDL_LOG_PRIORITY_ERROR)
        atomic_store(&s->swap_error,1);
    if(s->log)s->log(s->log_data,category,priority,msg);
}
static int init(void *p){
    rg64_oot_local *s=p;rg64_oot_local_config *c=&s->config;
    s->width=(int)c->width;s->height=(int)c->height;
    if(c->window){
        SDL_SetMainReady();
        if(SDL_InitSubSystem(SDL_INIT_VIDEO)!=0)return error(s,SDL_GetError());
        s->video=1;
        SDL_LogGetOutputFunction(&s->log,&s->log_data);SDL_LogSetOutputFunction(log_sdl,s);s->logging=1;
        const int attrs[][2]={{SDL_GL_CONTEXT_PROFILE_MASK,SDL_GL_CONTEXT_PROFILE_ES},
          {SDL_GL_CONTEXT_MAJOR_VERSION,3},{SDL_GL_CONTEXT_MINOR_VERSION,0},
          {SDL_GL_RED_SIZE,8},{SDL_GL_GREEN_SIZE,8},{SDL_GL_BLUE_SIZE,8},
          {SDL_GL_ALPHA_SIZE,8},{SDL_GL_DOUBLEBUFFER,1},{SDL_GL_MULTISAMPLEBUFFERS,0}};
        for(unsigned i=0;i<sizeof attrs/sizeof attrs[0];i++)
            if(SDL_GL_SetAttribute(attrs[i][0],attrs[i][1])<0)return error(s,SDL_GetError());
        s->window=SDL_CreateWindow("RGDS64 native",SDL_WINDOWPOS_CENTERED,SDL_WINDOWPOS_CENTERED,
                                  s->width,s->height,SDL_WINDOW_OPENGL|SDL_WINDOW_ALLOW_HIGHDPI);
        if(!s->window)return error(s,SDL_GetError());
        s->context=SDL_GL_CreateContext(s->window);
        if(!s->context||SDL_GL_MakeCurrent(s->window,s->context)!=0)return error(s,SDL_GetError());
        SDL_GL_GetDrawableSize(s->window,&s->width,&s->height);
        if(SDL_GL_SetSwapInterval((int)c->swap_interval)!=0)
            fprintf(stderr,"[rgds-local] swap interval request: %s\n",SDL_GetError());
    }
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
static int draw_menu(rg64_oot_local *s,uint32_t ui,int rw,int rh){
    if(!(ui&RG64_ZC_UI_OPEN))return 1;
    int dirty=!s->ui_valid||ui!=s->drawn_ui;
    if(!s->menu_pixels){s->menu_pixels=malloc(MENU_W*MENU_H*4u);dirty=1;}
    if(!s->menu_pixels)return 0;
    if(dirty){
        menu_rect(s->menu_pixels,0,0,MENU_W,MENU_H,0x070b12);
        const char *rows[]={"20 FPS (ORIGINAL)",
            ui&RG64_ZC_UI_CONFIRM?"A AGAIN TO QUIT":"EXIT GAME"};
        rgds_menu_draw(menu_rect,s->menu_pixels,MENU_W,MENU_H,"OCARINA OF TIME",rows,2,
            !!(ui&RG64_ZC_UI_EXIT_ROW),"D-PAD / A SELECT / B BACK");
    }
    int x=0,y=0,w=rw,h=rh;
    if(s->config.menu_bottom&&s->height>rh){w=s->width;h=s->height-rh;y=rh;}
    else {w=rw*4/5;h=rh*4/5;x=(rw-w)/2;y=(rh-h)/2;}
    if((int64_t)w*MENU_H>(int64_t)h*MENU_W){
        int nw=(int)((int64_t)h*MENU_W/MENU_H);x+=(w-nw)/2;w=nw;
    }else{
        int nh=(int)((int64_t)w*MENU_H/MENU_W);y+=(h-nh)/2;h=nh;
    }
    return rg64_oot_native_overlay(s->native,dirty?s->menu_pixels:NULL,MENU_W,MENU_H,x,y,w,h);
}
static int tick(void *p){
    rg64_oot_local *s=p;
    if(atomic_load(&s->fatal))return 0;
    if(s->window){
        SDL_Event e;
        while(SDL_PollEvent(&e)){
            if(e.type==SDL_QUIT||(e.type==SDL_WINDOWEVENT&&e.window.event==SDL_WINDOWEVENT_CLOSE))
                atomic_store(&s->quit,1);
        }
    }
    uint64_t vi=atomic_load_explicit(&s->vi,memory_order_acquire);
    uint32_t seq=(uint32_t)(vi>>32);
    if(seq&&seq!=s->vi_seen){s->vi_seen=seq;s->pending_addr=(uint32_t)vi;s->pending=1;}
    uint32_t ui=atomic_load_explicit(&s->ui,memory_order_acquire);
    int ui_changed=ui!=s->drawn_ui;
    int old_w=s->width,old_h=s->height;
    if(s->window)SDL_GL_GetDrawableSize(s->window,&s->width,&s->height);
    int resize=old_w!=s->width||old_h!=s->height;
    if(!s->pending&&!ui_changed&&!(resize&&s->last_valid))return 1;
    int rw=s->config.top_width?(int)s->config.top_width:s->width;
    int rh=s->config.top_height?(int)s->config.top_height:s->height;
    if(rw<=0||rh<=0||rw>s->width||rh>s->height)return error(s,"drawable resize outside top region");
    int w=rw,h=rh;
    if((int64_t)rw*3>(int64_t)rh*4)w=(int)((int64_t)rh*4/3);
    else h=(int)((int64_t)rw*3/4);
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
        int menu=(ui&RG64_ZC_UI_OPEN)||ui_changed;
        if(menu)s->menu_redraws++;
        if(s->window){
            atomic_store(&s->swap_error,0);atomic_store(&s->in_swap,1);
            SDL_GL_SwapWindow(s->window);atomic_store(&s->in_swap,0);
            if(atomic_load(&s->swap_error))return error(s,"SDL video error during native swap");
            s->swaps++;if(menu)s->menu_swaps++;
        }
        s->last_addr=addr;s->last_valid=1;
        s->drawn_ui=ui;s->ui_valid=!!(ui&RG64_ZC_UI_OPEN);
    }
    return 1;
}
static void close_owner(void *p){
    rg64_oot_local *s=p;
    if(s->native)rg64_oot_native_close(s->native);
    if(s->context)SDL_GL_DeleteContext(s->context);
    if(s->window)SDL_DestroyWindow(s->window);
    if(s->logging)SDL_LogSetOutputFunction(s->log,s->log_data);
    if(s->video)SDL_QuitSubSystem(SDL_INIT_VIDEO);
    free(s->menu_pixels);s->menu_pixels=NULL;
    s->native=NULL;s->window=NULL;s->context=NULL;
}
rg64_oot_local *rg64_oot_local_start(const rg64_oot_local_config *c,char *e,size_t n){
    if(!c||c->abi!=RG64_OOT_LOCAL_ABI||c->guest_end<=RG64_ZC_BASE||
       c->guest_end>RG64_ZC_BASE+RG64_ZC_SPAN||!c->width||!c->height||
       c->width>8192||c->height>8192||c->window>1||c->swap_interval>1||c->menu_bottom>1||
       (!!c->top_width!=!!c->top_height)||c->top_width>8192||c->top_height>8192){
        if(e&&n)snprintf(e,n,"invalid local backend configuration");return NULL;
    }
    rg64_oot_local *s=calloc(1,sizeof *s);
    if(!s){if(e&&n)snprintf(e,n,"local backend allocation failed");return NULL;}
    s->config=*c;atomic_init(&s->vi,0);atomic_init(&s->ui,0);atomic_init(&s->fatal,0);
    atomic_init(&s->stopping,0);atomic_init(&s->quit,0);
    atomic_init(&s->in_swap,0);atomic_init(&s->swap_error,0);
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
       (addr&&(addr<RG64_ZC_BASE||addr>=s->config.guest_end||
        RG64_ZC_COLOR_BYTES>s->config.guest_end-addr)))return 0;
    uint_least64_t old=atomic_load_explicit(&s->vi,memory_order_relaxed),next;
    do{
        uint32_t seq=(uint32_t)(old>>32)+1;if(!seq)seq=1;
        next=((uint64_t)seq<<32)|(uint32_t)addr;
    }while(!atomic_compare_exchange_weak_explicit(&s->vi,&old,next,memory_order_release,memory_order_relaxed));
    return 1;
}
int rg64_oot_local_ui(rg64_oot_local *s,uint32_t state){
    if(!s||atomic_load(&s->stopping)||atomic_load(&s->fatal)||
       (state&~(RG64_ZC_UI_OPEN|RG64_ZC_UI_EXIT_ROW|RG64_ZC_UI_CONFIRM))||
       ((state&RG64_ZC_UI_CONFIRM)&&!(state&RG64_ZC_UI_EXIT_ROW))||
       (state&&!(state&RG64_ZC_UI_OPEN)))return 0;
    atomic_store_explicit(&s->ui,state,memory_order_release);return 1;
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
