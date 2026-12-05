#include "rgds_rom_wire.h"
#include <string.h>

/* Reuse the two-pass bounded Yaz0 algorithm in conversion/rules/
 * wire.yaz0-bounded@1.json (P1). Internal helpers avoid a duplicate global
 * PortYaz0_DecodeBounded symbol when the converted donor is also linked.
 * YAR framing: MM donor f0b6e138, tools/extract_yars.py (7f6b3363).
 * DMA SYMS semantics: same donor, tools/buildtools/dmadata.py (06b9ae75). */
static uint32_t be32(const uint8_t* p) {
    return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3];
}
static bool span(const void* p, size_t n) {
    return n == 0 || (p != NULL && n-1 <= UINTPTR_MAX-(uintptr_t)p);
}
static bool overlap(const void* a, size_t an, const void* b, size_t bn) {
    if (!an || !bn) return false;
    uintptr_t x = (uintptr_t)a, y = (uintptr_t)b;
    return x <= y ? y-x < an : x-y < bn;
}
static bool yaz_pass(const uint8_t* src, size_t n, uint8_t* dst, size_t size) {
    size_t in=16, out=0;
    while (out<size) {
        if (in>=n) return false;
        unsigned flags=src[in++];
        for (unsigned bit=0; bit<8 && out<size; ++bit) {
            if (flags & (0x80u>>bit)) {
                if (in>=n) return false;
                if (dst) dst[out]=src[in];
                ++in; ++out;
            } else {
                if (n-in<2) return false;
                unsigned a=src[in++], b=src[in++];
                size_t dist=1u+((a&15u)<<8)+b, len=a>>4;
                if (len==0) {
                    if (in>=n) return false;
                    len=(size_t)src[in++]+18u;
                } else len+=2u;
                if (dist>out || len>size-out) return false;
                if (dst) {
                    for (size_t i=0; i<len; ++i) {
                        dst[out]=dst[out-dist];
                        ++out;
                    }
                } else out+=len;
            }
        }
    }
    return true;
}
static rgds_status_t yaz_size(const uint8_t* src, size_t n, size_t* result) {
    if (n<16 || !span(src,n) || n>RGDS_ROM_WIRE_LIMIT || be32(src)!=UINT32_C(0x59617a30))
        return RGDS_ERR_INVALID_ARG;
    size_t len=be32(src+4);
    if (len>RGDS_ROM_WIRE_LIMIT) return RGDS_ERR_RESOURCE_LIMIT;
    if (!yaz_pass(src,n,NULL,len)) return RGDS_ERR_INVALID_ARG;
    *result=len;
    return RGDS_OK;
}
static rgds_status_t destination(const void* src, size_t n, void* dst, size_t cap, size_t len) {
    if (!dst) return cap==0 ? RGDS_OK : RGDS_ERR_INVALID_ARG;
    if (len>cap) return RGDS_ERR_RESOURCE_LIMIT;
    if (!span(dst,len) || overlap(src,n,dst,len)) return RGDS_ERR_INVALID_ARG;
    return RGDS_OK;
}
rgds_status_t rgds_rom_yaz0(const void* input, size_t size, void* output,
    size_t capacity, size_t* written) {
    size_t len=0;
    rgds_status_t st=yaz_size(input,size,&len);
    if (st!=RGDS_OK) return st;
    st=destination(input,size,output,capacity,len);
    if (st!=RGDS_OK) return st;
    if (output && !yaz_pass(input,size,output,len)) return RGDS_ERR_INVALID_ARG;
    if (written) *written=len;
    return RGDS_OK;
}
static rgds_status_t dma_validate(const rgds_rom_dma_entry_t* e, size_t rom_size) {
    if (e->vrom_end<e->vrom_start) return RGDS_ERR_INVALID_ARG;
    bool syms=e->prom_start==UINT32_MAX && e->prom_end==UINT32_MAX;
    if (!syms && (e->prom_start==UINT32_MAX || e->prom_end==UINT32_MAX)) return RGDS_ERR_INVALID_ARG;
    bool compressed=!syms && e->prom_end!=0;
    if (e->syms!=syms || e->compressed!=compressed) return RGDS_ERR_INVALID_ARG;
    if (syms) return RGDS_OK;
    uint32_t len=e->vrom_end-e->vrom_start;
    if (len>RGDS_ROM_WIRE_LIMIT) return RGDS_ERR_RESOURCE_LIMIT;
    if (compressed) return e->prom_start<e->prom_end && e->prom_end<=rom_size ? RGDS_OK : RGDS_ERR_INVALID_ARG;
    return e->prom_start<=rom_size && len<=rom_size-e->prom_start ? RGDS_OK : RGDS_ERR_INVALID_ARG;
}
static rgds_rom_dma_entry_t dma_entry(const uint8_t* p) {
    rgds_rom_dma_entry_t e={0};
    e.vrom_start=be32(p); e.vrom_end=be32(p+4); e.prom_start=be32(p+8); e.prom_end=be32(p+12);
    e.syms=e.prom_start==UINT32_MAX && e.prom_end==UINT32_MAX;
    e.compressed=!e.syms && e.prom_end!=0;
    return e;
}
rgds_status_t rgds_rom_dma_parse(const void* rom, size_t size, size_t table_offset,
    rgds_rom_dma_entry_t* entries, size_t capacity, size_t* count) {
    const uint8_t* p=rom;
    if (!span(rom,size) || size>RGDS_ROM_WIRE_LIMIT || table_offset%4 || table_offset>size || size-table_offset<16)
        return RGDS_ERR_INVALID_ARG;
    size_t n=0, off=table_offset;
    for (;;) {
        if (size-off<16) return RGDS_ERR_INVALID_ARG;
        rgds_rom_dma_entry_t e=dma_entry(p+off);
        if (!e.vrom_start && !e.vrom_end && !e.prom_start && !e.prom_end) break;
        if (n==RGDS_ROM_DMA_LIMIT) return RGDS_ERR_RESOURCE_LIMIT;
        rgds_status_t st=dma_validate(&e,size);
        if (st!=RGDS_OK) return st;
        ++n; off+=16;
    }
    if (!n) return RGDS_ERR_INVALID_ARG;
    if (!entries && capacity) return RGDS_ERR_INVALID_ARG;
    if (entries) {
        if (n>capacity) return RGDS_ERR_RESOURCE_LIMIT;
        if (!span(entries,n*sizeof(*entries)) || overlap(rom,size,entries,n*sizeof(*entries))) return RGDS_ERR_INVALID_ARG;
        for (size_t i=0;i<n;++i) entries[i]=dma_entry(p+table_offset+i*16);
    }
    if (count) *count=n;
    return RGDS_OK;
}
rgds_status_t rgds_rom_dma_extract(const void* rom, size_t size,
    const rgds_rom_dma_entry_t* entry, void* output, size_t capacity, size_t* written) {
    if (!entry || !span(rom,size) || size>RGDS_ROM_WIRE_LIMIT) return RGDS_ERR_INVALID_ARG;
    rgds_rom_dma_entry_t e=*entry;
    rgds_status_t st=dma_validate(&e,size);
    if (st!=RGDS_OK) return st;
    if (e.syms) return RGDS_ERR_UNIMPLEMENTED;
    size_t len=e.vrom_end-e.vrom_start;
    st=destination(rom,size,output,capacity,len);
    if (st!=RGDS_OK) return st;
    if (e.compressed) {
        const uint8_t* src=(const uint8_t*)rom+e.prom_start;
        size_t n=e.prom_end-e.prom_start, actual=0;
        st=yaz_size(src,n,&actual);
        if (st!=RGDS_OK) return st;
        if (actual!=len) return RGDS_ERR_INVALID_ARG;
        if (output && !yaz_pass(src,n,output,len)) return RGDS_ERR_INVALID_ARG;
    } else if (output && len) memcpy(output,(const uint8_t*)rom+e.prom_start,len);
    if (written) *written=len;
    return RGDS_OK;
}
rgds_status_t rgds_rom_yar(const void* input, size_t size, void* output,
    size_t capacity, size_t* written, size_t* blocks) {
    const uint8_t* p=input;
    if (size<4 || size>RGDS_ROM_WIRE_LIMIT || !span(input,size)) return RGDS_ERR_INVALID_ARG;
    size_t base=be32(p), total=0, prev=0, count=0;
    if (base) {
        if (base<8 || base>size || base%4) return RGDS_ERR_INVALID_ARG;
        for (size_t i=4;i<base;i+=4) {
            size_t end=be32(p+i), len=0;
            if (end<=prev || end>size-base) return RGDS_ERR_INVALID_ARG;
            rgds_status_t st=yaz_size(p+base+prev,end-prev,&len);
            if (st!=RGDS_OK) return st;
            if (len>RGDS_ROM_WIRE_LIMIT-total) return RGDS_ERR_RESOURCE_LIMIT;
            total+=len; prev=end; ++count;
        }
    }
    rgds_status_t st=destination(input,size,output,capacity,total);
    if (st!=RGDS_OK) return st;
    if (output && base) {
        size_t off=0; prev=0;
        for (size_t i=4;i<base;i+=4) {
            size_t end=be32(p+i), len=be32(p+base+prev+4);
            if (!yaz_pass(p+base+prev,end-prev,(uint8_t*)output+off,len)) return RGDS_ERR_INVALID_ARG;
            off+=len; prev=end;
        }
    }
    if (written) *written=total;
    if (blocks) *blocks=count;
    return RGDS_OK;
}
