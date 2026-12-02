#define _GNU_SOURCE
#include "rgds_memory.h"
#include <assert.h>
#include <stdio.h>
#include <sys/mman.h>
#include <unistd.h>
int main(void){
    const size_t page=(size_t)sysconf(_SC_PAGESIZE);
    void *p=mmap(NULL,page*4,PROT_NONE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
    assert(p!=MAP_FAILED);
    uintptr_t base=(uintptr_t)p;
    assert(!mprotect(p,page,PROT_READ|PROT_WRITE));
    assert(!mprotect((void*)(base+page),page,PROT_READ));
    assert(!mprotect((void*)(base+page*3),page,PROT_READ|PROT_WRITE));
    *(volatile unsigned char*)p=42;
    assert(!rgds_memory_map(base,page)&&*(volatile unsigned char*)p==42);
    RgdsMemory m;
    assert(rgds_memory_snapshot(&m,base,base+page*4));
    assert(rgds_memory_contains(&m,base,page*2,RGDS_MEM_READ));
    assert(!rgds_memory_contains(&m,base,page*2,RGDS_MEM_WRITE));
    assert(!rgds_memory_contains(&m,base+page*2,1,RGDS_MEM_READ));
    assert(!rgds_memory_contains(&m,base+page*2-1,2,RGDS_MEM_READ));
    assert(!rgds_memory_contains(&m,UINTPTR_MAX-2,8,RGDS_MEM_READ));
    assert(rgds_memory_contains(&m,base+page*3,page,3));
    assert(!rgds_memory_contains(&m,base,0,1));
    assert(!munmap(p,page*4));
    assert(rgds_memory_map(base,page)==p);
    assert(*(volatile unsigned char*)p==0);
    assert(!munmap(p,page));
    puts("Native memory: private mapping, read-only ranges, holes and overflow passed");
}
