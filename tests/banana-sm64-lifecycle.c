#include "rgds_sm64_lifecycle.h"
#include <assert.h>
#include <signal.h>
#include <stdio.h>
int main(void){
    assert(rgds_sm64_lifecycle_install());
    assert(!rgds_sm64_lifecycle_resumed());
    assert(raise(SIGCONT)==0);
    assert(rgds_sm64_lifecycle_resumed());
    assert(!rgds_sm64_lifecycle_resumed());
    assert(!rgds_sm64_lifecycle_terminating());
    assert(raise(SIGTERM)==0);
    assert(rgds_sm64_lifecycle_terminating());
    puts("SM64 lifecycle: deferred SIGCONT and SIGTERM consumed at owner boundary");
}
