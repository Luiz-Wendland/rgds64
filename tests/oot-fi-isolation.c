#define _GNU_SOURCE
#include "oot_gpu_hooks.h"
#include "fi_replay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#define BASE 0x80000000u
#define BYTES (4u<<20)
#define FB (BASE+0x10000u)
#define CHECK(x) do{if(!(x)){fprintf(stderr,"FI isolation:%d %s\n",__LINE__,#x);goto done;}}while(0)
static int task(void){
    if(!oot_gpu_live_begin_task())return 0;
    gx_hr_pass_begin();
    return !gx_render(BASE,NULL)&&!gx.nBad&&oot_gpu_live_end_task();
}
int main(void){
    int rc=1,started=0;rg64 *r=NULL;
    rg64_fi_packet *p=calloc(1,sizeof *p);
    unsigned char *pixels=malloc(320*240*4);
    void *ram=mmap((void*)(uintptr_t)BASE,BYTES,PROT_READ|PROT_WRITE,
        MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0);
    CHECK(p&&pixels&&ram==(void*)(uintptr_t)BASE);
    uint32_t dl[]={0xff10013fu,FB,0xef300000u,0,0xf7000000u,0x07c107c1u,
        0xf6000000u|(1276u<<12)|956u,0,0xdf000000u,0};
    memcpy(ram,dl,sizeof dl);memset((void*)(uintptr_t)FB,0x5a,320*240*2);
    char err[512];r=rg64_create(320,240,err,sizeof err);CHECK(r);
    CHECK(oot_gpu_live_start(r));started=1;
    gx_ram_end=BASE+BYTES;gx_hr_max=gx_hr_max_opt=320;gx_hr_fixo=1;
    gx_fast=0;gx_brilho=0;gx_rdp_init();
    CHECK(task());
    uint32_t canonical=0,addr=0,extra=0;uint64_t gen,epoch;
    CHECK(oot_gpu_live_completed_color(FB,&canonical,&gen,&epoch)&&epoch==1);
    /* Change canonical fill to red. The FI packet changes only the
     * rectangle extent, so the right half remains previous green. */
    dl[5]=0xf801f801u;memcpy(ram,dl,sizeof dl);
    p->magic=RG64_FI_MAGIC;p->version=RG64_FI_VERSION;p->dl=BASE;p->end=BASE+BYTES;
    p->step=1;p->commands=1;p->command[0].addr=BASE+24;
    p->command[0].words[0]=0xf6000000u|(636u<<12)|956u;
    CHECK(!mprotect(ram,BYTES,PROT_READ));
    CHECK(oot_fi_bind(p,BASE,BASE+BYTES));
    int result=oot_gpu_live_intermediate_readonly(BASE,&extra,&addr);oot_fi_replay_close();
    CHECK(result==1&&addr==FB&&extra&&extra!=canonical);
    uint32_t same;uint64_t g,t;
    CHECK(oot_gpu_live_completed_color(FB,&same,&g,&t)&&same==canonical&&g==gen&&t==epoch);
    CHECK(rg64_read_color_rgba(r,extra,pixels,320*240*4));
    CHECK(pixels[4*(120*320+40)]==255&&pixels[4*(120*320+40)+1]==0);
    CHECK(pixels[4*(120*320+280)]==0&&pixels[4*(120*320+280)+1]==255);
    CHECK(rg64_read_color_rgba(r,canonical,pixels,320*240*4));
    CHECK(pixels[0]==0&&pixels[1]==255);
    CHECK(task());
    CHECK(oot_gpu_live_completed_color(FB,&same,&g,&t)&&t==2&&g!=gen);
    CHECK(rg64_read_color_rgba(r,same,pixels,320*240*4));
    CHECK(pixels[0]==255&&pixels[1]==0&&pixels[4*(120*320+280)]==255);
    CHECK(*(const unsigned char*)(uintptr_t)FB==0x5a);
    puts("FI isolated: substituted rectangle, distinct RGBA, canonical generation unchanged, protected guest RAM");
    rc=0;
done:
    oot_fi_replay_close();
    if(started)oot_gpu_stop();else if(r)rg64_destroy(r);
    if(ram!=MAP_FAILED)munmap(ram,BYTES);
    free(p);free(pixels);return rc;
}
