#include "rgds64.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"vertex resident:%d %s\n",__LINE__,#x);goto done;}}while(0)
int main(void){
    int rc=1;char err[256];rg64 *r=rg64_create(8,8,err,sizeof err);
    rg64_vertex *large=calloc(32769,sizeof *large);
    CHECK(r&&large);
    rg64_vertex v[6];const float pos[6][2]={{-1,-1},{1,-1},{1,1},{-1,-1},{1,1},{-1,1}};
    const float black[]={0,0,0,1};rg64_state s={0};rg64_stats a,b;uint8_t pixels[8*8*4];
    for(unsigned i=0;i<6;i++)v[i]=(rg64_vertex){.position={pos[i][0],pos[i][1],0,1},.rgba={255,0,0,255}};
    const char *setting=getenv("RG64_VERTEX_RESIDENT");int on=setting&&!strcmp(setting,"1");
    CHECK(rg64_begin(r,black)&&rg64_get_stats(r,&a));
    CHECK(rg64_draw(r,&s,v,6)&&rg64_draw(r,&s,v,6)&&rg64_get_stats(r,&b));
    CHECK(b.upload_bytes-a.upload_bytes==sizeof v*(on?1u:2u));
    CHECK(rg64_read_rgba(r,pixels,sizeof pixels));
    for(unsigned i=0;i<64;i++)CHECK(pixels[4*i]==255&&!pixels[4*i+1]&&!pixels[4*i+2]&&pixels[4*i+3]==255);
    /* Different bytes must never hit a sampled fingerprint alone. */
    for(unsigned i=0;i<6;i++){v[i].rgba[0]=0;v[i].rgba[1]=255;}
    CHECK(rg64_draw(r,&s,v,6)&&rg64_read_rgba(r,pixels,sizeof pixels));
    for(unsigned i=0;i<64;i++)CHECK(!pixels[4*i]&&pixels[4*i+1]==255&&!pixels[4*i+2]&&pixels[4*i+3]==255);
    /* Force store growth/orphan, then re-submit old geometry. It must
     * upload because the old byte offsets no longer identify this store. */
    for(unsigned i=0;i<32769;i++)large[i]=(rg64_vertex){.position={0,0,0,1}};
    CHECK(rg64_draw(r,&s,large,32769)&&rg64_get_stats(r,&a));
    CHECK(rg64_draw(r,&s,v,6)&&rg64_get_stats(r,&b)&&b.upload_bytes-a.upload_bytes==sizeof v);
    CHECK(rg64_read_rgba(r,pixels,sizeof pixels));
    for(unsigned i=0;i<64;i++)CHECK(!pixels[4*i]&&pixels[4*i+1]==255&&!pixels[4*i+2]&&pixels[4*i+3]==255);
    puts("resident vertices: exact byte equality, material-independent reuse and store growth invalidation");rc=0;
done:free(large);if(r)rg64_destroy(r);return rc;
}
