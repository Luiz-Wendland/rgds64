/* Differential donor RGBA5551 write and RGB dither: full synthetic frame,
 * all four color-dither selectors and all donor option values. */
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
#define BYTES (320u*240u*2u)
#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif
#define CHECK(x) do{if(!(x)){fprintf(stderr,"color quantize:%d %s\n",__LINE__,#x);goto done;}}while(0)
static void select_fb(uint32_t addr){
    gx.cimgRaw=gx.cimg.addr=(uint8_t*)(uintptr_t)addr;
    gx.cimgRawW=gx.cimg.width=320;gx.cimg.fmt=0;gx.cimg.siz=2;
    gx.zimgRaw=gx.zimg=NULL;gx.maxYc=239;gx.hrActive=0;gx.cle=0;
}
int main(void){
    int rc=1,started=0;rg64 *r=NULL;
    void *mem=mmap((void*)(uintptr_t)BASE,SPAN,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0);
    CHECK(mem==(void*)(uintptr_t)BASE);
    CHECK(!setenv("RG64_OOT_BLEND_SELECTORS","1",1)&&!setenv("RG64_OOT_COLOR_QUANTIZE","1",1));
    CHECK(!unsetenv("RG64_ZC_LEGACY_BLEND")&&!unsetenv("RG64_COMBINER_RDP9"));
    gx_ram_end=BASE+SPAN;gx_rdp_init();
    gx_fast=0;gx_hr_max=gx_hr_max_opt=320;gx_hr_fixo=1;
    gx.geom=0;gx.scissorX0=gx.scissorY0=0;gx.scissorX1=320;gx.scissorY1=240;
    gx.combW0=(15u<<5)|31u;gx.combW1=(15u<<24)|(7u<<21)|(7u<<18)|(3u<<6)|(7u<<3)|3u;
    const uint8_t prim[4]={31,63,127,87};memcpy(gx.prim,prim,4);
    const int shade[4]={255,255,255,255};
    uint8_t *fb=(void*)(uintptr_t)FB,*ref=(void*)(uintptr_t)REF;
    char err[512];r=rg64_create(320,240,err,sizeof err);CHECK(r);
    CHECK(oot_gpu_live_start(r));started=1;
    GxVtx v[4]={{0}};
    v[1].sx=v[2].sx=320;v[2].sy=v[3].sy=240;
    for(unsigned i=0;i<4;++i){v[i].w=1;v[i].sz=.5f;v[i].r=v[i].g=v[i].b=v[i].a=255;}
    unsigned differences=0;
    for(int opt=0;opt<3;++opt)for(unsigned cd=0;cd<4;++cd){
        CHECK(oot_gpu_live_invalidate(FB,BYTES));
        memset(fb,0,BYTES);memset(ref,0,BYTES);
        gx_pontilhado=opt;gx.omH=cd<<6;gx.omL=0;
        select_fb(REF);gx_pipe_begin();
        for(int y=0;y<240;++y)for(int x=0;x<320;++x)gx_pipe_px(x,y,131072,0,0,shade,0,0);
        select_fb(FB);CHECK(oot_gpu_live_begin_task());
        oot_gpu_tri(&v[0],&v[1],&v[2]);oot_gpu_tri(&v[0],&v[2],&v[3]);
        CHECK(oot_gpu_live_end_task());
        uint32_t addresses[16];unsigned count=0;
        CHECK(oot_gpu_live_sync(FB,BYTES,addresses,16,&count)&&count==1);
        if(memcmp(fb,ref,BYTES)){
            for(unsigned i=0;i<BYTES;i+=2)if(fb[i]!=ref[i]||fb[i+1]!=ref[i+1]){
                fprintf(stderr,"opt=%d cd=%u pixel=%u gpu=%02x%02x donor=%02x%02x\n",opt,cd,i/2,fb[i],fb[i+1],ref[i],ref[i+1]);break;
            }
            goto done;
        }
        for(unsigned i=0;i<BYTES;i+=2)if(fb[i]!=fb[0]||fb[i+1]!=fb[1])differences++;
    }
    CHECK(differences>0);puts("12 full-frame donor RGBA5551/color dither comparisons passed");rc=0;
done:
    if(started)oot_gpu_stop();else if(r)rg64_destroy(r);
    if(mem!=MAP_FAILED)munmap(mem,SPAN);return rc;
}
