#include "rgds64.h"
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#define CHECK(x) do {if(!(x)){fprintf(stderr,"failed: %s\n",#x);goto done;}}while(0)
int main(void){
    char error[1024];
    rg64 *r=rg64_create(64,64,error,sizeof error);
    if(!r){fprintf(stderr,"%s\n",error);return 1;}
    int rc=1;
    printf("renderer: %s\n",rg64_gpu_name(r));
    const float clear[4]={0,0,0,1};
    const uint8_t green[4]={0,255,0,255};
    uint32_t tex=rg64_texture_create(r,1,1,green);
    CHECK(tex);
    rg64_state s={1,1,0,tex};
    rg64_vertex v[3]={{{-1,-1,0,1},{0,0},{255,255,255,255}},
                      {{1,-1,0,1},{1,0},{255,255,255,255}},
                      {{0,1,0,1},{0.5f,1},{255,255,255,255}}};
    uint8_t p[64*64*4];
    CHECK(rg64_begin(r,clear));CHECK(rg64_draw(r,&s,v,3));
    s.texture=0;
    for(int i=0;i<3;i++){v[i].position[2]=0.8f;v[i].rgba[1]=0;v[i].rgba[2]=0;}
    CHECK(rg64_draw(r,&s,v,3));CHECK(rg64_read_rgba(r,p,sizeof p));
    CHECK(p[(32*64+32)*4+1]==255&&p[(32*64+32)*4]==0);
    CHECK(p[(60*64+2)*4]==0&&p[(60*64+2)*4+1]==0);
    uint8_t sample[4];
    CHECK(rg64_wait_idle(r));
    CHECK(rg64_read_pixel(r,32,32,sample));
    CHECK(memcmp(sample,p+4*(31*64+32),4)==0);
    CHECK(rg64_read_pixel(r,2,3,sample));
    CHECK(memcmp(sample,p+4*(60*64+2),4)==0);
    CHECK(!rg64_read_pixel(r,-1,0,sample));
    CHECK(!rg64_read_pixel(r,0,64,sample));
    CHECK(!rg64_read_pixel(r,0,0,NULL));
    /* Repeated draws must not overwrite in-flight vertex storage. Force
       stream wrap with degenerate geometry, then verify a visible draw. */
    rg64_stats before,after;
    CHECK(rg64_get_stats(r,&before));
    s=(rg64_state){0};
    rg64_vertex degenerate[3072]={0};
    for(unsigned i=0;i<3072;i++)degenerate[i].position[3]=1;
    for(unsigned i=0;i<12;i++)CHECK(rg64_draw(r,&s,degenerate,3072));
    CHECK(rg64_get_stats(r,&after));
    CHECK(after.vertex_orphans>before.vertex_orphans);
    CHECK(after.program_binds==before.program_binds);
    CHECK(after.uniform_updates==before.uniform_updates);
    CHECK(rg64_begin(r,clear));
    for(int i=0;i<3;i++){
        v[i].position[2]=0;
        v[i].rgba[0]=0;v[i].rgba[1]=0;v[i].rgba[2]=255;v[i].rgba[3]=255;
    }
    CHECK(rg64_draw(r,&s,v,3));CHECK(rg64_read_pixel(r,32,32,sample));
    CHECK(sample[0]==0&&sample[1]==0&&sample[2]==255);
    /* Clear enables depth writes. The next read-only depth draw must
       restore the cached mask, so a later farther triangle still passes. */
    CHECK(rg64_begin(r,clear));
    s.depth_test=1;s.depth_write=0;
    CHECK(rg64_draw(r,&s,v,3));
    for(int i=0;i<3;i++){v[i].position[2]=0.5f;v[i].rgba[1]=255;v[i].rgba[2]=0;}
    CHECK(rg64_draw(r,&s,v,3));CHECK(rg64_read_pixel(r,32,32,sample));
    CHECK(sample[0]==0&&sample[1]==255&&sample[2]==0);
    /* Texture deletion/recreation must invalidate the binding cache. */
    CHECK(rg64_texture_delete(r,tex));tex=0;
    const uint8_t red[4]={255,0,0,255};
    tex=rg64_texture_create(r,1,1,red);CHECK(tex);
    s=(rg64_state){.texture=tex};
    for(int i=0;i<3;i++)memset(v[i].rgba,255,4);
    CHECK(rg64_draw(r,&s,v,3));CHECK(rg64_read_pixel(r,32,32,sample));
    CHECK(memcmp(sample,red,4)==0);
    /* Full-capacity submit bypasses a redundant staging copy. Preserve
       ordering with a pending partial batch and an immediately following draw. */
    CHECK(rg64_begin(r,clear));
    CHECK(rg64_get_stats(r,&before));
    CHECK(rg64_submit(r,&s,degenerate,3072));
    CHECK(rg64_get_stats(r,&after));
    CHECK(after.flush_capacity==before.flush_capacity+1&&after.draw_calls==before.draw_calls+1);
    CHECK(rg64_submit(r,&s,v,3));
    CHECK(rg64_submit(r,&s,degenerate,3072));
    CHECK(rg64_flush(r));
    CHECK(rg64_get_stats(r,&after));
    CHECK(after.draw_calls==before.draw_calls+3&&after.triangles==before.triangles+2049);
    CHECK(rg64_read_pixel(r,32,32,sample));
    CHECK(memcmp(sample,red,4)==0);
    rc=0;puts("texture, triangle, depth, state cache, direct full batches and vertex stream smoke passed");
done:
    rg64_texture_delete(r,tex);rg64_destroy(r);return rc;
}
