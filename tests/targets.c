#include "rgds64.h"
#include <stdio.h>
#include <string.h>

#define CHECK(x) do {if(!(x)){fprintf(stderr,"failed at %d: %s\n",__LINE__,#x);goto done;}}while(0)
static void triangle(rg64_vertex v[3],float z,const uint8_t color[4]){
    const float pos[3][2]={{-1,-1},{3,-1},{-1,3}};
    for(int i=0;i<3;++i){
        v[i]=(rg64_vertex){.position={pos[i][0],pos[i][1],z,1},.uv={0.5f,0.5f}};
        memcpy(v[i].rgba,color,4);
    }
}
static int pixel(rg64 *r,int width,int height,int x,int y,const uint8_t want[4]){
    uint8_t p[8*8*4];
    if(width*height>64||!rg64_read_rgba(r,p,sizeof p))return 0;
    const uint8_t *got=p+(y*width+x)*4;
    if(memcmp(got,want,4)){
        fprintf(stderr,"pixel %d,%d got %u,%u,%u,%u expected %u,%u,%u,%u\n",
            x,y,got[0],got[1],got[2],got[3],want[0],want[1],want[2],want[3]);return 0;
    }
    return 1;
}
int main(void){
    char err[1024];
    rg64 *r=rg64_create(4,4,err,sizeof err);
    if(!r){fprintf(stderr,"%s\n",err);return 1;}
    int rc=1;
    uint32_t a=rg64_color_create(r,4,4),b=rg64_color_create(r,4,4),
             c=rg64_color_create(r,8,8),d=rg64_depth_create(r,4,4);
    const uint8_t red[4]={255,0,0,255},blue[4]={0,0,255,255},black[4]={0,0,0,0},
                  white[4]={255,255,255,255};
    const float clear[4]={0,0,0,0};
    rg64_vertex v[3];
    rg64_state state={.depth_test=1,.depth_write=1};
    rg64_stats stats;
    CHECK(a&&b&&c&&d);
    CHECK(!rg64_bind_target(r,c,d));
    CHECK(rg64_bind_target(r,a,d));
    CHECK(rg64_begin(r,clear));
    triangle(v,-0.5f,red);
    CHECK(rg64_submit(r,&state,v,3));CHECK(rg64_submit(r,&state,v,3));
    CHECK(rg64_get_stats(r,&stats)&&stats.draw_calls==0);
    /* Bind must flush before switching targets. Depth is shared. */
    CHECK(rg64_bind_target(r,b,d));
    CHECK(rg64_get_stats(r,&stats)&&stats.draw_calls==1&&stats.triangles==2&&stats.batch_flushes==1);
    CHECK(rg64_clear(r,RG64_CLEAR_COLOR,clear,1.f));
    triangle(v,0.5f,blue);
    CHECK(rg64_submit(r,&state,v,3));
    CHECK(pixel(r,4,4,2,2,black));
    /* GPU copy, no CPU readback used in copy. */
    CHECK(rg64_copy_color(r,b,a));CHECK(pixel(r,4,4,2,2,red));
    CHECK(rg64_copy_color(r,c,a));
    CHECK(rg64_bind_target(r,c,0));
    CHECK(pixel(r,8,8,5,5,red));
    CHECK(!rg64_submit(r,&state,v,3)); /* missing depth */
    CHECK(rg64_begin(r,clear));
    state=(rg64_state){.texture=c};
    CHECK(!rg64_submit(r,&state,v,3)); /* texture feedback */
    CHECK(!rg64_color_delete(r,c)); /* live target */
    state.texture=a;triangle(v,0,white);
    CHECK(rg64_scissor(r,0,0,4,4));
    CHECK(rg64_submit(r,&state,v,3));
    CHECK(pixel(r,8,8,2,6,red));CHECK(pixel(r,8,8,2,1,black));
    CHECK(rg64_bind_target(r,0,0));
    CHECK(rg64_color_delete(r,a)&&rg64_color_delete(r,b)&&rg64_color_delete(r,c)&&rg64_depth_delete(r,d));
    CHECK(rg64_get_stats(r,&stats)&&stats.color_copies==2&&stats.flush_boundary>=3);
    rc=0;puts("shared depth, ordered batching, resident blits, scissor and feedback guards passed");
done:
    rg64_destroy(r);return rc;
}
