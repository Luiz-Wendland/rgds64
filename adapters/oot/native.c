#include "rg64_oot_native.h"
#include "oot_gpu_hooks.h"
#include "rg64_oot_guest.h"
#include "rgds_memory.h"
#include "zc_capture.h"
#include "fi_replay.h"
#include "rgds_fi_budget.h"
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct rg64_oot_native {
    rg64 *r;
    RgdsMemory memory;
    pthread_t owner;
    uint32_t end,last_addr;
    struct {uint32_t id;int w,h;} overlays[2];
    int attach,width,height,failed,last_valid;
    uint64_t tasks,presents,last_generation,last_task;
    uint32_t last_color;
    int fi_direct_slot;
    struct {uint32_t dl,addr;} fi_target_hint[8];
    int prepared,prepared_intermediate;
    int finish_before_swap,trace,profiling;
    unsigned trace_count;
    uint32_t probe_task;
    int probe_x,probe_y;
    ZcCapture capture;
    double canonical_ms,fi_step_ms[2];
    RgdsFiCost canonical_cost,pose_cost[2];
    uint64_t fi_backoff,fi_cooldown_skip,fi_canonical_skip,fi_pose_skip,fi_deadline_skip;
    double canonical_sum,pose_sum[2];uint64_t canonical_count,pose_count[2];
    unsigned cooldown;
    uint64_t fi_requests,fi_attempts,fi_batches,fi_budget_skips,fi_rejected,fi_presents,fi_partial;
    uint64_t fi_invalid_packet,fi_replay_reject,fi_color_mismatch,fi_generation_reject,fi_late_reject;
    unsigned fi_reject_streak,fi_retry;
    const char *fi_previous_reason;
    Rg64NativeFiBatch selected;
    unsigned selected_pending;
    double presentation_ms;
};
static atomic_int used;
static int owner(rg64_oot_native *n){return n&&pthread_equal(n->owner,pthread_self());}
static int ready(rg64_oot_native *n){return owner(n)&&!n->failed;}
static int range(rg64_oot_native *n,uintptr_t addr,uint32_t bytes,unsigned access){
    return addr>=RG64_OOT_GUEST_BASE&&addr<n->end&&bytes<=n->end-addr&&
           rgds_memory_contains(&n->memory,addr,bytes,access);
}
static int fail(rg64_oot_native *n){n->failed=1;return 0;}
static int same_batch(const Rg64NativeFiBatch *a,const Rg64NativeFiBatch *b){
    return a&&b&&a->mask==b->mask&&a->addr==b->addr&&a->generation==b->generation&&
        a->task==b->task&&a->mode==b->mode&&!memcmp(a->ids,b->ids,sizeof a->ids);
}
void rg64_oot_native_fi_cancel(rg64_oot_native *n){
    if(owner(n))n->selected_pending=0;
}
int rg64_oot_native_fi_selected(rg64_oot_native *n,const Rg64NativeFiBatch *b){
    return ready(n)&&n->selected_pending&&same_batch(&n->selected,b);
}
void rg64_oot_native_fi_present_cost(rg64_oot_native *n,double ms){
    if(!ready(n)||!(ms>=0&&ms<=250))return;
    n->presentation_ms=n->presentation_ms>0?.875*n->presentation_ms+.125*ms:ms;
}
static void error_msg(char *e,size_t cap,const char *msg){if(e&&cap)snprintf(e,cap,"%s",msg);}
static int probe_number(const char **text,char sep,unsigned long max,unsigned long *out){
    const char *p=*text;
    if(*p<'0'||*p>'9')return 0;
    char *end;
    errno=0;
    unsigned long n=strtoul(p,&end,10);
    if(errno||n>max||*end!=sep)return 0;
    *out=n;*text=end+(sep!=0);return 1;
}
static void init_probe(rg64_oot_native *n){
    const char *p=getenv("RGDS_NATIVE_PROBE");
    if(!p||!*p)return;
    unsigned long task,x,y;
    if(!probe_number(&p,':',UINT32_MAX,&task)||!task||
       !probe_number(&p,',',319,&x)||!probe_number(&p,0,239,&y)){
        fprintf(stderr,"[native-probe] invalid TASK:X,Y; disabled\n");return;
    }
    n->probe_task=(uint32_t)task;n->probe_x=(int)x;n->probe_y=(int)y;
}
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
    oot_gpu_replay_scope(1,0);
    const char *direct_slot=getenv("RGDS_NATIVE_FI_DIRECT_SLOT");
    n->fi_direct_slot=direct_slot&&!strcmp(direct_slot,"1");
    gx_ram_end=end;gx_hr_max=gx_hr_max_opt=320;gx_hr_fixo=1;gx_fast=0;gx_brilho=0;gx_pontilhado=0;
    gx_rdp_init();
    const char *prof=getenv("RGDS_NATIVE_PROFILE");
    n->profiling=prof&&!strcmp(prof,"1")&&rg64_profile_begin(n->r);
    if(n->profiling)fprintf(stderr,"[native-profile] host CPU/driver wall time; no GPU timer or added readback\n");
    zc_capture_init_env(&n->capture,"RGDS_NATIVE_CAPTURE_DIR","RGDS_NATIVE_CAPTURE_AT");
    init_probe(n);
    const char *finish=getenv("RGDS_NATIVE_FINISH_BEFORE_SWAP");
    n->finish_before_swap=finish&&!strcmp(finish,"1");
    const char *trace=getenv("RGDS_NATIVE_VISUAL_TRACE");
    n->trace=trace&&!strcmp(trace,"1");
    if(n->trace||n->finish_before_swap||n->capture.fd>=0)
        fprintf(stderr,"[native-visual] finish_before_swap=%d capture=%d trace=%d\n",
                n->finish_before_swap,n->capture.fd>=0,n->trace);
    return n;
}
int rg64_oot_native_task(rg64_oot_native *n,uintptr_t dl,uint32_t *commands){
    if(!ready(n)||n->prepared||!commands||!range(n,dl,8,RGDS_MEM_READ)||(dl&7u))return 0;
    double t0=oot_gpu_now_ms();
    if(!oot_gpu_live_begin_task())return fail(n);
    const int probe=n->probe_task&&n->tasks+1==n->probe_task;
    if(probe){
        oot_gpu_set_probe(n->probe_x,n->probe_y);
        fprintf(stderr,"[native-probe] begin task=%u xy=%d,%d (timing affected)\n",
                n->probe_task,n->probe_x,n->probe_y);
    }
    gx_hr_pass_begin();
    int rc=gx_render((uint32_t)dl,NULL);
    if(probe){
        oot_gpu_clear_live_probe(n->probe_task);
        n->probe_task=0;
    }
    if(rc||gx.nBad||!oot_gpu_live_end_task())return fail(n);
    *commands=gx.nCmd;n->tasks++;n->canonical_ms=oot_gpu_now_ms()-t0;
    n->canonical_sum+=n->canonical_ms;n->canonical_count++;
    rgds_fi_cost_observe(&n->canonical_cost,n->canonical_ms,1);return 1;
}
int rg64_oot_native_task_fi(rg64_oot_native *n,uintptr_t dl,uint32_t *commands,
                            unsigned mode,const void *p1,const void *p2,size_t bytes,Rg64NativeFiBatch *b){
    if(!ready(n)||n->prepared||!commands||!b||!range(n,dl,8,RGDS_MEM_READ)||(dl&7u))return 0;
    /* Slots are caller-owned. Never keep a selected token alive when
     * a new FI task can overwrite any of its resident output textures. */
    if(n->selected_pending)for(unsigned i=0;i<3;i++)for(unsigned j=0;j<3;j++)
        if(b->ids[i]&&b->ids[i]==n->selected.ids[j])n->selected_pending=0;
    b->mask=0;
    unsigned want=(p1?1u:0u)|(p2?2u:0u),good=0;
    uint32_t common=0;
    unsigned hint_slot=((uint32_t)dl>>3)&7u;
    uint32_t hint=n->fi_target_hint[hint_slot].dl==(uint32_t)dl?n->fi_target_hint[hint_slot].addr:0;
    const rg64_fi_packet *packets[2]={p1,p2};
    /* A missed deadline must never suppress the canonical task. The
     * previous measured wall cost estimates the budget, not GPU time. */
    int valid=bytes==sizeof(rg64_fi_packet)&&((mode==30&&(want==1||want==2))||(mode==60&&want==3));
    n->fi_requests++;
    if(!valid)n->fi_invalid_packet++;
    /* Use observed per-pose wall cost, reserving a canonical render and
     * presentation margin. Retry after one task rather than seven. A 60 Hz
     * request may admit one real intermediate if only that fits. */
    /* Back off repeated unsupported replay, but periodically probe to
     * recover after scene transitions. Do not skip the canonical task. */
    if(valid&&n->attach&&n->fi_retry){n->fi_retry--;n->fi_backoff++;valid=0;}
    const double budget=rgds_fi_budget_limit(n->presentation_ms,mode);
    double canonical=n->canonical_cost.estimate;
    if(n->canonical_ms>canonical)canonical=n->canonical_ms;
    if(valid&&n->attach&&n->cooldown){
        n->cooldown--;n->fi_cooldown_skip++;n->fi_budget_skips++;valid=0;
    }
    if(valid&&n->attach&&canonical>budget-2){
        n->fi_canonical_skip++;n->fi_budget_skips++;valid=0;
    }
    double t0=oot_gpu_now_ms();
    int budget_stop=0,invalid_pose=0;
    if(valid){
        n->fi_attempts++;
        for(unsigned i=0;i<2;i++)if(want&(1u<<i)){
            double elapsed=oot_gpu_now_ms()-t0;
            if(n->attach&&!rgds_fi_cost_allow(&n->pose_cost[i],budget-elapsed-canonical)){
                n->fi_pose_skip++;budget_stop=1;break;
            }
            const rg64_fi_packet *p=packets[i];uint32_t addr=0;
            if(p->step!=i+1||!oot_fi_bind(p,(uint32_t)dl,n->end)){n->fi_invalid_packet++;invalid_pose=1;break;}
            oot_gpu_replay_scope(1,1);
            double start=oot_gpu_now_ms();
            oot_gpu_fi_set_deadline(n->attach?t0+budget-canonical:0);
            /* Admission invalidated any previous selected token sharing
             * this slot. Preserve the last displayed image on rejection. */
            uint32_t target_hint=n->fi_direct_slot&&(!b->ids[i]||b->ids[i]!=n->last_color)?(common?common:hint):0;
            int rc=oot_gpu_live_intermediate_slot((uint32_t)dl,&b->ids[i],&addr,target_hint);
            oot_gpu_fi_set_deadline(0);
            oot_fi_replay_close();
            n->fi_step_ms[i]=oot_gpu_now_ms()-start;
            n->pose_sum[i]+=n->fi_step_ms[i];n->pose_count[i]++;
            if(rc<0){oot_gpu_replay_scope(1,0);return fail(n);}
            if(!rc){
                const char *why=oot_gpu_fi_last_reason();
                if(!strcmp(why,"pose_deadline")){
                    rgds_fi_cost_observe(&n->pose_cost[i],n->fi_step_ms[i],0);
                    n->fi_deadline_skip++;budget_stop=1;break;
                }
                n->fi_replay_reject++;
                if(n->fi_previous_reason&&!strcmp(n->fi_previous_reason,why))n->fi_reject_streak++;
                else n->fi_reject_streak=1;
                n->fi_previous_reason=why;
                if(n->fi_reject_streak>=3&&n->attach)n->fi_retry=2;
                invalid_pose=1;break;
            }
            if(!addr||(common&&common!=addr)){n->fi_color_mismatch++;invalid_pose=1;break;}
            rgds_fi_cost_observe(&n->pose_cost[i],n->fi_step_ms[i],1);
            common=addr;good|=1u<<i;n->fi_reject_streak=0;n->fi_previous_reason=NULL;
            n->fi_target_hint[hint_slot].dl=(uint32_t)dl;n->fi_target_hint[hint_slot].addr=addr;
        }
        if(budget_stop)n->fi_budget_skips++;
        if(invalid_pose)n->fi_rejected++;
    }
    int canonical_ok=rg64_oot_native_task(n,dl,commands);
    oot_gpu_replay_scope(1,0);
    if(!canonical_ok)return 0;
    uint32_t id;uint64_t gen,task;
    int late_before_copy=n->attach&&oot_gpu_now_ms()-t0>48.0;
    if(valid&&!invalid_pose&&good&&late_before_copy){
        n->cooldown=1;n->fi_late_reject++;n->fi_budget_skips++;
    }else if(valid&&!invalid_pose&&(good==want||(mode==60&&good&&budget_stop))&&
       oot_gpu_live_completed_color(common,&id,&gen,&task)&&task==n->tasks){
        unsigned mask=mode==30&&want==2?2:good|4;
        if(mask&4){
            if(!b->ids[2])b->ids[2]=rg64_color_create(n->r,320,240);
            if(!b->ids[2]||!rg64_copy_color(n->r,b->ids[2],id))return fail(n);
        }
        b->addr=common;b->generation=gen;b->task=task;b->mode=mode;b->mask=mask;
    }else if(valid&&!invalid_pose&&good)n->fi_generation_reject++;
    if(b->mask&&n->attach&&oot_gpu_now_ms()-t0>48.0){
        b->mask=0;n->cooldown=1;n->fi_late_reject++;n->fi_budget_skips++;
    }
    /* Count only admitted batches, not candidates dropped after replay. */
    if(b->mask){n->fi_batches++;if(good!=want)n->fi_partial++;}
    return 1;
}
int rg64_oot_native_fi_matches(rg64_oot_native *n,uintptr_t addr,const Rg64NativeFiBatch *b){
    uint32_t id;uint64_t gen,task;
    return ready(n)&&b&&b->mask&&b->addr==addr&&range(n,addr,RG64_OOT_COLOR_BYTES,RGDS_MEM_READ)&&
        oot_gpu_live_completed_color((uint32_t)addr,&id,&gen,&task)&&gen==b->generation&&task==b->task;
}
int rg64_oot_native_fi_select(rg64_oot_native *n,uintptr_t addr,const Rg64NativeFiBatch *b){
    if(!rg64_oot_native_fi_matches(n,addr,b)||rg64_oot_native_fi_selected(n,b)||
       (n->last_valid&&n->last_addr==addr&&n->last_generation==b->generation))return 0;
    /* Validation against completed VI generation is required at admission.
     * Selection alone is not a successful draw and must not poison dedup. */
    n->selected=*b;n->selected_pending=b->mask;
    return 1;
}
static int present_rect_valid(rg64_oot_native *n,int x,int y,int w,int h){
    return x>=0&&y>=0&&w>0&&h>0&&x<n->width&&y<n->height&&w<=n->width-x&&h<=n->height-y;
}
static int prepare_fi(rg64_oot_native *n,const Rg64NativeFiBatch *b,unsigned index,
                      int selected,int check_rect,int x,int y,int w,int h){
    if(!ready(n)||n->prepared||!b||index>=3||!(b->mask&(1u<<index))||!b->ids[index])return 0;
    if(selected){
        /* Only an admitted immutable snapshot, not an arbitrary old
         * descriptor. Token is cleared by newer VI, slot reuse, invalidate,
         * resize or UI change. Strict public test path remains generation-bound. */
        if(!rg64_oot_native_fi_selected(n,b)||!(n->selected_pending&(1u<<index)))return 0;
    }else if(!rg64_oot_native_fi_matches(n,b->addr,b))return 0;
    if(n->attach&&!rg64_refresh_drawable(n->r,&n->width,&n->height))return fail(n);
    if(check_rect&&!present_rect_valid(n,x,y,w,h))return 0;
    n->last_valid=1;n->last_color=b->ids[index];n->last_task=b->task;n->last_addr=b->addr;n->last_generation=b->generation;
    if(rg64_oot_native_fi_selected(n,b))n->selected_pending&=~((2u<<index)-1u);
    n->prepared=1;n->prepared_intermediate=index<2;return RG64_NATIVE_PRESENTED;
}
int rg64_oot_native_prepare_fi(rg64_oot_native *n,const Rg64NativeFiBatch *b,unsigned index){
    return prepare_fi(n,b,index,0,0,0,0,0,0);
}
int rg64_oot_native_draw_prepared(rg64_oot_native *n,int x,int y,int w,int h){
    if(!ready(n)||!n->prepared||!present_rect_valid(n,x,y,w,h))return 0;
    n->prepared=0;
    if(n->last_color&&!rg64_present_color(n->r,n->last_color,x,y,w,h,0))return fail(n);
    if(!oot_gpu_live_default_target())return fail(n);
    if(!n->last_color){const float black[]={0,0,0,1};if(!rg64_begin(n->r,black))return fail(n);}
    n->presents++;if(n->prepared_intermediate)n->fi_presents++;return 1;
}
int rg64_oot_native_present_fi(rg64_oot_native *n,const Rg64NativeFiBatch *b,
                               unsigned index,int x,int y,int w,int h){
    return prepare_fi(n,b,index,0,1,x,y,w,h)&&rg64_oot_native_draw_prepared(n,x,y,w,h);
}
int rg64_oot_native_prepare_selected_fi(rg64_oot_native *n,const Rg64NativeFiBatch *b,unsigned index){
    return prepare_fi(n,b,index,1,0,0,0,0,0);
}
int rg64_oot_native_present_selected_fi(rg64_oot_native *n,const Rg64NativeFiBatch *b,unsigned index,int x,int y,int w,int h){
    return prepare_fi(n,b,index,1,1,x,y,w,h)&&rg64_oot_native_draw_prepared(n,x,y,w,h);
}
int rg64_oot_native_sync(rg64_oot_native *n,uintptr_t addr,uint32_t bytes){
    if(!ready(n)||!range(n,addr,bytes,RGDS_MEM_READ|RGDS_MEM_WRITE))return 0;
    uint32_t colors[RG64_OOT_MAX_COLORS];unsigned count=0;
    return oot_gpu_live_sync((uint32_t)addr,bytes,colors,RG64_OOT_MAX_COLORS,&count)||fail(n);
}
int rg64_oot_native_invalidate(rg64_oot_native *n,uintptr_t addr,uint32_t bytes){
    if(!ready(n)||!range(n,addr,bytes,RGDS_MEM_READ))return 0;
    if(n->selected_pending&&bytes&&addr<(uint64_t)n->selected.addr+RG64_OOT_COLOR_BYTES&&
       (uint64_t)addr+bytes>n->selected.addr)rg64_oot_native_fi_cancel(n);
    return oot_gpu_live_invalidate((uint32_t)addr,bytes)||fail(n);
}
int rg64_oot_native_depth(rg64_oot_native *n,uintptr_t addr,const int xy[][2],
                          unsigned count,uint32_t *words){
    if(!ready(n)||!xy||!words||!count||count>RG64_DEPTH_BATCH_MAX||
       !range(n,addr,RG64_OOT_COLOR_BYTES,RGDS_MEM_READ))return 0;
    for(unsigned i=0;i<count;i++)if(xy[i][0]<0||xy[i][0]>=320||xy[i][1]<0||xy[i][1]>=240)return 0;
    return oot_gpu_live_depth_many((uint32_t)addr,xy,count,words)||fail(n);
}
static int prepare_present(rg64_oot_native *n,uintptr_t addr,int force,
                           int check_rect,int x,int y,int w,int h){
    if(!ready(n)||n->prepared||(addr&&!range(n,addr,RG64_OOT_COLOR_BYTES,RGDS_MEM_READ)))return 0;
    if(n->attach&&!rg64_refresh_drawable(n->r,&n->width,&n->height))return fail(n);
    if(check_rect&&!present_rect_valid(n,x,y,w,h))return 0;
    uint32_t id=0;uint64_t generation=0,task=0;
    if(addr&&!oot_gpu_live_completed_color((uint32_t)addr,&id,&generation,&task))
        return RG64_NATIVE_DEFERRED;
    if(!force&&n->last_valid&&n->last_addr==addr&&n->last_generation==generation)
        return RG64_NATIVE_UNCHANGED;
    n->last_valid=1;n->last_addr=(uint32_t)addr;n->last_generation=generation;
    n->last_color=id;n->last_task=task;
    n->prepared=1;n->prepared_intermediate=0;return RG64_NATIVE_PRESENTED;
}
int rg64_oot_native_prepare_present(rg64_oot_native *n,uintptr_t addr,int force){
    return prepare_present(n,addr,force,0,0,0,0,0);
}
int rg64_oot_native_present(rg64_oot_native *n,uintptr_t addr,int x,int y,int w,int h,int force){
    int result=prepare_present(n,addr,force,1,x,y,w,h);
    if(result!=RG64_NATIVE_PRESENTED)return result;
    return rg64_oot_native_draw_prepared(n,x,y,w,h);
}
/* Called on the graphics owner after all composition and before SDL swap.
 * Never read scanout or mutate guest memory. Trace refers to submitted
 * presentations, not physical flips. Normal operation has zero added reads. */
int rg64_oot_native_before_swap(rg64_oot_native *n,int w,int h,uint32_t vi_seq,
                               int menu,uint64_t now){
    if(!ready(n))return 0;
    if(n->trace&&n->trace_count<16384){
        fprintf(stderr,"[native-visual] ns=%llu vi=%u present=%llu task=%llu completed_task=%llu addr=%08x gen=%llu color=%u menu=%d\n",
            (unsigned long long)now,vi_seq,(unsigned long long)n->presents,
            (unsigned long long)n->tasks,(unsigned long long)n->last_task,
            n->last_addr,(unsigned long long)n->last_generation,n->last_color,menu);
        n->trace_count++;
    }
    if(!menu&&n->last_color&&n->presents<=UINT32_MAX&&n->tasks<=UINT32_MAX&&
       zc_capture_wanted(&n->capture,(unsigned)n->presents,now))
        zc_capture_pair(&n->capture,n->r,n->last_color,w,h,(unsigned)n->presents,
                        (unsigned)n->tasks,n->last_generation,now);
    if(n->finish_before_swap&&!rg64_wait_idle(n->r))return fail(n);
    return 1;
}
int rg64_oot_native_overlay(rg64_oot_native *n,const void *pixels,int sw,int sh,
                            int x,int y,int w,int h){
    if(!ready(n)||sw<1||sh<1||sw>2048||sh>2048||x<0||y<0||w<1||h<1||
       x>=n->width||y>=n->height||w>n->width-x||h>n->height-y)return 0;
    unsigned slot=0;
    for(;slot<2;slot++)if(n->overlays[slot].id&&n->overlays[slot].w==sw&&n->overlays[slot].h==sh)break;
    if(slot==2){
        if(!pixels)return 0;
        for(slot=0;slot<2&&n->overlays[slot].id;slot++){}
        if(slot==2)return 0;
        n->overlays[slot].id=rg64_color_create(n->r,sw,sh);
        if(!n->overlays[slot].id)return fail(n);
        n->overlays[slot].w=sw;n->overlays[slot].h=sh;
    }
    uint32_t id=n->overlays[slot].id;
    if(pixels&&!rg64_color_upload(n->r,id,pixels,(size_t)sw*sh*4))return fail(n);
    return rg64_present_layer(n->r,id,x,y,w,h,0)||fail(n);
}
int rg64_oot_native_stats(rg64_oot_native *n,rg64_stats *s,uint64_t *tasks,uint64_t *presents){
    if(!ready(n)||!s||!tasks||!presents||!rg64_get_stats(n->r,s))return 0;
    *tasks=n->tasks;*presents=n->presents;return 1;
}
int rg64_oot_native_close(rg64_oot_native *n){
    if(!owner(n))return 0;
    if(n->profiling){
        rg64_profile p;rg64_stats s;
        if(rg64_get_profile(n->r,&p)&&rg64_get_stats(n->r,&s)){
            fprintf(stderr,"[native-profile-render] tasks=%llu presents=%llu draws=%llu triangles=%llu readbacks=%llu color_copies=%llu "
                    "target_switches=%llu shader_hits=%llu shader_misses=%llu shader_builds=%llu shader_evictions=%llu "
                    "texture_creates=%llu texture_bytes=%llu color_upload_bytes=%llu "
                    "shader_build_ms=%.3f draw_driver_ms=%.3f texture_create_ms=%.3f target_alloc_ms=%.3f "
                    "color_upload_ms=%.3f target_bind_ms=%.3f clear_ms=%.3f\n",
                    (unsigned long long)n->tasks,(unsigned long long)n->presents,(unsigned long long)s.draw_calls,
                    (unsigned long long)s.triangles,(unsigned long long)s.readbacks,(unsigned long long)s.color_copies,
                    (unsigned long long)s.target_switches,(unsigned long long)s.shader_hits,(unsigned long long)s.shader_misses,
                    (unsigned long long)p.shader_builds,(unsigned long long)p.shader_evictions,
                    (unsigned long long)p.texture_creates,(unsigned long long)p.texture_bytes,
                    (unsigned long long)p.color_upload_bytes,p.shader_build_ns/1e6,p.draw_driver_ns/1e6,
                    p.texture_create_ns/1e6,p.target_alloc_ns/1e6,p.color_upload_ns/1e6,p.target_bind_ns/1e6,p.clear_ns/1e6);
        }
    }
    if(n->fi_requests)fprintf(stderr,"[native-fi] canonical_tasks=%llu attempts=%llu batches=%llu rejected=%llu budget_skips=%llu intermediate_presents=%llu total_presents=%llu requests=%llu partial=%llu canonical_ms=%.2f pose1_ms=%.2f pose2_ms=%.2f\n",
        (unsigned long long)n->tasks,(unsigned long long)n->fi_attempts,(unsigned long long)n->fi_batches,
        (unsigned long long)n->fi_rejected,(unsigned long long)n->fi_budget_skips,
        (unsigned long long)n->fi_presents,(unsigned long long)n->presents,
        (unsigned long long)n->fi_requests,(unsigned long long)n->fi_partial,n->canonical_ms,n->fi_step_ms[0],n->fi_step_ms[1]);
    if(n->fi_requests)fprintf(stderr,"[native-fi-admission] invalid_packet=%llu replay_reject=%llu color_mismatch=%llu generation_reject=%llu late_reject=%llu\n",
        (unsigned long long)n->fi_invalid_packet,(unsigned long long)n->fi_replay_reject,(unsigned long long)n->fi_color_mismatch,
        (unsigned long long)n->fi_generation_reject,(unsigned long long)n->fi_late_reject);
    if(n->fi_requests)fprintf(stderr,"[native-fi-budget] backoff=%llu cooldown=%llu canonical=%llu predicted_pose=%llu aborted_pose=%llu late=%llu present_ms=%.3f canonical_avg_ms=%.3f pose1_avg_ms=%.3f pose2_avg_ms=%.3f canonical_est_ms=%.3f pose1_est_ms=%.3f pose2_est_ms=%.3f\n",
        (unsigned long long)n->fi_backoff,(unsigned long long)n->fi_cooldown_skip,
        (unsigned long long)n->fi_canonical_skip,(unsigned long long)n->fi_pose_skip,
        (unsigned long long)n->fi_deadline_skip,(unsigned long long)n->fi_late_reject,n->presentation_ms,
        n->canonical_count?n->canonical_sum/n->canonical_count:0,n->pose_count[0]?n->pose_sum[0]/n->pose_count[0]:0,
        n->pose_count[1]?n->pose_sum[1]/n->pose_count[1]:0,n->canonical_cost.estimate,n->pose_cost[0].estimate,n->pose_cost[1].estimate);
    zc_capture_close(&n->capture);
    gx_tex_flush();oot_gpu_stop();free(n);
    return 1;
}
