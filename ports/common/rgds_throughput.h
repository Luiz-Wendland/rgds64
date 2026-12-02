#ifndef RGDS_THROUGHPUT_H
#define RGDS_THROUGHPUT_H
#include <stdbool.h>
#include <stdint.h>
typedef struct {
    void *ctx;
    uint64_t (*now)(void *);
    bool (*pose)(void *);
    bool (*drain)(void *);
    /* Return a static reason token to stop, or NULL. */
    const char *(*stop)(void *);
} RgdsThroughputOps;
typedef struct { const char *status; uint64_t poses,ticks; } RgdsThroughputResult;
/* Called on the graphics owner with an already-warmed frozen pose.
 * Completion includes GPU drain; no presentation or simulation. */
static inline RgdsThroughputResult rgds_throughput_run(const RgdsThroughputOps *ops,
        uint64_t hz,unsigned seconds,unsigned batch){
    RgdsThroughputResult r={"invalid",0,0};
    if(!ops||!ops->now||!ops->pose||!ops->drain||!ops->stop||!hz||!seconds||
       hz>UINT64_MAX/seconds||!batch||batch>32)return r;
    const uint64_t start=ops->now(ops->ctx),limit=hz*seconds;
    r.status="complete";
    for(;;){
        const char *stop=ops->stop(ops->ctx);
        if(stop){r.status=stop;break;}
        unsigned submitted=0;
        for(;submitted<batch;submitted++)if(!ops->pose(ops->ctx))break;
        bool drained=ops->drain(ops->ctx);
        if(!drained||submitted!=batch){r.status="render_failed";break;}
        r.poses+=submitted;
        uint64_t now=ops->now(ops->ctx);
        if(now<start){r.status="clock_regression";break;}
        r.ticks=now-start;
        if(r.ticks>=limit)break;
        if(r.poses>=UINT64_C(10000000)){r.status="pose_limit";break;}
    }
    return r;
}
#endif
