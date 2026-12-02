#include "rgds_gpu_fdinfo.h"
#include <assert.h>
#include <math.h>
static RgdsGpuClient parse(const char *s){
    FILE *f=tmpfile();assert(f);fputs(s,f);rewind(f);
    RgdsGpuClient c=rgds_gpu_parse(f);fclose(f);return c;
}
static RgdsGpuClient client(unsigned id,uint64_t f,uint64_t t){
    char s[512];snprintf(s,sizeof s,"drm-driver:\tpanfrost\ndrm-client-id:\t%u\n"
       "drm-engine-fragment:\t%" PRIu64 " ns\ndrm-engine-vertex-tiler:\t%" PRIu64 " ns\n",id,f,t);
    return parse(s);
}
int main(void){
    RgdsGpuSample a={.when=1000},b={.when=2000};
    rgds_gpu_add(&a,client(14,100,20));rgds_gpu_add(&a,client(14,110,21));
    rgds_gpu_add(&a,client(19,300,50));rgds_gpu_finalize(&a);
    assert(a.count==2&&a.fds==3&&a.client[0].frag==110);
    rgds_gpu_add(&b,client(19,100000300,10000050));
    rgds_gpu_add(&b,client(14,200000110,20000021));rgds_gpu_finalize(&b);
    RgdsGpuDelta d=rgds_gpu_delta(&a,&b,1000);
    assert(d.status==RGDS_GPU_OK&&fabs(d.frag_pct-30)<.001&&fabs(d.tiler_pct-3)<.001);
    RgdsGpuSample z={.when=2000};
    rgds_gpu_add(&z,client(14,0,0));rgds_gpu_finalize(&z);
    assert(rgds_gpu_delta(&z,&z,1000).status==RGDS_GPU_BAD_CLOCK);
    z.when=1000;RgdsGpuSample z2=z;z2.when=2000;
    assert(rgds_gpu_delta(&z,&z2,1000).status==RGDS_GPU_ZERO_COUNTERS);
    assert(rgds_gpu_delta(&a,&z2,1000).status==RGDS_GPU_CLIENT_CHANGED);
    b.client[0].frag=0;assert(rgds_gpu_delta(&a,&b,1000).status==RGDS_GPU_COUNTER_REGRESSION);
    b.client[0].frag=2000000300;assert(rgds_gpu_delta(&a,&b,1000).status==RGDS_GPU_RATE_OVER_100);
    RgdsGpuSample missing={0};
    rgds_gpu_add(&missing,parse("drm-driver: panfrost\ndrm-client-id: 2\ndrm-engine-fragment: 10 us\n"));
    rgds_gpu_finalize(&missing);assert(missing.status==RGDS_GPU_MISSING_FIELDS&&missing.missing==1);
    RgdsGpuSample none={0};rgds_gpu_add(&none,parse("drm-driver: rockchip\ndrm-client-id: 9\n"));
    rgds_gpu_finalize(&none);assert(none.status==RGDS_GPU_NO_CLIENT);
    puts("Panfrost fdinfo: multi-client, duplicate, units, warmup, invalid and excessive rates passed");
}
