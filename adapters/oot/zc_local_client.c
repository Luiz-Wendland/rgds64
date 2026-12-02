/* Alternative implementation of the existing game-facing v4 API.
 * Link this file INSTEAD OF zc_client.c, never both. No worker or IPC.
 * The allocation fd exists only to preserve the established RAM-map ABI.
 * There is no graphics mirror/control mapping, static remap or FI packet.
 * A game build using this client must be dynamically linked against the
 * native DSO, pass NULL worker, and explicitly disable FI/static sharing.
 */
#define _GNU_SOURCE
#include "rg64_oot_zc_client.h"
#include "rg64_oot_local.h"
#include <stdatomic.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif
struct rg64_zc {rg64_oot_local *local;atomic_int stopping,invalid;};
static int number(const char *key,int fallback,int low,int high){
    const char *v=getenv(key);
    if(!v||!*v)return fallback;
    char *end;long n=strtol(v,&end,10);
    return end!=v&&!*end&&n>=low&&n<=high?(int)n:-1;
}
int rg64_zc_map_ram(uint32_t bytes){
    long page=sysconf(_SC_PAGESIZE);
    if(page<=0||!bytes||bytes>RG64_ZC_SPAN||bytes%(unsigned long)page)return -1;
    int fd=memfd_create("oot-rgds64-local-ram",MFD_CLOEXEC|MFD_ALLOW_SEALING);
    if(fd<0)return -1;
    if(ftruncate(fd,bytes)||fcntl(fd,F_ADD_SEALS,F_SEAL_SHRINK|F_SEAL_GROW|F_SEAL_SEAL)<0){
        close(fd);return -1;
    }
    void *ram=mmap((void*)(uintptr_t)RG64_ZC_BASE,bytes,PROT_READ|PROT_WRITE,
                   MAP_SHARED|MAP_FIXED_NOREPLACE,fd,0);
    if(ram!=(void*)(uintptr_t)RG64_ZC_BASE){
        if(ram!=MAP_FAILED)munmap(ram,bytes);
        close(fd);return -1;
    }
    return fd;
}
int rg64_zc_share_static(int fd,uint32_t address,uint32_t bytes){
    (void)fd;(void)address;(void)bytes;
    fprintf(stderr,"[rgds-local] static remap unsupported and unnecessary\n");return 0;
}
rg64_zc *rg64_zc_open(const char *worker,int fd,uint32_t shared,uint32_t end,int window){
    struct stat st;
    if(worker||fd<0||!shared||shared>RG64_ZC_SPAN||end<RG64_ZC_BASE+shared||
       end>RG64_ZC_BASE+RG64_ZC_SPAN||fstat(fd,&st)||st.st_size!=shared||window<0||window>1){
        fprintf(stderr,"[rgds-local] expected local mode, guest RAM allocation and NULL worker\n");return NULL;
    }
    int width=window?number("RG64_ZC_WINDOW_WIDTH",640,1,8192):320;
    int height=window?number("RG64_ZC_WINDOW_HEIGHT",480,1,8192):240;
    int top_w=window?number("RG64_ZC_TOP_WIDTH",0,1,8192):0;
    int top_h=window?number("RG64_ZC_TOP_HEIGHT",0,1,8192):0;
    int swap=window?number("RG64_ZC_SWAP_INTERVAL",0,0,1):0;
    if(width<0||height<0||top_w<0||top_h<0||swap<0)return NULL;
    const char *panel=getenv("RGDS_MENU_PANEL");
    rg64_oot_local_config cfg={RG64_OOT_LOCAL_ABI,end,window,width,height,top_w,top_h,swap,
                               panel&&!strcmp(panel,"bottom")};
    rg64_zc *z=calloc(1,sizeof *z);if(!z)return NULL;
    atomic_init(&z->stopping,0);atomic_init(&z->invalid,0);
    char error[512]={0};z->local=rg64_oot_local_start(&cfg,error,sizeof error);
    if(!z->local){fprintf(stderr,"[rgds-local] %s\n",error);free(z);return NULL;}
    return z;
}
int rg64_zc_failed(rg64_zc *z){
    return !z||atomic_load(&z->stopping)||atomic_load(&z->invalid)||rg64_oot_local_failed(z->local);
}
static uint32_t narrow(uint64_t n){return n>UINT32_MAX?UINT32_MAX:(uint32_t)n;}
static void reply(rg64_zc_reply *r,const rg64_oot_local_stats *s,unsigned op,uint32_t commands){
    memset(r,0,sizeof *r);r->magic=RG64_ZC_MAGIC;r->version=RG64_ZC_VERSION;
    r->op=op;r->status=RG64_ZC_OK;r->commands=commands;r->tasks=narrow(s->tasks);
    /* Match the existing host-present counter, including menu redraws.
       Local API also provides separate swaps and menu counters. */
    r->presents=narrow(s->submitted_presents);r->readbacks=narrow(s->gpu.readbacks);
    r->depth_queries=narrow(s->depth_queries);r->color_syncs=narrow(s->color_syncs);
    r->draws=narrow(s->gpu.draw_calls);
}
int rg64_zc_task_fi(rg64_zc *z,uint32_t dl,unsigned mode,const rg64_fi_packet *p1,
                    const rg64_fi_packet *p2,rg64_zc_reply *r){
    if(rg64_zc_failed(z)||!r||mode||p1||p2)return 0;
    uint32_t commands;rg64_oot_local_stats s;
    if(!rg64_oot_local_task_stats(z->local,dl,&commands,&s))return 0;
    reply(r,&s,RG64_ZC_TASK,commands);return 1;
}
int rg64_zc_task(rg64_zc *z,uint32_t dl,rg64_zc_reply *r){return rg64_zc_task_fi(z,dl,0,NULL,NULL,r);}
void rg64_zc_ui(rg64_zc *z,uint32_t state){
    if(!rg64_zc_failed(z)&&!rg64_oot_local_ui(z->local,state))atomic_store(&z->invalid,1);
}
int rg64_zc_sync_color(rg64_zc *z,uint32_t addr,uint32_t bytes){
    return !rg64_zc_failed(z)&&rg64_oot_local_sync(z->local,addr,bytes);
}
int rg64_zc_invalidate(rg64_zc *z,uint32_t addr,uint32_t bytes){
    return !rg64_zc_failed(z)&&rg64_oot_local_invalidate(z->local,addr,bytes);
}
int rg64_zc_depth_many(rg64_zc *z,uint32_t addr,const int xy[][2],unsigned count,uint32_t *words){
    return !rg64_zc_failed(z)&&rg64_oot_local_depth(z->local,addr,xy,count,words);
}
int rg64_zc_depth(rg64_zc *z,uint32_t addr,int x,int y,uint32_t *word){
    const int xy[1][2]={{x,y}};return rg64_zc_depth_many(z,addr,xy,1,word);
}
void rg64_zc_vi(rg64_zc *z,uint32_t addr){
    if(!rg64_zc_failed(z)&&!rg64_oot_local_vi(z->local,addr))atomic_store(&z->invalid,1);
}
int rg64_zc_present(rg64_zc *z,uint32_t addr){
    return !rg64_zc_failed(z)&&rg64_oot_local_present(z->local,addr);
}
int rg64_zc_stats(rg64_zc *z,rg64_zc_reply *r,uint64_t *copied){
    if(rg64_zc_failed(z)||!r||!copied)return 0;
    rg64_oot_local_stats s;if(!rg64_oot_local_get_stats(z->local,&s))return 0;
    *copied=0;reply(r,&s,RG64_ZC_STATS,0);return 1;
}
void rg64_zc_stop(rg64_zc *z){
    if(z){atomic_store(&z->stopping,1);rg64_oot_local_stop(z->local);}
}
void rg64_zc_close(rg64_zc *z){
    if(z){rg64_zc_stop(z);rg64_oot_local_destroy(z->local);free(z);}
}
