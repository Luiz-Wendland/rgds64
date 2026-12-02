#ifndef RGDS_TEX_INDEX_H
#define RGDS_TEX_INDEX_H
#include <stdint.h>
/* Stable slot IDs; zero is the null chain link. Exact key+size equality.
 * No allocation or tombstones. LRU stays external. */
enum { RGDS_TEX_SLOTS=128, RGDS_TEX_BUCKETS=256 };
typedef struct {uint64_t key;unsigned w,h;uint16_t next;unsigned char used;} RgdsTexEntry;
typedef struct {uint16_t head[RGDS_TEX_BUCKETS];RgdsTexEntry entry[RGDS_TEX_SLOTS];} RgdsTexIndex;
static inline unsigned rgds_tex_bucket(uint64_t key,unsigned w,unsigned h){
    uint64_t x=key^((uint64_t)w<<32)^h;
    x^=x>>33;x*=UINT64_C(0xff51afd7ed558ccd);x^=x>>33;
    return (unsigned)x&(RGDS_TEX_BUCKETS-1);
}
static inline int rgds_tex_find(const RgdsTexIndex *t,uint64_t key,unsigned w,unsigned h,unsigned *steps){
    unsigned b=rgds_tex_bucket(key,w,h);
    for(unsigned link=t->head[b];link;link=t->entry[link-1].next){
        const RgdsTexEntry *e=&t->entry[link-1];
        if(steps)(*steps)++;
        if(e->key==key&&e->w==w&&e->h==h)return (int)link-1;
    }
    return -1;
}
static inline void rgds_tex_remove(RgdsTexIndex *t,unsigned slot){
    if(slot>=RGDS_TEX_SLOTS||!t->entry[slot].used)return;
    RgdsTexEntry *e=&t->entry[slot];
    unsigned b=rgds_tex_bucket(e->key,e->w,e->h);
    uint16_t *link=&t->head[b];
    while(*link&&*link!=slot+1)link=&t->entry[*link-1].next;
    if(*link)*link=e->next;
    *e=(RgdsTexEntry){0};
}
static inline void rgds_tex_set(RgdsTexIndex *t,unsigned slot,uint64_t key,unsigned w,unsigned h){
    if(slot>=RGDS_TEX_SLOTS)return;
    rgds_tex_remove(t,slot);
    unsigned b=rgds_tex_bucket(key,w,h);
    t->entry[slot]=(RgdsTexEntry){key,w,h,t->head[b],1};
    t->head[b]=(uint16_t)(slot+1);
}
#endif
