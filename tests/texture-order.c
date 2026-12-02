#include "rgds64.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"resource order:%d %s\n",__LINE__,#x);goto done;}}while(0)
static void quad(rg64_vertex v[6],float x0,float x1){
    const float p[6][2]={{x0,-1},{x1,-1},{x1,1},{x0,-1},{x1,1},{x0,1}};
    for(unsigned i=0;i<6;i++)v[i]=(rg64_vertex){.position={p[i][0],p[i][1],0,1},.uv={.5f,.5f},.rgba={255,255,255,255}};
}
int main(int argc,char **argv){
    int optimized=argc==2&&!strcmp(argv[1],"--optimized"),rc=1;
    char error[512];rg64 *r=rg64_create(8,8,error,sizeof error);
    if(!r){fprintf(stderr,"%s\n",error);return 1;}
    const uint8_t red[4]={255,0,0,255},green[4]={0,255,0,255},blue[4]={0,0,255,255},white[4]={255,255,255,255};
    uint32_t a=rg64_texture_create(r,1,1,red),b=rg64_texture_create(r,1,1,blue),c=rg64_texture_create(r,1,1,white);
    CHECK(a&&b&&c);
    const float bg[4]={0,0,0,1};rg64_state state={.texture=a};
    rg64_vertex v[6];rg64_stats stats;
    CHECK(rg64_begin(r,bg)&&rg64_scissor(r,0,0,8,8));
    quad(v,-1,0);CHECK(rg64_submit(r,&state,v,6));
    CHECK(rg64_texture_upload(r,b,1,1,green));
    CHECK(rg64_texture_delete(r,c));
    CHECK(rg64_scissor(r,0,0,8,8));
    CHECK(rg64_get_stats(r,&stats)&&stats.draw_calls==(optimized?0:1));
    CHECK(rg64_texture_upload(r,a,1,1,blue)); /* pending user must finish first */
    CHECK(rg64_get_stats(r,&stats)&&stats.draw_calls==1);
    quad(v,0,1);CHECK(rg64_submit(r,&state,v,6));
    CHECK(rg64_read_pixel(r,1,4,(uint8_t[4]){0})); /* flush */
    uint8_t p[4];CHECK(rg64_read_pixel(r,1,4,p)&&!memcmp(p,red,4));
    CHECK(rg64_read_pixel(r,6,4,p)&&!memcmp(p,blue,4));
    /* Second texture dependency cannot be missed. D=TEXEL1. */
    rg64_material m={.cycles=1,.texture1=b,.combine_w0=(15u<<5)|31u,
        .combine_w1=(15u<<24)|(7u<<21)|(7u<<18)|(2u<<6)|(7u<<3)|2u};
    state.texture=0;
    CHECK(rg64_begin(r,bg));quad(v,-1,0);
    CHECK(rg64_submit_material(r,&state,&m,v,6));
    CHECK(rg64_texture_upload(r,b,1,1,red));
    quad(v,0,1);CHECK(rg64_submit_material(r,&state,&m,v,6));
    CHECK(rg64_read_pixel(r,1,4,p)&&!memcmp(p,green,4));
    CHECK(rg64_read_pixel(r,6,4,p)&&!memcmp(p,red,4));
    /* Same-state consecutive geometry remains one ordered batch even when
     * an unrelated upload is interposed. */
    CHECK(rg64_begin(r,bg)&&rg64_get_stats(r,&stats));uint64_t before=stats.draw_calls;
    state.texture=a;quad(v,-1,0);CHECK(rg64_submit(r,&state,v,6));
    CHECK(rg64_texture_upload(r,b,1,1,green));
    quad(v,0,1);CHECK(rg64_submit(r,&state,v,6)&&rg64_flush(r));
    CHECK(rg64_get_stats(r,&stats)&&stats.draw_calls-before==(optimized?1:2));
    CHECK(rg64_read_pixel(r,1,4,p)&&!memcmp(p,blue,4)&&rg64_read_pixel(r,6,4,p)&&!memcmp(p,blue,4));
    puts("texture dependencies, repeated scissor, draw order and batching passed");rc=0;
done:rg64_destroy(r);return rc;
}
