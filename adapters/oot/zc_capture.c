#define _GNU_SOURCE
#include "zc_capture.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
/* Explicit opt-in. The directory is local/private, not a symlink.
   A regular empty "request" file triggers a pair on the next nonblack
   present. At most eight pairs per run, and 4 MiB pixels per image. */
void zc_capture_init_env(ZcCapture *c,const char *dir_env,const char *at_env){
    c->fd=-1;const char *dir=getenv(dir_env);
    if(!dir||!*dir)return;
    if(mkdir(dir,0700)&&errno!=EEXIST)goto bad;
    c->fd=open(dir,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
    if(c->fd<0)goto bad;
    struct stat st;
    if(fstat(c->fd,&st)||st.st_uid!=geteuid()||(st.st_mode&0077))goto bad;
    const char *p=getenv(at_env);
    while(p&&*p){
        if(c->count==8)goto bad;
        char *end;unsigned long n=strtoul(p,&end,10);
        if(end==p||!n||n>0xfffffffful||(*end&&*end!=','))goto bad;
        c->at[c->count++]=(unsigned)n;p=*end?end+1:end;
    }
    fprintf(stderr,"[zc-capture] enabled max_pairs=8 scheduled=%u trigger=request\n",c->count);
    return;
bad:
    fprintf(stderr,"[zc-capture] invalid/private directory or schedule; disabled\n");
    zc_capture_close(c);
}
void zc_capture_init(ZcCapture *c){
    zc_capture_init_env(c,"RG64_ZC_CAPTURE_DIR","RG64_ZC_CAPTURE_AT");
}
void zc_capture_close(ZcCapture *c){
    if(c->fd>=0)close(c->fd);
    c->fd=-1;
}
int zc_capture_wanted(ZcCapture *c,unsigned present,uint64_t now){
    if(c->fd<0||c->done>=8)return 0;
    int wanted=0;
    for(unsigned i=0;i<c->count;i++)if(c->at[i]==present){wanted=1;c->at[i]=0;}
    if(now>=c->poll_ns){
        c->poll_ns=now+250000000ull;
        struct stat st;
        if(!fstatat(c->fd,"request",&st,AT_SYMLINK_NOFOLLOW)&&S_ISREG(st.st_mode)&&
           st.st_size==0&&!unlinkat(c->fd,"request",0))wanted=1;
    }
    return wanted;
}
static int ppm(ZcCapture *c,const char *name,const unsigned char *rgba,int w,int h){
    int fd=openat(c->fd,name,O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC,0600);
    if(fd<0)return 0;
    FILE *f=fdopen(fd,"wb");
    if(!f){close(fd);unlinkat(c->fd,name,0);return 0;}
    unsigned char *line=malloc((size_t)w*3);
    int ok=line&&fprintf(f,"P6\n%d %d\n255\n",w,h)>0;
    for(int y=h-1;ok&&y>=0;y--){
        for(int x=0;x<w;x++)memcpy(line+3*x,rgba+4*((size_t)y*w+x),3);
        ok=fwrite(line,3,(size_t)w,f)==(size_t)w;
    }
    free(line);if(fclose(f))ok=0;
    if(!ok)unlinkat(c->fd,name,0);
    return ok;
}
void zc_capture_pair(ZcCapture *c,rg64 *r,uint32_t color,int width,int height,
                     unsigned present,unsigned tasks,uint64_t generation,uint64_t now){
    if(c->fd<0||!color||c->done>=8||width<=0||height<=0||
       (size_t)width>4194304u/4/(size_t)height)return;
    c->done++;
    unsigned char *source=malloc(320u*240u*4u),*top=malloc((size_t)width*height*4u);
    char a[128],b[128];int ok=0;
    snprintf(a,sizeof a,"p%u-t%u-%llu-gpu.ppm",present,tasks,(unsigned long long)now);
    snprintf(b,sizeof b,"p%u-t%u-%llu-top.ppm",present,tasks,(unsigned long long)now);
    if(source&&top&&rg64_read_color_rgba(r,color,source,320u*240u*4u)){
        c->reads++;
        if(rg64_read_region_rgba(r,0,0,width,height,top,(size_t)width*height*4u)){
            c->reads++;
            ok=ppm(c,a,source,320,240)&&ppm(c,b,top,width,height);
        }
    }
    free(source);free(top);
    fprintf(stderr,"[zc-capture] ns=%llu presents=%u tasks=%u gen=%llu ok=%d diagnostic_reads=%llu source=%s top=%s\n",
        (unsigned long long)now,present,tasks,(unsigned long long)generation,ok,
        (unsigned long long)c->reads,a,b);
}
