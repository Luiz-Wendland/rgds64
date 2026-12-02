#include "rgds_metrics.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
int main(void){
    RgdsCpuCounter a,b;
    assert(rgds_metric_cpu_line("cpu 10 0 5 85 0 0 0 0",&a)==0);
    assert(rgds_metric_cpu_line("cpu0 50 0 15 135 0 0 0 0",&b)==1);
    assert(rgds_metric_cpu_delta(a,b)==50);
    assert(rgds_metric_cpu_delta(b,a)<0);
    assert(rgds_metric_cpu_line("cpu5 1 2 3 4 5 6 7 8",&b)<0);
    assert(rgds_metric_gpu_load("42@800000000Hz\n")==42);
    assert(rgds_metric_gpu_load("0\n")==0);
    assert(rgds_metric_gpu_load("97%")==97);
    assert(rgds_metric_gpu_load("800000000")<0);
    assert(rgds_metric_gpu_load("nan")<0);
    assert(rgds_metric_gpu_load("42@junk")<0);
    FILE *f=tmpfile();assert(f);
    fputs("drm-driver: panfrost\ndrm-client-id: 4\ndrm-engine-fragment: 100 ns\ndrm-engine-vertex-tiler: 200 ns\n",f);
    rewind(f);RgdsGpuCounter x=rgds_metric_gpu_fd(f);fclose(f);
    assert(x.valid&&x.client==4&&x.fragment==100&&x.tiler==200);
    RgdsGpuCounter y=x;y.fragment+=400;y.tiler+=700;
    assert(rgds_metric_gpu_delta(x,y,1000,1)==70);
    assert(rgds_metric_gpu_delta(x,y,1000,0)<0);
    y.client=5;assert(rgds_metric_gpu_delta(x,y,1000,1)<0);
    puts("Linux CPU deltas, Rockchip load, Panfrost fdinfo and reset guards passed");
    return 0;
}
