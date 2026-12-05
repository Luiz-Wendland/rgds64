#define _POSIX_C_SOURCE 200809L
#include "rgds_firstboot.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static bool track;
static size_t allocations, allocated;
void* __real_malloc(size_t n);
void* __wrap_malloc(size_t n) {
    if (track) { ++allocations; allocated+=n; }
    return __real_malloc(n);
}
static void write_file(const char* path,const void* p,size_t n) {
    FILE* f=fopen(path,"wb"); assert(f);
    assert(fwrite(p,1,n,f)==n); assert(!fclose(f));
}
static void patch_byte(const char* path,off_t offset,uint8_t value) {
    int fd=open(path,O_WRONLY); assert(fd>=0);
    assert(pwrite(fd,&value,1,offset)==1); assert(!close(fd));
}
static void old_version(const char* path) {
    FILE* f=fopen(path,"r+b"); assert(f);
    uint8_t h[216]; assert(fread(h,1,sizeof(h),f)==sizeof(h));
    h[8]=1; h[9]=h[10]=h[11]=0;
    rgds_firstboot_sha256(h,184,h+184);
    rewind(f); assert(fwrite(h,1,sizeof(h),f)==sizeof(h)); assert(!fclose(f));
}
static rgds_firstboot_manifest_t manifest(void) {
    rgds_firstboot_manifest_t m={.title_id="fixture",.donor_id="donor-v1",
        .reconstructor_version=7,.check_sha256=true};
    rgds_firstboot_sha256("ROM",3,m.expected_rom_sha256);
    rgds_firstboot_sha256("rules",5,m.rules_digest);
    return m;
}
static const uint8_t data[]={1,2,3,4,0,0xff,0x80};
static const uint8_t newer[]={4,3,2,1,0,0xff,0x80};
static void load_check(const char* path,const rgds_firstboot_manifest_t* m,
    const uint8_t* expected,const uint8_t* bytes,size_t size) {
    uint8_t* p=NULL,sha[32],known[32]; size_t n=0;
    rgds_firstboot_cache_status_t cs=RGDS_FB_CACHE_NONE; int e=-1;
    allocations=allocated=0; track=true;
    rgds_status_t st=rgds_firstboot_load_cache(path,m,expected,&p,&n,sha,&cs,&e);
    track=false;
    assert(st==RGDS_OK && cs==RGDS_FB_CACHE_HIT && !e && n==size && p);
    assert(allocations==1 && allocated==size);
    assert(!memcmp(p,bytes,n));
    rgds_firstboot_sha256(bytes,size,known); assert(!memcmp(sha,known,32));
    free(p);
}
static void reject(const char* path,const rgds_firstboot_manifest_t* m,const uint8_t* expected,
    rgds_status_t code,rgds_firstboot_cache_status_t status) {
    uint8_t* p=(void*)1; size_t n=123; rgds_firstboot_cache_status_t cs=RGDS_FB_CACHE_HIT;
    assert(rgds_firstboot_load_cache(path,m,expected,&p,&n,NULL,&cs,NULL)==code);
    assert(!p && !n && cs==status);
}
int main(int argc,char** argv) {
    rgds_firstboot_manifest_t m=manifest();
    if (argc==3) {
        if (!strcmp(argv[1],"write")) {
            assert(rgds_firstboot_publish_cache(argv[2],&m,m.expected_rom_sha256,data,sizeof(data),RGDS_FB_FAULT_NONE,NULL)==RGDS_OK);
        } else {
            assert(!strcmp(argv[1],"read")); load_check(argv[2],&m,NULL,data,sizeof(data));
        }
        return 0;
    }
    assert(argc==1);
    char dir[]="/tmp/rgds-cache-test-XXXXXX"; assert(mkdtemp(dir));
    char path[256],fifo[256],link[256];
    snprintf(path,sizeof(path),"%s/cache",dir);
    snprintf(fifo,sizeof(fifo),"%s/fifo",dir);
    snprintf(link,sizeof(link),"%s/link",dir);
    uint8_t digest[32];
    rgds_firstboot_sha256("abc",3,digest);
    const uint8_t abc[32]={0xba,0x78,0x16,0xbf,0x8f,0x01,0xcf,0xea,0x41,0x41,0x40,0xde,0x5d,0xae,0x22,0x23,0xb0,0x03,0x61,0xa3,0x96,0x17,0x7a,0x9c,0xb4,0x10,0xff,0x61,0xf2,0x00,0x15,0xad};
    assert(!memcmp(digest,abc,32));
    reject(path,&m,NULL,RGDS_ERR_BAD_STATE,RGDS_FB_CACHE_NONE);
    assert(rgds_firstboot_publish_cache(path,&m,m.expected_rom_sha256,data,sizeof(data),RGDS_FB_FAULT_NONE,NULL)==RGDS_OK);
    load_check(path,&m,NULL,data,sizeof(data));
    rgds_firstboot_manifest_t unpinned=m; unpinned.check_sha256=false;
    reject(path,&unpinned,NULL,RGDS_ERR_ABI_MISMATCH,RGDS_FB_CACHE_INVALIDATED_ROM);
    load_check(path,&unpinned,m.expected_rom_sha256,data,sizeof(data));
    reject(path,&m,digest,RGDS_ERR_ABI_MISMATCH,RGDS_FB_CACHE_INVALIDATED_ROM);
    assert(rgds_firstboot_publish_cache(path,&m,digest,newer,sizeof(newer),RGDS_FB_FAULT_NONE,NULL)==RGDS_ERR_ABI_MISMATCH);
    load_check(path,&m,NULL,data,sizeof(data));
    rgds_firstboot_manifest_t different=m; ++different.reconstructor_version;
    reject(path,&different,NULL,RGDS_ERR_ABI_MISMATCH,RGDS_FB_CACHE_INVALIDATED_VERSION);
    different=m; different.rules_digest[0]^=1;
    reject(path,&different,NULL,RGDS_ERR_ABI_MISMATCH,RGDS_FB_CACHE_INVALIDATED_RULES);
    different=m; different.expected_rom_sha256[0]^=1;
    reject(path,&different,NULL,RGDS_ERR_ABI_MISMATCH,RGDS_FB_CACHE_INVALIDATED_ROM);
    for (int f=RGDS_FB_FAULT_SHORT_WRITE;f<=RGDS_FB_FAULT_INTERRUPTED;++f) {
        int e=0;
        assert(rgds_firstboot_publish_cache(path,&m,m.expected_rom_sha256,data,sizeof(data),RGDS_FB_FAULT_NONE,NULL)==RGDS_OK);
        assert(rgds_firstboot_publish_cache(path,&m,m.expected_rom_sha256,newer,sizeof(newer),(rgds_firstboot_fault_point_t)f,&e)==RGDS_ERR_SUBSYSTEM_FAIL && e);
        load_check(path,&m,NULL,f==RGDS_FB_FAULT_DIR_FSYNC?newer:data,sizeof(data));
    }
    old_version(path); reject(path,&m,NULL,RGDS_ERR_ABI_MISMATCH,RGDS_FB_CACHE_INVALIDATED_VERSION);
    assert(rgds_firstboot_publish_cache(path,&m,m.expected_rom_sha256,data,sizeof(data),RGDS_FB_FAULT_NONE,NULL)==RGDS_OK);
    patch_byte(path,216,0x99); reject(path,&m,NULL,RGDS_ERR_ABI_MISMATCH,RGDS_FB_CACHE_INVALIDATED_CORRUPT);
    write_file(path,data,sizeof(data)); reject(path,&m,NULL,RGDS_ERR_ABI_MISMATCH,RGDS_FB_CACHE_INVALIDATED_CORRUPT);
    assert(!truncate(path,(off_t)RGDS_FIRSTBOOT_MAX_CACHE_SIZE+217));
    reject(path,&m,NULL,RGDS_ERR_ABI_MISMATCH,RGDS_FB_CACHE_INVALIDATED_CORRUPT);
    assert(!mkfifo(fifo,0600)); alarm(3);
    reject(fifo,&m,NULL,RGDS_ERR_ABI_MISMATCH,RGDS_FB_CACHE_INVALIDATED_CORRUPT); alarm(0);
    assert(!symlink(path,link)); reject(link,&m,NULL,RGDS_ERR_SUBSYSTEM_FAIL,RGDS_FB_CACHE_NONE);
    assert(!unlink(link) && !unlink(fifo) && !unlink(path) && !rmdir(dir));
    puts("PASS: firstboot cache identity, single allocation, fault injection, version, size, special files");
    return 0;
}
