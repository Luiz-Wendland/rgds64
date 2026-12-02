#define _POSIX_C_SOURCE 200809L
#include "rgds_owner.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <time.h>

struct RgdsOwner {
    pthread_t thread;
    pthread_mutex_t submit,lock;
    pthread_cond_t changed;
    RgdsOwnerOps ops;
    void *context,*request;
    unsigned poll_ms;
    int initialized,running,closing,joined,pending,result,notified;
    atomic_int failed;
};
static struct timespec deadline(unsigned ms){
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC,&t);
    t.tv_nsec+=(long)ms*1000000L;
    t.tv_sec+=t.tv_nsec/1000000000L;
    t.tv_nsec%=1000000000L;
    return t;
}
static void *owner_main(void *opaque){
    RgdsOwner *o=opaque;
    int ok=o->ops.init(o->context);
    pthread_mutex_lock(&o->lock);
    o->initialized=1;o->running=!!ok;
    if(!ok)atomic_store(&o->failed,1);
    pthread_cond_broadcast(&o->changed);
    while(ok&&!o->closing){
        if(o->pending){
            void *request=o->request;
            pthread_mutex_unlock(&o->lock);
            int result=o->ops.dispatch(o->context,request);
            pthread_mutex_lock(&o->lock);
            o->result=result;o->request=NULL;o->pending=0;
            pthread_cond_broadcast(&o->changed);
        }
        if(o->closing)break;
        o->notified=0;
        pthread_mutex_unlock(&o->lock);
        ok=!o->ops.tick||o->ops.tick(o->context);
        pthread_mutex_lock(&o->lock);
        if(!ok)break;
        if(!o->pending&&!o->closing&&!o->notified){
            struct timespec t=deadline(o->poll_ms);
            pthread_cond_timedwait(&o->changed,&o->lock,&t);
        }
    }
    if(!ok)atomic_store(&o->failed,1);
    o->running=0;o->pending=0;o->request=NULL;
    pthread_cond_broadcast(&o->changed);
    pthread_mutex_unlock(&o->lock);
    if(o->ops.close)o->ops.close(o->context);
    return NULL;
}
RgdsOwner *rgds_owner_start(const RgdsOwnerOps *ops,void *context,unsigned poll_ms){
    if(!ops||!ops->init||!ops->dispatch||!poll_ms||poll_ms>1000)return NULL;
    RgdsOwner *o=calloc(1,sizeof *o);
    if(!o)return NULL;
    o->ops=*ops;o->context=context;o->poll_ms=poll_ms;
    atomic_init(&o->failed,0);
    if(pthread_mutex_init(&o->submit,NULL))goto free_only;
    if(pthread_mutex_init(&o->lock,NULL))goto submit_only;
    pthread_condattr_t attr;
    if(pthread_condattr_init(&attr))goto mutexes;
    int rc=pthread_condattr_setclock(&attr,CLOCK_MONOTONIC);
    if(!rc)rc=pthread_cond_init(&o->changed,&attr);
    pthread_condattr_destroy(&attr);
    if(rc)goto mutexes;
    if(pthread_create(&o->thread,NULL,owner_main,o))goto cond;
    pthread_mutex_lock(&o->lock);
    while(!o->initialized)pthread_cond_wait(&o->changed,&o->lock);
    int ok=o->running;
    pthread_mutex_unlock(&o->lock);
    if(ok)return o;
    pthread_join(o->thread,NULL);
cond:
    pthread_cond_destroy(&o->changed);
mutexes:
    pthread_mutex_destroy(&o->lock);
submit_only:
    pthread_mutex_destroy(&o->submit);
free_only:
    free(o);return NULL;
}
int rgds_owner_call(RgdsOwner *o,void *request){
    if(!o||!request||pthread_equal(o->thread,pthread_self()))return 0;
    pthread_mutex_lock(&o->submit);
    pthread_mutex_lock(&o->lock);
    int result=0;
    if(o->running&&!o->closing){
        o->request=request;o->pending=1;o->result=0;
        pthread_cond_broadcast(&o->changed);
        while(o->pending&&o->running)pthread_cond_wait(&o->changed,&o->lock);
        result=o->result;
    }
    pthread_mutex_unlock(&o->lock);
    pthread_mutex_unlock(&o->submit);
    return result;
}
void rgds_owner_notify(RgdsOwner *o){
    if(!o)return;
    pthread_mutex_lock(&o->lock);
    o->notified=1;pthread_cond_broadcast(&o->changed);
    pthread_mutex_unlock(&o->lock);
}
int rgds_owner_failed(const RgdsOwner *o){
    return !o||atomic_load(&o->failed);
}
void rgds_owner_stop(RgdsOwner *o){
    if(!o||pthread_equal(o->thread,pthread_self()))return;
    pthread_mutex_lock(&o->submit);
    if(!o->joined){
        pthread_mutex_lock(&o->lock);o->closing=1;
        pthread_cond_broadcast(&o->changed);pthread_mutex_unlock(&o->lock);
        pthread_join(o->thread,NULL);o->joined=1;
    }
    pthread_mutex_unlock(&o->submit);
}
void rgds_owner_destroy(RgdsOwner *o){
    if(!o||pthread_equal(o->thread,pthread_self()))return;
    rgds_owner_stop(o);
    pthread_cond_destroy(&o->changed);pthread_mutex_destroy(&o->lock);
    pthread_mutex_destroy(&o->submit);free(o);
}
