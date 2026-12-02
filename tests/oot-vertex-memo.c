#define _GNU_SOURCE
#include "oot_gpu_hooks.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <sys/mman.h>
#define BASE 0x80000000u
#define SIZE (4u<<20)
#define VTX (BASE+0x1000u)
#define OP(x) ((uint32_t)(x)<<24)
#define CHECK(x) do{if(!(x)){fprintf(stderr,"vertex memo:%d %s\n",__LINE__,#x);goto done;}}while(0)
static int render(void){return !gx_run_dl(BASE,NULL)&&!gx.nBad;}
static int values(float x,float red,float alpha){
    const GxVtx *v=&gx.vtx[0];
    return v->valid&&fabsf(v->x-x)<.001f&&fabsf(v->r-red)<.001f&&fabsf(v->a-alpha)<.001f&&
           v->s==8.f&&v->t==8.f&&gx.vtx[1].r==32.f&&gx.vtx[2].r==32.f;
}
int main(void){
    int rc=1,started=0;rg64 *r=NULL;
    void *ram=mmap((void*)(uintptr_t)BASE,SIZE,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0);
    CHECK(ram==(void*)(uintptr_t)BASE);
    char error[512];r=rg64_create(320,240,error,sizeof error);CHECK(r);
    CHECK(oot_gpu_live_start(r));started=1;gx_ram_end=BASE+SIZE;gx_fast=0;gx_brilho=0;gx_rdp_init();
    gx.numLights=1;gx.lightsDirty=0;gx.mpDirty=0;
    memset(gx.mp,0,sizeof gx.mp);gx.mp[0]=gx.mp[5]=gx.mp[10]=gx.mp[15]=1;
    gx.lightDirModel[1][0]=1;gx.lightDirModel[1][1]=gx.lightDirModel[1][2]=0;
    gx.light[1].col[0]=64;gx.light[1].col[1]=32;gx.light[1].col[2]=16;
    gx.light[2].col[0]=32;gx.light[2].col[1]=16;gx.light[2].col[2]=8;
    gx.texScaleS=.5f;gx.texScaleT=.25f;gx.fogMul=0;gx.fogOff=10;
    uint8_t *raw=(void*)(uintptr_t)VTX;
    for(unsigned i=0;i<3;i++){
        int16_t xyz[3]={1,0,0},uv[2]={16,32};memcpy(raw+i*16,xyz,6);memcpy(raw+i*16+8,uv,4);
        raw[i*16+12]=i==0?127:i==2?129:0;raw[i*16+13]=i==1?127:0;raw[i*16+15]=255;
    }
    const GxCmd list[]={
        {OP(GX_GEOMETRYMODE)|0xffffffu,GX_G_LIGHTING|GX_G_FOG},
        {OP(GX_VTX)|(3u<<12)|(3u<<1),VTX},{OP(GX_ENDDL),0},
    };
    memcpy(ram,list,sizeof list);
    CHECK(oot_gpu_live_begin_task());
    CHECK(render()&&values(1.f,96.f,10.f));
    gx.mp[12]=2;gx.fogOff=20;CHECK(render()&&values(3.f,96.f,20.f));
    gx.light[1].col[0]=96;CHECK(render()&&values(3.f,128.f,20.f));
    raw[12]=0;CHECK(render()&&values(3.f,32.f,20.f));
    CHECK(render()&&values(3.f,32.f,20.f));
    CHECK(oot_gpu_live_end_task()&&oot_gpu_live_begin_task());
    CHECK(render()&&values(3.f,32.f,20.f)&&oot_gpu_live_end_task());
    uint64_t stats[3];oot_gpu_vertex_memo_stats(stats);
    const char *enabled=getenv("RG64_OOT_VERTEX_MEMO");
    if(enabled&&!strcmp(enabled,"1"))CHECK(stats[0]==6&&stats[1]==2&&stats[2]==6);
    else CHECK(!stats[0]&&!stats[1]&&!stats[2]);
    uint64_t projected[3];oot_gpu_projected_stats(projected);
    const char *full=getenv("RG64_OOT_PROJECTED_MEMO");
    if(full&&!strcmp(full,"1"))CHECK(projected[0]==6&&projected[1]==1&&projected[2]==3);
    else CHECK(!projected[0]&&!projected[1]&&!projected[2]);
    puts("vertex memo: exact lighting and UV, independent position and fog, changed inputs and task boundary miss");rc=0;
done:
    if(started)oot_gpu_stop();else if(r)rg64_destroy(r);
    if(ram!=MAP_FAILED)munmap(ram,SIZE);
    return rc;
}
