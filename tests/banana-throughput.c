#include <stddef.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "rgds_throughput.h"
typedef struct{uint64_t now;unsigned poses,drains,stop_at;bool fail;} Test;
static uint64_t now(void *p){return ((Test *)p)->now;}
static bool pose(void *p){Test *t=p;t->poses++;t->now+=2;return !t->fail;}
static bool drain(void *p){Test *t=p;t->drains++;t->now+=4;return true;}
static const char *stop(void *p){Test *t=p;return t->stop_at&&t->drains>=t->stop_at?"thermal_stop":NULL;}
int main(void){
    Test t={0};RgdsThroughputOps ops={&t,now,pose,drain,stop};
    RgdsThroughputResult r=rgds_throughput_run(&ops,100,1,8);
    assert(!strcmp(r.status,"complete")&&r.poses==40&&r.ticks==100&&t.drains==5);
    t=(Test){.stop_at=2};r=rgds_throughput_run(&ops,100,30,8);
    assert(!strcmp(r.status,"thermal_stop")&&r.poses==16&&r.ticks==40);
    t=(Test){.fail=true};r=rgds_throughput_run(&ops,100,1,8);
    assert(!strcmp(r.status,"render_failed")&&r.poses==0&&t.drains==1);
    assert(!strcmp(rgds_throughput_run(&ops,100,1,0).status,"invalid"));
    puts("Throughput scheduler: GPU drain, actual elapsed time, thermal stop and render failure passed");
}
