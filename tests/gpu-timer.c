#include "gpu-timer.h"
#include <stdio.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"timer:%d %s\n",__LINE__,#x);return 1;}}while(0)
static unsigned ready[RG64_TIMER_SLOTS+1],bad,active,begins,ends,results,deletes;
static int disjoint;
static void GL_APIENTRY begin(GLenum e,GLuint id){if(e!=0x88bf||!id||active)bad++;active=id;begins++;}
static void GL_APIENTRY end(GLenum e){if(e!=0x88bf||!active)bad++;active=0;ends++;}
static void GL_APIENTRY available(GLuint id,GLenum e,GLuint *v){if(e!=0x8867||id>RG64_TIMER_SLOTS)bad++;*v=ready[id];}
static void GL_APIENTRY result(GLuint id,GLenum e,GLuint64 *v){if(e!=0x8866||!ready[id])bad++;results++;*v=100+id;}
static void GL_APIENTRY integer(GLenum e,GLint *v){if(e!=0x8fbb)bad++;*v=disjoint;disjoint=0;}
static void GL_APIENTRY del(GLsizei n,const GLuint *p){if(n!=RG64_TIMER_SLOTS||!p)bad++;deletes++;}
int main(void){
    rg64_gpu_timer t={0};
    CHECK(!rg64_gpu_timer_begin(&t,RG64_TIMER_DRAW));
    t.enabled=1;t.requested=1;t.begin=begin;t.end=end;t.available=available;t.result=result;t.integer=integer;t.del=del;
    for(unsigned i=0;i<RG64_TIMER_SLOTS;i++)t.ids[i]=i+1;
    for(unsigned i=0;i<RG64_TIMER_SLOTS;i++){
        CHECK(rg64_gpu_timer_begin(&t,RG64_TIMER_DRAW));rg64_gpu_timer_end(&t);
    }
    CHECK(!rg64_gpu_timer_begin(&t,RG64_TIMER_DRAW)&&t.dropped==1&&results==0);
    ready[1]=1;rg64_gpu_timer_poll(&t);
    CHECK(t.samples[RG64_TIMER_DRAW]==1&&t.ns[RG64_TIMER_DRAW]==101&&results==1);
    CHECK(rg64_gpu_timer_begin(&t,RG64_TIMER_DEPTH_COPY));rg64_gpu_timer_end(&t);
    ready[1]=0;disjoint=1;rg64_gpu_timer_poll(&t);
    CHECK(t.disjoints==1&&t.count==RG64_TIMER_SLOTS&&results==1);
    memset(ready,1,sizeof ready);rg64_gpu_timer_poll(&t);
    CHECK(t.count==0&&t.discarded==RG64_TIMER_SLOTS&&results==1);
    CHECK(rg64_gpu_timer_begin(&t,RG64_TIMER_COLOR_COPY));rg64_gpu_timer_end(&t);rg64_gpu_timer_poll(&t);
    CHECK(t.samples[RG64_TIMER_COLOR_COPY]==1&&results==2);
    memset(ready,0,sizeof ready);
    CHECK(rg64_gpu_timer_begin(&t,RG64_TIMER_PRESENT));rg64_gpu_timer_end(&t);
    rg64_gpu_timer_destroy(&t,1);
    CHECK(deletes==1&&t.count==1&&results==2&&begins==ends&&!bad);
    puts("GPU timer ring: unavailable results never fetched, bounded drops, disjoint invalidation, nonblocking teardown");
    return 0;
}
