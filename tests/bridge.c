#define _GNU_SOURCE
#include "rg64_oot_bridge_client.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif
#define CHECK(x) do{if(!(x)){fprintf(stderr,"bridge test failed at %d: %s\n",__LINE__,#x);goto done;}}while(0)
int main(int argc,char **argv){
    if(argc!=2)return 2;
    const uint32_t base=RG64_BRIDGE_BASE,color=base+0x10000;
    void *ram=mmap((void*)(uintptr_t)base,RG64_BRIDGE_SPAN,PROT_READ|PROT_WRITE,
        MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0);
    if(ram==MAP_FAILED||(uintptr_t)ram!=base){if(ram!=MAP_FAILED)munmap(ram,RG64_BRIDGE_SPAN);return 1;}
    int rc=1;
    rg64_bridge *bridge=NULL;
    uint32_t *dl=ram;
    uint8_t *fb=(uint8_t*)(uintptr_t)color;
    /* Live command list, not OOTCAP1. First task sets RGBA16 color
       image and fill cycle; second relies on persistent RDP state. */
    const uint32_t first[]={0xff10013fu, color, 0xef300000u,0,
        0xf7000000u,0xf801f801u,0xf6000000u|(1276u<<12)|956u,0,0xdf000000u,0};
    const uint32_t second[]={0xf7000000u,0x07c107c1u,
        0xf6000000u|(1276u<<12)|956u,0,0xdf000000u,0};
    memcpy(dl,first,sizeof first);
    *((uint8_t*)ram+0x9000)=0x5a;
    bridge=rg64_bridge_open(argv[1]);CHECK(bridge);
    rg64_bridge_reply r;
    CHECK(rg64_bridge_task(bridge,base,base+RG64_BRIDGE_SPAN,&r));
    CHECK(r.sequence==1&&r.count==1&&r.colors[0]==color&&r.flags==0);
    CHECK(fb[0]==0xf8&&fb[1]==0x01&&fb[RG64_BRIDGE_COLOR_BYTES-2]==0xf8);
    memcpy(dl,second,sizeof second);
    CHECK(rg64_bridge_task(bridge,base,base+RG64_BRIDGE_SPAN,&r));
    CHECK(r.sequence==2&&r.count==1&&r.colors[0]==color);
    CHECK(fb[0]==0x07&&fb[1]==0xc1&&fb[RG64_BRIDGE_COLOR_BYTES-2]==0x07);
    CHECK(*((uint8_t*)ram+0x9000)==0x5a);
    /* Reject an unmapped/misaligned display list without changing color. */
    CHECK(!rg64_bridge_task(bridge,base+1,base+RG64_BRIDGE_SPAN,&r));
    CHECK(fb[0]==0x07&&fb[1]==0xc1);
    rc=0;puts("live bridge: two tasks, persistent RDP state, RGBA16 writeback passed");
done:
    rg64_bridge_close(bridge);munmap(ram,RG64_BRIDGE_SPAN);return rc;
}
