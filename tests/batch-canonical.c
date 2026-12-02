/* Same ordered RGBA result; dead combiner bank and unused texture/tile
 * must not split a batch. Alpha-only dependencies must remain barriers. */
#include "rgds64.h"
#include <stdio.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"batch canonical:%d %s\n",__LINE__,#x);goto done;}}while(0)
static void quad(rg64_vertex v[6],float x0,float x1){
    const float p[6][2]={{x0,-1},{x1,-1},{x1,1},{x0,-1},{x1,1},{x0,1}};
    for(unsigned i=0;i<6;i++)v[i]=(rg64_vertex){.position={p[i][0],p[i][1],0,1},.uv={.5f,.5f},.rgba={255,255,255,255}};
}
int main(int argc,char **argv){
    int optimized=argc==2&&!strcmp(argv[1],"--optimized"),rc=1;
    char err[512];rg64 *r=rg64_create(8,8,err,sizeof err);
    if(!r){fprintf(stderr,"%s\n",err);return 1;}
    const uint8_t red[]={255,0,0,255},blue[]={0,0,255,255},green[]={0,255,0,255};
    uint32_t a=rg64_texture_create(r,1,1,red),b=rg64_texture_create(r,1,1,blue);
    CHECK(a&&b);
    rg64_state state={.texture=a};
    rg64_material m={.cycles=1,.texture1=b,.combine_w0=(15u<<5)|31u,
        .combine_w1=(15u<<24)|(7u<<21)|(7u<<18)|(1u<<6)|(7u<<3)|1u};
    const float black[4]={0,0,0,1};rg64_vertex v[6];rg64_stats before,after;
    CHECK(rg64_begin(r,black)&&rg64_get_stats(r,&before));
    quad(v,-1,0);CHECK(rg64_submit_material(r,&state,&m,v,6));
    CHECK(rg64_texture_upload(r,b,1,1,green));
    m.texture1=0;m.tile[1]=(rg64_tile){.mode=1,.clip_width=1,.clip_height=1};
    m.combine_w0|=4u<<20;m.combine_w1|=3u<<15; /* dead first bank */
    quad(v,0,1);CHECK(rg64_submit_material(r,&state,&m,v,6)&&rg64_flush(r));
    CHECK(rg64_get_stats(r,&after)&&after.draw_calls-before.draw_calls==(optimized?1u:2u));
    uint8_t rgba[8*8*4];CHECK(rg64_read_rgba(r,rgba,sizeof rgba));
    for(unsigned i=0;i<64;i++)CHECK(!memcmp(rgba+4*i,red,4));
    /* Alpha-only read of slot 1 is not a dead dependency. Changing its
     * content between two otherwise-identical draws must flush first. */
    m.texture1=b;m.tile[1]=(rg64_tile){0};m.alpha_compare=1;m.alpha_threshold=128;
    m.combine_w1=(m.combine_w1&~7u)|2u;
    const uint8_t transparent[]={0,255,0,0};
    CHECK(rg64_begin(r,black));quad(v,-1,0);
    CHECK(rg64_submit_material(r,&state,&m,v,6));
    CHECK(rg64_texture_upload(r,b,1,1,transparent));
    quad(v,0,1);CHECK(rg64_submit_material(r,&state,&m,v,6));
    CHECK(rg64_read_rgba(r,rgba,sizeof rgba));
    for(unsigned y=0;y<8;y++)for(unsigned x=0;x<8;x++){
        const uint8_t *p=rgba+4*(y*8+x);
        CHECK(x<4?!memcmp(p,red,4):(!p[0]&&!p[1]&&!p[2]&&p[3]==255));
    }
    puts("dead material state canonicalized; full RGBA and alpha dependency preserved");rc=0;
done:rg64_destroy(r);return rc;
}
