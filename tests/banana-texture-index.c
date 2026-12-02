#define RGDS_TEXTURE_SLOTS 8
#include "rgds_texture_index.h"
#include <assert.h>
#include <stdio.h>
static RgdsTextureKey key(unsigned v){return (RgdsTextureKey){.addr=v*32+1,.bytes=64,.pitch=8};}
int main(void){
    RgdsTextureIndex c={0};bool hit;
    unsigned keep=rgds_texture_get(&c,key(1),-1,&hit);assert(!hit);
    for(unsigned i=2;i<10000;i++){
        unsigned s=rgds_texture_get(&c,key(i),(int)keep,&hit);
        assert(!hit&&s!=keep&&rgds_texture_find(&c,key(i))==(int)s);
        assert(rgds_texture_get(&c,key(i),(int)keep,&hit)==s&&hit);
        assert(rgds_texture_find(&c,key(1))==(int)keep);
        unsigned visited=0;
        for(unsigned b=0;b<RGDS_TEXTURE_BUCKETS;b++){
            unsigned n=0;for(unsigned j=c.bucket[b];j;j=c.entry[j-1].next){
                assert(j<=RGDS_TEXTURE_SLOTS&&++n<=RGDS_TEXTURE_SLOTS);
                assert(rgds_texture_hash(c.entry[j-1].key)==b);
                visited++;
            }
        }
        assert(visited==c.used);
    }
    RgdsTextureKey k=key(1);k.pitch++;
    assert(rgds_texture_find(&c,k)==-1);
    k=key(1);k.palette_version=2;assert(rgds_texture_find(&c,k)==-1);
    k=key(1);k.bytes++;assert(rgds_texture_find(&c,k)==-1);
    puts("Texture index: 9998 replacements, protected tile, hash chains and exact key fields passed");
}
