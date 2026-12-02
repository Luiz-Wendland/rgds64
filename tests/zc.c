#define _GNU_SOURCE
#include "rg64_oot_zc_client.h"
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif
#define CHECK(x) do{if(!(x)){fprintf(stderr,"zero-copy test failed at %d: %s\n",__LINE__,#x);goto done;}}while(0)
int main(int argc,char **argv){
    if(argc<2||argc>4)return 2;
    int window=0,share=0,rc=1,fd=-1;
    for(int i=2;i<argc;i++){
        if(!strcmp(argv[i],"--window"))window=1;
        else if(!strcmp(argv[i],"--shared-statics"))share=1;
        else return 2;
    }
    const uint32_t base=RG64_ZC_BASE,shared=4u<<20,color=base+0x10000,depth=base+0x40000;
    const uint32_t static_base=base+shared,end=static_base+8192;
    rg64_zc *z=NULL;void *statics=MAP_FAILED;
    uint8_t *fb=(uint8_t*)(uintptr_t)color;
    fd=rg64_zc_map_ram(shared);CHECK(fd>=0);
    statics=mmap((void*)(uintptr_t)static_base,8192,PROT_READ|PROT_WRITE,
        MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0);
    CHECK(statics!=MAP_FAILED&&(uintptr_t)statics==static_base);
    uint32_t *dl=(uint32_t*)(uintptr_t)base,*static_dl=statics;
    const uint32_t first[]={
        0xff10013fu,color,0xef300000u,0,0xf7000000u,0xf801f801u,
        0xf6000000u|(1276u<<12)|956u,0,0xdf000000u,0
    };
    const uint32_t second[]={
        0xf7000000u,0x07c107c1u,0xf6000000u|(636u<<12)|956u,0,0xdf000000u,0
    };
    memcpy(dl,first,sizeof first);memcpy(static_dl,second,sizeof second);
    memset(fb,0x5a,RG64_ZC_COLOR_BYTES);
    CHECK(mprotect((uint8_t*)statics+4096,4096,PROT_READ)==0);
    if(share)CHECK(rg64_zc_share_static(fd,static_base,4096));
    z=rg64_zc_open(argv[1],fd,shared,end,window);CHECK(z);
    rg64_zc_reply r;uint64_t copied=0,initial=0;
    CHECK(rg64_zc_stats(z,&r,&initial)&&initial==(share?4096u:8192u)&&r.readbacks==0);
    CHECK(rg64_zc_task(z,base,&r)&&r.tasks==1&&r.readbacks==0);
    CHECK(rg64_zc_present(z,color));
    CHECK(fb[0]==0x5a&&fb[1]==0x5a);
    CHECK(rg64_zc_task(z,static_base,&r)&&r.tasks==2&&r.readbacks==0);
    /* VI notification is asynchronous, and must select the resident target. */
    rg64_zc_vi(z,color);
    struct timespec delay={0,10000000};
    int seen=0;
    for(int i=0;i<200;i++){
        CHECK(rg64_zc_stats(z,&r,&copied));
        if(r.presents>=2){seen=1;break;}
        nanosleep(&delay,NULL);
    }
    CHECK(seen&&r.readbacks==0&&copied==initial&&fb[0]==0x5a);
    CHECK(rg64_zc_sync_color(z,color,RG64_ZC_COLOR_BYTES));
    CHECK(fb[0]==0x07&&fb[1]==0xc1&&fb[RG64_ZC_COLOR_BYTES-2]==0xf8&&fb[RG64_ZC_COLOR_BYTES-1]==1);
    CHECK(rg64_zc_stats(z,&r,&copied)&&r.readbacks==1&&copied==initial);
    CHECK(rg64_zc_sync_color(z,color,2));
    CHECK(rg64_zc_stats(z,&r,&copied)&&r.readbacks==1);
    /* CPU ownership change: update a pixel and invalidate explicitly. The
       later partial GPU draw must preserve the CPU-written pixel. */
    fb[0]=0x00;fb[1]=0x3f;
    CHECK(rg64_zc_invalidate(z,color,2));
    const uint32_t partial[]={0xf7000000u,0xffffFFFFu,
        0xf6000000u|(1276u<<12)|956u,(640u<<12),0xdf000000u,0};
    memcpy(static_dl,partial,sizeof partial);
    CHECK(rg64_zc_task(z,static_base,&r)&&r.tasks==3&&r.readbacks==1);
    CHECK(rg64_zc_sync_color(z,color,RG64_ZC_COLOR_BYTES));
    CHECK(fb[0]==0x00&&fb[1]==0x3f&&fb[RG64_ZC_COLOR_BYTES-2]==0xff);
    CHECK(rg64_zc_stats(z,&r,&copied)&&r.readbacks==2&&copied==initial+(share?0u:4096u));
    const uint32_t clear_depth[]={0xfe000000u,depth,0xff10013fu,depth,
        0xef300000u,0,0xf7000000u,0xfffcfffcu,
        0xf6000000u|(1276u<<12)|956u,0,
        /* A non-far partial clear invalidates touched tiles only. */
        0xf7000000u,0,0xf6000000u|(700u<<12)|540u,(600u<<12)|440u,
        0xdf000000u,0};
    memcpy(dl,clear_depth,sizeof clear_depth);
    CHECK(rg64_zc_task(z,base,&r)&&r.tasks==4&&r.readbacks==2);
    uint32_t word=0;
    CHECK(rg64_zc_depth(z,depth,300,220,&word)&&word==0xfffcu);
    CHECK(rg64_zc_stats(z,&r,&copied)&&r.readbacks==2);
    const int batch_xy[3][2]={{160,120},{161,121},{300,220}};
    uint32_t words[3];
    CHECK(rg64_zc_depth_many(z,depth,batch_xy,3,words)&&words[0]==0&&words[1]==0&&words[2]==0xfffcu);
    CHECK(rg64_zc_depth(z,depth,160,120,&word)&&word==0);
    CHECK(rg64_zc_present(z,color));
    CHECK(rg64_zc_stats(z,&r,&copied)&&r.readbacks==3&&r.depth_queries==5&&r.tasks==4);
    CHECK(rg64_zc_present(z,0));
    /* Exercise S2DEX and custom resident-copy tags through the same real
       display-list interpreter and mixed-ABI protocol used by the game. */
    const uint32_t desc=base+0x70000,src=base+0x71000,dst=base+0x100000;
    typedef struct {
        uint16_t ix,iw;int16_t fx;uint16_t fw;
        uint16_t iy,ih;int16_t fy;uint16_t fh;
        uint32_t ptr;uint16_t load;uint8_t fmt,siz;
        uint16_t pal,flip,sw,sh;int32_t yorig;
    } Bg;
    _Static_assert(sizeof(Bg)==36,"S2DEX descriptor ABI");
    Bg b={.iw=8,.ih=8,.fw=16,.fh=16,.ptr=src,.fmt=0,.siz=2};
    const uint8_t pixels[]={0xf8,1,0x07,0xc1,0,0x3f,0xff,0xff};
    memcpy((void*)(uintptr_t)desc,&b,sizeof b);
    memcpy((void*)(uintptr_t)src,pixels,sizeof pixels);
    const uint32_t bg_dl[]={0xff10013fu,color,0xef200000u,0,0x0a000000u,desc,0xdf000000u,0};
    memcpy(dl,bg_dl,sizeof bg_dl);
    CHECK(rg64_zc_task(z,base,&r)&&r.tasks==5&&r.readbacks==3);
    CHECK(rg64_zc_present(z,color)&&rg64_zc_sync_color(z,color,RG64_ZC_COLOR_BYTES));
    CHECK(!memcmp(fb,pixels,4)&&!memcmp(fb+640,pixels+4,4));
    const uint32_t copy_dl[]={color&0xffffffu,0x5a434001u,dst&0xffffffu,0x5a434003u,0xdf000000u,0};
    memcpy(dl,copy_dl,sizeof copy_dl);
    CHECK(rg64_zc_task(z,base,&r)&&r.tasks==6&&r.readbacks==4);
    CHECK(rg64_zc_present(z,dst)&&rg64_zc_sync_color(z,dst,RG64_ZC_COLOR_BYTES));
    CHECK(!memcmp((void*)(uintptr_t)dst,fb,RG64_ZC_COLOR_BYTES));
    CHECK(rg64_zc_stats(z,&r,&copied)&&r.readbacks==5);
    /* Request a not-yet-rendered VI address. It must not be lazily
       initialized from guest RAM or presented before the next task. */
    const uint32_t future=base+0x150000;
    uint32_t prior_presents=r.presents;
    rg64_zc_vi(z,future);
    for(int i=0;i<10;i++){nanosleep(&delay,NULL);CHECK(rg64_zc_stats(z,&r,&copied));}
    CHECK(r.presents==prior_presents&&r.readbacks==5);
    memcpy(dl,first,sizeof first);dl[1]=future;
    CHECK(rg64_zc_task(z,base,&r)&&r.tasks==7);
    seen=0;
    for(int i=0;i<200;i++){
        CHECK(rg64_zc_stats(z,&r,&copied));
        if(r.presents==prior_presents+1){seen=1;break;}
        nanosleep(&delay,NULL);
    }
    CHECK(seen&&r.readbacks==5);
    /* Exercise the game-specific preview tags via actual IPC and donor
       display lists. Color and depth both alias the last VI framebuffer;
       neither is registered as a main image. The export is exceptional. */
    const uint32_t small_z=future+64u*112u*2u,portrait=base+0x1a0000;
    const uint32_t preview_dl[]={
        small_z&0xffffffu,0x5a434004u,future&0xffffffu,0x5a434005u,
        0xed000000u,(256u<<12)|448u,
        0xff10003fu,small_z,0xef300000u,0,
        0xf7000000u,0xfffcfffcu,0xf6000000u|(252u<<12)|444u,0,
        0xff10003fu,future,0xf7000000u,0x07c107c1u,
        0xf6000000u|(252u<<12)|444u,0,
        0,0x5a434006u,portrait&0xffffffu,0x5a434007u,
        0xff10013fu,future,0xed000000u,(1280u<<12)|960u,0xdf000000u,0
    };
    memcpy(dl,preview_dl,sizeof preview_dl);
    CHECK(rg64_zc_task(z,base,&r)&&r.tasks==8&&r.readbacks==6);
    const uint8_t *portrait_bytes=(const uint8_t*)(uintptr_t)portrait;
    for(unsigned i=0;i<64u*112u*2u;i+=2)
        CHECK(portrait_bytes[i]==0x07&&portrait_bytes[i+1]==0xc1);
    CHECK(rg64_zc_sync_color(z,future,RG64_ZC_COLOR_BYTES));
    const uint8_t *main_bytes=(const uint8_t*)(uintptr_t)future;
    CHECK(main_bytes[0]==0xf8&&main_bytes[1]==1&&main_bytes[RG64_ZC_COLOR_BYTES-2]==0xf8);
    CHECK(rg64_zc_stats(z,&r,&copied)&&r.readbacks==7);
    prior_presents=r.presents;
    rg64_zc_vi(z,small_z);
    for(int i=0;i<10;i++){nanosleep(&delay,NULL);CHECK(rg64_zc_stats(z,&r,&copied));}
    CHECK(r.presents==prior_presents&&r.readbacks==7);
    rg64_zc_vi(z,future);
    CHECK(rg64_zc_present(z,future));
    printf("zero-copy passed: tasks=%u presents=%u shared_ram_copy=0 normal_present_readbacks=0 exceptional_readbacks=%u static_copied=%llu\n",
        r.tasks,r.presents,r.readbacks,(unsigned long long)copied);
    rc=0;
done:
    rg64_zc_close(z);
    if(statics!=MAP_FAILED)munmap(statics,8192);
    if(fd>=0){munmap((void*)(uintptr_t)base,shared);close(fd);}
    return rc;
}
