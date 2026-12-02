#ifndef RGDS_TEXTURE_INDEX_H
#define RGDS_TEXTURE_INDEX_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifndef RGDS_TEXTURE_SLOTS
#define RGDS_TEXTURE_SLOTS 512
#endif
#define RGDS_TEXTURE_BUCKETS (RGDS_TEXTURE_SLOTS*2)
typedef struct {
    uintptr_t addr,palette;
    uint64_t palette_version;
    uint32_t bytes,pitch,format,size;
} RgdsTextureKey;
typedef struct {
    RgdsTextureKey key;
    unsigned next; /* index+1, zero is end */
} RgdsTextureEntry;
typedef struct {
    unsigned bucket[RGDS_TEXTURE_BUCKETS], used, cursor;
    RgdsTextureEntry entry[RGDS_TEXTURE_SLOTS];
} RgdsTextureIndex;
static inline bool rgds_texture_equal(RgdsTextureKey a,RgdsTextureKey b){
    return a.addr==b.addr&&a.palette==b.palette&&a.palette_version==b.palette_version&&
        a.bytes==b.bytes&&a.pitch==b.pitch&&a.format==b.format&&a.size==b.size;
}
static inline unsigned rgds_texture_hash(RgdsTextureKey k){
    uint64_t h=(uint64_t)k.addr^((uint64_t)k.palette<<1)^k.palette_version;
    h^=((uint64_t)k.bytes<<32)|k.pitch;h^=((uint64_t)k.format<<8)|k.size;
    h^=h>>33;h*=UINT64_C(0xff51afd7ed558ccd);h^=h>>33;
    return (unsigned)(h%RGDS_TEXTURE_BUCKETS);
}
static inline int rgds_texture_find(const RgdsTextureIndex *c,RgdsTextureKey key){
    for(unsigned n=c->bucket[rgds_texture_hash(key)];n;n=c->entry[n-1].next)
        if(rgds_texture_equal(c->entry[n-1].key,key))return (int)n-1;
    return -1;
}
/* Called only after queued triangles referencing the old texture were
 * submitted. Never replace the other currently bound tile. Stable GPU
 * texture names stay owned by their slots; no wholesale invalidation. */
static inline unsigned rgds_texture_get(RgdsTextureIndex *c,RgdsTextureKey key,
    int protect,bool *hit){
    int existing=rgds_texture_find(c,key);
    if(existing>=0){*hit=true;return (unsigned)existing;}
    *hit=false;
    unsigned slot;
    if(c->used<RGDS_TEXTURE_SLOTS)slot=c->used++;
    else{
        slot=c->cursor;
        if((int)slot==protect)slot=(slot+1)%RGDS_TEXTURE_SLOTS;
        c->cursor=(slot+1)%RGDS_TEXTURE_SLOTS;
        unsigned *link=&c->bucket[rgds_texture_hash(c->entry[slot].key)];
        while(*link&&*link!=slot+1)link=&c->entry[*link-1].next;
        if(*link)*link=c->entry[slot].next;
    }
    unsigned h=rgds_texture_hash(key);
    c->entry[slot]=(RgdsTextureEntry){key,c->bucket[h]};
    c->bucket[h]=slot+1;
    return slot;
}
#endif
