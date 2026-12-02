#define _GNU_SOURCE
#include "rgds_sm64_lifecycle.h"
#include <signal.h>
#include <stdatomic.h>
#include <time.h>
#include <stdint.h>

_Static_assert(ATOMIC_BOOL_LOCK_FREE==2,"signal flags must be lock-free");
static atomic_bool resumed, terminating;
static int64_t previous_sleep_ns;
static bool sampled;

static void notice(int sig)
{
    if(sig==SIGCONT)atomic_store_explicit(&resumed,true,memory_order_relaxed);
    else atomic_store_explicit(&terminating,true,memory_order_relaxed);
}
bool rgds_sm64_lifecycle_install(void)
{
    struct sigaction action={0};
    action.sa_handler=notice;
    action.sa_flags=SA_RESTART;
    if(sigemptyset(&action.sa_mask)<0)return false;
    if(sigaction(SIGCONT,&action,NULL)<0||sigaction(SIGTERM,&action,NULL)<0)
        return false;
    return true;
}
bool rgds_sm64_lifecycle_resumed(void)
{
    /* SIGCONT alone covers dark sleep as well as suspend-to-RAM. The clock
     * difference is a fallback if the system freezes us by another path. */
    bool wake=atomic_exchange_explicit(&resumed,false,memory_order_relaxed);
#ifdef CLOCK_BOOTTIME
    struct timespec b,m;
    if(clock_gettime(CLOCK_BOOTTIME,&b)==0&&clock_gettime(CLOCK_MONOTONIC,&m)==0){
        int64_t ns=((int64_t)b.tv_sec-m.tv_sec)*1000000000LL+b.tv_nsec-m.tv_nsec;
        if(sampled&&ns-previous_sleep_ns>100000000LL)wake=true;
        previous_sleep_ns=ns;sampled=true;
    }
#endif
    return wake;
}
bool rgds_sm64_lifecycle_terminating(void){return atomic_load_explicit(&terminating,memory_order_relaxed);}
