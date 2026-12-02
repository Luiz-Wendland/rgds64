#include "rg64_oot_native.h"
#include "oot_gpu_hooks.h"
#include "rg64_oot_guest.h"
#include "rgds_memory.h"
#include "fi_replay.h"
#include "rg64_fi_wire.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct rg64_oot_native {
    rg64 *r;
    RgdsMemory memory;
    pthread_t owner;
    uint32_t end,last_addr,overlay,hud;
    int overlay_w,overlay_h;
    int attach,width,height,failed,last_valid;
    uint64_t tasks,presents,last_generation;
    double canonical_ms;
};
static atomic_int used;
static int owner(rg64_oot_native *n){return n&&pthread_equal(n->owner,pthread_self());}
static int ready(rg64_oot_native *n){return owner(n)&&!n->failed;}
static int range(rg64_oot_native *n,uintptr_t addr,uint32_t bytes,unsigned access){
    return addr>=RG64_OOT_GUEST_BASE&&addr<n->end&&bytes<=n->end-addr&&
           rgds_memory_contains(&n->memory,addr,bytes,access);
}
static int fail(rg64_oot_native *n){n->failed=1;return 0;}
static void error_msg(char *e,size_t cap,const char *msg){if(e&&cap)snprintf(e,cap,"%s",msg);}
rg64_oot_native *rg64_oot_native_open(uint32_t end,int width,int height,int attach,
                                    char *error,size_t error_size){
    if(end<=RG64_OOT_GUEST_BASE||end>RG64_OOT_GUEST_BASE+RG64_OOT_GUEST_SPAN||width<=0||height<=0){
        error_msg(error,error_size,"invalid guest/drawable bounds");return NULL;
    }
    int expected=0;
    if(!atomic_compare_exchange_strong(&used,&expected,1)){
        error_msg(error,error_size,"native donor session already used in this process");return NULL;
    }
    rg64_oot_native *n=calloc(1,sizeof *n);
    if(!n){atomic_store(&used,0);error_msg(error,error_size,"native allocation failed");return NULL;}
    if(!rgds_memory_snapshot(&n->memory,RG64_OOT_GUEST_BASE,end)){
        free(n);atomic_store(&used,0);error_msg(error,error_size,"guest mappings unavailable");return NULL;
    }
    n->r=attach?rg64_attach_current(width,height,error,error_size):rg64_create(width,height,error,error_size);
    if(!n->r){free(n);atomic_store(&used,0);return NULL;}
    if(!rg64_set_present_mode(n->r,RG64_PRESENT_TEXTURE)||!oot_gpu_live_start(n->r)){
        rg64_destroy(n->r);free(n);atomic_store(&used,0);
        error_msg(error,error_size,"native adapter initialization failed");return NULL;
    }
    n->owner=pthread_self();n->end=end;n->width=width;n->height=height;n->attach=!!attach;
    gx_ram_end=end;gx_hr_max=gx_hr_max_opt=320;gx_hr_fixo=1;gx_fast=0;gx_brilho=0;gx_pontilhado=0;
    gx_rdp_init();
    return n;
}
int rg64_oot_native_task(rg64_oot_native *n,uintptr_t dl,uint32_t *commands){
    if(!ready(n)||!commands||!range(n,dl,8,RGDS_MEM_READ)||(dl&7u))return 0;
    double t0=oot_gpu_now_ms();
    if(!oot_gpu_live_begin_task())return fail(n);
    gx_hr_pass_begin();
    int rc=gx_render((uint32_t)dl,NULL);
    if(rc||gx.nBad||!oot_gpu_live_end_task())return fail(n);
    *commands=gx.nCmd;n->tasks++;n->canonical_ms=oot_gpu_now_ms()-t0;return 1;
}
int rg64_oot_native_task_fi(rg64_oot_native *n,uintptr_t dl,uint32_t *commands,
                            const void *p1,const void *p2,size_t bytes,Rg64NativeFiBatch *b){
    if(!ready(n)||!commands||!b||!range(n,dl,8,RGDS_MEM_READ)||(dl&7u))return 0;
    b->mask=0;
    const rg64_fi_packet *packets[2]={p1,p2};
    uint32_t addr[2]={0,0};int good=0;
    /* Headless fixtures exercise the full path. On device, avoid extra
       work when the last canonical task already exceeded the 20 Hz budget. */
    double t0=oot_gpu_now_ms();
    if(p1&&p2&&bytes==sizeof(rg64_fi_packet)&&(!n->attach||n->canonical_ms<25.0)){
        for(unsigned i=0;i<2;i++){
            const rg64_fi_packet *p=packets[i];
            if(p->step!=i+1||!oot_fi_bind(p,(uint32_t)dl,n->end))break;
            int rc=oot_gpu_live_intermediate_readonly((uint32_t)dl,&b->ids[i],&addr[i]);
            oot_fi_replay_close();
            if(rc<0)return fail(n);
            if(!rc)break;
            good++;
            if(i==0&&n->attach&&oot_gpu_now_ms()-t0>25.0)break;
        }
    }
    if(!rg64_oot_native_task(n,dl,commands))return 0;
    uint32_t id;uint64_t gen,task;
    if(good==2&&addr[0]&&addr[0]==addr[1]&&
       oot_gpu_live_completed_color(addr[0],&id,&gen,&task)&&task==n->tasks){
        if(!b->ids[2])b->ids[2]=rg64_color_create(n->r,320,240);
        if(!b->ids[2]||!rg64_copy_color(n->r,b->ids[2],id))return fail(n);
        b->addr=addr[0];b->generation=gen;b->task=task;b->mask=7;
    }
    return 1;
}
int rg64_oot_native_fi_select(rg64_oot_native *n,uintptr_t addr,const Rg64NativeFiBatch *b){
    uint32_t id;uint64_t gen,task;
    if(!ready(n)||!b||b->mask!=7||b->addr!=addr||
       !range(n,addr,RG64_OOT_COLOR_BYTES,RGDS_MEM_READ)||
       !oot_gpu_live_completed_color((uint32_t)addr,&id,&gen,&task)||
       gen!=b->generation||task!=b->task||
       (n->last_valid&&n->last_addr==addr&&n->last_generation==gen))return 0;
    n->last_valid=1;n->last_addr=(uint32_t)addr;n->last_generation=gen;
    return 1;
}
int rg64_oot_native_present_fi(rg64_oot_native *n,const Rg64NativeFiBatch *b,
                               unsigned index,int x,int y,int w,int h){
    if(!ready(n)||!b||index>=3||!(b->mask&(1u<<index))||!b->ids[index])return 0;
    if(n->attach&&!rg64_refresh_drawable(n->r,&n->width,&n->height))return fail(n);
    if(x<0||y<0||w<=0||h<=0||x>=n->width||y>=n->height||
       w>n->width-x||h>n->height-y)return 0;
    if(!rg64_present_color(n->r,b->ids[index],x,y,w,h,0)||
       !oot_gpu_live_default_target())return fail(n);
    n->presents++;return 1;
}
int rg64_oot_native_sync(rg64_oot_native *n,uintptr_t addr,uint32_t bytes){
    if(!ready(n)||!range(n,addr,bytes,RGDS_MEM_READ|RGDS_MEM_WRITE))return 0;
    uint32_t colors[RG64_OOT_MAX_COLORS];unsigned count=0;
    return oot_gpu_live_sync((uint32_t)addr,bytes,colors,RG64_OOT_MAX_COLORS,&count)||fail(n);
}
int rg64_oot_native_invalidate(rg64_oot_native *n,uintptr_t addr,uint32_t bytes){
    if(!ready(n)||!range(n,addr,bytes,RGDS_MEM_READ))return 0;
    return oot_gpu_live_invalidate((uint32_t)addr,bytes)||fail(n);
}
int rg64_oot_native_depth(rg64_oot_native *n,uintptr_t addr,const int xy[][2],
                          unsigned count,uint32_t *words){
    if(!ready(n)||!xy||!words||!count||count>RG64_DEPTH_BATCH_MAX||
       !range(n,addr,RG64_OOT_COLOR_BYTES,RGDS_MEM_READ))return 0;
    for(unsigned i=0;i<count;i++)if(xy[i][0]<0||xy[i][0]>=320||xy[i][1]<0||xy[i][1]>=240)return 0;
    return oot_gpu_live_depth_many((uint32_t)addr,xy,count,words)||fail(n);
}
int rg64_oot_native_present(rg64_oot_native *n,uintptr_t addr,int x,int y,int w,int h,int force){
    if(!ready(n)||(addr&&!range(n,addr,RG64_OOT_COLOR_BYTES,RGDS_MEM_READ)))return 0;
    if(n->attach&&!rg64_refresh_drawable(n->r,&n->width,&n->height))return fail(n);
    if(x<0||y<0||w<=0||h<=0||x>=n->width||y>=n->height||
       w>n->width-x||h>n->height-y)return 0;
    uint32_t id=0;uint64_t generation=0,task=0;
    if(addr&&!oot_gpu_live_completed_color((uint32_t)addr,&id,&generation,&task))
        return RG64_NATIVE_DEFERRED;
    if(!force&&n->last_valid&&n->last_addr==addr&&n->last_generation==generation)
        return RG64_NATIVE_UNCHANGED;
    if(addr&&!rg64_present_color(n->r,id,x,y,w,h,0))return fail(n);
    if(!oot_gpu_live_default_target())return fail(n);
    if(!addr){const float black[]={0,0,0,1};if(!rg64_begin(n->r,black))return fail(n);}
    n->last_valid=1;n->last_addr=(uint32_t)addr;n->last_generation=generation;
    n->presents++;return RG64_NATIVE_PRESENTED;
}
int rg64_oot_native_overlay(rg64_oot_native *n,const void *pixels,int sw,int sh,
                            int x,int y,int w,int h){
    if(!ready(n)||sw<1||sh<1||sw>2048||sh>2048||x<0||y<0||w<1||h<1||
       x>=n->width||y>=n->height||w>n->width-x||h>n->height-y)return 0;
    if(!n->overlay){
        if(!pixels)return 0;
        n->overlay=rg64_color_create(n->r,sw,sh);
        if(!n->overlay)return fail(n);
        n->overlay_w=sw;n->overlay_h=sh;
    }
    if(sw!=n->overlay_w||sh!=n->overlay_h)return 0;
    if(pixels&&!rg64_color_upload(n->r,n->overlay,pixels,(size_t)sw*sh*4))return fail(n);
    return rg64_present_layer(n->r,n->overlay,x,y,w,h,0)||fail(n);
}
int rg64_oot_native_hud(rg64_oot_native *n,const void *pixels,int sw,int sh,
                        int x,int y,int w,int h){
    if(!ready(n)||sw!=432||sh!=144||x<0||y<0||w<1||h<1||
       x>=n->width||y>=n->height||w>n->width-x||h>n->height-y)return 0;
    if(!n->hud){
        if(!pixels)return 0;
        n->hud=rg64_color_create(n->r,sw,sh);
        if(!n->hud)return fail(n);
    }
    if(pixels&&!rg64_color_upload(n->r,n->hud,pixels,(size_t)sw*sh*4))return fail(n);
    return rg64_present_layer(n->r,n->hud,x,y,w,h,0)||fail(n);
}
int rg64_oot_native_stats(rg64_oot_native *n,rg64_stats *s,uint64_t *tasks,uint64_t *presents){
    if(!ready(n)||!s||!tasks||!presents||!rg64_get_stats(n->r,s))return 0;
    *tasks=n->tasks;*presents=n->presents;return 1;
}
int rg64_oot_native_close(rg64_oot_native *n){
    if(!owner(n))return 0;
    gx_tex_flush();oot_gpu_stop();free(n);
    return 1;
}
