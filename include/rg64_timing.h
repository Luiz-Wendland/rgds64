#ifndef RG64_TIMING_H
#define RG64_TIMING_H
/* Bounded, allocation-free wall-time histogram. Approximate quantiles:
 * 0.25 ms buckets up to 255.75 ms; overflow is reported separately.
 * CLOCK_MONOTONIC timings are CPU/driver wall time, never GPU timers. */
#include <stdint.h>
#include <stdio.h>
#include <time.h>
typedef struct {
    uint64_t n,sum,max,overflow;
    uint32_t buckets[1024];
} rg64_timing;
static inline uint64_t rg64_now_ns(void){
    struct timespec t;
    if(clock_gettime(CLOCK_MONOTONIC,&t))return 0;
    return (uint64_t)t.tv_sec*1000000000ull+(uint64_t)t.tv_nsec;
}
static inline void rg64_timing_add(rg64_timing *h,uint64_t start){
    uint64_t end=rg64_now_ns();
    if(!start||end<start)return;
    uint64_t ns=end-start,k=ns/250000u;
    h->n++;h->sum+=ns;if(ns>h->max)h->max=ns;
    if(k>=1024){h->overflow++;k=1023;}
    h->buckets[k]++;
}
static inline double rg64_quantile(const rg64_timing *h,unsigned pct){
    uint64_t goal=(h->n*pct+99)/100,seen=0;
    if(!goal)return 0;
    for(unsigned i=0;i<1024;i++){
        seen+=h->buckets[i];
        if(seen>=goal)return (i+1)*0.25;
    }
    return 256.;
}
static inline void rg64_timing_log(const char *side,const char *stage,const rg64_timing *h){
    if(!h->n)return;
    fprintf(stderr,"[zc-timing] side=%s stage=%s n=%llu mean_ms=%.3f p50_upper_ms=%.2f p95_upper_ms=%.2f p99_upper_ms=%.2f max_ms=%.3f overflow=%llu\n",
        side,stage,(unsigned long long)h->n,(double)h->sum/h->n/1e6,
        rg64_quantile(h,50),rg64_quantile(h,95),rg64_quantile(h,99),
        h->max/1e6,(unsigned long long)h->overflow);
}
#endif
