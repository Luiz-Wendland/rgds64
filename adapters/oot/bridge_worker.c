#define _GNU_SOURCE
#include "oot_gpu_hooks.h"
#include "rg64_oot_bridge_wire.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif
static int fd_number(const char *s){
    char *end;long n=strtol(s,&end,10);
    return end!=s&&!*end&&n>=3&&n<=65535?(int)n:-1;
}
static int reply(int sock,const rg64_bridge_reply *r){
    ssize_t n;
    do{n=send(sock,r,sizeof *r,MSG_NOSIGNAL);}while(n<0&&errno==EINTR);
    return n==(ssize_t)sizeof *r;
}
int main(int argc,char **argv){
    if(argc!=4||strcmp(argv[1],"--serve")){
        fprintf(stderr,"usage: %s --serve inherited-socket-fd inherited-memory-fd\n",argv[0]);return 2;
    }
    int sock=fd_number(argv[2]),mem=fd_number(argv[3]),type=0;
    socklen_t len=sizeof type;struct stat st;
    if(sock<0||mem<0||sock==mem||getsockopt(sock,SOL_SOCKET,SO_TYPE,&type,&len)<0||
       type!=SOCK_SEQPACKET||fstat(mem,&st)<0||!S_ISREG(st.st_mode)||st.st_size!=RG64_BRIDGE_SPAN)return 2;
    void *ram=mmap((void*)(uintptr_t)RG64_BRIDGE_BASE,RG64_BRIDGE_SPAN,PROT_READ|PROT_WRITE,
                   MAP_SHARED|MAP_FIXED_NOREPLACE,mem,0);
    if(ram==MAP_FAILED||(uintptr_t)ram!=RG64_BRIDGE_BASE){
        if(ram!=MAP_FAILED)munmap(ram,RG64_BRIDGE_SPAN);
        fprintf(stderr,"bridge worker: fixed guest mirror unavailable\n");return 1;
    }
    close(mem);
    /* No display owner conflict with the existing ARM32 VI/DRM path. */
    setenv("EGL_PLATFORM","surfaceless",1);
    char error[1024];
    rg64 *r=rg64_create(320,240,error,sizeof error);
    if(!r){fprintf(stderr,"bridge worker: %s\n",error);munmap(ram,RG64_BRIDGE_SPAN);return 1;}
    gx_ram_end=RG64_BRIDGE_BASE+RG64_BRIDGE_SPAN;
    gx_hr_max=gx_hr_max_opt=320;gx_hr_fixo=1;gx_fast=0;gx_brilho=0;gx_pontilhado=0;
    gx_rdp_init();
    if(!oot_gpu_start(r)){rg64_destroy(r);munmap(ram,RG64_BRIDGE_SPAN);return 1;}
    fprintf(stderr,"bridge worker: %s, GPU color writeback, experimental depth\n",rg64_gpu_name(r));
    rg64_bridge_reply hello={.magic=RG64_BRIDGE_MAGIC,.version=RG64_BRIDGE_VERSION,.command=RG64_BRIDGE_HELLO};
    int ok=reply(sock,&hello);
    uint32_t seq=0;
    while(ok){
        rg64_bridge_request req;
        ssize_t n;
        do{n=recv(sock,&req,sizeof req,MSG_TRUNC);}while(n<0&&errno==EINTR);
        if(n==0)break;
        if(n!=(ssize_t)sizeof req){ok=0;break;}
        rg64_bridge_reply res={.magic=RG64_BRIDGE_MAGIC,.version=RG64_BRIDGE_VERSION,
            .command=RG64_BRIDGE_TASK,.sequence=req.sequence};
        if(req.magic!=RG64_BRIDGE_MAGIC||req.version!=RG64_BRIDGE_VERSION||
           req.command!=RG64_BRIDGE_TASK||seq==UINT32_MAX||req.sequence!=seq+1||
           req.end<=RG64_BRIDGE_BASE||req.end>RG64_BRIDGE_BASE+RG64_BRIDGE_SPAN||
           req.dl<RG64_BRIDGE_BASE||req.dl>=req.end||(req.dl&7)){
            res.status=RG64_BRIDGE_BAD_REQUEST;
        }else{
            seq=req.sequence;gx_ram_end=req.end;
            /* The RDP state persists across actual game tasks; do NOT
               restore a capture, reset gx, or run a CPU raster first. */
            if(!oot_gpu_release_frame(1))res.status=RG64_BRIDGE_RENDER_FAILED;
            else{
                oot_gpu_reset_cpu_texture_memo();
                gx_hr_pass_begin();
                int rc=gx_render(req.dl,NULL);
                if(rc||gx.nBad||
                   !oot_gpu_export_colors(res.colors,RG64_BRIDGE_MAX_COLORS,&res.count,&res.flags))
                    res.status=RG64_BRIDGE_RENDER_FAILED;
                res.commands=gx.nCmd;res.triangles=gx.nTriDrawn;
            }
        }
        if(!reply(sock,&res)||res.status!=RG64_BRIDGE_OK){ok=0;break;}
    }
    gx_tex_flush();oot_gpu_stop();munmap(ram,RG64_BRIDGE_SPAN);close(sock);
    return ok?0:1;
}
