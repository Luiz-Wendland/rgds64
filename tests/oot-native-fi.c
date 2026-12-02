#define _GNU_SOURCE
#include "rg64_oot_native.h"
#include "rg64_fi_wire.h"
#include "oot_gpu_hooks.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"native FI test line %d: %s\n",__LINE__,#x);goto done;}}while(0)
int main(void){
    const uintptr_t base=0x80000000u,color=base+0x10000u;
    const uint32_t bytes=4u<<20,end=(uint32_t)(base+bytes);
    int rc=1;rg64_oot_native *n=NULL;
    rg64_fi_packet *p=calloc(2,sizeof *p);
    void *ram=mmap((void*)base,bytes,PROT_READ|PROT_WRITE,
                   MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0);
    CHECK(p&&ram==(void*)base);
    uint32_t fill[]={0xff10013fu,(uint32_t)color,0xef300000u,0,0xf7000000u,0xf801f801u,
        0xf6000000u|(1276u<<12)|956u,0,0xdf000000u,0};
    memcpy(ram,fill,sizeof fill);memset((void*)color,0x5a,320*240*2);
    char error[256]={0};n=rg64_oot_native_open(end,320,240,0,error,sizeof error);CHECK(n);
    /* Protect all synthetic guest pages: any unintended CPU write fails the test. */
    CHECK(!mprotect(ram,bytes,PROT_READ));
    for(unsigned i=0;i<2;i++){
        p[i].magic=RG64_FI_MAGIC;p[i].version=RG64_FI_VERSION;
        p[i].dl=(uint32_t)base;p[i].end=end;p[i].step=i+1;
    }
    Rg64NativeFiBatch b={0};uint32_t commands;
    CHECK(rg64_oot_native_task_fi(n,base,&commands,60,p,p+1,sizeof *p,&b));
    CHECK(b.mask==7&&b.addr==color&&b.task==1);
    uint64_t block_stats[6];oot_gpu_command_block_stats(block_stats);
    const char *block_setting=getenv("RG64_OOT_COMMAND_BLOCKS");
    if(block_setting&&!strcmp(block_setting,"1"))CHECK(block_stats[0]>0&&block_stats[1]>0&&block_stats[3]>=4);
    CHECK(rg64_oot_native_fi_select(n,color,&b));
    CHECK(!rg64_oot_native_fi_select(n,color,&b));
    for(unsigned i=0;i<3;i++)CHECK(rg64_oot_native_present_fi(n,&b,i,0,0,320,240));
    rg64_stats s;uint64_t tasks,presents;
    CHECK(rg64_oot_native_stats(n,&s,&tasks,&presents)&&tasks==1&&presents==3&&s.readbacks==0);
    CHECK(*(const unsigned char*)color==0x5a);
    /* 30 Hz A/B cadence: only one extra render per canonical task. */
    Rg64NativeFiBatch stale=b;
    CHECK(rg64_oot_native_task_fi(n,base,&commands,30,p,NULL,sizeof *p,&b)&&b.mask==5);
    /* The previous task used the same color address and reused the output
     * slots. Do not submit an old descriptor even if it still names live IDs. */
    CHECK(!rg64_oot_native_present_fi(n,&stale,0,0,0,320,240));
    CHECK(rg64_oot_native_stats(n,&s,&tasks,&presents)&&tasks==2&&presents==3);
    CHECK(rg64_oot_native_fi_select(n,color,&b));
    CHECK(rg64_oot_native_present_fi(n,&b,0,0,0,320,240)&&rg64_oot_native_present_fi(n,&b,2,0,0,320,240));
    CHECK(rg64_oot_native_task_fi(n,base,&commands,30,NULL,p+1,sizeof *p,&b)&&b.mask==2);
    CHECK(rg64_oot_native_fi_select(n,color,&b)&&rg64_oot_native_present_fi(n,&b,1,0,0,320,240));
    CHECK(rg64_oot_native_stats(n,&s,&tasks,&presents)&&tasks==3&&presents==6&&s.readbacks==0);
    /* A selected resident canonical image survives a newer canonical task
     * without a new VI, but the strict path still rejects the stale generation. */
    Rg64NativeFiBatch queued={0};
    CHECK(rg64_oot_native_task_fi(n,base,&commands,60,p,p+1,sizeof *p,&queued)&&queued.mask==7);
    CHECK(rg64_oot_native_fi_select(n,color,&queued));
    CHECK(rg64_oot_native_present_selected_fi(n,&queued,0,0,0,320,240));
    oot_gpu_command_block_stats(block_stats);uint64_t before_blocks=block_stats[0],before_reuse=block_stats[3];
    CHECK(rg64_oot_native_task(n,base,&commands));
    oot_gpu_command_block_stats(block_stats);CHECK(block_stats[0]==before_blocks&&block_stats[3]==before_reuse);
    CHECK(!rg64_oot_native_fi_matches(n,color,&queued));
    CHECK(!rg64_oot_native_present_fi(n,&queued,2,0,0,320,240));
    CHECK(rg64_oot_native_present_selected_fi(n,&queued,2,0,0,320,240));
    CHECK(!rg64_oot_native_present_selected_fi(n,&queued,1,0,0,320,240));
    CHECK(rg64_oot_native_task_fi(n,base,&commands,60,p,p+1,sizeof *p,&queued)&&queued.mask==7);
    CHECK(rg64_oot_native_fi_select(n,color,&queued));
    Rg64NativeFiBatch overwritten=queued;
    CHECK(rg64_oot_native_task_fi(n,base,&commands,60,p,p+1,sizeof *p,&queued));
    CHECK(!rg64_oot_native_present_selected_fi(n,&overwritten,2,0,0,320,240));
    CHECK(rg64_oot_native_fi_select(n,color,&queued));
    rg64_oot_native_fi_cancel(n);
    CHECK(!rg64_oot_native_present_selected_fi(n,&queued,0,0,0,320,240));
    /* Invalid pose packet: canonical still runs and no extra images are admitted. */
    p[1].step=1;
    CHECK(rg64_oot_native_task_fi(n,base,&commands,60,p,p+1,sizeof *p,&b)&&!b.mask);
    CHECK(!mprotect(ram,bytes,PROT_READ|PROT_WRITE));
    CHECK(rg64_oot_native_sync(n,color,320*240*2));
    CHECK(((unsigned char*)color)[0]==0xf8&&((unsigned char*)color)[1]==1);
    puts("Native FI: protected guest, three snapshots, canonical fallback passed");
    rc=0;
done:
    if(n)rg64_oot_native_close(n);
    if(ram!=MAP_FAILED)munmap(ram,bytes);
    free(p);return rc;
}
