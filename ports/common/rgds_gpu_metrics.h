#ifndef RGDS_GPU_METRICS_H
#define RGDS_GPU_METRICS_H
#include <stdint.h>
#include <stdio.h>
/* Extracted from the existing zero-copy worker. Source 1 is whole-device
 * devfreq load, 2 is busiest per-process DRM engine; negative is unknown. */
typedef struct {
    char gpu_dir[512];
    uint64_t engine_ns[4],engine_sample_ns;
    unsigned engine_valid,engine_clients;
    uint64_t engine_ids[64];
    double engine_pct[4];
    int source;
} RgdsGpuMetrics;
unsigned rgds_gpu_fdinfo(FILE *f,uint64_t *id,uint64_t ns[4]);
void rgds_gpu_sample(RgdsGpuMetrics *h,uint64_t now,int profile_active,double *load,double *mhz);
#endif
