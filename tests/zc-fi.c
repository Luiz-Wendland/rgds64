#define _GNU_SOURCE
#include "rg64_oot_zc_client.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"live FI line %d: %s\n",__LINE__,#x);goto done;}}while(0)
static int wait_presents(rg64_zc *z,uint32_t want,rg64_zc_reply *r){
    const struct timespec delay={0,5000000};uint64_t copied=0;
    for(int i=0;i<400;i++){
        if(!rg64_zc_stats(z,r,&copied))return 0;
        if(r->presents>=want)return r->presents==want;
        nanosleep(&delay,NULL);
    }
    return 0;
}
static void packet(rg64_fi_packet *p,uint32_t base,uint32_t end,unsigned step){
    memset(p,0,sizeof *p);
    p->magic=RG64_FI_MAGIC;p->version=RG64_FI_VERSION;p->dl=base;p->end=end;p->step=step;
    p->commands=1;p->command[0].addr=base+8u*3u;
    /* Override fill rectangle geometry. The canonical frame remains full.
       Step 1 draws a third, step 2 draws two thirds of its width. */
    p->command[0].words[0]=0xf6000000u|(((320u*step/3u-1u)*4u)<<12)|956u;
}
int main(int argc,char **argv){
    if(argc!=2)return 2;
    int rc=1,fd=-1;rg64_zc *z=NULL;
    const uint32_t base=RG64_ZC_BASE,bytes=4u<<20,end=base+bytes,color=base+0x10000,depth=base+0x40000;
    rg64_fi_packet *a=malloc(sizeof *a),*b=malloc(sizeof *b);
    CHECK(a&&b);
    fd=rg64_zc_map_ram(bytes);CHECK(fd>=0);
    uint32_t *dl=(uint32_t*)(uintptr_t)base;
    uint8_t *fb=(uint8_t*)(uintptr_t)color;
    const uint32_t clear[]={0xff10013fu,color,0xef300000u,0,0xf7000000u,0xf801f801u,
        0xf6000000u|(1276u<<12)|956u,0,0xdf000000u,0};
    memcpy(dl,clear,sizeof clear);
    memset(fb,0x5a,RG64_ZC_COLOR_BYTES);
    z=rg64_zc_open(argv[1],fd,bytes,end,0);CHECK(z);
    rg64_zc_reply r;uint64_t copied=0;
    CHECK(rg64_zc_task(z,base,&r)&&r.tasks==1);
    CHECK(rg64_zc_present(z,color));
    CHECK(rg64_zc_stats(z,&r,&copied)&&r.presents==1);
    rg64_zc_ui(z,2);
    const struct timespec pause={0,30000000};nanosleep(&pause,NULL);
    packet(a,base,end,1);packet(b,base,end,2);
    dl[5]=0x07c107c1u; /* canonical GREEN */
    CHECK(rg64_zc_task_fi(z,base,2,a,b,&r)&&r.tasks==2);
    CHECK(fb[0]==0x5a&&fb[1]==0x5a&&r.readbacks==0);
    rg64_zc_vi(z,color);
    CHECK(wait_presents(z,4,&r));
    CHECK(r.readbacks==0&&r.tasks==2);
    CHECK(rg64_zc_sync_color(z,color,RG64_ZC_COLOR_BYTES));
    CHECK(fb[0]==7&&fb[1]==0xc1&&fb[RG64_ZC_COLOR_BYTES-2]==7&&fb[RG64_ZC_COLOR_BYTES-1]==0xc1);
    /* 30 Hz cadence A (1/3 + canonical), then B (2/3 only). */
    rg64_zc_ui(z,1);nanosleep(&pause,NULL);
    dl[5]=0xf801f801u;
    CHECK(rg64_zc_task_fi(z,base,1,a,NULL,&r)&&r.tasks==3);
    rg64_zc_vi(z,color);CHECK(wait_presents(z,6,&r));
    dl[5]=0x003f003fu;
    CHECK(rg64_zc_task_fi(z,base,1,NULL,b,&r)&&r.tasks==4);
    rg64_zc_vi(z,color);CHECK(wait_presents(z,7,&r));
    CHECK(rg64_zc_sync_color(z,color,RG64_ZC_COLOR_BYTES));
    CHECK(fb[0]==0&&fb[1]==0x3f&&fb[RG64_ZC_COLOR_BYTES-1]==0x3f);
    /* Menu open and invalid packets must fall back to a canonical frame. */
    rg64_zc_ui(z,1|RG64_ZC_UI_OPEN);nanosleep(&pause,NULL);
    dl[5]=0xffffffffu;
    CHECK(rg64_zc_task_fi(z,base,1,a,NULL,&r)&&r.tasks==5);
    rg64_zc_vi(z,color);CHECK(wait_presents(z,8,&r));
    rg64_zc_ui(z,1);nanosleep(&pause,NULL);
    a->version=99;dl[5]=0x07c107c1u;
    CHECK(rg64_zc_task_fi(z,base,1,a,NULL,&r)&&r.tasks==6);
    rg64_zc_vi(z,color);CHECK(wait_presents(z,9,&r));
    /* A depth target created by the canonical path survives scratch cloning. */
    const uint32_t dz[]={0xfe000000u,depth,0xff10013fu,depth,0xef300000u,0,
        0xf7000000u,0xfffcfffcu,0xf6000000u|(1276u<<12)|956u,0,0xdf000000u,0};
    memcpy(dl,dz,sizeof dz);CHECK(rg64_zc_task(z,base,&r)&&r.tasks==7);
    uint32_t word=0;CHECK(rg64_zc_depth(z,depth,160,120,&word)&&word==0xfffcu);
    memcpy(dl,clear,sizeof clear);packet(a,base,end,1);
    CHECK(rg64_zc_task_fi(z,base,1,a,NULL,&r)&&r.tasks==8);
    rg64_zc_vi(z,color);CHECK(wait_presents(z,11,&r));
    CHECK(rg64_zc_depth(z,depth,160,120,&word)&&word==0xfffcu);
    puts("Live interpolation: 30/60 pacing, canonical color/depth and menu fallback passed");
    rc=0;
done:
    rg64_zc_close(z);free(a);free(b);
    if(fd>=0){munmap((void*)(uintptr_t)base,bytes);close(fd);}
    return rc;
}
