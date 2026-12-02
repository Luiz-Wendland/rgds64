#define _POSIX_C_SOURCE 200809L
#include "rgds_owner.h"
#include <pthread.h>
#include <stdatomic.h>
#include <assert.h>
#include <stdio.h>
#include <time.h>

struct State {pthread_t thread;unsigned total;atomic_int fail,closed,ticks;int bad_init;};
static int init(void *p){struct State *s=p;s->thread=pthread_self();return !s->bad_init;}
static int dispatch(void *p,void *q){
    struct State *s=p;int *v=q;
    assert(pthread_equal(s->thread,pthread_self()));
    if(*v<0)return 0;
    s->total+=(unsigned)*v;*v=123;return 1;
}
static int tick(void *p){
    struct State *s=p;assert(pthread_equal(s->thread,pthread_self()));
    atomic_fetch_add(&s->ticks,1);return !atomic_load(&s->fail);
}
static void close_owner(void *p){
    struct State *s=p;assert(pthread_equal(s->thread,pthread_self()));
    atomic_fetch_add(&s->closed,1);
}
static void *producer(void *p){
    RgdsOwner *o=p;
    for(int i=0;i<1000;i++){int v=1;assert(rgds_owner_call(o,&v)&&v==123);}
    return NULL;
}
int main(void){
    RgdsOwnerOps ops={init,dispatch,tick,close_owner};
    struct State bad={.bad_init=1};
    assert(!rgds_owner_start(&ops,&bad,2)&&atomic_load(&bad.closed)==1);
    struct State s={0};RgdsOwner *o=rgds_owner_start(&ops,&s,2);assert(o);
    pthread_t threads[4];
    for(int i=0;i<4;i++)assert(!pthread_create(&threads[i],NULL,producer,o));
    for(int i=0;i<4;i++)assert(!pthread_join(threads[i],NULL));
    int v=-1;assert(!rgds_owner_call(o,&v)&&!rgds_owner_failed(o));
    atomic_store(&s.fail,1);
    struct timespec delay={0,1000000};
    for(int i=0;i<2000&&!rgds_owner_failed(o);i++)nanosleep(&delay,NULL);
    assert(rgds_owner_failed(o));v=1;assert(!rgds_owner_call(o,&v)&&v==1);
    rgds_owner_stop(o);rgds_owner_stop(o);
    assert(s.total==4000&&atomic_load(&s.closed)==1&&atomic_load(&s.ticks)>0);
    rgds_owner_destroy(o);
    puts("Same-process owner service: serialized requests, failure and cleanup passed");
}
