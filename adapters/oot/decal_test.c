#define _GNU_SOURCE
#include "oot_gpu_hooks.h"
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>

#define BASE 0x80000000u
#define SPAN (1u<<20)
#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif

static void draw(float slope,float offset,const uint8_t color[4]){
    const float xy[3][2]={{0,0},{320,0},{160,240}};
    GxVtx v[3]={{0}};
    for(unsigned i=0;i<3;i++){
        v[i].sx=xy[i][0];v[i].sy=xy[i][1];v[i].w=1.f;
        v[i].sz=0.4f+slope*(float)i+offset;
        v[i].r=color[0];v[i].g=color[1];v[i].b=color[2];v[i].a=color[3];
    }
    oot_gpu_tri(&v[0],&v[1],&v[2]);
}

/* Asset-free end-to-end pixel test: near decal must pass only with the
 * candidate tolerance; a truly farther decal must still fail depth.
 * Exercise both a flat and sloped floor. */
int oot_gpu_decal_selftest(void){
    int ok=0;
    void *mem=mmap((void *)(uintptr_t)BASE,SPAN,PROT_READ|PROT_WRITE,
                   MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0);
    if(mem==MAP_FAILED||(uintptr_t)mem!=BASE){
        if(mem!=MAP_FAILED)munmap(mem,SPAN);
        fprintf(stderr,"decal selftest: cannot map fixture memory\n");return 0;
    }
    char err[1024];
    rg64 *r=rg64_create(320,240,err,sizeof err);
    if(!r){fprintf(stderr,"%s\n",err);munmap(mem,SPAN);return 0;}
    GxCapState st={0};
    st.cimgAddr=BASE+0x10000;st.zimgAddr=BASE+0x40000;
    st.cimgWidth=320;st.cimgFmt=0;st.cimgSiz=2;
    st.scissorX1=320;st.scissorY1=240;st.texScaleS=st.texScaleT=1.f;
    st.combW0=(15u<<5)|31u;
    st.combW1=(15u<<24)|(7u<<21)|(7u<<18)|(4u<<6)|(7u<<3)|4u;
    gx_ram_end=BASE+SPAN;gx_hr_max=gx_hr_max_opt=320;gx_hr_fixo=1;
    gx_fast=0;gx_brilho=0;gx_pontilhado=0;gx_rdp_init();
    if(!oot_gpu_start(r)){rg64_destroy(r);munmap(mem,SPAN);return 0;}
    GxState initial=gx;
    const uint8_t green[4]={0,255,0,255},red[4]={255,0,0,255},blue[4]={0,0,255,255};
    for(unsigned i=0;i<4;i++){
        if(i&&!oot_gpu_release_frame(1))goto done;
        gx=initial;oot_gpu_reset_cpu_texture_memo();
        gx_cap_load(&st);gx_hr_pass_begin();
        int candidate=i&1;
        if(!oot_gpu_start(r)||!oot_gpu_diagnostics(0,0,candidate?OOT_DIAG_DECAL_TOLERANCE:OOT_DIAG_NORMAL))goto done;
        gx.geom=GX_G_ZBUFFER;gx.omL=GX_RM_Z_CMP|GX_RM_Z_UPD;
        float slope=i>=2?0.075f:0.f;
        float offset=i>=2?0.0005f:0.00003f;
        draw(slope,0.f,green);
        gx.omL=GX_RM_Z_CMP|GX_RM_ZMODE_DEC;
        draw(slope,offset,red);draw(slope,0.01f,blue);
        uint32_t id=0,addr=0;uint8_t pixel[4];
        if(!oot_gpu_complete_task(&id,&addr)||!id||addr!=st.cimgAddr||
           !rg64_read_pixel(r,160,120,pixel))goto done;
        if(memcmp(pixel,candidate?red:green,4)){
            fprintf(stderr,"decal selftest: slope=%g candidate=%d got %u,%u,%u,%u\n",
                slope,candidate,pixel[0],pixel[1],pixel[2],pixel[3]);goto done;
        }
    }
    ok=1;puts("bounded decal tolerance: flat/sloped near pass, farther rejects");
done:
    oot_gpu_stop();munmap(mem,SPAN);
    return ok;
}
