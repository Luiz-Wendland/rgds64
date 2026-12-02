#define _GNU_SOURCE
#include "oot_gpu_hooks.h"
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif
#define BASE 0x80000000u
#define SIZE (4u<<20)
#define FB (BASE+0x10000u)
#define REF (BASE+0x40000u)
#define DESC (BASE+0x80000u)
#define SRC (BASE+0x90000u)
#define CHECK(x) do{if(!(x)){fprintf(stderr,"S2DEX test line %d: %s\n",__LINE__,#x);goto done;}}while(0)
typedef struct {
    uint16_t ix,iw;int16_t fx;uint16_t fw;
    uint16_t iy,ih;int16_t fy;uint16_t fh;
    uint32_t ptr;
    uint16_t load;uint8_t fmt,siz;
    uint16_t pal,flip,sw,sh;int32_t yorig;
} Desc;
_Static_assert(sizeof(Desc)==36,"descriptor size");
static void set16(uint8_t *p,unsigned v){p[0]=v>>8;p[1]=v;}
static void select_fb(uint32_t addr){
    gx.cimgRaw=gx.cimg.addr=(uint8_t*)(uintptr_t)addr;
    gx.cimgRawW=gx.cimg.width=320;gx.cimg.fmt=0;gx.cimg.siz=2;
    gx.maxYc=239;gx.hrActive=0;gx.cle=0;
}
int main(void){
    int rc=1;rg64 *r=NULL;uint8_t *ram=mmap((void*)(uintptr_t)BASE,SIZE,PROT_READ|PROT_WRITE,
        MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0);
    if(ram==MAP_FAILED)return 1;
    if((uintptr_t)ram!=BASE){munmap(ram,SIZE);return 1;}
    uint8_t *fb=(uint8_t*)(uintptr_t)FB,*ref=(uint8_t*)(uintptr_t)REF,*src=(uint8_t*)(uintptr_t)SRC;
    Desc *d=(Desc*)(uintptr_t)DESC;
    char error[512]={0};
    gx_ram_end=BASE+SIZE;gx_rdp_init();gx_fast=0;
    gx_hr_max=gx_hr_max_opt=320;gx_hr_fixo=1;gx_brilho=0;
    r=rg64_create(320,240,error,sizeof error);CHECK(r);
    CHECK(oot_gpu_live_start(r));
    for(int i=0;i<320*240;i++){set16(fb+2*i,0x003f);set16(ref+2*i,0x003f);}
    /* Exact comparison of every RGBA16 word with the original software
       donor background loop, including untouched pixels. */
    for(unsigned n=0;n<6;n++){
        *d=(Desc){.ix=32,.iw=8*4,.fx=-2*4,.fw=21*4,.iy=2*32,.ih=4*4,
            .fy=(int16_t)(n*29*4),.fh=19*4,.ptr=SRC,.fmt=0,.siz=2,.sw=1536,.sh=768};
        int copy=n!=1;gx.omL=n==2?1:0;
        if(n==1||n==2)d->flip=1;
        if(n==3){d->fmt=2;d->siz=0;d->pal=3;}
        if(n==4){d->fmt=2;d->siz=1;}
        if(n==5){d->fmt=4;d->siz=1;}
        for(unsigned i=0;i<32;i++)set16(src+2*i,(i*1979u)&65535u);
        if(n==3||n==4)for(unsigned i=0;i<256;i++)set16(gx.tmem+0x800+8*i,i*257u);
        gx.scissorX0=2;gx.scissorY0=1;gx.scissorX1=319;gx.scissorY1=239;
        select_fb(REF);gx_bg_rect_reference(DESC,copy);
        select_fb(FB);CHECK(oot_gpu_live_begin_task());
        oot_gpu_bg(DESC,copy);CHECK(oot_gpu_live_end_task());
        uint32_t addresses[16],count=0;
        CHECK(oot_gpu_live_sync(FB,320*240*2,addresses,16,&count)&&count==1);
        CHECK(!memcmp(fb,ref,320*240*2));
    }
    /* Repeated source must be a cache hit; resident framebuffer copy must
       not perform a readback even when source and destination are equal. */
    uint64_t before[4],after[4];oot_gpu_background_stats(before);
    oot_gpu_bg(DESC,1);CHECK(oot_gpu_live_end_task());
    oot_gpu_background_stats(after);CHECK(after[2]==before[2]+1);
    *d=(Desc){.iw=320*4,.ih=240*4,.fw=320*4,.fh=240*4,.ptr=FB,.fmt=0,.siz=2};
    rg64_stats a,b;CHECK(rg64_get_stats(r,&a));
    oot_gpu_bg(DESC,1);CHECK(oot_gpu_live_end_task());
    CHECK(rg64_get_stats(r,&b)&&b.readbacks==a.readbacks&&b.color_copies==a.color_copies+1);
    oot_gpu_background_stats(after);CHECK(after[3]==1);
    /* Pause uses the former Z address as a color destination. Make an
       initialized depth target there first, then switch roles explicitly. */
    const uint32_t depth=BASE+0xc0000u;
    gx.zimgRaw=(uint8_t*)(uintptr_t)depth;
    select_fb(depth);gx.omH=3u<<20;gx.fillColor=0xfffcfffcu;
    oot_gpu_fill(0xf6000000u|(1276u<<12)|956u,0);CHECK(oot_gpu_live_end_task());
    uint32_t word=0;CHECK(oot_gpu_live_depth(depth,10,10,&word)&&word==0xfffcu);
    select_fb(FB);CHECK(rg64_get_stats(r,&a));
    CHECK(oot_gpu_port_command(0x5a434001u,FB));
    CHECK(oot_gpu_port_command(0x5a434003u,depth));
    CHECK(oot_gpu_live_end_task()&&oot_gpu_resident_copies()==1);
    CHECK(oot_gpu_resident_copy(depth,FB,0)&&oot_gpu_resident_copies()==2);
    CHECK(rg64_get_stats(r,&b)&&b.readbacks==a.readbacks);
    puts("S2DEX reference, cached source, resident copies and depth/color role transition passed");rc=0;
done:
    if(r)oot_gpu_stop();gx_tex_flush();munmap(ram,SIZE);return rc;
}
