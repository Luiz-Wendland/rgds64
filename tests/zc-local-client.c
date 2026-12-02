#define _GNU_SOURCE
#include "rg64_oot_zc_client.h"
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif
#define CHECK(x) do{if(!(x)){fprintf(stderr,"local v4 client line %d: %s\n",__LINE__,#x);goto done;}}while(0)
int main(void){
    int rc=1,fd=-1;rg64_zc *z=NULL;
    const uint32_t base=RG64_ZC_BASE,shared=4u<<20,statics=base+shared,color=base+0x10000;
    void *mapping=MAP_FAILED;
    fd=rg64_zc_map_ram(shared);CHECK(fd>=0);
    mapping=mmap((void*)(uintptr_t)statics,4096,PROT_READ|PROT_WRITE,
                 MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0);
    CHECK(mapping==(void*)(uintptr_t)statics);
    uint32_t *dl=mapping;uint8_t *fb=(void*)(uintptr_t)color;
    const uint32_t fill[]={0xff10013fu,color,0xef300000u,0,0xf7000000u,0xf801f801u,
        0xf6000000u|(1276u<<12)|956u,0,0xdf000000u,0};
    memcpy(dl,fill,sizeof fill);memset(fb,0x5a,RG64_ZC_COLOR_BYTES);
    z=rg64_zc_open(NULL,fd,shared,statics+4096,0);CHECK(z);close(fd);fd=-1;
    rg64_zc_reply r;uint64_t copied=1;
    CHECK(rg64_zc_stats(z,&r,&copied)&&copied==0&&r.tasks==0);
    CHECK(!rg64_zc_task_fi(z,statics,2,NULL,NULL,&r)&&!rg64_zc_failed(z));
    CHECK(rg64_zc_task(z,statics,&r)&&r.tasks==1&&r.readbacks==0);
    CHECK(rg64_zc_present(z,color)&&fb[0]==0x5a&&fb[1]==0x5a);
    CHECK(rg64_zc_sync_color(z,color,RG64_ZC_COLOR_BYTES)&&fb[0]==0xf8&&fb[1]==1);
    dl[5]=0x07c107c1u;
    CHECK(rg64_zc_task(z,statics,&r)&&r.tasks==2);
    CHECK(rg64_zc_present(z,color)&&rg64_zc_sync_color(z,color,RG64_ZC_COLOR_BYTES));
    CHECK(fb[0]==7&&fb[1]==0xc1&&rg64_zc_stats(z,&r,&copied)&&copied==0);
    CHECK(r.tasks==2&&r.presents==2&&r.readbacks==2);
    rg64_zc_stop(z);CHECK(rg64_zc_failed(z));
    puts("Local v4 client: actual guest/static memory, no mirror, 20 Hz canonical path passed");
    rc=0;
done:
    rg64_zc_close(z);
    if(mapping!=MAP_FAILED)munmap(mapping,4096);
    if(fd>=0)close(fd);
    munmap((void*)(uintptr_t)base,shared);
    return rc;
}
