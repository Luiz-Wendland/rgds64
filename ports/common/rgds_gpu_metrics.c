#define _POSIX_C_SOURCE 200809L
#include "rgds_gpu_metrics.h"
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int read_line(const char *path,char *buf,size_t n){
    FILE *f=fopen(path,"r");if(!f)return 0;
    int ok=fgets(buf,(int)n,f)!=NULL;fclose(f);return ok;
}
static long long read_num(const char *path){
    char b[128],*e;if(!read_line(path,b,sizeof b))return -1;
    long long v=strtoll(b,&e,10);return e==b||v<0?-1:v;
}
static void gpu_discover(RgdsGpuMetrics *h){
    DIR *d=opendir("/sys/class/devfreq");if(!d)return;
    struct dirent *e;char p[512],b[256];unsigned matches=0;
    while((e=readdir(d))){
        if(e->d_name[0]=='.')continue;
        snprintf(p,sizeof p,"/sys/class/devfreq/%s/name",e->d_name);
        int named=read_line(p,b,sizeof b);
        if(strstr(e->d_name,"gpu")||strstr(e->d_name,"mali")||
           (named&&(strstr(b,"gpu")||strstr(b,"mali")||strstr(b,"panfrost")))){
            snprintf(h->gpu_dir,sizeof h->gpu_dir,"/sys/class/devfreq/%s",e->d_name);matches++;
        }
    }
    closedir(d);
    if(matches!=1)h->gpu_dir[0]=0;
}
/* Some Panfrost kernels export per-client drm-engine-* nanoseconds in
   fdinfo instead of devfreq load. Deduplicate GEM clients; show the busiest
   individual engine, not a misleading sum or whole-GPU utilization. */
static int cmp_id(const void *a,const void *b){
    uint64_t x=*(const uint64_t*)a,y=*(const uint64_t*)b;
    return x<y?-1:x>y;
}
static int engine_ns(const char *line,const char *key,uint64_t *value){
    size_t n=strlen(key);
    if(strncmp(line,key,n))return 0;
    const char *p=line+n;while(isspace((unsigned char)*p))p++;
    if(!isdigit((unsigned char)*p))return 0;
    char *end;unsigned long long x=strtoull(p,&end,10);
    while(isspace((unsigned char)*end))end++;
    if(strncmp(end,"ns",2))return 0;
    end+=2;while(isspace((unsigned char)*end))end++;
    if(*end)return 0;
    *value=(uint64_t)x;return 1;
}
unsigned rgds_gpu_fdinfo(FILE *f,uint64_t *id,uint64_t ns[4]){
    if(!f||!id||!ns)return 0;
    char b[256],driver[64]={0};unsigned bits=0;int hasid=0;
    memset(ns,0,4*sizeof *ns);
    while(fgets(b,sizeof b,f)){
        unsigned long long x;
        if(sscanf(b,"drm-driver: %63s",driver)==1)continue;
        if(sscanf(b,"drm-client-id: %llu",&x)==1){*id=x;hasid=1;continue;}
        if(engine_ns(b,"drm-engine-fragment:",&ns[0]))bits|=1;
        else if(engine_ns(b,"drm-engine-vertex-tiler:",&ns[1]))bits|=2;
        else if(engine_ns(b,"drm-engine-compute:",&ns[2]))bits|=4;
        else if(engine_ns(b,"drm-engine-vertex:",&ns[3]))bits|=8;
    }
    return !strcmp(driver,"panfrost")&&hasid?bits:0;
}
static double gpu_engines(RgdsGpuMetrics *h,uint64_t now,int profile_active){
    for(unsigned i=0;i<4;i++)h->engine_pct[i]=-1;
    DIR *d=opendir("/proc/self/fdinfo");if(!d)return -1;
    struct dirent *e;uint64_t sums[4]={0},seen[64];unsigned nseen=0,valid=0;
    while((e=readdir(d))){
        if(!isdigit((unsigned char)e->d_name[0]))continue;
        char path[128];uint64_t id=0,ns[4]={0};unsigned bits=0;
        snprintf(path,sizeof path,"/proc/self/fdinfo/%.32s",e->d_name);
        FILE *f=fopen(path,"r");if(!f)continue;
        bits=rgds_gpu_fdinfo(f,&id,ns);fclose(f);
        if(!bits||nseen==64)continue;
        int dup=0;for(unsigned i=0;i<nseen;i++)if(seen[i]==id)dup=1;
        if(dup)continue;
        seen[nseen++]=id;valid|=bits;
        for(unsigned i=0;i<4;i++)if(bits&(1u<<i))sums[i]+=ns[i];
    }
    closedir(d);double busiest=-1;
    qsort(seen,nseen,sizeof seen[0],cmp_id);
    /* Zero counters on an unprofiled kernel are not evidence of idle.
     * Do not compute deltas across client replacement or counter resets. */
    int confirmed=profile_active;
    for(unsigned i=0;i<4;i++)if(sums[i])confirmed=1;
    if(confirmed&&h->engine_sample_ns&&now>h->engine_sample_ns&&valid==h->engine_valid&&
       nseen==h->engine_clients&&!memcmp(seen,h->engine_ids,nseen*sizeof seen[0])){
        for(unsigned i=0;i<4;i++)if((valid&(1u<<i))&&sums[i]>=h->engine_ns[i]){
            double v=100.0*(sums[i]-h->engine_ns[i])/(now-h->engine_sample_ns);
            if(v<=100.5){h->engine_pct[i]=v>100?100:v;if(h->engine_pct[i]>busiest)busiest=h->engine_pct[i];}
        }
    }
    h->engine_sample_ns=now;h->engine_valid=valid;h->engine_clients=nseen;
    memcpy(h->engine_ids,seen,nseen*sizeof seen[0]);memcpy(h->engine_ns,sums,sizeof sums);
    return busiest;
}
void rgds_gpu_sample(RgdsGpuMetrics *h,uint64_t now,int profile_active,double *load,double *mhz){
    *load=*mhz=-1;h->source=0;
    for(unsigned i=0;i<4;i++)h->engine_pct[i]=-1;
    if(!h->gpu_dir[0])gpu_discover(h);
    if(!h->gpu_dir[0]){*load=gpu_engines(h,now,profile_active);h->source=*load>=0?2:0;return;}
    char p[640],b[128];
    snprintf(p,sizeof p,"%s/cur_freq",h->gpu_dir);long long hz=read_num(p);
    if(hz>=0)*mhz=hz/1e6;
    snprintf(p,sizeof p,"%s/load",h->gpu_dir);
    if(read_line(p,b,sizeof b)){
        /* Rockchip's explicit load format is e.g. "42@800000000Hz".
           Plain 0..100 is also accepted. Never infer load from frequency. */
        char *e;double v=strtod(b,&e);
        if(e!=b&&v>=0&&v<=100){
            while(isspace((unsigned char)*e))e++;
            if(!*e||*e=='@'||*e=='%'){*load=v;h->source=1;}
        }
    }
    if(*load<0){*load=gpu_engines(h,now,profile_active);h->source=*load>=0?2:0;}
}
