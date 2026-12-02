#define _GNU_SOURCE
#include "rg64_oot_native.h"
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/stat.h>
#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif
#define CHECK(x) do{if(!(x)){fprintf(stderr,"native test line %d: %s\n",__LINE__,#x);goto done;}}while(0)
static void *wrong_thread(void *p){
    uint32_t commands;
    return (void*)(uintptr_t)(rg64_oot_native_task(p,0x80000000u,&commands)||
                            rg64_oot_native_close(p));
}
int main(int argc,char **argv){
    int probe=argc==2&&!strcmp(argv[1],"--probe");
    const uintptr_t base=0x80000000u,color=base+0x10000u,depth=base+0x40000u;
    const uint32_t bytes=4u<<20,end=(uint32_t)(base+bytes);
    int rc=1;rg64_oot_native *n=NULL;
    char tmp[]="/tmp/rg64-native-visual-XXXXXX",a[512]={0},b[512]={0};
    char *dir=NULL;
    void *ram=mmap((void*)base,bytes,PROT_READ|PROT_WRITE,
                   MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0);
    CHECK(ram==(void*)base);
    CHECK(!mprotect((void*)(base+bytes-4096),4096,PROT_NONE));
    uint32_t *dl=ram;uint8_t *fb=(void*)color;
    uint32_t fill[]={0xff10013fu,(uint32_t)color,0xef300000u,0,0xf7000000u,0xf801f801u,
        0xf6000000u|(1276u<<12)|956u,0,0xdf000000u,0};
    memcpy(dl,fill,sizeof fill);memset(fb,0x5a,320*240*2);
    dir=mkdtemp(tmp);CHECK(dir);
    CHECK(!setenv("RGDS_NATIVE_CAPTURE_DIR",dir,1));
    CHECK(!setenv("RGDS_NATIVE_CAPTURE_AT","1",1));
    if(probe){CHECK(!setenv("RGDS_NATIVE_PROBE","2:220,120",1));}
    else{CHECK(!unsetenv("RGDS_NATIVE_PROBE"));}
    char error[256]={0};n=rg64_oot_native_open(end,320,240,0,error,sizeof error);
    if(!n)fprintf(stderr,"%s\n",error);
    CHECK(n);
    CHECK(!rg64_oot_native_open(end,320,240,0,error,sizeof error));
    pthread_t th;void *result=(void*)1;
    CHECK(!pthread_create(&th,NULL,wrong_thread,n));CHECK(!pthread_join(th,&result)&&!result);
    uint32_t commands=0;
    CHECK(!rg64_oot_native_task(n,base+1,&commands));
    CHECK(!rg64_oot_native_task(n,base+bytes-4096,&commands));
    CHECK(!rg64_oot_native_sync(n,base+bytes-4097,2));
#if UINTPTR_MAX > UINT32_MAX
    CHECK(!rg64_oot_native_task(n,base+UINT64_C(0x100000000),&commands));
#endif
    CHECK(rg64_oot_native_present(n,color,0,0,320,240,0)==RG64_NATIVE_DEFERRED);
    CHECK(rg64_oot_native_task(n,base,&commands)&&commands>0);
    CHECK(rg64_oot_native_present(n,color,0,0,320,240,0)==RG64_NATIVE_PRESENTED);
    CHECK(rg64_oot_native_present(n,color,0,0,320,240,0)==RG64_NATIVE_UNCHANGED);
    rg64_stats s;uint64_t tasks,presents;
    CHECK(rg64_oot_native_stats(n,&s,&tasks,&presents)&&tasks==1&&presents==1&&s.readbacks==0);
    CHECK(fb[0]==0x5a&&fb[1]==0x5a);
    /* A menu redraw must not consume the scheduled gameplay capture. */
    CHECK(rg64_oot_native_before_swap(n,320,240,1,1,1000000000ull));
    CHECK(rg64_oot_native_stats(n,&s,&tasks,&presents)&&s.readbacks==0);
    CHECK(rg64_oot_native_before_swap(n,320,240,1,0,1000000001ull));
    CHECK(rg64_oot_native_stats(n,&s,&tasks,&presents)&&s.readbacks==2);
    CHECK(fb[0]==0x5a&&fb[1]==0x5a);
    snprintf(a,sizeof a,"%s/p1-t1-1000000001-gpu.ppm",dir);
    snprintf(b,sizeof b,"%s/p1-t1-1000000001-top.ppm",dir);
    struct stat sa,sb;CHECK(!stat(a,&sa)&&!stat(b,&sb)&&sa.st_size==sb.st_size);
    FILE *fa=fopen(a,"rb"),*fbp=fopen(b,"rb");
    if(!fa||!fbp){if(fa)fclose(fa);if(fbp)fclose(fbp);goto done;}
    int same=1;
    for(;;){int x=fgetc(fa),y=fgetc(fbp);if(x!=y){same=0;break;}if(x==EOF)break;}
    fclose(fa);fclose(fbp);CHECK(same);
    CHECK(rg64_oot_native_before_swap(n,320,240,1,0,2000000000ull));
    CHECK(rg64_oot_native_stats(n,&s,&tasks,&presents)&&s.readbacks==2);
    CHECK(rg64_oot_native_sync(n,color,320*240*2)&&fb[0]==0xf8&&fb[1]==1);
    fb[0]=0;fb[1]=0x3f;CHECK(rg64_oot_native_invalidate(n,color,2));
    CHECK(rg64_oot_native_present(n,color,0,0,320,240,0)==RG64_NATIVE_DEFERRED);
    const uint32_t partial[]={0xf7000000u,0xffffffffu,
        0xf6000000u|(1276u<<12)|956u,640u<<12,0xdf000000u,0};
    CHECK(rg64_oot_native_stats(n,&s,&tasks,&presents));
    uint64_t before=s.readbacks;
    memcpy(dl,partial,sizeof partial);CHECK(rg64_oot_native_task(n,base,&commands));
    CHECK(rg64_oot_native_stats(n,&s,&tasks,&presents)&&s.readbacks==before+(probe?2u:0u));
    CHECK(rg64_oot_native_sync(n,color,320*240*2)&&fb[0]==0&&fb[1]==0x3f&&fb[320*240*2-2]==255);
    const uint32_t dz[]={0xfe000000u,(uint32_t)depth,0xff10013fu,(uint32_t)depth,0xef300000u,0,
        0xf7000000u,0xfffcfffcu,0xf6000000u|(1276u<<12)|956u,0,0xdf000000u,0};
    CHECK(rg64_oot_native_stats(n,&s,&tasks,&presents));before=s.readbacks;
    /* Task 3 would read the pixel again if the one-shot stayed active. */
    CHECK(rg64_oot_native_task(n,base,&commands));
    CHECK(rg64_oot_native_stats(n,&s,&tasks,&presents)&&s.readbacks==before);
    memcpy(dl,dz,sizeof dz);CHECK(rg64_oot_native_task(n,base,&commands));
    const int xy[2][2]={{160,120},{300,220}};uint32_t values[2];
    CHECK(rg64_oot_native_depth(n,depth,xy,2,values)&&values[0]==0xfffcu&&values[1]==0xfffcu);
    CHECK(rg64_oot_native_present(n,0,0,0,320,240,0)==RG64_NATIVE_PRESENTED);
    CHECK(rg64_oot_native_stats(n,&s,&tasks,&presents)&&tasks==4&&presents==2);
    puts("Direct native OoT tasks, VI, ownership, color sync and depth passed (no worker)");
    rc=0;
done:
    if(n)rg64_oot_native_close(n);
    if(a[0])unlink(a);if(b[0])unlink(b);if(dir)rmdir(dir);
    if(ram!=MAP_FAILED)munmap(ram,bytes);
    return rc;
}
