/* Exercise the actual patched donor LOADBLOCK/LOADTILE/LOADTLUT paths,
 * not a mock of the range hook. No ROM, private captures or assets. */
#define _GNU_SOURCE
#include "oot_gpu_hooks.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <sys/mman.h>
#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif
#define BASE 0x80000000u
#define SPAN (4u<<20)
#define FB (BASE+0x10000u)
#define OTHER (BASE+0x40000u)
#define Z (BASE+0x80000u)
#define BYTES (320u*240u*2u)
#define CHECK(x) do{if(!(x)){fprintf(stderr,"TMEM feedback:%d %s\n",__LINE__,#x);goto done;}}while(0)
static void fb_select(uint32_t addr){
    gx.cimgRaw=gx.cimg.addr=(uint8_t*)(uintptr_t)addr;
    gx.cimgRawW=gx.cimg.width=320;gx.cimg.fmt=0;gx.cimg.siz=2;
    gx.maxYc=239;gx.hrActive=0;gx.cle=0;
}
static void fill(uint32_t addr,uint16_t word){
    fb_select(addr);gx.omH=GX_CYC_FILL<<GX_CYC_SHIFT;
    gx.fillColor=((uint32_t)word<<16)|word;
    oot_gpu_fill((1276u<<12)|956u,0);
}
static void image(uint32_t addr,unsigned width){
    gx_rdp_cmd(GX_SETTIMG,(2u<<19)|(width-1),addr);
}
static void tile(unsigned slot,unsigned tmem){
    gx_rdp_cmd(GX_SETTILE,(2u<<19)|(1u<<9)|tmem,slot<<24);
}
static int color_at(unsigned offset,uint16_t word){
    return gx.tmem[offset]==(uint8_t)(word>>8)&&gx.tmem[offset+1]==(uint8_t)word;
}
int main(int argc,char **argv){
    int rc=1,started=0,optimized=argc==2&&(!strcmp(argv[1],"--direct")||!strcmp(argv[1],"--depth"));
    int depth_feedback=argc==2&&!strcmp(argv[1],"--depth");
    rg64 *r=NULL;
    void *ram=mmap((void*)(uintptr_t)BASE,SPAN,PROT_READ|PROT_WRITE,
        MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0);
    CHECK(ram==(void*)(uintptr_t)BASE);
    gx_ram_end=BASE+SPAN;gx_rdp_init();gx_fast=0;
    gx_hr_max=gx_hr_max_opt=320;gx_hr_fixo=1;gx_brilho=0;
    gx.scissorX0=gx.scissorY0=0;gx.scissorX1=320;gx.scissorY1=240;
    char error[512];r=rg64_create(320,240,error,sizeof error);CHECK(r);
    CHECK(oot_gpu_live_start(r));started=1;
    memset((void*)(uintptr_t)(FB-8),0x5a,BYTES+8);
    CHECK(oot_gpu_live_begin_task());fill(FB,0xf801);fill(OTHER,0x003f);
    CHECK(oot_gpu_live_end_task());
    rg64_stats before,after;
    CHECK(rg64_get_stats(r,&before));
    /* SETTIMG alone must not read the GPU, even inside a framebuffer. */
    image(FB,320);CHECK(rg64_get_stats(r,&after)&&after.readbacks==before.readbacks);
    /* Select texture, then change framebuffer before LOADBLOCK. The load
     * observes current generation, not the generation at SETTIMG. */
    CHECK(oot_gpu_live_begin_task());fill(FB,0x07c1);fill(OTHER,0x003f);
    tile(0,0);image(FB-8,320);
    CHECK(rg64_get_stats(r,&before));
    gx_rdp_cmd(GX_LOADBLOCK,0,7u<<12); /* starts before FB, ends within it */
    CHECK(rg64_get_stats(r,&after)&&after.readbacks==before.readbacks+1);
    CHECK(after.target_switches-before.target_switches==(optimized?0u:2u));
    CHECK(gx.tmem[0]==0x5a&&color_at(8,0x07c1));
    /* A row offset reaches FB although SETTIMG base is outside it.
     * Repeated LOADTILE and TLUT in the same generation reuse the export. */
    tile(1,16);image(FB-8,4);
    gx_rdp_cmd(GX_LOADTILE,4,(1u<<24)|(12u<<12)|4u);
    CHECK(color_at(16*8,0x07c1));
    tile(2,256);gx_rdp_cmd(GX_LOADTLUT,4,(2u<<24)|(12u<<12));
    CHECK(color_at(256*8,0x07c1));
    CHECK(rg64_get_stats(r,&before)&&before.readbacks==after.readbacks);
    /* A later draw in the SAME task must invalidate the cached export. */
    fill(FB,0xffff);image(FB,320);tile(0,0);
    gx_rdp_cmd(GX_LOADBLOCK,0,3u<<12);
    CHECK(color_at(0,0xffff)&&rg64_get_stats(r,&after)&&after.readbacks==before.readbacks+1);
    CHECK(oot_gpu_live_end_task());
    /* Bridge RAM may be refreshed between tasks: dirty GPU ownership
     * must re-export even when generation did not change. */
    memset((void*)(uintptr_t)FB,0x5a,8);
    CHECK(oot_gpu_live_begin_task());
    gx_rdp_cmd(GX_LOADBLOCK,0,3u<<12);
    CHECK(color_at(0,0xffff)&&rg64_get_stats(r,&before)&&before.readbacks==after.readbacks+1);
    CHECK(oot_gpu_live_end_task());
    /* Control rejects GPU-owned depth. Opt-in exports donor-visible
     * packed Z, without readback when the complete image is known far. */
    CHECK(oot_gpu_live_begin_task());
    gx.zimgRaw=(uint8_t*)(uintptr_t)Z;fill(Z,0xfffc);CHECK(oot_gpu_live_end_task());
    CHECK(oot_gpu_live_begin_task());image(Z-8,320);tile(0,0);
    CHECK(rg64_get_stats(r,&before));
    gx_rdp_cmd(GX_LOADBLOCK,0,7u<<12);
    if(!depth_feedback){
        CHECK(!oot_gpu_live_end_task());
        puts("Actual LOADBLOCK/TILE/TLUT range, generations, lazy export and depth rejection passed");rc=0;goto done;
    }
    CHECK(color_at(8,0xfffc)&&rg64_get_stats(r,&after)&&after.readbacks==before.readbacks);
    CHECK(oot_gpu_live_end_task());
    /* Write actual non-far resident Z; compare TMEM bytes with the
     * existing independent point-query API and donor compression. */
    fb_select(FB);gx.geom=GX_G_ZBUFFER;gx.omH=0;gx.omL=GX_RM_Z_UPD;
    gx.combW0=(15u<<5)|31u;
    gx.combW1=(15u<<24)|(7u<<21)|(7u<<18)|(4u<<6)|(7u<<3)|4u;
    GxVtx v[3]={{0}};
    v[1].sx=640;v[2].sy=480;
    for(unsigned i=0;i<3;i++){v[i].w=1;v[i].sz=.25f;v[i].a=255;}
    CHECK(oot_gpu_live_begin_task());oot_gpu_tri(v,v+1,v+2);CHECK(oot_gpu_live_end_task());
    uint32_t expected;CHECK(oot_gpu_live_depth(Z,0,0,&expected)&&expected!=0xfffc);
    CHECK(oot_gpu_live_begin_task());image(Z,320);tile(0,0);
    CHECK(rg64_get_stats(r,&before));gx_rdp_cmd(GX_LOADBLOCK,0,3u<<12);
    CHECK(color_at(0,(uint16_t)expected)&&rg64_get_stats(r,&after)&&after.readbacks==before.readbacks+1);
    gx_rdp_cmd(GX_LOADBLOCK,0,3u<<12);
    CHECK(rg64_get_stats(r,&before)&&before.readbacks==after.readbacks);
    CHECK(oot_gpu_live_end_task());
    memset((void*)(uintptr_t)Z,0x5a,8);
    CHECK(oot_gpu_live_begin_task());gx_rdp_cmd(GX_LOADBLOCK,0,3u<<12);
    CHECK(color_at(0,(uint16_t)expected)&&rg64_get_stats(r,&after)&&after.readbacks==before.readbacks+1);
    CHECK(oot_gpu_live_end_task());
    puts("Depth-to-TMEM: known-far elision, compressed GPU depth, one export per generation/task");rc=0;
done:
    if(started)oot_gpu_stop();else if(r)rg64_destroy(r);
    gx_tex_flush();if(ram!=MAP_FAILED)munmap(ram,SPAN);return rc;
}
