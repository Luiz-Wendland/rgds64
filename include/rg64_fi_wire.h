#ifndef RG64_FI_WIRE_H
#define RG64_FI_WIRE_H
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <math.h>
#include <float.h>

/* Private replay sidecar, not the live IPC protocol. Fixed-width guest
 * addresses and IEEE binary32, no native pointers, same ARMHF/LP64 ABI.
 * Match with the capture from the SAME task; address alone is not identity.
 * Trusted local captures only, never upload ROM-derived data. */
#define RG64_FI_MAGIC UINT32_C(0x31494652)
#define RG64_FI_VERSION 1u
#define RG64_FI_BASE UINT32_C(0x80000000)
#define RG64_FI_SPAN (16u<<20)
#define RG64_FI_MTX_MAX 12288u
#define RG64_FI_SKIN_MAX 256u
#define RG64_FI_TILE_MAX 2048u
#define RG64_FI_CMD_MAX 512u
#define RG64_FI_VTX_BYTES (16384u*16u)
typedef struct { uint32_t addr;float matrix[16]; } rg64_fi_matrix;
typedef struct { uint32_t addr,bytes,offset; } rg64_fi_skin;
typedef struct { uint32_t addr,w0,w1; } rg64_fi_tile;
typedef struct { uint32_t addr,words[4]; } rg64_fi_command;
typedef struct {
    uint32_t magic,version,dl,end,step,matrices,skins,tiles,commands,vertex_bytes;
    rg64_fi_matrix matrix[RG64_FI_MTX_MAX];
    rg64_fi_skin skin[RG64_FI_SKIN_MAX];
    rg64_fi_tile tile[RG64_FI_TILE_MAX];
    rg64_fi_command command[RG64_FI_CMD_MAX];
    uint8_t vertices[RG64_FI_VTX_BYTES];
} rg64_fi_packet;
_Static_assert(sizeof(float)==4 && FLT_RADIX==2 && FLT_MANT_DIG==24,"binary32");
_Static_assert(sizeof(rg64_fi_matrix)==68 && sizeof(rg64_fi_skin)==12 &&
               sizeof(rg64_fi_tile)==12 && sizeof(rg64_fi_command)==20,"FI record ABI");
_Static_assert(sizeof(rg64_fi_packet)==1135656u,"FI packet ABI");
#if !defined(__BYTE_ORDER__) || __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error "FI replay format requires little-endian host"
#endif
static inline int rg64_fi_range(uint32_t addr,uint32_t bytes,uint32_t end){
    return bytes&&addr>=RG64_FI_BASE&&addr<end&&bytes<=end-addr;
}
static inline int rg64_fi_validate(const rg64_fi_packet *p){
    if(!p||p->magic!=RG64_FI_MAGIC||p->version!=RG64_FI_VERSION||
       p->end<=RG64_FI_BASE||p->end>RG64_FI_BASE+RG64_FI_SPAN||
       !rg64_fi_range(p->dl,8,p->end)||(p->dl&7u)||
       (p->step!=1&&p->step!=2)||p->matrices>RG64_FI_MTX_MAX||
       p->skins>RG64_FI_SKIN_MAX||p->tiles>RG64_FI_TILE_MAX||
       p->commands>RG64_FI_CMD_MAX||p->vertex_bytes>RG64_FI_VTX_BYTES||
       (p->vertex_bytes&15u))return 0;
    for(uint32_t i=0;i<p->matrices;i++){
        const rg64_fi_matrix *m=&p->matrix[i];
        if(!rg64_fi_range(m->addr,64,p->end)||(m->addr&7u)||
           (i&&p->matrix[i-1].addr>=m->addr))return 0;
        for(unsigned j=0;j<16;j++)if(!isfinite(m->matrix[j]))return 0;
    }
    for(uint32_t i=0;i<p->skins;i++){
        const rg64_fi_skin *s=&p->skin[i];
        if(!rg64_fi_range(s->addr,s->bytes,p->end)||(s->addr&7u)||
           (s->bytes&15u)||(s->offset&15u)||s->offset>p->vertex_bytes||
           s->bytes>p->vertex_bytes-s->offset||
           (i&&p->skin[i-1].addr+p->skin[i-1].bytes>s->addr))return 0;
    }
    for(uint32_t i=0;i<p->tiles;i++)
        if(!rg64_fi_range(p->tile[i].addr,8,p->end)||(p->tile[i].addr&7u)||
           (p->tile[i].w0>>24)!=0xf2u||(i&&p->tile[i-1].addr>=p->tile[i].addr))return 0;
    for(uint32_t i=0;i<p->commands;i++){
        const rg64_fi_command *c=&p->command[i];uint32_t op=c->words[0]>>24;
        if(!rg64_fi_range(c->addr,op==0xe4u||op==0xe5u?24u:8u,p->end)||(c->addr&7u)||
           (i&&p->command[i-1].addr>=c->addr)||
           (op!=0xe4u&&op!=0xe5u&&op!=0xfau&&op!=0xf6u&&op!=0xedu))return 0;
    }
    return 1;
}
/* Records are sorted by their first uint32_t address. */
static inline const void *rg64_fi_find(const void *records,size_t stride,uint32_t n,uint32_t addr){
    const uint8_t *base=records;uint32_t lo=0,hi=n;
    while(lo<hi){
        uint32_t mid=lo+(hi-lo)/2,key;memcpy(&key,base+(size_t)mid*stride,4);
        if(key<addr)lo=mid+1;else if(key>addr)hi=mid;
        else return base+(size_t)mid*stride;
    }
    return NULL;
}
static inline const float *rg64_fi_mtx(const rg64_fi_packet *p,uint32_t addr){
    const rg64_fi_matrix *m=rg64_fi_find(p->matrix,sizeof p->matrix[0],p->matrices,addr);
    return m?m->matrix:NULL;
}
static inline const void *rg64_fi_vtx(const rg64_fi_packet *p,uint32_t addr,uint32_t bytes){
    if(!bytes)return NULL;
    uint32_t lo=0,hi=p->skins;
    while(lo<hi){
        uint32_t mid=lo+(hi-lo)/2;const rg64_fi_skin *s=&p->skin[mid];
        if(addr<s->addr)hi=mid;
        else if(addr-s->addr>=s->bytes)lo=mid+1;
        else {uint32_t off=addr-s->addr;return bytes<=s->bytes-off?p->vertices+s->offset+off:NULL;}
    }
    return NULL;
}
static inline const rg64_fi_tile *rg64_fi_scroll(const rg64_fi_packet *p,uint32_t addr){
    return rg64_fi_find(p->tile,sizeof p->tile[0],p->tiles,addr);
}
static inline const uint32_t *rg64_fi_cmd(const rg64_fi_packet *p,uint32_t addr){
    const rg64_fi_command *c=rg64_fi_find(p->command,sizeof p->command[0],p->commands,addr);
    return c?c->words:NULL;
}
#endif
