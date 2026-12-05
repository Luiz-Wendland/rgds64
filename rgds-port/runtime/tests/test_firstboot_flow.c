#define _POSIX_C_SOURCE 200809L
#include "rgds_firstboot.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* This fixture exercises the actual flow, not a substitute cache or ROM parser.
 * Its builder is deliberately synthetic; no title provider is certified here. */
typedef struct fixture_s { unsigned calls; bool oversized; } fixture_t;
static rgds_status_t build(void* opaque,const uint8_t* rom,size_t n,
    const rgds_rom_info_t* info,uint8_t** payload,size_t* size) {
    fixture_t* f=opaque; ++f->calls;
    assert(n==8192 && rom[0]==0x80 && rom[1]==0x37);
    assert(info->size==n);
    *payload=malloc(32); assert(*payload);
    memcpy(*payload,rom+4096,32);
    *size=f->oversized ? (size_t)RGDS_FIRSTBOOT_MAX_CACHE_SIZE+1 : 32;
    return RGDS_OK;
}
static void write_rom(const char* path,const void* bytes,size_t n) {
    FILE* f=fopen(path,"wb"); assert(f);
    assert(fwrite(bytes,1,n,f)==n && !fclose(f));
}
int main(void) {
    char dir[]="/tmp/rgds-flow-XXXXXX"; assert(mkdtemp(dir));
    char rom_path[256],cache_path[256];
    snprintf(rom_path,sizeof(rom_path),"%s/rom",dir);
    snprintf(cache_path,sizeof(cache_path),"%s/cache",dir);
    uint8_t rom[8192]={0x80,0x37,0x12,0x40};
    rom[0x3e]='E';
    for (size_t i=4096;i<sizeof(rom);++i) rom[i]=(uint8_t)(i*17);
    rgds_firstboot_manifest_t m={.title_id="fixture",.donor_id="donor-v1",
        .reconstructor_version=1,.expected_rom_size=sizeof(rom),.expected_region='E',.check_sha256=true};
    rgds_firstboot_sha256(rom,sizeof(rom),m.expected_rom_sha256);
    rgds_firstboot_sha256("rules",5,m.rules_digest);
    fixture_t f={0};
    rgds_firstboot_config_t cfg={.manifest=&m,.rom_path=rom_path,.cache_path=cache_path,.build_fn=build,.build_ctx=&f};
    rgds_firstboot_result_t result;
    assert(rgds_firstboot_run(&cfg,&result)==RGDS_ERR_BAD_STATE && f.calls==0);
    uint8_t v64[sizeof(rom)];
    for (size_t i=0;i<sizeof(rom);++i) v64[i]=rom[i^1u];
    write_rom(rom_path,v64,sizeof(v64));
    assert(rgds_firstboot_run(&cfg,&result)==RGDS_OK && f.calls==1 && !result.loaded_from_cache);
    assert(result.rom_info.format==RGDS_ROM_FORMAT_V64 && result.payload_size==32);
    assert(!memcmp(result.payload,rom+4096,32)); rgds_firstboot_result_free(&result);
    assert(rgds_firstboot_run(&cfg,&result)==RGDS_OK && f.calls==1 && result.loaded_from_cache);
    rgds_firstboot_result_free(&result);
    assert(!unlink(rom_path));
    assert(rgds_firstboot_run(&cfg,&result)==RGDS_OK && f.calls==1 && result.loaded_from_cache);
    assert(result.rom_info.format==RGDS_ROM_FORMAT_UNKNOWN && !memcmp(result.rom_info.sha256,m.expected_rom_sha256,32));
    rgds_firstboot_result_free(&result);
    cfg.rom_path=NULL; m.check_sha256=false;
    assert(rgds_firstboot_run(&cfg,&result)==RGDS_ERR_ABI_MISMATCH && f.calls==1);
    assert(result.cache_status==RGDS_FB_CACHE_INVALIDATED_ROM && !result.payload);
    m.check_sha256=true; cfg.rom_path=rom_path;
    assert(!mkfifo(rom_path,0600)); alarm(3);
    assert(rgds_firstboot_run(&cfg,&result)==RGDS_ERR_INVALID_ARG && f.calls==1); alarm(0);
    assert(!unlink(rom_path));
    rom[4096]^=1; write_rom(rom_path,rom,sizeof(rom));
    assert(rgds_firstboot_run(&cfg,&result)==RGDS_ERR_ABI_MISMATCH && f.calls==1);
    rom[4096]^=1; write_rom(rom_path,rom,sizeof(rom));
    ++m.reconstructor_version; f.oversized=true;
    assert(rgds_firstboot_run(&cfg,&result)==RGDS_ERR_RESOURCE_LIMIT && f.calls==2 && !result.payload);
    --m.reconstructor_version; f.oversized=false;
    assert(rgds_firstboot_run(&cfg,&result)==RGDS_OK && f.calls==2 && result.loaded_from_cache);
    rgds_firstboot_result_free(&result);
    assert(!unlink(cache_path) && !unlink(rom_path) && !rmdir(dir));
    puts("PASS: real firstboot flow, warm/offline boot, invalid ROM and oversized builder rejection");
    return 0;
}
