/* Full framebuffer comparison of the donor's supported memory blend
 * subset. Overlapping primitives exercise strict order and quantization
 * between draws. All input is synthetic. */
#define _GNU_SOURCE
#include "oot_gpu_hooks.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif
#define BASE 0x80000000u
#define SPAN (4u<<20)
#define FB (BASE+0x10000u)
#define REF (BASE+0x40000u)
#define BYTES (320u*240u*2u)
#define CHECK(x) do{if(!(x)){fprintf(stderr,"memory blend:%d %s\n",__LINE__,#x);goto done;}}while(0)
static void select_fb(uint32_t addr){
    gx.cimgRaw=gx.cimg.addr=(uint8_t*)(uintptr_t)addr;
    gx.cimgRawW=gx.cimg.width=320;gx.cimg.fmt=0;gx.cimg.siz=2;
    gx.zimgRaw=gx.zimg=NULL;gx.maxYc=239;gx.hrActive=0;gx.cle=0;
}
int main(void){
    int rc=1,started=0;rg64 *r=NULL;
    void *mem=mmap((void*)(uintptr_t)BASE,SPAN,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0);
    CHECK(mem==(void*)(uintptr_t)BASE);
    CHECK(!setenv("RG64_OOT_BLEND_SELECTORS","1",1)&&!setenv("RG64_OOT_MEMORY_BLEND","1",1));
    CHECK(!unsetenv("RG64_ZC_LEGACY_BLEND")&&!unsetenv("RG64_COMBINER_RDP9"));
    gx_ram_end=BASE+SPAN;gx_rdp_init();gx_fast=0;
    gx_hr_max=gx_hr_max_opt=320;gx_hr_fixo=1;
    gx.geom=0;gx.scissorX0=gx.scissorY0=0;gx.scissorX1=320;gx.scissorY1=240;
    gx.combW0=(15u<<20)|(31u<<15)|(7u<<12)|(7u<<9)|(15u<<5)|31u;
    gx.combW1=(15u<<28)|(15u<<24)|(7u<<21)|(7u<<18)|(3u<<15)|(7u<<12)|(3u<<9)|(3u<<6)|(7u<<3)|3u;
    const uint8_t prim[4]={183,67,29,79},fog[4]={71,193,81,192};
    memcpy(gx.prim,prim,4);memcpy(gx.fogc,fog,4);
    const int shade[4]={255,255,255,128};
    uint8_t *fb=(void*)(uintptr_t)FB,*ref=(void*)(uintptr_t)REF;
    char err[512];r=rg64_create(320,240,err,sizeof err);CHECK(r);
    CHECK(oot_gpu_live_start(r));started=1;
    GxVtx v[4]={{0}};
    v[1].sx=v[2].sx=320;v[2].sy=v[3].sy=240;
    for(unsigned i=0;i<4;++i){v[i].w=1;v[i].sz=.5f;v[i].r=v[i].g=v[i].b=255;v[i].a=128;}
    for(int opt=0;opt<3;++opt)for(unsigned two=0;two<2;++two){
        CHECK(oot_gpu_live_invalidate(FB,BYTES));
        for(unsigned i=0;i<BYTES;i+=2){fb[i]=ref[i]=0x35;fb[i+1]=ref[i+1]=0x9d;}
        gx_pontilhado=opt;gx.omH=(two?GX_CYC_2:GX_CYC_1)<<GX_CYC_SHIFT;
        gx.omH|=1u<<6; /* Bayer when enabled */
        gx.omL=GX_RM_FORCE_BL|(two?((3u<<30)|(2u<<26)|(1u<<20)):(1u<<22));
        select_fb(REF);gx_pipe_begin();
        for(unsigned layer=0;layer<2;++layer)
            for(int y=0;y<240;++y)for(int x=0;x<320;++x)gx_pipe_px(x,y,131072,0,0,shade,0,0);
        select_fb(FB);CHECK(oot_gpu_live_begin_task());
        rg64_stats before,after;CHECK(rg64_get_stats(r,&before));
        for(unsigned layer=0;layer<2;++layer){
            oot_gpu_tri(&v[0],&v[1],&v[2]);oot_gpu_tri(&v[0],&v[2],&v[3]);
        }
        CHECK(oot_gpu_live_end_task()&&rg64_get_stats(r,&after));
        CHECK(after.color_copies==before.color_copies+4&&after.readbacks==before.readbacks);
        uint32_t addresses[16];unsigned count=0;
        CHECK(oot_gpu_live_sync(FB,BYTES,addresses,16,&count)&&count==1);
        if(memcmp(fb,ref,BYTES)){
            for(unsigned i=0;i<BYTES;i+=2)if(fb[i]!=ref[i]||fb[i+1]!=ref[i+1]){
                fprintf(stderr,"opt=%d two=%u pixel=%u GPU=%02x%02x donor=%02x%02x\n",opt,two,i/2,fb[i],fb[i+1],ref[i],ref[i+1]);break;
            }
            goto done;
        }
    }
    puts("Six full-frame ordered donor memory-blend comparisons passed; GPU copies only");rc=0;
done:
    if(started)oot_gpu_stop();else if(r)rg64_destroy(r);
    if(mem!=MAP_FAILED)munmap(mem,SPAN);return rc;
}
