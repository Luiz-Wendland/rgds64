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
    rc=0;puts("texture, triangle, depth and clear smoke passed");
done:
    rg64_texture_delete(r,tex);rg64_destroy(r);return rc;
}
