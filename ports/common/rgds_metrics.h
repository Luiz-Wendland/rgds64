#ifndef RGDS_METRICS_H
#define RGDS_METRICS_H
#include <stdint.h>
#include <stdio.h>

typedef struct {
    uint64_t total,idle;
    int valid;
} RgdsCpuCounter;
typedef struct {
    uint64_t client,fragment,tiler;
    int valid;
} RgdsGpuCounter;
typedef struct {
    uint64_t previous_ns,process_ns;
    RgdsCpuCounter cpu[5];
    RgdsGpuCounter gpu;
    int gpu_observed;
    char gpu_dir[512];
} RgdsMetrics;
typedef struct {
    double cpu,core[4],process,cpu_mhz,temp,gpu,gpu_mhz,rss_mib,ram;
    int gpu_source; /* 1=device load, 2=per-client engine, 0=unavailable */
} RgdsMetricSample;

/* Parsers take actual Linux counter text. No frequency-as-utilization fallback. */
int rgds_metric_cpu_line(const char *line,RgdsCpuCounter *out);
double rgds_metric_cpu_delta(RgdsCpuCounter before,RgdsCpuCounter after);
double rgds_metric_gpu_load(const char *line);
RgdsGpuCounter rgds_metric_gpu_fd(FILE *f);
double rgds_metric_gpu_delta(RgdsGpuCounter before,RgdsGpuCounter after,uint64_t elapsed,int observed);
void rgds_metrics_sample(RgdsMetrics *state,uint64_t now,RgdsMetricSample *out);
#endif
