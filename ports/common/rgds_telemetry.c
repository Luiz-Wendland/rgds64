#define _POSIX_C_SOURCE 200809L
#include "rgds_telemetry.h"
#include "rgds_gpu_metrics.h"
#include "panfrost_profile.h"
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/resource.h>

struct RgdsTelemetry {
    pthread_t thread;
    pthread_mutex_t mutex;
    pthread_cond_t changed;
    unsigned epoch;
    int enabled,stop,profile,log;
    RgdsTelemetrySample latest;
};
static uint64_t ns(clockid_t clk){
    struct timespec t;
    if(clock_gettime(clk,&t))return 0;
    return (uint64_t)t.tv_sec*1000000000ull+(uint64_t)t.tv_nsec;
}
void rgds_telemetry_empty(RgdsTelemetrySample *v){
    memset(v,0,sizeof *v);
    for(unsigned i=0;i<RGDS_CPU_MAX;i++)v->cpu[i]=-1;
    v->gpu=v->gpu_mhz=v->fragment=v->tiler=v->ram_used_mib=v->ram_total_mib=-1;
}
unsigned rgds_cpu_read(FILE *f,RgdsCpuTicks out[RGDS_CPU_MAX]){
    memset(out,0,RGDS_CPU_MAX*sizeof *out);
    if(!f)return 0;
    unsigned cores=0,id;char line[512];
    while(fgets(line,sizeof line,f)){
        if(strncmp(line,"cpu",3))break;
        if(line[3]<'0'||line[3]>'9')continue; /* aggregate row is not a core */
        unsigned long long u,n,s,idle,io,irq,soft,steal;
        if(sscanf(line,"cpu%u %llu %llu %llu %llu %llu %llu %llu %llu",
                  &id,&u,&n,&s,&idle,&io,&irq,&soft,&steal)!=9||id>=RGDS_CPU_MAX)continue;
        out[id]=(RgdsCpuTicks){u+n+s+idle+io+irq+soft+steal,idle+io,1};
        if(id+1>cores)cores=id+1;
    }
    return cores;
}
double rgds_cpu_delta(RgdsCpuTicks old,RgdsCpuTicks now){
    if(!old.valid||!now.valid||now.total<=old.total||now.idle<old.idle)return -1;
    uint64_t dt=now.total-old.total,di=now.idle-old.idle;
    return di<=dt?100.0*(double)(dt-di)/(double)dt:-1;
}
int rgds_ram_read(FILE *f,double *used,double *total){
    *used=*total=-1;
    if(!f)return 0;
    char line[256];unsigned long long all=0,avail=0;unsigned seen=0;
    while(fgets(line,sizeof line,f)){
        if(sscanf(line,"MemTotal: %llu kB",&all)==1)seen|=1;
        if(sscanf(line,"MemAvailable: %llu kB",&avail)==1)seen|=2;
        if(seen==3)break;
    }
    if(seen!=3||!all||avail>all)return 0;
    *used=(all-avail)/1024.0;*total=all/1024.0;
    return 1;
}
static void release_profile(Rg64PanfrostProfile *p){
    if(!rg64_panfrost_profile_close(p))
        fprintf(stderr,"[rgds-telemetry] profiling restoration failed: %s\n",p->path);
}
static void *sample_thread(void *arg){
    RgdsTelemetry *t=arg;
    /* Linux nice is per thread. No GL calls or guest access here. */
    (void)setpriority(PRIO_PROCESS,0,19);
    RgdsCpuTicks prev[RGDS_CPU_MAX]={0};
    RgdsGpuMetrics gpu={0};Rg64PanfrostProfile lease={0};
    int tried=0;unsigned epoch=0;
    pthread_mutex_lock(&t->mutex);
    while(!t->stop){
        if(epoch!=t->epoch||!t->enabled){
            epoch=t->epoch;
            pthread_mutex_unlock(&t->mutex);
            release_profile(&lease);
            memset(prev,0,sizeof prev);memset(&gpu,0,sizeof gpu);tried=0;
            pthread_mutex_lock(&t->mutex);
            if(epoch!=t->epoch)continue;
        }
        if(!t->enabled){
            pthread_cond_wait(&t->changed,&t->mutex);
            continue;
        }
        pthread_mutex_unlock(&t->mutex);
        RgdsTelemetrySample v;rgds_telemetry_empty(&v);
        v.ns=ns(CLOCK_MONOTONIC);
        uint64_t start=ns(CLOCK_THREAD_CPUTIME_ID);
        RgdsCpuTicks next[RGDS_CPU_MAX];FILE *fp=fopen("/proc/stat","r");
        v.cores=rgds_cpu_read(fp,next);if(fp)fclose(fp);
        for(unsigned i=0;i<v.cores;i++)v.cpu[i]=rgds_cpu_delta(prev[i],next[i]);
        memcpy(prev,next,sizeof prev);
        fp=fopen("/proc/meminfo","r");
        rgds_ram_read(fp,&v.ram_used_mib,&v.ram_total_mib);if(fp)fclose(fp);
        rgds_gpu_sample(&gpu,v.ns,lease.active,&v.gpu,&v.gpu_mhz);
        /* Global devfreq first. Otherwise enable the documented Panfrost
         * counter ABI only when explicitly permitted by the launcher. */
        if(gpu.source!=1&&t->profile&&!tried){
            tried=1;
            int ok=rg64_panfrost_profile_discover(&lease);
            fprintf(stderr,"[rgds-telemetry] panfrost_profiling=%s changed=%d\n",ok?"enabled":"unavailable",lease.changed);
        }
        v.gpu_source=gpu.source;v.fragment=gpu.engine_pct[0];v.tiler=gpu.engine_pct[1];
        uint64_t end=ns(CLOCK_THREAD_CPUTIME_ID);
        v.sample_cpu_ns=start&&end>=start?end-start:0;
        if(t->log)fprintf(stderr,"[rgds-telemetry] ns=%llu cpu0=%.1f cpu1=%.1f cpu2=%.1f cpu3=%.1f gpu=%.1f source=%s fragment=%.1f tiler=%.1f gpu_mhz=%.1f ram_used_mib=%.1f ram_total_mib=%.1f sampler_us=%.1f\n",
            (unsigned long long)v.ns,v.cpu[0],v.cpu[1],v.cpu[2],v.cpu[3],v.gpu,
            v.gpu_source==1?"devfreq":v.gpu_source==2?"panfrost_engine_max":"unavailable",
            v.fragment,v.tiler,v.gpu_mhz,v.ram_used_mib,v.ram_total_mib,v.sample_cpu_ns/1000.0);
        pthread_mutex_lock(&t->mutex);
        if(t->enabled&&!t->stop&&epoch==t->epoch)t->latest=v;
        uint64_t deadline=v.ns+1000000000ull;
        struct timespec until={(time_t)(deadline/1000000000ull),(long)(deadline%1000000000ull)};
        while(t->enabled&&!t->stop&&epoch==t->epoch&&ns(CLOCK_MONOTONIC)<deadline)
            pthread_cond_timedwait(&t->changed,&t->mutex,&until);
    }
    pthread_mutex_unlock(&t->mutex);release_profile(&lease);return NULL;
}
RgdsTelemetry *rgds_telemetry_start(int allow_profile,int log){
    RgdsTelemetry *t=calloc(1,sizeof *t);
    if(!t)return NULL;
    t->enabled=1;t->profile=allow_profile;t->log=log;rgds_telemetry_empty(&t->latest);
    if(pthread_mutex_init(&t->mutex,NULL))goto free_only;
    pthread_condattr_t attr;
    if(pthread_condattr_init(&attr))goto mutex_only;
    int rc=pthread_condattr_setclock(&attr,CLOCK_MONOTONIC);
    if(!rc)rc=pthread_cond_init(&t->changed,&attr);
    pthread_condattr_destroy(&attr);
    if(rc)goto mutex_only;
    if(pthread_create(&t->thread,NULL,sample_thread,t))goto cond_only;
    return t;
cond_only:pthread_cond_destroy(&t->changed);
mutex_only:pthread_mutex_destroy(&t->mutex);
free_only:free(t);return NULL;
}
void rgds_telemetry_enable(RgdsTelemetry *t,int enabled){
    if(!t)return;
    pthread_mutex_lock(&t->mutex);
    if(t->enabled!=!!enabled){
        t->enabled=!!enabled;t->epoch++;
        rgds_telemetry_empty(&t->latest);pthread_cond_signal(&t->changed);
    }
    pthread_mutex_unlock(&t->mutex);
}
int rgds_telemetry_get(RgdsTelemetry *t,RgdsTelemetrySample *v){
    if(!t||!v||pthread_mutex_trylock(&t->mutex))return 0;
    int ok=t->enabled&&t->latest.ns!=0;
    if(ok)*v=t->latest;
    pthread_mutex_unlock(&t->mutex);return ok;
}
void rgds_telemetry_stop(RgdsTelemetry *t){
    if(!t)return;
    pthread_mutex_lock(&t->mutex);t->stop=1;pthread_cond_signal(&t->changed);
    pthread_mutex_unlock(&t->mutex);pthread_join(t->thread,NULL);
    pthread_cond_destroy(&t->changed);pthread_mutex_destroy(&t->mutex);free(t);
}
