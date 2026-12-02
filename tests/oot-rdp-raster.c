#define _GNU_SOURCE
#include "oot_gpu_hooks.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#define BASE 0x80000000u
#define SPAN 0x200000u
#define FB (BASE+0x10000u)
#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif
#define CHECK(x) do{if(!(x)){fprintf(stderr,"oot-rdp-raster:%d %s\n",__LINE__,#x);goto done;}}while(0)
int main(void){
    int rc=1,started=0;rg64 *r=NULL;
    void *mem=mmap((void*)(uintptr_t)BASE,SPAN,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0);
    CHECK(mem==(void*)(uintptr_t)BASE);
    gx_ram_end=BASE+SPAN;gx_rdp_init();gx_fast=0;gx_hr_max=gx_hr_max_opt=320;gx_hr_fixo=1;
    gx.cimgRaw=gx.cimg.addr=(uint8_t*)(uintptr_t)FB;
    gx.cimgRawW=gx.cimg.width=320;gx.cimg.fmt=0;gx.cimg.siz=2;gx.maxYc=239;gx.cle=gx.hrActive=0;
    gx.zimgRaw=gx.zimg=NULL;gx.geom=0;
    gx.scissorX0=gx.scissorY0=0;gx.scissorX1=320;gx.scissorY1=240;
    gx.omH=0xf0;gx.omL=8|64|256;
    gx.combW0=(15u<<5)|31u;
    gx.combW1=(15u<<24)|(7u<<21)|(7u<<18)|(4u<<6)|(7u<<3)|4u;
    char err[512];r=rg64_create(320,240,err,sizeof err);CHECK(r);
    CHECK(oot_gpu_live_start(r));started=1;
    GxVtx v[3]={{0}};
    for(unsigned i=0;i<3;i++){v[i].sx=1.25f+(i==1?3.f:0);v[i].sy=1.25f+(i==2?3.f:0);
        v[i].w=1;v[i].sz=.5f;v[i].r=255;v[i].a=255;}
    rg64_stats before,after;CHECK(rg64_get_stats(r,&before));
    CHECK(oot_gpu_live_begin_task());oot_gpu_tri(v,v+1,v+2);CHECK(oot_gpu_live_end_task());
    CHECK(rg64_get_stats(r,&after)&&after.readbacks==before.readbacks);
    uint32_t id,cv;CHECK(oot_gpu_live_color(FB,&id)&&rg64_read_coverage(r,id,1,1,&cv)&&cv==6);
    /* Unsupported stochastic RGB mode explicitly takes the donor fallback. */
    gx.omH=0xb0;
    CHECK(oot_gpu_live_begin_task());oot_gpu_tri(v,v+1,v+2);CHECK(oot_gpu_live_end_task());
    CHECK(rg64_read_coverage(r,id,2,2,&cv)&&cv==UINT32_MAX);
    puts("OoT actual triangle hook: projected coverage and explicit stochastic fallback");
    rc=0;
done:if(started)oot_gpu_stop();else if(r)rg64_destroy(r);if(mem!=MAP_FAILED)munmap(mem,SPAN);return rc;
}
