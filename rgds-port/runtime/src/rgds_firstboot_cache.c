#define _POSIX_C_SOURCE 200809L
#include "rgds_firstboot.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* Same 216-byte wire framing as v1. Version 2 is a mandatory cache
 * invalidation boundary for the corrected reconstruction semantics. */
enum { H_SIZE=216, H_VERSION=8, H_RECON=12, H_TITLE=16, H_DONOR=48,
       H_ROM=80, H_RULES=112, H_LENGTH=144, H_PAYLOAD_SHA=152, H_HEADER_SHA=184 };
static uint64_t read_le(const uint8_t* p, unsigned n) {
    uint64_t v=0;
    for (unsigned i=0;i<n;++i) v |= (uint64_t)p[i] << (8u*i);
    return v;
}
static void write_le(uint8_t* p, uint64_t v, unsigned n) {
    for (unsigned i=0;i<n;++i) p[i]=(uint8_t)(v>>(8u*i));
}
static bool valid_digest(const uint8_t* p) {
    if (!p) return false;
    for (size_t i=0;i<32;++i) if (p[i]) return true;
    return false;
}
static bool id_field(uint8_t* dst, const char* id) {
    if (!id) return false;
    size_t n=strnlen(id,RGDS_FIRSTBOOT_ID_MAX);
    if (!n || n>=RGDS_FIRSTBOOT_ID_MAX) return false;
    memset(dst,0,RGDS_FIRSTBOOT_ID_MAX);
    memcpy(dst,id,n);
    return true;
}
static bool manifest_ids(const rgds_firstboot_manifest_t* m, uint8_t* title, uint8_t* donor) {
    return m && m->reconstructor_version && id_field(title,m->title_id) && id_field(donor,m->donor_id);
}
static rgds_status_t io_error(int* out_errno,int e) {
    if (out_errno) *out_errno=e;
    return RGDS_ERR_SUBSYSTEM_FAIL;
}
/* Read exactly the requested extent. A short file is malformed, not a
 * successful partial read. Actual I/O errors remain distinguishable. */
static rgds_status_t read_exact(int fd, uint8_t* p, size_t n, int* out_errno) {
    while (n) {
        ssize_t r=read(fd,p,n);
        if (r<0 && errno==EINTR) continue;
        if (r<0) return io_error(out_errno,errno);
        if (!r) return RGDS_ERR_ABI_MISMATCH;
        p+=r; n-=(size_t)r;
    }
    return RGDS_OK;
}
static rgds_status_t write_exact(int fd,const uint8_t* p,size_t n,rgds_firstboot_fault_point_t fault,int* out_errno) {
    if (fault==RGDS_FB_FAULT_DISK_FULL) return io_error(out_errno,ENOSPC);
    if (fault==RGDS_FB_FAULT_INTERRUPTED) return io_error(out_errno,EINTR);
    while (n) {
        size_t chunk=fault==RGDS_FB_FAULT_SHORT_WRITE && n>16 ? 16 : n;
        ssize_t r=write(fd,p,chunk);
        if (r<0 && errno==EINTR) continue;
        if (r<0) return io_error(out_errno,errno);
        if (!r || fault==RGDS_FB_FAULT_SHORT_WRITE) return io_error(out_errno,EIO);
        p+=r; n-=(size_t)r;
    }
    return RGDS_OK;
}
rgds_status_t rgds_firstboot_publish_cache(const char* path,const rgds_firstboot_manifest_t* m,
    const uint8_t rom[32],const uint8_t* payload,size_t n,rgds_firstboot_fault_point_t fault,int* out_errno) {
    if (out_errno) *out_errno=0;
    uint8_t h[H_SIZE]={0};
    if (!path || !*path || !payload || !n || n>RGDS_FIRSTBOOT_MAX_CACHE_SIZE ||
        !manifest_ids(m,h+H_TITLE,h+H_DONOR) || !valid_digest(rom) ||
        fault<RGDS_FB_FAULT_NONE || fault>RGDS_FB_FAULT_INTERRUPTED) return RGDS_ERR_INVALID_ARG;
    if (m->check_sha256 && memcmp(rom,m->expected_rom_sha256,32)) return RGDS_ERR_ABI_MISMATCH;
    memcpy(h,RGDS_FIRSTBOOT_CACHE_MAGIC,8);
    write_le(h+H_VERSION,RGDS_FIRSTBOOT_CACHE_FORMAT_VERSION,4);
    write_le(h+H_RECON,m->reconstructor_version,4);
    memcpy(h+H_ROM,rom,32); memcpy(h+H_RULES,m->rules_digest,32);
    write_le(h+H_LENGTH,n,8);
    rgds_firstboot_sha256(payload,n,h+H_PAYLOAD_SHA);
    rgds_firstboot_sha256(h,H_HEADER_SHA,h+H_HEADER_SHA);
    const char* slash=strrchr(path,'/');
    if (slash && !slash[1]) return RGDS_ERR_INVALID_ARG;
    size_t len=strlen(path), dn=slash?(size_t)(slash-path):1;
    if (len>SIZE_MAX-16) return RGDS_ERR_INVALID_ARG;
    char* tmp=malloc(len+16),*dir=malloc(dn+2);
    if (!tmp || !dir) { free(tmp); free(dir); return RGDS_ERR_OOM; }
    if (!slash) strcpy(dir,".");
    else if (!dn) strcpy(dir,"/");
    else { memcpy(dir,path,dn); dir[dn]='\0'; }
    snprintf(tmp,len+16,"%s.tmp.XXXXXX",path);
    int dfd=open(dir,O_RDONLY|O_DIRECTORY|O_CLOEXEC);
    rgds_status_t st=RGDS_OK;
    if (dfd<0) { st=io_error(out_errno,errno); goto done; }
    int fd=mkstemp(tmp);
    if (fd<0) { st=io_error(out_errno,errno); goto close_dir; }
    if (fcntl(fd,F_SETFD,FD_CLOEXEC)<0) st=io_error(out_errno,errno);
    if (st==RGDS_OK) st=write_exact(fd,h,sizeof(h),RGDS_FB_FAULT_NONE,out_errno);
    if (st==RGDS_OK) st=write_exact(fd,payload,n,fault,out_errno);
    if (st==RGDS_OK) {
        if (fault==RGDS_FB_FAULT_FSYNC) st=io_error(out_errno,EIO);
        else if (fsync(fd)<0) st=io_error(out_errno,errno);
    }
    if (close(fd)<0 && st==RGDS_OK) st=io_error(out_errno,errno);
    if (st==RGDS_OK) {
        if (fault==RGDS_FB_FAULT_RENAME) st=io_error(out_errno,EIO);
        else if (rename(tmp,path)<0) st=io_error(out_errno,errno);
    }
    if (st!=RGDS_OK) (void)unlink(tmp);
    else if (fault==RGDS_FB_FAULT_DIR_FSYNC) st=io_error(out_errno,EIO);
    else if (fsync(dfd)<0) st=io_error(out_errno,errno);
close_dir:
    close(dfd);
done:
    free(tmp); free(dir);
    return st;
}
rgds_status_t rgds_firstboot_load_cache(const char* path,const rgds_firstboot_manifest_t* m,
    const uint8_t* expected,uint8_t** payload,size_t* n,uint8_t digest[32],
    rgds_firstboot_cache_status_t* status,int* out_errno) {
    if (out_errno) *out_errno=0;
    if (status) *status=RGDS_FB_CACHE_NONE;
    if (payload) *payload=NULL;
    if (n) *n=0;
    uint8_t title[32],donor[32],h[H_SIZE],sha[32];
    if (!path || !*path || !payload || !n || !manifest_ids(m,title,donor)) return RGDS_ERR_INVALID_ARG;
    /* No ROM is permitted on subsequent boots only with a pinned identity. */
    if (!expected && m->check_sha256) expected=m->expected_rom_sha256;
    if (!valid_digest(expected) || (m->check_sha256 && memcmp(expected,m->expected_rom_sha256,32))) {
        if (status) *status=RGDS_FB_CACHE_INVALIDATED_ROM;
        return RGDS_ERR_ABI_MISMATCH;
    }
    int fd=open(path,O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
    if (fd<0) {
        int e=errno;
        if (e==ENOENT) { if (out_errno) *out_errno=e; return RGDS_ERR_BAD_STATE; }
        return io_error(out_errno,e);
    }
    rgds_status_t st=RGDS_ERR_ABI_MISMATCH;
    rgds_firstboot_cache_status_t cs=RGDS_FB_CACHE_INVALIDATED_CORRUPT;
    uint8_t* p=NULL;
    struct stat sb;
    if (fstat(fd,&sb)<0) { st=io_error(out_errno,errno); goto done; }
    if (!S_ISREG(sb.st_mode) || sb.st_size<=H_SIZE ||
        (uint64_t)sb.st_size>H_SIZE+(uint64_t)RGDS_FIRSTBOOT_MAX_CACHE_SIZE) goto done;
    st=read_exact(fd,h,sizeof(h),out_errno);
    if (st!=RGDS_OK) goto done;
    st=RGDS_ERR_ABI_MISMATCH;
    rgds_firstboot_sha256(h,H_HEADER_SHA,sha);
    if (memcmp(sha,h+H_HEADER_SHA,32) || memcmp(h,RGDS_FIRSTBOOT_CACHE_MAGIC,8)) goto done;
    if (read_le(h+H_VERSION,4)!=RGDS_FIRSTBOOT_CACHE_FORMAT_VERSION ||
        read_le(h+H_RECON,4)!=m->reconstructor_version) {
        cs=RGDS_FB_CACHE_INVALIDATED_VERSION; goto done;
    }
    if (memcmp(h+H_TITLE,title,32) || memcmp(h+H_DONOR,donor,32) || memcmp(h+H_RULES,m->rules_digest,32)) {
        cs=RGDS_FB_CACHE_INVALIDATED_RULES; goto done;
    }
    if (memcmp(h+H_ROM,expected,32)) { cs=RGDS_FB_CACHE_INVALIDATED_ROM; goto done; }
    uint64_t len=read_le(h+H_LENGTH,8);
    if (!len || len>RGDS_FIRSTBOOT_MAX_CACHE_SIZE || len!=(uint64_t)sb.st_size-H_SIZE) goto done;
    /* Header and identity are verified before the only payload allocation. */
    p=malloc((size_t)len);
    if (!p) { st=RGDS_ERR_OOM; goto done; }
    st=read_exact(fd,p,(size_t)len,out_errno);
    if (st!=RGDS_OK) goto done;
    uint8_t tail; ssize_t r;
    do { r=read(fd,&tail,1); } while (r<0 && errno==EINTR);
    if (r<0) { st=io_error(out_errno,errno); goto done; }
    st=RGDS_ERR_ABI_MISMATCH;
    if (r) goto done;
    rgds_firstboot_sha256(p,(size_t)len,sha);
    if (memcmp(sha,h+H_PAYLOAD_SHA,32)) goto done;
    *payload=p; p=NULL; *n=(size_t)len;
    if (digest) memcpy(digest,sha,32);
    st=RGDS_OK; cs=RGDS_FB_CACHE_HIT;
done:
    free(p); close(fd);
    if (status && (st==RGDS_OK || st==RGDS_ERR_ABI_MISMATCH)) *status=cs;
    return st;
}
