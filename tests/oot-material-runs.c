#define _GNU_SOURCE
#include "oot_gpu_hooks.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#define BASE 0x80000000u
#define SIZE (4u<<20)
#define FB (BASE+0x10000u)
#define OP(x) ((uint32_t)(x)<<24)
#define TRI(a,b,c) {OP(GX_TRI1)|(2u*(a)<<16)|(2u*(b)<<8)|2u*(c),0}
#define CHECK(x) do{if(!(x)){fprintf(stderr,"material runs:%d %s\n",__LINE__,#x);goto done;}}while(0)
static void vtx(unsigned i,float x,float y){
    gx.vtx[i]=(GxVtx){.x=x/160.f-1.f,.y=1.f-y/120.f,.w=1.f,.sx=x,.sy=y,.sz=.5f,.r=255,.g=255,.b=255,.a=255,.valid=1};
}
int main(void){
    int rc=1,started=0;rg64 *r=NULL;uint8_t *rgba=malloc(320u*240u*4u);
    void *ram=mmap((void*)(uintptr_t)BASE,SIZE,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0);
    CHECK(rgba&&ram==(void*)(uintptr_t)BASE);
    char error[512];r=rg64_create(320,240,error,sizeof error);CHECK(r);
    CHECK(oot_gpu_live_start(r));started=1;gx_ram_end=BASE+SIZE;gx_hr_max=gx_hr_max_opt=320;gx_hr_fixo=1;
    gx_fast=0;gx_brilho=0;gx_rdp_init();
    gx.cimgRaw=gx.cimg.addr=(void*)(uintptr_t)FB;gx.cimgRawW=gx.cimg.width=320;gx.cimg.fmt=0;gx.cimg.siz=2;
    gx.geom=GX_G_SHADING_SMOOTH;gx.omL=gx.omH=0;gx.texDirty=0;gx.rtex[0]=gx.rtex[1]=NULL;
    gx.combW0=(15u<<5)|31u;gx.combW1=(15u<<24)|(7u<<21)|(7u<<18)|(3u<<6)|(7u<<3)|3u;
    vtx(0,0,0);vtx(1,160,0);vtx(2,160,240);vtx(3,0,240);vtx(4,320,0);vtx(5,320,240);
    const GxCmd list[]={
        {OP(GX_SETPRIMCOLOR),0xff0000ffu},TRI(0,1,2),TRI(0,2,3),
        {OP(GX_SETPRIMCOLOR),0x00ff00ffu},TRI(1,4,5),TRI(1,5,2),{OP(GX_ENDDL),0},
    };
    memcpy(ram,list,sizeof list);
    CHECK(oot_gpu_live_begin_task()&&!gx_run_dl(BASE,NULL)&&!gx.nBad&&oot_gpu_live_end_task());
    uint32_t id=0;uint64_t g,t,stats[4];CHECK(oot_gpu_live_completed_color(FB,&id,&g,&t));
    CHECK(rg64_read_color_rgba(r,id,rgba,320u*240u*4u));
    for(unsigned y=0;y<240;y++)for(unsigned x=0;x<320;x++){
        const uint8_t *p=rgba+4*(y*320+x);
        CHECK(p[0]==(x<160?255:0)&&p[1]==(x<160?0:255)&&p[2]==0&&p[3]==255);
    }
    oot_gpu_tri_run_stats(stats);
    const char *enabled=getenv("RG64_OOT_MATERIAL_RUNS");
    if(enabled&&!strcmp(enabled,"1"))CHECK(stats[0]==2&&stats[1]==2);
    else CHECK(!stats[0]&&!stats[1]);
    puts("triangle runs: full RGBA and primitive-color command barrier verified");rc=0;
done:
    if(started)oot_gpu_stop();else if(r)rg64_destroy(r);
    if(ram!=MAP_FAILED)munmap(ram,SIZE);free(rgba);return rc;
}
