#define _GNU_SOURCE
#include "rgds_memory.h"
#include <sys/mman.h>
#include <unistd.h>
#include <stdio.h>
#include <errno.h>
#include <string.h>
#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif

void *rgds_memory_map(uintptr_t address,size_t bytes){
    long page=sysconf(_SC_PAGESIZE);
    if(!address||!bytes||bytes>UINTPTR_MAX-address||page<=0||
       address%(uintptr_t)page||bytes%(size_t)page){errno=EINVAL;return NULL;}
    void *p=mmap((void*)address,bytes,PROT_READ|PROT_WRITE,
                 MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0);
    if(p==MAP_FAILED)return NULL;
    if(p!=(void*)address){munmap(p,bytes);errno=EEXIST;return NULL;}
    return p;
}
int rgds_memory_snapshot(RgdsMemory *m,uintptr_t start,uintptr_t end){
    if(!m||start>=end)return 0;
    RgdsMemory result={0};
    FILE *f=fopen("/proc/self/maps","r");
    if(!f)return 0;
    char line[8192],perms[5];
    int ok=1;
    while(fgets(line,sizeof line,f)){
        unsigned long long lo,hi;
        if(!strchr(line,'\n')&&!feof(f)){ok=0;break;}
        if(sscanf(line,"%llx-%llx %4s",&lo,&hi,perms)!=3||lo>=hi||hi>UINTPTR_MAX){ok=0;break;}
        if(hi<=start||lo>=end||perms[0]!='r')continue;
        uintptr_t a=lo<start?start:(uintptr_t)lo,b=hi>end?end:(uintptr_t)hi;
        unsigned access=RGDS_MEM_READ|(perms[1]=='w'?RGDS_MEM_WRITE:0);
        RgdsRegion *prev=result.count?&result.ranges[result.count-1]:NULL;
        if(prev&&a<prev->end){ok=0;break;}
        if(prev&&a==prev->end&&prev->access==access){prev->end=b;continue;}
        if(result.count>=RGDS_MEM_REGIONS){ok=0;break;}
        result.ranges[result.count++]=(RgdsRegion){a,b,access};
    }
    if(ferror(f))ok=0;
    fclose(f);
    if(!ok||!result.count)return 0;
    *m=result;return 1;
}
int rgds_memory_contains(const RgdsMemory *m,uintptr_t addr,size_t bytes,unsigned access){
    if(!m||!bytes||bytes>UINTPTR_MAX-addr||!access||(access&~3u)||
       m->count>RGDS_MEM_REGIONS)return 0;
    uintptr_t end=addr+bytes;
    for(size_t i=0;i<m->count;i++){
        const RgdsRegion *r=&m->ranges[i];
        if(addr>=r->end)continue;
        if(addr<r->start||(r->access&access)!=access)return 0;
        if(end<=r->end)return 1;
        addr=r->end;
    }
    return 0;
}
