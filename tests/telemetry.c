#define _GNU_SOURCE
#include "rgds_hud.h"
#include "rgds_gpu_metrics.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"telemetry line %d: %s\n",__LINE__,#x);return 1;}}while(0)
static unsigned bad,rects;
static void rect(void *p,int x,int y,int w,int h,unsigned rgb){
    (void)p;(void)rgb;rects++;
    if(x<0||y<0||w<=0||h<=0||x+w>RGDS_HUD_W||y+h>RGDS_HUD_H)bad++;
}
int main(void){
    char first[]="cpu  10 0 10 80 0 0 0 0 0 0\ncpu0 10 0 10 80 0 0 0 0 12 0\ncpu2 1 0 9 90 0 0 0 0\nintr 0\n";
    char second[]="cpu  40 0 20 140 0 0 0 0\ncpu0 40 0 20 140 0 0 0 0 99 0\ncpu2 1 0 9 190 0 0 0 0\n";
    RgdsCpuTicks a[RGDS_CPU_MAX],b[RGDS_CPU_MAX];
    FILE *f=fmemopen(first,strlen(first),"r");CHECK(f);CHECK(rgds_cpu_read(f,a)==3&&!a[10].valid);fclose(f);
    f=fmemopen(second,strlen(second),"r");CHECK(f);CHECK(rgds_cpu_read(f,b)==3);fclose(f);
    CHECK(rgds_cpu_delta(a[0],b[0])==40.0);
    CHECK(rgds_cpu_delta(a[1],b[1])<0);CHECK(rgds_cpu_delta(a[2],b[2])==0.0);CHECK(rgds_cpu_delta(b[0],a[0])<0);
    char memory[]="MemTotal: 2048000 kB\nMemAvailable: 1024000 kB\n";
    double used,total;f=fmemopen(memory,strlen(memory),"r");CHECK(f);
    CHECK(rgds_ram_read(f,&used,&total)&&used==1000.0&&total==2000.0);fclose(f);
    char drm[]="drm-driver: panfrost\ndrm-client-id: 7\ndrm-engine-fragment: 123456789 ns\ndrm-engine-vertex-tiler: 50000000 ns\n";
    uint64_t id=0,engines[4];f=fmemopen(drm,strlen(drm),"r");CHECK(f);
    CHECK(rgds_gpu_fdinfo(f,&id,engines)==3&&id==7&&engines[0]==123456789&&engines[1]==50000000);fclose(f);
    char wrong[]="drm-driver: panfrost\ndrm-client-id: 7\ndrm-engine-fragment: 50 cycles\n";
    f=fmemopen(wrong,strlen(wrong),"r");CHECK(f);CHECK(!rgds_gpu_fdinfo(f,&id,engines));fclose(f);
    RgdsTelemetrySample v;rgds_telemetry_empty(&v);CHECK(v.gpu<0&&v.cpu[0]<0&&v.ram_used_mib<0);
    rgds_hud_draw(rect,NULL,&v,-1,60);CHECK(!bad&&rects);
    for(unsigned i=0;i<4;i++)v.cpu[i]=100.0;
    v.cores=4;v.gpu=100;v.gpu_source=2;v.fragment=100;v.tiler=80;v.ram_used_mib=1000;v.ram_total_mib=2000;
    rgds_hud_draw(rect,NULL,&v,29.9,30);CHECK(!bad);
    RgdsTelemetry *t=rgds_telemetry_start(0,0);CHECK(t);
    const struct timespec wait={0,10000000};int got=0;
    for(int i=0;i<200&&!got;i++){got=rgds_telemetry_get(t,&v);if(!got)nanosleep(&wait,NULL);}
    rgds_telemetry_enable(t,0);CHECK(!rgds_telemetry_get(t,&v));
    rgds_telemetry_enable(t,1);rgds_telemetry_stop(t);CHECK(got);
    puts("Telemetry: per-core deltas, Panfrost units, RAM, bounded HUD, snapshot and lifecycle");return 0;
}
