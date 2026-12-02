#ifndef RGDS_GPU_FDINFO_H
#define RGDS_GPU_FDINFO_H
#include <stdint.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <stdbool.h>
#include <stdlib.h>
#include <errno.h>

enum { RGDS_GPU_MAX_CLIENTS=32 };
typedef enum {
    RGDS_GPU_OK, RGDS_GPU_NO_FDINFO, RGDS_GPU_NO_CLIENT, RGDS_GPU_MISSING_FIELDS,
    RGDS_GPU_CAPACITY, RGDS_GPU_MULTIPLE_DEVICES, RGDS_GPU_WARMUP,
    RGDS_GPU_CLIENT_CHANGED, RGDS_GPU_COUNTER_REGRESSION, RGDS_GPU_ZERO_COUNTERS,
    RGDS_GPU_BAD_CLOCK, RGDS_GPU_RATE_OVER_100
} RgdsGpuStatus;
static inline const char *rgds_gpu_status(RgdsGpuStatus s){
    static const char *const names[]={"ok","fdinfo_unreadable","no_panfrost_client",
        "missing_engine_fields","too_many_clients","multiple_devices","warmup",
        "client_set_changed","counter_regression","zero_counters","bad_clock","rate_over_100"};
    return (unsigned)s<sizeof names/sizeof names[0]?names[s]:"unknown";
}
typedef struct {
    uint64_t id,frag,tiler;
    char device[64];
    unsigned seen;
    bool panfrost;
} RgdsGpuClient;
typedef struct {
    RgdsGpuClient client[RGDS_GPU_MAX_CLIENTS];
    unsigned count,fds,missing;
    uint64_t when;
    RgdsGpuStatus status;
} RgdsGpuSample;
typedef struct {
    RgdsGpuStatus status;
    uint64_t frag_ns,tiler_ns;
    double seconds,frag_pct,tiler_pct;
} RgdsGpuDelta;

static inline bool rgds_gpu_u64(const char *s,const char *unit,uint64_t *out){
    char *end;
    while(*s==' '||*s=='\t')++s;
    if(*s<'0'||*s>'9')return false;
    errno=0;unsigned long long v=strtoull(s,&end,10);
    if(errno)return false;
    while(*end==' '||*end=='\t')++end;
    size_t n=strlen(unit);
    if(strncmp(end,unit,n))return false;
    end+=n;
    while(*end==' '||*end=='\t'||*end=='\n'||*end=='\r')++end;
    if(*end)return false;
    *out=(uint64_t)v;return true;
}
static inline RgdsGpuClient rgds_gpu_parse(FILE *f){
    RgdsGpuClient c={0};char line[512],token[64];
    while(fgets(line,sizeof line,f)){
        if(sscanf(line,"drm-driver: %63s",token)==1)c.panfrost=!strcmp(token,"panfrost");
        if(!strncmp(line,"drm-pdev:",9)&&sscanf(line+9,"%63s",token)==1)
            memcpy(c.device,token,strlen(token)+1);
        if(!strncmp(line,"drm-client-id:",14)&&rgds_gpu_u64(line+14,"",&c.id))c.seen|=1;
        if(!strncmp(line,"drm-engine-fragment:",20)&&rgds_gpu_u64(line+20,"ns",&c.frag))c.seen|=2;
        if(!strncmp(line,"drm-engine-vertex-tiler:",24)&&rgds_gpu_u64(line+24,"ns",&c.tiler))c.seen|=4;
    }
    return c;
}
static inline bool rgds_gpu_same(const RgdsGpuClient *a,const RgdsGpuClient *b){
    return a->id==b->id&&!strcmp(a->device,b->device);
}
static inline void rgds_gpu_add(RgdsGpuSample *s,RgdsGpuClient c){
    if(!c.panfrost)return;
    ++s->fds;
    if(c.seen!=7){++s->missing;return;}
    for(unsigned i=0;i<s->count;i++){
        RgdsGpuClient *p=&s->client[i];
        if(strcmp(c.device,p->device)){s->status=RGDS_GPU_MULTIPLE_DEVICES;return;}
        if(rgds_gpu_same(&c,p)){
            if(c.frag>p->frag)p->frag=c.frag;
            if(c.tiler>p->tiler)p->tiler=c.tiler;
            return;
        }
    }
    if(s->count==RGDS_GPU_MAX_CLIENTS){s->status=RGDS_GPU_CAPACITY;return;}
    s->client[s->count++]=c;
}
static inline void rgds_gpu_finalize(RgdsGpuSample *s){
    if(s->status!=RGDS_GPU_OK)return;
    if(s->missing)s->status=RGDS_GPU_MISSING_FIELDS;
    else if(!s->count)s->status=RGDS_GPU_NO_CLIENT;
}
static inline RgdsGpuDelta rgds_gpu_delta(const RgdsGpuSample *old,const RgdsGpuSample *now,uint64_t hz){
    RgdsGpuDelta d={.status=now->status,.frag_pct=-1,.tiler_pct=-1};
    if(now->status!=RGDS_GPU_OK)return d;
    if(old->status!=RGDS_GPU_OK){d.status=RGDS_GPU_WARMUP;return d;}
    if(!hz||now->when<=old->when){d.status=RGDS_GPU_BAD_CLOCK;return d;}
    if(old->count!=now->count){d.status=RGDS_GPU_CLIENT_CHANGED;return d;}
    d.seconds=(double)(now->when-old->when)/hz;
    bool nonzero=false;
    for(unsigned i=0;i<now->count;i++){
        const RgdsGpuClient *n=&now->client[i],*o=NULL;
        for(unsigned j=0;j<old->count;j++)if(rgds_gpu_same(n,&old->client[j])){o=&old->client[j];break;}
        if(!o){d.status=RGDS_GPU_CLIENT_CHANGED;return d;}
        if(n->frag<o->frag||n->tiler<o->tiler){d.status=RGDS_GPU_COUNTER_REGRESSION;return d;}
        uint64_t f=n->frag-o->frag,t=n->tiler-o->tiler;
        if(UINT64_MAX-d.frag_ns<f||UINT64_MAX-d.tiler_ns<t){d.status=RGDS_GPU_COUNTER_REGRESSION;return d;}
        d.frag_ns+=f;d.tiler_ns+=t;
        nonzero|=n->frag||n->tiler;
    }
    if(!nonzero){d.status=RGDS_GPU_ZERO_COUNTERS;return d;}
    /* Panfrost reports estimated job durations. Pipeline overlap can
       exceed wall time. Preserve raw delta; don't label >100 as utilization. */
    d.frag_pct=d.frag_ns/(d.seconds*1e7);d.tiler_pct=d.tiler_ns/(d.seconds*1e7);
    if(d.frag_pct>100||d.tiler_pct>100)d.status=RGDS_GPU_RATE_OVER_100;
    return d;
}
#endif
