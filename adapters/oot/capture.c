#define _GNU_SOURCE
#include "capture.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>

#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif
static uint32_t read32(const uint8_t *p){
    return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);
}
int oot_capture_read(const char *path,oot_capture *out){
    if(!path||!out)return 0;
    memset(out,0,sizeof *out);
    FILE *f=fopen(path,"rb");
    if(!f){perror("open capture");return 0;}
    uint8_t header[24],seen[OOT_CAPTURE_SPAN/OOT_CAPTURE_PAGE]={0},address[4];
    int ok=0;
    if(fread(header,1,sizeof header,f)!=sizeof header||memcmp(header,"OOTCAP1",8))goto done;
    out->dl=read32(header+8);out->end=read32(header+12);out->count=read32(header+20);
    if(out->dl<OOT_CAPTURE_BASE||out->dl>=out->end||(out->dl&7)||
       out->end<=OOT_CAPTURE_BASE||out->end>OOT_CAPTURE_BASE+OOT_CAPTURE_SPAN||
       !out->count||out->count>OOT_CAPTURE_SPAN/OOT_CAPTURE_PAGE||
       read32(header+16)!=sizeof out->state||
       fread(&out->state,1,sizeof out->state,f)!=sizeof out->state)goto done;
    out->pages=calloc(out->count,sizeof *out->pages);
    if(!out->pages)goto done;
    for(uint32_t i=0;i<out->count;++i){
        if(fread(address,1,sizeof address,f)!=sizeof address)goto done;
        uint32_t a=read32(address);
        if(a<OOT_CAPTURE_BASE||a>OOT_CAPTURE_BASE+OOT_CAPTURE_SPAN-OOT_CAPTURE_PAGE||
           (a&(OOT_CAPTURE_PAGE-1u))||seen[(a-OOT_CAPTURE_BASE)/OOT_CAPTURE_PAGE])goto done;
        if(fread(out->pages[i].bytes,1,OOT_CAPTURE_PAGE,f)!=OOT_CAPTURE_PAGE)goto done;
        seen[(a-OOT_CAPTURE_BASE)/OOT_CAPTURE_PAGE]=1;
        out->pages[i].address=a;
    }
    ok=seen[(out->dl-OOT_CAPTURE_BASE)/OOT_CAPTURE_PAGE]&&fgetc(f)==EOF&&!ferror(f);
done:
    fclose(f);
    if(!ok){fprintf(stderr,"invalid capture header/state/pages\n");oot_capture_free(out);}
    return ok;
}
void oot_capture_free(oot_capture *c){
    if(c){free(c->pages);memset(c,0,sizeof *c);}
}
void *oot_capture_map(void){
    void *memory=mmap((void *)(uintptr_t)OOT_CAPTURE_BASE,OOT_CAPTURE_SPAN,
                      PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0);
    if(memory==MAP_FAILED||(uintptr_t)memory!=OOT_CAPTURE_BASE){
        if(memory!=MAP_FAILED)munmap(memory,OOT_CAPTURE_SPAN);
        fprintf(stderr,"cannot map capture memory\n");return NULL;
    }
    return memory;
}
void oot_capture_unmap(void *memory){
    if(memory)munmap(memory,OOT_CAPTURE_SPAN);
}
int oot_capture_restore(void *memory,const oot_capture *c){
    if((uintptr_t)memory!=OOT_CAPTURE_BASE||!c||!c->pages)return 0;
    /* This is our private anonymous map, never game-process memory.
     * DONTNEED discards old pages without writing the full 16 MiB first. */
    if(madvise(memory,OOT_CAPTURE_SPAN,MADV_DONTNEED)!=0)
        memset(memory,0,OOT_CAPTURE_SPAN);
    for(uint32_t i=0;i<c->count;++i)
        memcpy((void *)(uintptr_t)c->pages[i].address,c->pages[i].bytes,OOT_CAPTURE_PAGE);
    return 1;
}

static int write32(FILE *f,uint32_t v){
    uint8_t b[4]={(uint8_t)v,(uint8_t)(v>>8),(uint8_t)(v>>16),(uint8_t)(v>>24)};
    return fwrite(b,1,4,f)==4;
}
/* One deliberately opt-in diagnostic snapshot; not part of the normal
 * zero-copy render path. The caller must own the mapped guest range. */
int oot_capture_snapshot_at(int dirfd,const void *memory,uint32_t dl,uint32_t end,const GxCapState *state){
    if(!memory||!state||end<=OOT_CAPTURE_BASE||end>OOT_CAPTURE_BASE+OOT_CAPTURE_SPAN||
       dl<OOT_CAPTURE_BASE||dl>end-8||(dl&7u))return 0;
    uint32_t count=(end-OOT_CAPTURE_BASE+OOT_CAPTURE_PAGE-1u)/OOT_CAPTURE_PAGE;
    int fd=openat(dirfd,"frame.cap",O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC,0600);
    if(fd<0)return 0;
    FILE *f=fdopen(fd,"wb");
    if(!f){close(fd);unlinkat(dirfd,"frame.cap",0);return 0;}
    int ok=fwrite("OOTCAP1",1,8,f)==8&&write32(f,dl)&&write32(f,end)&&
        write32(f,sizeof *state)&&write32(f,count)&&fwrite(state,1,sizeof *state,f)==sizeof *state;
    for(uint32_t i=0;ok&&i<count;i++){
        size_t off=(size_t)i*OOT_CAPTURE_PAGE;
        uint8_t page[OOT_CAPTURE_PAGE]={0};
        size_t bytes=end-OOT_CAPTURE_BASE-off;
        if(bytes>sizeof page)bytes=sizeof page;
        memcpy(page,(const uint8_t*)memory+off,bytes);
        ok=write32(f,OOT_CAPTURE_BASE+(uint32_t)off)&&fwrite(page,1,sizeof page,f)==sizeof page;
    }
    if(fclose(f)!=0)ok=0;
    if(!ok)unlinkat(dirfd,"frame.cap",0);
    return ok;
}
