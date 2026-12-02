#define _GNU_SOURCE
#include "rg64_oot_zc_client.h"
#include "rg64_timing.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif
extern char **environ;
enum { MAX_MAPS=128 };
typedef struct {uint32_t lo,hi;int writable,shared;} Range;
struct rg64_zc {
    int sock;pid_t child;pthread_mutex_t lock;
    uint8_t *mirror,*baseline;
    rg64_zc_control *control;
    uint32_t shared,end,sequence,completed_tasks;
    uint64_t static_copied,static_scanned,static_shared,static_changed_pages;
    int profile;
    rg64_timing refresh_time,task_time,request_time;
    Range maps[MAX_MAPS];unsigned count;
    int failed,stopping;
};
static int valid(uint32_t addr,uint32_t bytes,uint32_t end){
    return bytes&&addr>=RG64_ZC_BASE&&addr<end&&bytes<=end-addr;
}
int rg64_zc_map_ram(uint32_t bytes){
    long page=sysconf(_SC_PAGESIZE);
    if(page!=4096||!bytes||bytes>RG64_ZC_SPAN||bytes%4096u)return -1;
    int fd=memfd_create("oot-rgds64-live",MFD_CLOEXEC|MFD_ALLOW_SEALING);
    if(fd<0)return -1;
    if(ftruncate(fd,RG64_ZC_FILE_BYTES)<0||
       fcntl(fd,F_ADD_SEALS,F_SEAL_SHRINK|F_SEAL_GROW|F_SEAL_SEAL)<0){close(fd);return -1;}
    void *m=mmap((void*)(uintptr_t)RG64_ZC_BASE,bytes,PROT_READ|PROT_WRITE,MAP_SHARED|MAP_FIXED_NOREPLACE,fd,0);
    if(m==MAP_FAILED||(uintptr_t)m!=RG64_ZC_BASE){
        if(m!=MAP_FAILED)munmap(m,bytes);
        close(fd);return -1;
    }
    return fd;
}
int rg64_zc_share_static(int fd,uint32_t addr,uint32_t bytes){
    struct stat st;
    if(fd<0||sysconf(_SC_PAGESIZE)!=4096||addr<RG64_ZC_BASE+(4u<<20)||
       addr>=RG64_ZC_BASE+RG64_ZC_SPAN||!bytes||bytes>RG64_ZC_BASE+RG64_ZC_SPAN-addr||
       (addr&4095u)||(bytes&4095u)||fstat(fd,&st)||st.st_size!=RG64_ZC_FILE_BYTES)return 0;
    /* Verify that every page of the explicitly isolated section is
       presently readable/writable/private, with no execute permission. */
    FILE *f=fopen("/proc/self/maps","r");
    if(!f)return 0;
    char line[1024],perms[5];unsigned long long lo,hi;
    uint32_t cursor=addr,end=addr+bytes;
    while(cursor<end&&fgets(line,sizeof line,f)){
        if(sscanf(line,"%llx-%llx %4s",&lo,&hi,perms)!=3||hi<=cursor)continue;
        if(lo>cursor||strcmp(perms,"rw-p"))break;
        cursor=hi>end?end:(uint32_t)hi;
    }
    fclose(f);
    if(cursor!=end)return 0;
    off_t offset=(off_t)(addr-RG64_ZC_BASE);
    void *copy=mmap(NULL,bytes,PROT_READ|PROT_WRITE,MAP_SHARED,fd,offset);
    if(copy==MAP_FAILED)return 0;
    memcpy(copy,(const void*)(uintptr_t)addr,bytes);
    /* The source pages have been checked above. This is intentionally
       MAP_FIXED: the game ABI must retain every native guest address.
       Do not retry or continue if replacement fails. */
    void *mapped=mmap((void*)(uintptr_t)addr,bytes,PROT_READ|PROT_WRITE,MAP_SHARED|MAP_FIXED,fd,offset);
    int ok=mapped==(void*)(uintptr_t)addr;
    munmap(copy,bytes);
    return ok;
}
static int fail(rg64_zc *z,const char *why){
    if(z&&!__atomic_exchange_n(&z->failed,1,__ATOMIC_ACQ_REL))fprintf(stderr,"RGDS64 zero-copy: %s\n",why);
    return 0;
}
int rg64_zc_failed(rg64_zc *z){
    return !z||__atomic_load_n(&z->stopping,__ATOMIC_ACQUIRE)||__atomic_load_n(&z->failed,__ATOMIC_ACQUIRE)||
        __atomic_load_n(&z->control->failed,__ATOMIC_ACQUIRE);
}
/* Discover stable mappings above actual guest RAM, excluding the bridge's
 * high-address alias. Copy only readable mappings, never unmapped holes. */
static int collect_maps(rg64_zc *z,int fd){
    struct stat st;if(fstat(fd,&st)<0)return 0;
    FILE *f=fopen("/proc/self/maps","r");if(!f)return 0;
    char line[1024],perms[5];unsigned long long lo,hi,off,ino;
    unsigned maj,min;
    uint32_t start=RG64_ZC_BASE+z->shared,cursor=start;
    while(fgets(line,sizeof line,f)){
        if(sscanf(line,"%llx-%llx %4s %llx %x:%x %llu",&lo,&hi,perms,&off,&maj,&min,&ino)!=7||
           perms[0]!='r'||hi<=start||lo>=z->end)continue;
        uint32_t a=lo<start?start:(uint32_t)lo,b=hi>z->end?z->end:(uint32_t)hi;
        if(a>=b||a<cursor||z->count==MAX_MAPS){fclose(f);return 0;}
        int shared=perms[3]=='s'&&ino==(unsigned long long)st.st_ino&&
            maj==major(st.st_dev)&&min==minor(st.st_dev)&&
            off+(a-lo)==(uint64_t)(a-RG64_ZC_BASE);
        z->maps[z->count++]=(Range){a,b,perms[1]=='w',shared};
        if(shared)z->static_shared+=b-a;
        else{
            const uint8_t *src=(const uint8_t*)(uintptr_t)a;
            memcpy(z->mirror+(a-RG64_ZC_BASE),src,b-a);
            if(perms[1]=='w')memcpy(z->baseline+(a-start),z->mirror+(a-RG64_ZC_BASE),b-a);
            z->static_copied+=b-a;
        }
        cursor=b;
    }
    int ok=!ferror(f);fclose(f);return ok;
}
static int mapped(rg64_zc *z,uint32_t addr,uint32_t bytes,int write){
    if(!valid(addr,bytes,z->end))return 0;
    uint32_t cursor=addr,finish=addr+bytes,shared_end=RG64_ZC_BASE+z->shared;
    if(cursor<shared_end)cursor=shared_end;
    for(unsigned i=0;i<z->count&&cursor<finish;i++){
        Range r=z->maps[i];if(r.hi<=cursor)continue;
        if(r.lo>cursor||(write&&!r.writable))return 0;
        cursor=r.hi;
    }
    return cursor>=finish;
}
static void refresh_static(rg64_zc *z){
    uint64_t started=z->profile?rg64_now_ns():0;
    uint32_t start=RG64_ZC_BASE+z->shared;
    /* Compare against the last CPU image, not the mirror: the GPU worker
       may have synchronized a static render target into that mirror. */
    for(unsigned i=0;i<z->count;i++){
        Range r=z->maps[i];if(!r.writable||r.shared)continue;
        for(uint32_t p=r.lo;p<r.hi;){
            uint32_t n=r.hi-p;if(n>4096)n=4096;
            const uint8_t *src=(const uint8_t*)(uintptr_t)p;uint8_t *old=z->baseline+(p-start);
            z->static_scanned+=n;
            if(memcmp(src,old,n)){
                /* One source snapshot: baseline and mirror must contain
                   identical bytes even if another game thread subsequently
                   changes a static page. This does not replace guest
                   ownership barriers for actively written resources. */
                memcpy(old,src,n);memcpy(z->mirror+(p-RG64_ZC_BASE),old,n);
                z->static_copied+=n;z->static_changed_pages++;
            }
            p+=n;
        }
    }
    if(z->profile)rg64_timing_add(&z->refresh_time,started);
}
static int receive(rg64_zc *z,rg64_zc_reply *r,int timeout){
    struct pollfd p={.fd=z->sock,.events=POLLIN};int rc;
    do{rc=poll(&p,1,timeout);}while(rc<0&&errno==EINTR);
    if(rc<=0||!(p.revents&POLLIN))return fail(z,"worker timeout or disconnect");
    ssize_t n;do{n=recv(z->sock,r,sizeof *r,MSG_TRUNC);}while(n<0&&errno==EINTR);
    if(n!=(ssize_t)sizeof *r||r->magic!=RG64_ZC_MAGIC||r->version!=RG64_ZC_VERSION)return fail(z,"invalid reply");
    return 1;
}
static int request(rg64_zc *z,uint32_t op,uint32_t addr,uint32_t bytes,uint32_t x,uint32_t y,rg64_zc_reply *r){
    /* lock is held by caller; no renderer calls from VI while game lock held. */
    if(rg64_zc_failed(z)||z->sequence==UINT32_MAX)return fail(z,"worker unavailable");
    uint64_t started=z->profile?rg64_now_ns():0;
    rg64_zc_request q={RG64_ZC_MAGIC,RG64_ZC_VERSION,++z->sequence,op,addr,bytes,x,y};
    ssize_t n;do{n=send(z->sock,&q,sizeof q,MSG_NOSIGNAL);}while(n<0&&errno==EINTR);
    if(n!=(ssize_t)sizeof q||!receive(z,r,10000))return fail(z,"request failed");
    if(r->sequence!=q.sequence||r->op!=op||r->status!=RG64_ZC_OK||r->count>RG64_ZC_MAX_COLORS){
        fprintf(stderr,"RGDS64 zero-copy: op=%u seq=%u status=%u\n",op,q.sequence,r->status);
        return fail(z,"worker rejected request");
    }
    if(z->profile)rg64_timing_add(&z->request_time,started);
    return 1;
}
void rg64_zc_stop(rg64_zc *z){
    if(!z||__atomic_exchange_n(&z->stopping,1,__ATOMIC_ACQ_REL))return;
    if(z->control&&z->control!=MAP_FAILED)__atomic_store_n(&z->control->stop,1,__ATOMIC_RELEASE);
    if(z->sock>=0)shutdown(z->sock,SHUT_RDWR);
    if(z->child>0){
        pid_t rc=0;int status;const struct timespec delay={0,20000000};
        for(int i=0;i<100;i++){
            rc=waitpid(z->child,&status,WNOHANG);
            if(rc==z->child||(rc<0&&errno==ECHILD))break;
            if(i==49)kill(z->child,SIGTERM);
            nanosleep(&delay,NULL);
        }
        if(rc==0||(rc<0&&errno==EINTR)){
            kill(z->child,SIGKILL);do{rc=waitpid(z->child,&status,0);}while(rc<0&&errno==EINTR);
        }
    }
    z->child=0;
}
void rg64_zc_close(rg64_zc *z){
    if(!z)return;
    rg64_zc_stop(z);
    if(z->sock>=0)close(z->sock);
    if(z->mirror&&z->mirror!=MAP_FAILED)munmap(z->mirror,RG64_ZC_FILE_BYTES);
    free(z->baseline);pthread_mutex_destroy(&z->lock);free(z);
}
rg64_zc *rg64_zc_open(const char *worker,int fd,uint32_t shared,uint32_t end,int window){
    struct stat st;
    if(!worker||worker[0]!='/'||fd<0||!shared||shared>RG64_ZC_SPAN||shared%4096u||
       end<RG64_ZC_BASE+shared||end>RG64_ZC_BASE+RG64_ZC_SPAN||
       fstat(fd,&st)<0||st.st_size!=RG64_ZC_FILE_BYTES)return NULL;
    rg64_zc *z=calloc(1,sizeof *z);if(!z)return NULL;
    z->sock=-1;z->shared=shared;z->end=end;
    z->profile=getenv("RG64_ZC_PROFILE")&&strcmp(getenv("RG64_ZC_PROFILE"),"0");
    if(pthread_mutex_init(&z->lock,NULL)){free(z);return NULL;}
    int sv[2]={-1,-1};
    z->mirror=mmap(NULL,RG64_ZC_FILE_BYTES,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
    if(z->mirror==MAP_FAILED)goto bad;
    /* Reject an alias accidentally allocated over the static guest range. */
    uint64_t alias=(uintptr_t)z->mirror;
    if(alias<end&&alias+RG64_ZC_FILE_BYTES>RG64_ZC_BASE)goto bad;
    z->control=(rg64_zc_control*)(z->mirror+RG64_ZC_SPAN);
    memset(z->control,0,sizeof *z->control);
    z->control->magic=RG64_ZC_MAGIC;z->control->version=RG64_ZC_VERSION;
    z->control->shared_bytes=shared;z->control->end=end;
    size_t static_len=end-(RG64_ZC_BASE+shared);
    z->baseline=calloc(static_len?static_len:1,1);
    if(!z->baseline||!collect_maps(z,fd)||socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,sv)<0)goto bad;
    if(fd==RG64_ZC_SOCK_FD||fd==RG64_ZC_MEM_FD||sv[1]==RG64_ZC_SOCK_FD||sv[1]==RG64_ZC_MEM_FD)goto bad;
    posix_spawn_file_actions_t fa;int rc=posix_spawn_file_actions_init(&fa);
    if(rc)goto bad;
    rc=posix_spawn_file_actions_adddup2(&fa,sv[1],RG64_ZC_SOCK_FD);
    if(!rc)rc=posix_spawn_file_actions_adddup2(&fa,fd,RG64_ZC_MEM_FD);
    char sock_arg[16],mem_arg[16];
    snprintf(sock_arg,sizeof sock_arg,"%d",RG64_ZC_SOCK_FD);
    snprintf(mem_arg,sizeof mem_arg,"%d",RG64_ZC_MEM_FD);
    char *const argv[]={(char*)worker,"--serve",sock_arg,mem_arg,window?"--window":"--headless",NULL};
    if(!rc)rc=posix_spawn(&z->child,worker,&fa,NULL,argv,environ);
    posix_spawn_file_actions_destroy(&fa);
    if(rc){z->child=0;errno=rc;goto bad;}
    close(sv[1]);sv[1]=-1;z->sock=sv[0];sv[0]=-1;
    rg64_zc_reply r;
    if(!receive(z,&r,15000)||r.sequence||r.op!=RG64_ZC_HELLO||r.status||r.count)goto bad;
    fprintf(stderr,"RGDS64 zero-copy: ready shared=%u static_shared=%llu static_initial_copy=%llu window=%d\n",
        shared,(unsigned long long)z->static_shared,(unsigned long long)z->static_copied,window);return z;
bad:
    if(sv[0]>=0)close(sv[0]);if(sv[1]>=0)close(sv[1]);
    rg64_zc_close(z);return NULL;
}
void rg64_zc_ui(rg64_zc *z,uint32_t state){
    if(z&&!rg64_zc_failed(z)&&(state&RG64_ZC_UI_MODE_MASK)<=2&&!(state&~RG64_ZC_UI_MASK))
        __atomic_store_n(&z->control->ui_state,state,__ATOMIC_RELEASE);
}
int rg64_zc_task(rg64_zc *z,uint32_t dl,rg64_zc_reply *r){
    return rg64_zc_task_fi(z,dl,0,NULL,NULL,r);
}
int rg64_zc_task_fi(rg64_zc *z,uint32_t dl,unsigned mode,const rg64_fi_packet *p1,
                    const rg64_fi_packet *p2,rg64_zc_reply *r){
    if(!z||!r||dl&7u||!mapped(z,dl,8,0))return fail(z,"invalid display list");
    uint64_t started=z->profile?rg64_now_ns():0;
    pthread_mutex_lock(&z->lock);if(!rg64_zc_failed(z))refresh_static(z);
    unsigned mask=(p1?1u:0u)|(p2?2u:0u);
    /* Invalid optional data is a canonical-only frame, not a dead bridge. */
    if(!((mode==1&&(mask==1||mask==2))||(mode==2&&mask==3))||
       (p1&&(!rg64_fi_validate(p1)||p1->dl!=dl||p1->end!=z->end||p1->step!=1))||
       (p2&&(!rg64_fi_validate(p2)||p2->dl!=dl||p2->end!=z->end||p2->step!=2)))mask=mode=0;
    if(!rg64_zc_failed(z)){
        if(mask&1u)memcpy(z->mirror+RG64_ZC_FI_OFFSET,p1,sizeof *p1);
        if(mask&2u)memcpy(z->mirror+RG64_ZC_FI_OFFSET+RG64_ZC_FI_STRIDE,p2,sizeof *p2);
    }
    int ok=request(z,RG64_ZC_TASK,dl,0,mode,mask,r)&&r->count==0;
    if(ok)__atomic_store_n(&z->completed_tasks,r->tasks,__ATOMIC_RELEASE);
    __atomic_store_n(&z->control->static_copied_kib,(uint32_t)(z->static_copied/1024),__ATOMIC_RELAXED);
    __atomic_store_n(&z->control->static_scanned_kib,(uint32_t)(z->static_scanned/1024),__ATOMIC_RELAXED);
    __atomic_store_n(&z->control->static_shared_kib,(uint32_t)(z->static_shared/1024),__ATOMIC_RELAXED);
    if(z->profile)rg64_timing_add(&z->task_time,started);
    if(!ok)fail(z,"task failed");pthread_mutex_unlock(&z->lock);return ok;
}
int rg64_zc_sync_color(rg64_zc *z,uint32_t addr,uint32_t bytes){
    if(!z||!mapped(z,addr,bytes,0))return fail(z,"invalid color sync range");
    pthread_mutex_lock(&z->lock);rg64_zc_reply r;
    int ok=request(z,RG64_ZC_SYNC_COLOR,addr,bytes,0,0,&r);
    uint32_t shared_end=RG64_ZC_BASE+z->shared;
    for(uint32_t i=0;ok&&i<r.count;i++){
        uint32_t a=r.colors[i],b=a+RG64_ZC_COLOR_BYTES;
        if(!mapped(z,a,RG64_ZC_COLOR_BYTES,1)||a>=addr+bytes||b<=addr)ok=0;
    }
    /* Shared RAM is already coherent. Copy back only the static suffix of
       an explicitly requested color buffer (never entire game memory). */
    for(uint32_t i=0;ok&&i<r.count;i++){
        uint32_t a=r.colors[i],b=a+RG64_ZC_COLOR_BYTES;
        if(a<shared_end)a=shared_end;
        for(unsigned j=0;j<z->count&&a<b;j++){
            Range m=z->maps[j];
            if(m.hi<=a||m.lo>=b)continue;
            uint32_t lo=m.lo>a?m.lo:a,hi=m.hi<b?m.hi:b;
            if(!m.shared){
                const uint8_t *src=z->mirror+(lo-RG64_ZC_BASE);
                memcpy((void*)(uintptr_t)lo,src,hi-lo);
                memcpy(z->baseline+(lo-shared_end),src,hi-lo);z->static_copied+=hi-lo;
            }
        }
    }
    if(!ok)fail(z,"color sync failed");pthread_mutex_unlock(&z->lock);return ok;
}
int rg64_zc_invalidate(rg64_zc *z,uint32_t addr,uint32_t bytes){
    if(!z||!mapped(z,addr,bytes,1))return fail(z,"invalid CPU write range");
    pthread_mutex_lock(&z->lock);if(!rg64_zc_failed(z))refresh_static(z);rg64_zc_reply r;
    int ok=request(z,RG64_ZC_INVALIDATE,addr,bytes,0,0,&r);
    pthread_mutex_unlock(&z->lock);return ok;
}
int rg64_zc_depth(rg64_zc *z,uint32_t addr,int x,int y,uint32_t *word){
    if(!z||!word||x<0||y<0||x>=320||y>=240||!mapped(z,addr,RG64_ZC_COLOR_BYTES,0))return 0;
    pthread_mutex_lock(&z->lock);rg64_zc_reply r;
    int ok=request(z,RG64_ZC_DEPTH,addr,0,(uint32_t)x,(uint32_t)y,&r)&&r.value<=65535u;
    if(ok)*word=r.value;else fail(z,"depth query failed");
    pthread_mutex_unlock(&z->lock);return ok;
}
int rg64_zc_depth_many(rg64_zc *z,uint32_t addr,const int xy[][2],unsigned count,uint32_t *words){
    if(!z||!xy||!words||!count||count>RG64_ZC_DEPTH_MAX||!mapped(z,addr,RG64_ZC_COLOR_BYTES,0))return 0;
    for(unsigned i=0;i<count;i++)if(xy[i][0]<0||xy[i][0]>=320||xy[i][1]<0||xy[i][1]>=240)return 0;
    pthread_mutex_lock(&z->lock);rg64_zc_reply r;
    for(unsigned i=0;i<count;i++){
        __atomic_store_n(&z->control->depth_xy[i][0],(uint32_t)xy[i][0],__ATOMIC_RELEASE);
        __atomic_store_n(&z->control->depth_xy[i][1],(uint32_t)xy[i][1],__ATOMIC_RELEASE);
    }
    int ok=request(z,RG64_ZC_DEPTH_MANY,addr,count,0,0,&r)&&r.value==count;
    if(ok)for(unsigned i=0;i<count;i++){
        words[i]=__atomic_load_n(&z->control->depth_words[i],__ATOMIC_ACQUIRE);
        if(words[i]>65535u)ok=0;
    }
    if(!ok)fail(z,"depth batch failed");
    pthread_mutex_unlock(&z->lock);return ok;
}
void rg64_zc_vi(rg64_zc *z,uint32_t addr){
    if(!z||rg64_zc_failed(z))return;
    /* Exactly one producer. A seq_cst fence between odd sequence and the
       address store prevents the consumer from accepting a torn update. */
    __atomic_add_fetch(&z->control->vi_seq,1,__ATOMIC_SEQ_CST);
    __atomic_store_n(&z->control->vi_addr,addr,__ATOMIC_SEQ_CST);
    __atomic_store_n(&z->control->vi_task,__atomic_load_n(&z->completed_tasks,__ATOMIC_ACQUIRE),__ATOMIC_SEQ_CST);
    __atomic_add_fetch(&z->control->vi_seq,1,__ATOMIC_SEQ_CST);
}
int rg64_zc_present(rg64_zc *z,uint32_t addr){
    if(!z||(addr&&!mapped(z,addr,RG64_ZC_COLOR_BYTES,0)))return fail(z,"invalid VI target");
    pthread_mutex_lock(&z->lock);rg64_zc_reply r;
    int ok=request(z,RG64_ZC_PRESENT,addr,0,0,0,&r);pthread_mutex_unlock(&z->lock);return ok;
}
int rg64_zc_stats(rg64_zc *z,rg64_zc_reply *r,uint64_t *copied){
    if(!z||!r||!copied)return 0;
    pthread_mutex_lock(&z->lock);
    int ok=request(z,RG64_ZC_STATS,0,0,0,0,r);*copied=z->static_copied;
    if(z->profile){
        fprintf(stderr,"[zc-static] shared_static_bytes=%llu scanned_bytes=%llu copied_bytes=%llu changed_pages=%llu\n",
            (unsigned long long)z->static_shared,(unsigned long long)z->static_scanned,
            (unsigned long long)z->static_copied,(unsigned long long)z->static_changed_pages);
        rg64_timing_log("client","refresh",&z->refresh_time);
        rg64_timing_log("client","task_roundtrip",&z->task_time);
        rg64_timing_log("client","ipc_all_ops",&z->request_time);
    }
    pthread_mutex_unlock(&z->lock);return ok;
}
