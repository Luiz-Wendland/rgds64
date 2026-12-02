#ifndef RGDS_TELEMETRY_H
#define RGDS_TELEMETRY_H
#include <stdint.h>
#include <stdio.h>
enum { RGDS_CPU_MAX=16 };
typedef struct { uint64_t total,idle; int valid; } RgdsCpuTicks;
typedef struct {
    uint64_t ns,sample_cpu_ns;
    double cpu[RGDS_CPU_MAX],gpu,gpu_mhz,fragment,tiler,ram_used_mib,ram_total_mib;
    int gpu_source;
    unsigned cores;
} RgdsTelemetrySample;
typedef struct RgdsTelemetry RgdsTelemetry;
unsigned rgds_cpu_read(FILE *f,RgdsCpuTicks out[RGDS_CPU_MAX]);
double rgds_cpu_delta(RgdsCpuTicks old,RgdsCpuTicks now);
int rgds_ram_read(FILE *f,double *used,double *total);
void rgds_telemetry_empty(RgdsTelemetrySample *out);
RgdsTelemetry *rgds_telemetry_start(int allow_profile,int log);
void rgds_telemetry_enable(RgdsTelemetry *t,int enabled);
/* Never waits for a sensor sample or for the worker lock. */
int rgds_telemetry_get(RgdsTelemetry *t,RgdsTelemetrySample *out);
void rgds_telemetry_stop(RgdsTelemetry *t);
#endif
