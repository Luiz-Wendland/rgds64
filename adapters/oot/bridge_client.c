#define _GNU_SOURCE
#include "rg64_oot_bridge_client.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

extern char **environ;
enum { MAX_MAPS=128 };
typedef struct { uint32_t lo,hi; int writable; } Range;
struct rg64_bridge {
    int sock;
    pid_t child;
    uint8_t *mirror;
    uint32_t seq;
    int failed;
    Range ranges[MAX_MAPS];
    size_t n;
};
static int failure(rg64_bridge *b,const char *why){
    if(b&&!b->failed)fprintf(stderr,"RGDS64 bridge: %s\n",why);
    if(b)b->failed=1;
    return 0;
}
static int receive(rg64_bridge *b,rg64_bridge_reply *r,int timeout){
    struct pollfd p={.fd=b->sock,.events=POLLIN};
    int rc;
    do {rc=poll(&p,1,timeout);}while(rc<0&&errno==EINTR);
    if(rc<=0||!(p.revents&POLLIN))return failure(b,"worker timeout or disconnected");
    ssize_t n;
    do {n=recv(b->sock,r,sizeof *r,MSG_TRUNC);}while(n<0&&errno==EINTR);
    if(n!=(ssize_t)sizeof *r||r->magic!=RG64_BRIDGE_MAGIC||r->version!=RG64_BRIDGE_VERSION)
        return failure(b,"invalid worker reply");
    return 1;
}
void rg64_bridge_close(rg64_bridge *b){
    if(!b)return;
    if(b->sock>=0)close(b->sock);
    if(b->child>0){
        int status;pid_t rc=0;
        const struct timespec delay={0,20000000};
        for(int i=0;i<100;i++){
            rc=waitpid(b->child,&status,WNOHANG);
            if(rc==b->child||(rc<0&&errno==ECHILD))break;
            if(i==49)kill(b->child,SIGTERM);
            nanosleep(&delay,NULL);
        }
        if(rc==0||(rc<0&&errno==EINTR)){
            kill(b->child,SIGKILL);
            do {rc=waitpid(b->child,&status,0);}while(rc<0&&errno==EINTR);
        }
    }
    if(b->mirror&&b->mirror!=MAP_FAILED)munmap(b->mirror,RG64_BRIDGE_SPAN);
    free(b);
}
rg64_bridge *rg64_bridge_open(const char *worker){
    if(!worker||worker[0]!='/'){fprintf(stderr,"RGDS64 bridge: absolute worker path required\n");return NULL;}
    rg64_bridge *b=calloc(1,sizeof *b);
    if(!b)return NULL;
    b->sock=-1;
    int mem=memfd_create("oot-rgds64-mirror",MFD_CLOEXEC);
    int sv[2]={-1,-1};
    if(mem<0||ftruncate(mem,RG64_BRIDGE_SPAN)<0)goto bad;
    b->mirror=mmap(NULL,RG64_BRIDGE_SPAN,PROT_READ|PROT_WRITE,MAP_SHARED,mem,0);
    if(b->mirror==MAP_FAILED||socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,sv)<0)goto bad;
    /* Avoid descriptor aliasing in ordered spawn dup2 operations. */
    if(mem==RG64_BRIDGE_SOCKET_FD||mem==RG64_BRIDGE_MEMORY_FD||
       sv[1]==RG64_BRIDGE_SOCKET_FD||sv[1]==RG64_BRIDGE_MEMORY_FD)goto bad;
    posix_spawn_file_actions_t fa;
    int rc=posix_spawn_file_actions_init(&fa);
    if(rc)goto bad;
    rc=posix_spawn_file_actions_adddup2(&fa,sv[1],RG64_BRIDGE_SOCKET_FD);
    if(!rc)rc=posix_spawn_file_actions_adddup2(&fa,mem,RG64_BRIDGE_MEMORY_FD);
    char sock_arg[16],mem_arg[16];
    snprintf(sock_arg,sizeof sock_arg,"%d",RG64_BRIDGE_SOCKET_FD);
    snprintf(mem_arg,sizeof mem_arg,"%d",RG64_BRIDGE_MEMORY_FD);
    char *const argv[]={(char*)worker,"--serve",sock_arg,mem_arg,NULL};
    if(!rc)rc=posix_spawn(&b->child,worker,&fa,NULL,argv,environ);
    posix_spawn_file_actions_destroy(&fa);
    if(rc){errno=rc;b->child=0;goto bad;}
    close(mem);mem=-1;close(sv[1]);sv[1]=-1;
    b->sock=sv[0];sv[0]=-1;
    rg64_bridge_reply reply;
    if(!receive(b,&reply,15000)||reply.command!=RG64_BRIDGE_HELLO||
       reply.sequence!=0||reply.status!=RG64_BRIDGE_OK||reply.count!=0)goto bad;
    fprintf(stderr,"RGDS64 bridge: worker ready pid=%ld\n",(long)b->child);
    return b;
bad:
    if(mem>=0)close(mem);
    if(sv[0]>=0)close(sv[0]);
    if(sv[1]>=0)close(sv[1]);
    rg64_bridge_close(b);
    return NULL;
}
/* Copy only readable mappings from the bounded guest range, including
 * game statics above the 4 MiB heap. Clear holes so omitted pages never
 * inherit old data. The game scheduler must already guarantee display-list
 * input lifetime; this does not stop other game threads. */
static int snapshot(rg64_bridge *b,uint32_t end){
    FILE *f=fopen("/proc/self/maps","r");
    if(!f)return failure(b,"cannot read process maps");
    char line[1024],perms[5];
    unsigned long long lo,hi;
    uint32_t cursor=RG64_BRIDGE_BASE;
    b->n=0;
    int ok=1;
    while(fgets(line,sizeof line,f)){
        if(sscanf(line,"%llx-%llx %4s",&lo,&hi,perms)!=3)continue;
        if(hi<=RG64_BRIDGE_BASE||lo>=end||perms[0]!='r')continue;
        uint32_t a=lo<RG64_BRIDGE_BASE?RG64_BRIDGE_BASE:(uint32_t)lo;
        uint32_t z=hi>end?end:(uint32_t)hi;
        if(a>=z||a<cursor||b->n==MAX_MAPS){ok=0;break;}
        memset(b->mirror+(cursor-RG64_BRIDGE_BASE),0,a-cursor);
        memcpy(b->mirror+(a-RG64_BRIDGE_BASE),(const void*)(uintptr_t)a,z-a);
        b->ranges[b->n++]=(Range){a,z,perms[1]=='w'};
        cursor=z;
    }
    if(ferror(f))ok=0;
    fclose(f);
    if(!ok||!b->n)return failure(b,"invalid guest memory map");
    memset(b->mirror+(cursor-RG64_BRIDGE_BASE),0,end-cursor);
    return 1;
}
static int contains(rg64_bridge *b,uint32_t a,uint32_t bytes,int write){
    uint32_t cursor=a;
    if(a<RG64_BRIDGE_BASE||bytes>RG64_BRIDGE_SPAN||
       a>RG64_BRIDGE_BASE+RG64_BRIDGE_SPAN-bytes)return 0;
    for(size_t i=0;i<b->n&&cursor<a+bytes;i++){
        Range r=b->ranges[i];
        if(r.hi<=cursor)continue;
        if(r.lo>cursor||(write&&!r.writable))return 0;
        cursor=r.hi;
    }
    return cursor>=a+bytes;
}
int rg64_bridge_task(rg64_bridge *b,uint32_t dl,uint32_t end,rg64_bridge_reply *out){
    if(!b||b->failed||!out)return 0;
    if(end<=RG64_BRIDGE_BASE||end>RG64_BRIDGE_BASE+RG64_BRIDGE_SPAN||
       dl<RG64_BRIDGE_BASE||dl>=end||(dl&7)||b->seq==UINT32_MAX)
        return failure(b,"invalid guest bounds");
    if(!snapshot(b,end)||!contains(b,dl,8,0))return failure(b,"display list not mapped");
    rg64_bridge_request request={RG64_BRIDGE_MAGIC,RG64_BRIDGE_VERSION,RG64_BRIDGE_TASK,++b->seq,dl,end};
    ssize_t sent;
    do{sent=send(b->sock,&request,sizeof request,MSG_NOSIGNAL);}while(sent<0&&errno==EINTR);
    if(sent!=(ssize_t)sizeof request)return failure(b,"send task failed");
    rg64_bridge_reply reply;
    if(!receive(b,&reply,10000))return 0;
    if(reply.command!=RG64_BRIDGE_TASK||reply.sequence!=request.sequence||
       reply.status!=RG64_BRIDGE_OK||reply.count>RG64_BRIDGE_MAX_COLORS||
       (reply.flags&~RG64_BRIDGE_DEPTH_APPROX))
        return failure(b,"worker failed or reply mismatch");
    /* Validate every range before changing any game memory. Never copy
       the whole mirror back: it contains stale CPU-owned game objects. */
    for(uint32_t i=0;i<reply.count;i++){
        uint32_t a=reply.colors[i];
        if(!contains(b,a,RG64_BRIDGE_COLOR_BYTES,1))return failure(b,"invalid color writeback");
        for(uint32_t j=0;j<i;j++){
            uint32_t z=reply.colors[j];
            if((a>=z?a-z:z-a)<RG64_BRIDGE_COLOR_BYTES)return failure(b,"overlapping color writeback");
        }
    }
    for(uint32_t i=0;i<reply.count;i++){
        uint32_t a=reply.colors[i];
        memcpy((void*)(uintptr_t)a,b->mirror+(a-RG64_BRIDGE_BASE),RG64_BRIDGE_COLOR_BYTES);
    }
    *out=reply;
    return 1;
}
