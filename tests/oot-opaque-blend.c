#define _GNU_SOURCE
#include "oot_gpu_hooks.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#define BASE 0x80000000u
#define SPAN (4u<<20)
#define FB (BASE+0x10000u)
#define REF (BASE+0x40000u)
#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif
#define CHECK(x) do{if(!(x)){fprintf(stderr,"opaque blend test line %d: %s\n",__LINE__,#x);goto done;}}while(0)
static void set16(uint8_t *p,uint16_t v){p[0]=v>>8;p[1]=v;}
static uint16_t get16(const uint8_t *p){return (uint16_t)(p[0]<<8|p[1]);}
static void select_fb(uint32_t addr){
    gx.cimgRaw=gx.cimg.addr=(uint8_t*)(uintptr_t)addr;
    gx.cimgRawW=gx.cimg.width=320;gx.cimg.fmt=0;gx.cimg.siz=2;
    gx.zimgRaw=gx.zimg=NULL;
    gx.maxYc=239;gx.hrActive=0;gx.cle=0;
}
int main(int argc,char **argv){
    const int legacy=argc==2&&!strcmp(argv[1],"--legacy");
    const int selectors=argc==2&&!strcmp(argv[1],"--selectors");
    int rc=1,started=0;
    rg64 *r=NULL;
    void *mem=mmap((void*)(uintptr_t)BASE,SPAN,PROT_READ|PROT_WRITE,
                   MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0);
    CHECK(mem==(void*)(uintptr_t)BASE);
    CHECK(!unsetenv("RG64_ZC_LEGACY_BLEND"));
    if(legacy||selectors)CHECK(!unsetenv("RG64_OOT_OPAQUE_BLEND"));
    else CHECK(!setenv("RG64_OOT_OPAQUE_BLEND","1",1));
    CHECK(!setenv("RG64_OOT_BLEND_SELECTORS",selectors?"1":"0",1));
    uint8_t *fb=(void*)(uintptr_t)FB,*ref=(void*)(uintptr_t)REF;
    gx_ram_end=BASE+SPAN;gx_rdp_init();
    gx_fast=0;gx_hr_max=gx_hr_max_opt=320;gx_hr_fixo=1;gx_pontilhado=0;
    gx.geom=0;gx.scissorX0=gx.scissorY0=0;gx.scissorX1=320;gx.scissorY1=240;
    /* Both combiner cycles select primitive RGBA, independent of textures. */
    gx.combW0=(15u<<20)|(31u<<15)|(7u<<12)|(7u<<9)|(15u<<5)|31u;
    gx.combW1=(15u<<28)|(15u<<24)|(7u<<21)|(7u<<18)|(3u<<15)|(7u<<12)|(3u<<9)|(3u<<6)|(7u<<3)|3u;
    const uint8_t prim[4]={255,0,0,64},fog[4]={0,255,0,255};
    memcpy(gx.prim,prim,4);memcpy(gx.fogc,fog,4);
    char err[512];r=rg64_create(320,240,err,sizeof err);CHECK(r);
    CHECK(oot_gpu_live_start(r));started=1;
    const uint32_t pass=(3u<<26)|(2u<<18),fogshade=(3u<<30)|(2u<<26);
    const uint32_t xlu=(1u<<22);
    const struct {uint32_t cyc,mode;int reject,corrected,no_force;} cases[]={
        {GX_CYC_1,pass,0,1},                 /* G_RM_OPA_SURF */
        {GX_CYC_2,pass|(pass>>2),0,1},       /* G_RM_PASS + OPA_SURF2 */
        {GX_CYC_2,fogshade|(pass>>2),0,1},   /* FOG_SHADE_A + OPA_SURF2 */
        {GX_CYC_1,pass,1,0},                 /* reject before forcing alpha */
        {GX_CYC_1,xlu,0,0},                  /* true SRC_ALPHA over memory */
        {GX_CYC_1,pass|GX_RM_CVG_X_ALPHA,1,0,0},/* coverage rejects low alpha */
        {GX_CYC_2,(3u<<30)|(1u<<26)|(pass>>2),0,1,0}, /* fog color alpha */
        {GX_CYC_1,fogshade,0,1,0}, /* single-cycle fog blend */
        {GX_CYC_2,fogshade|(pass>>2),0,1,1}, /* no FORCE_BL */
        {GX_CYC_2,(3u<<30)|(pass>>2),0,1,0}, /* combiner alpha fog */
        {GX_CYC_2,(3u<<30)|(pass>>2)|GX_RM_ALPHA_CVG_SEL,0,1,0},
        {GX_CYC_1,3u<<30,0,1,1}, /* select fog directly */
        {GX_CYC_1,xlu|GX_RM_ALPHA_CVG_SEL,0,1,0},
        {GX_CYC_2,fogshade|(pass>>2),1,0,0}, /* reject before fog/opacity */
    };
    const int shade[4]={255,255,255,128};
    GxVtx v[3]={{0}};
    v[0].sx=0;v[0].sy=0;v[1].sx=320;v[1].sy=0;v[2].sx=160;v[2].sy=240;
    for(unsigned i=0;i<3;i++){v[i].sz=.5f;v[i].w=1;v[i].r=v[i].g=v[i].b=255;v[i].a=128;}
    const unsigned p=2u*(120u*320u+160u);
    for(unsigned i=0;i<(selectors?sizeof cases/sizeof cases[0]:6u);i++){
        CHECK(oot_gpu_live_invalidate(FB,320*240*2));
        for(unsigned k=0;k<320u*240u;k++){set16(fb+2*k,0x003f);set16(ref+2*k,0x003f);}
        gx.omH=cases[i].cyc<<GX_CYC_SHIFT;
        gx.omL=(cases[i].no_force?0:GX_RM_FORCE_BL)|cases[i].mode;
        gx.fogc[3]=192;
        gx.prim[3]=i==5?16:64;
        if(cases[i].reject&&i!=5)gx.omL|=1u;
        gx.blendc[3]=128;
        select_fb(REF);gx_pipe_begin();gx_pipe_px(160,120,131072,0,0,shade,0,0);
        select_fb(FB);CHECK(oot_gpu_live_begin_task());
        oot_gpu_tri(&v[0],&v[1],&v[2]);CHECK(oot_gpu_live_end_task());
        uint32_t addresses[16];unsigned count=0;
        CHECK(oot_gpu_live_sync(FB,320*240*2,addresses,16,&count)&&count==1);
        uint16_t want=get16(ref+p),got=get16(fb+p);
        fprintf(stderr,"opaque case=%u legacy=%d donor=%04x gpu=%04x\n",i,legacy,want,got);
        if(cases[i].reject)CHECK(want==0x003f&&got==want);
        else if(legacy&&cases[i].corrected)CHECK(got!=want);
        else CHECK(got==want);
        if(i==0||i==1)CHECK(want==0xf801);
    }
    puts(legacy?"Legacy FORCE_BL transparency mismatch reproduced":
                "Opaque donor selectors, fog, alpha rejection and real transparency passed");
    rc=0;
done:
    if(started)oot_gpu_stop();else if(r)rg64_destroy(r);
    if(mem!=MAP_FAILED)munmap(mem,SPAN);
    return rc;
}
