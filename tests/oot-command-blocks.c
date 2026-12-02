#define _GNU_SOURCE
#include "oot_gpu_hooks.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#define BASE 0x80000000u
#define SIZE (4u<<20)
#define FB (BASE+0x10000u)
#define CHILD (BASE+0x1000u)
#define OTHER (BASE+0x2000u)
#define OP(x) ((uint32_t)(x)<<24)
#define TRI(a,b,c) {OP(GX_TRI1)|(2u*(a)<<16)|(2u*(b)<<8)|2u*(c),0}
#define CHECK(x) do{if(!(x)){fprintf(stderr,"command blocks:%d %s\n",__LINE__,#x);goto done;}}while(0)
static void vertex(unsigned i,float x,float y){
    gx.vtx[i]=(GxVtx){.x=x/160.f-1.f,.y=1.f-y/120.f,.w=1,.sx=x,.sy=y,.sz=.5f,
        .r=255,.g=255,.b=255,.a=255,.valid=1};
}
static int pixels(rg64 *r,uint8_t *rgba,unsigned red,unsigned green,unsigned blue){
    uint32_t id=0,addr=0;
    if(!oot_gpu_complete_task(&id,&addr)||addr!=FB||!rg64_read_color_rgba(r,id,rgba,320*240*4))return 0;
    for(unsigned i=0;i<320u*240u;i++)
        if(rgba[4*i]!=red||rgba[4*i+1]!=green||rgba[4*i+2]!=blue||rgba[4*i+3]!=255)return 0;
    return 1;
}
int main(void){
    int rc=1,started=0;rg64 *r=NULL;uint8_t *rgba=malloc(320*240*4);
    void *ram=mmap((void*)(uintptr_t)BASE,SIZE,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0);
    CHECK(rgba&&ram==(void*)(uintptr_t)BASE);
    char error[512];r=rg64_create(320,240,error,sizeof error);CHECK(r&&oot_gpu_live_start(r));started=1;
    gx_ram_end=BASE+SIZE;gx_fast=0;gx_brilho=0;gx_hr_max=gx_hr_max_opt=320;gx_hr_fixo=1;gx_rdp_init();
    gx.cimgRaw=gx.cimg.addr=(void*)(uintptr_t)FB;gx.cimgRawW=gx.cimg.width=320;gx.cimg.fmt=0;gx.cimg.siz=2;
    gx.texDirty=0;gx.rtex[0]=gx.rtex[1]=NULL;
    vertex(0,0,0);vertex(1,320,0);vertex(2,320,240);vertex(3,0,240);
    /* Static state writes use ENV color. Dynamic branch is re-evaluated
     * on every pass; both its taken and not-taken paths are tested. */
    GxCmd child[]={
        {OP(GX_GEOMETRYMODE)|0xffffffu,GX_G_SHADING_SMOOTH},
        {OP(GX_RDPSETOTHERMODE),0},
        {OP(GX_SETOTHERMODE_L)|(31u<<8),0},
        {OP(GX_SETCOMBINE)|(15u<<5)|31u,(15u<<24)|(7u<<21)|(7u<<18)|(5u<<6)|(7u<<3)|5u},
        {OP(GX_SETENVCOLOR),0xff0000ffu},
        {OP(GX_RDPFULLSYNC),0},
        TRI(0,1,2),TRI(0,2,3),{OP(GX_ENDDL),0}
    };
    GxCmd other[]={{OP(GX_SETENVCOLOR),0x0000ffffu},{OP(GX_RDPPIPESYNC),0},TRI(0,1,2),TRI(0,2,3),{OP(GX_ENDDL),0}};
    const GxCmd root[]={{OP(GX_DL),CHILD},{OP(GX_RDPHALF_1),OTHER},{OP(GX_BRANCH_Z),0},{OP(GX_ENDDL),0}};
    memcpy(ram,root,sizeof root);memcpy((void*)(uintptr_t)CHILD,child,sizeof child);memcpy((void*)(uintptr_t)OTHER,other,sizeof other);
    CHECK(oot_gpu_live_begin_task());
    gx.vtx[0].z=1;uint32_t before=gx.nCmd;
    CHECK(!gx_run_dl(BASE,NULL)&&!gx.nBad&&pixels(r,rgba,255,0,0));
    uint32_t count=gx.nCmd-before,hist[256];memcpy(hist,gx.opHist,sizeof hist);
    before=gx.nCmd;CHECK(!gx_run_dl(BASE,NULL)&&!gx.nBad&&pixels(r,rgba,255,0,0)&&gx.nCmd-before==count);
    for(unsigned i=0;i<256;i++)CHECK(gx.opHist[i]==hist[i]*2u);
    uint64_t s[6];oot_gpu_command_block_stats(s);const char *opt=getenv("RG64_OOT_COMMAND_BLOCKS");int on=opt&&!strcmp(opt,"1");
    if(on)CHECK(s[1]>=1&&s[2]>=1&&s[3]>=8);else CHECK(!s[0]&&!s[3]);
    ((GxCmd*)(uintptr_t)CHILD)[4].w1=0x00ff00ffu;
    CHECK(!gx_run_dl(BASE,NULL)&&pixels(r,rgba,0,255,0));
    oot_gpu_command_block_stats(s);if(on)CHECK(s[4]>=1);
    gx.vtx[0].z=-1;
    CHECK(!gx_run_dl(BASE,NULL)&&pixels(r,rgba,0,0,255));
    CHECK(oot_gpu_live_end_task());
    /* No reuse across a new task epoch even at the identical address. */
    oot_gpu_command_block_stats(s);uint64_t reused=s[3];
    CHECK(oot_gpu_live_begin_task()&&!gx_run_dl(BASE,NULL)&&pixels(r,rgba,0,0,255)&&oot_gpu_live_end_task());
    oot_gpu_command_block_stats(s);CHECK(s[3]==reused);
    oot_gpu_replay_scope(1,0);oot_gpu_command_block_stats(s);uint64_t built=s[0];
    CHECK(oot_gpu_live_begin_task()&&!gx_run_dl(BASE,NULL)&&!gx_run_dl(BASE,NULL)&&pixels(r,rgba,0,0,255)&&oot_gpu_live_end_task());
    oot_gpu_command_block_stats(s);CHECK(s[0]==built&&s[3]==reused);
    puts("command blocks: exact pixels/histogram, nested DL, changed command and dynamic branch, epoch isolation");rc=0;
done:
    if(started)oot_gpu_stop();else if(r)rg64_destroy(r);
    if(ram!=MAP_FAILED)munmap(ram,SIZE);free(rgba);return rc;
}
