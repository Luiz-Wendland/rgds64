/* Pure CPU contract: also execute with the release rootfs under QEMU. */
#include "rgds64_miyoo64.h"
#include "combiner.h"
#include <stdio.h>
#include <string.h>
#include <math.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"CPU contract:%d %s\n",__LINE__,#x);return 1;}}while(0)
static void packed(uint8_t *p,float x,float y,float invw){
    const float uv[2]={.25f,.75f},pos[4]={x,y,.25f,invw};
    memcpy(p,uv,8);memcpy(p+8,(uint8_t[4]){17,31,63,255},4);memcpy(p+12,pos,16);
}
int main(void){
    uint8_t bytes[85],*raw=bytes+1;rg64_vertex v[3];
    packed(raw,0,64,1);packed(raw+28,64,64,.5f);packed(raw+56,32,0,.25f);
    CHECK(rg64_hh_convert(raw,84,1,64,64,1,v,3)==RG64_HH_OK);
    CHECK(v[0].position[0]==-1&&v[1].position[0]==2&&v[2].position[1]==4&&v[2].rgba[2]==63);
    CHECK(rg64_hh_convert(raw,83,1,64,64,1,v,3)==RG64_HH_BAD_ARGUMENT);
    CHECK(rg64_hh_convert(raw,84,SIZE_MAX,64,64,1,v,3)==RG64_HH_BAD_ARGUMENT);
    float bad=NAN;memcpy(raw+20,&bad,4);
    CHECK(rg64_hh_convert(raw,84,1,64,64,1,v,3)==RG64_HH_BAD_VERTEX);
    const uint8_t t0[4]={200,100,50,200},t1[4]={128,128,128,255},shade[4]={128,128,128,255};
    rg64_material m={.cycles=1,.combine_w0=(15u<<5)|31u,
        .combine_w1=(15u<<24)|(7u<<21)|(7u<<18)|(1u<<6)|(7u<<3)|1u};
    uint8_t out[4];
    CHECK(rg64_material_texture_mask(&m)==1&&rg64_combiner_eval(&m,t0,t1,shade,out)&&!memcmp(out,t0,4));
    m.combine_w1=(m.combine_w1&~(7u<<6))|(4u<<6);
    CHECK(rg64_material_texture_mask(&m)==1);
    m.cycles=2;
    m.combine_w0|=(15u<<20)|(31u<<15)|(7u<<12)|(7u<<9);
    m.combine_w1|=(15u<<28)|(4u<<15)|(7u<<12)|(4u<<9);
    CHECK(rg64_material_texture_mask(&m)==2);
    CHECK(rg64_combiner_eval(&m,t0,t1,shade,out)&&!memcmp(out,shade,4));
    CHECK(rg64_material_texture_mask(NULL)==0);
    m.cycles=0;CHECK(!rg64_material_texture_mask(&m)&&!rg64_combiner_eval(&m,t0,t1,shade,out));
    puts("CPU contract: unaligned SoftVtx, invalid input, alpha-only dependency and two-cycle remap passed");
    return 0;
}
