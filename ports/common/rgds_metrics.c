#define _POSIX_C_SOURCE 200809L
#include "rgds_metrics.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <inttypes.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static int read_line(const char *path,char *b,size_t n){
    FILE *f=fopen(path,"r");if(!f)return 0;
    int ok=fgets(b,(int)n,f)!=NULL;fclose(f);return ok;
}
static double read_num(const char *path){
    char b[128],*e;if(!read_line(path,b,sizeof b))return -1;
    errno=0;double v=strtod(b,&e);
    if(errno||e==b||!isfinite(v)||v<0)return -1;
    while(isspace((unsigned char)*e))e++;
    return *e?-1:v;
}
int rgds_metric_cpu_line(const char *line,RgdsCpuCounter *out){
    char label[16];uint64_t t[8];
    if(sscanf(line,"%15s %" SCNu64 " %" SCNu64 " %" SCNu64 " %" SCNu64
        " %" SCNu64 " %" SCNu64 " %" SCNu64 " %" SCNu64,
        label,&t[0],&t[1],&t[2],&t[3],&t[4],&t[5],&t[6],&t[7])!=9)return -1;
    if(strncmp(label,"cpu",3))return -1;
    int index=0;
    if(label[3]){
        if(label[4]||label[3]<'0'||label[3]>'3')return -1;
        index=label[3]-'0'+1;
    }
    uint64_t total=0;
    for(unsigned i=0;i<8;i++){if(UINT64_MAX-total<t[i])return -1;total+=t[i];}
    *out=(RgdsCpuCounter){total,t[3]+t[4],1};return index;
}
double rgds_metric_cpu_delta(RgdsCpuCounter a,RgdsCpuCounter b){
    if(!a.valid||!b.valid||b.total<=a.total||b.idle<a.idle||b.idle-a.idle>b.total-a.total)return -1;
    return 100.0*(1.0-(double)(b.idle-a.idle)/(b.total-a.total));
}
double rgds_metric_gpu_load(const char *s){
    char *e;errno=0;double v=strtod(s,&e);
    if(e==s||errno||!isfinite(v)||v<0||v>100)return -1;
    while(isspace((unsigned char)*e))e++;
    if(*e=='%')e++;
    else if(*e=='@'){ /* Rockchip devfreq: percentage@frequencyHz */
        if(!isdigit((unsigned char)*++e))return -1;
        while(isdigit((unsigned char)*e))e++;
        if(strncmp(e,"Hz",2))return -1;
        e+=2;
    }
    while(isspace((unsigned char)*e))e++;
    return *e?-1:v;
}
RgdsGpuCounter rgds_metric_gpu_fd(FILE *f){
    RgdsGpuCounter c={0};unsigned bits=0;char b[256],name[32],unit[8],extra;
    while(fgets(b,sizeof b,f)){
        if(sscanf(b,"drm-driver: %31s",name)==1&&!strcmp(name,"panfrost"))bits|=1;
        if(sscanf(b,"drm-client-id: %" SCNu64,&c.client)==1)bits|=2;
        if(sscanf(b,"drm-engine-fragment: %" SCNu64 " %7s %c",&c.fragment,unit,&extra)==2&&!strcmp(unit,"ns"))bits|=4;
        if(sscanf(b,"drm-engine-vertex-tiler: %" SCNu64 " %7s %c",&c.tiler,unit,&extra)==2&&!strcmp(unit,"ns"))bits|=8;
    }
    c.valid=bits==15;return c;
}
double rgds_metric_gpu_delta(RgdsGpuCounter a,RgdsGpuCounter b,uint64_t dt,int observed){
    if(!a.valid||!b.valid||a.client!=b.client||!dt||!observed||
       b.fragment<a.fragment||b.tiler<a.tiler)return -1;
    double f=100.0*(b.fragment-a.fragment)/dt,t=100.0*(b.tiler-a.tiler)/dt;
    if(f>100.0||t>100.0)return -1;
    return f>t?f:t;
}
static RgdsGpuCounter gpu_fd_sample(void){
    RgdsGpuCounter out={0};DIR *d=opendir("/proc/self/fdinfo");if(!d)return out;
    struct dirent *e;
    while((e=readdir(d))){
        if(!*e->d_name||strspn(e->d_name,"0123456789")!=strlen(e->d_name))continue;
        char p[128];snprintf(p,sizeof p,"/proc/self/fdinfo/%.32s",e->d_name);
        FILE *f=fopen(p,"r");if(!f)continue;
        RgdsGpuCounter v=rgds_metric_gpu_fd(f);fclose(f);
        if(!v.valid)continue;
        if(!out.valid)out=v;
        else if(out.client!=v.client){out.valid=0;break;}
        else {if(v.fragment>out.fragment)out.fragment=v.fragment;if(v.tiler>out.tiler)out.tiler=v.tiler;}
    }
    closedir(d);return out;
}
static void gpu_discover(RgdsMetrics *s){
    DIR *d=opendir("/sys/class/devfreq");if(!d)return;
    struct dirent *e;char p[640],name[128];
    while((e=readdir(d))){
        if(e->d_name[0]=='.')continue;
        snprintf(p,sizeof p,"/sys/class/devfreq/%s/name",e->d_name);
        int ok=read_line(p,name,sizeof name);
        if(strstr(e->d_name,"gpu")||strstr(e->d_name,"mali")||
           (ok&&(strstr(name,"gpu")||strstr(name,"mali")||strstr(name,"panfrost")))){
            snprintf(s->gpu_dir,sizeof s->gpu_dir,"/sys/class/devfreq/%s",e->d_name);break;
        }
    }
    closedir(d);
}
static uint64_t process_ns(void){
    struct timespec t;if(clock_gettime(CLOCK_PROCESS_CPUTIME_ID,&t))return 0;
    return (uint64_t)t.tv_sec*UINT64_C(1000000000)+(uint64_t)t.tv_nsec;
}
void rgds_metrics_sample(RgdsMetrics *s,uint64_t now,RgdsMetricSample *o){
    *o=(RgdsMetricSample){.cpu=-1,.core={-1,-1,-1,-1},.process=-1,.cpu_mhz=-1,
        .temp=-1,.gpu=-1,.gpu_mhz=-1,.rss_mib=-1,.ram=-1};
    uint64_t dt=s->previous_ns&&now>s->previous_ns?now-s->previous_ns:0;
    RgdsCpuCounter next[5]={{0}};char b[256];
    FILE *f=fopen("/proc/stat","r");
    if(f){while(fgets(b,sizeof b,f)){
        RgdsCpuCounter c;int i=rgds_metric_cpu_line(b,&c);if(i>=0)next[i]=c;
        if(strncmp(b,"cpu",3))break;
    }fclose(f);}
    o->cpu=rgds_metric_cpu_delta(s->cpu[0],next[0]);
    for(int i=0;i<4;i++)o->core[i]=rgds_metric_cpu_delta(s->cpu[i+1],next[i+1]);
    memcpy(s->cpu,next,sizeof next);
    uint64_t cpu=process_ns();
    if(dt&&cpu&&s->process_ns&&cpu>=s->process_ns)o->process=100.0*(cpu-s->process_ns)/dt;
    s->process_ns=cpu;
    double khz=read_num("/sys/devices/system/cpu/cpufreq/policy0/scaling_cur_freq");
    if(khz>=0)o->cpu_mhz=khz/1000.0;
    for(unsigned i=0;i<4;i++){
        char p[128];snprintf(p,sizeof p,"/sys/devices/system/cpu/cpu%u/cpufreq/scaling_cur_freq",i);
        double v=read_num(p);if(v>=0&&v/1000.0>o->cpu_mhz)o->cpu_mhz=v/1000.0;
    }
    for(unsigned i=0;i<16;i++){
        char p[128];snprintf(p,sizeof p,"/sys/class/thermal/thermal_zone%u/type",i);
        if(read_line(p,b,sizeof b)&&(strstr(b,"cpu")||strstr(b,"soc"))){
            snprintf(p,sizeof p,"/sys/class/thermal/thermal_zone%u/temp",i);
            double v=read_num(p);if(v>0&&v<150000){o->temp=v/1000.0;break;}
        }
    }
    if(!s->gpu_dir[0])gpu_discover(s);
    if(s->gpu_dir[0]){
        char p[640];snprintf(p,sizeof p,"%s/cur_freq",s->gpu_dir);
        double hz=read_num(p);if(hz>=0)o->gpu_mhz=hz/1000000.0;
        snprintf(p,sizeof p,"%s/load",s->gpu_dir);
        if(read_line(p,b,sizeof b)){o->gpu=rgds_metric_gpu_load(b);if(o->gpu>=0)o->gpu_source=1;}
    }
    RgdsGpuCounter g=gpu_fd_sample();
    if(!g.valid||!s->gpu.valid||s->gpu.client!=g.client||g.fragment<s->gpu.fragment||g.tiler<s->gpu.tiler)
        s->gpu_observed=0;
    if(g.valid&&(g.fragment||g.tiler))s->gpu_observed=1;
    if(o->gpu<0){o->gpu=rgds_metric_gpu_delta(s->gpu,g,dt,s->gpu_observed);if(o->gpu>=0)o->gpu_source=2;}
    s->gpu=g;s->previous_ns=now;
    unsigned long pages=0;long page=sysconf(_SC_PAGESIZE);
    f=fopen("/proc/self/statm","r");
    if(f){if(fscanf(f,"%*u %lu",&pages)==1&&page>0)o->rss_mib=(double)pages*page/1048576.0;fclose(f);}
    unsigned long long total=0,available=0;int got=0;
    f=fopen("/proc/meminfo","r");
    if(f){while(fgets(b,sizeof b,f)){
        if(sscanf(b,"MemTotal: %llu kB",&total)==1)got|=1;
        if(sscanf(b,"MemAvailable: %llu kB",&available)==1)got|=2;
        if(got==3)break;
    }fclose(f);}
    if(got==3&&total&&available<=total)o->ram=100.0*(total-available)/total;
}
