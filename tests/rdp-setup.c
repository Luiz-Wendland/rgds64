#include "rdp.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"RDP setup:%d %s\n",__LINE__,#x);return 1;}}while(0)
int main(void){
    uint8_t lut[32768];rg64_rdp_divider(lut);
    uint32_t h=2166136261u;for(unsigned i=0;i<sizeof lut;i++)h=(h^lut[i])*16777619u;
    /* Independent reference: all bytes in paraLLEl-RDP 1cecd04 luts.hpp. */
    CHECK(h==3345804742u);
    Rg64RdpPrimitive p;const rg64_state s={.depth_test=1,.depth_write=1,.affine_shade=1};
    const uint8_t blend[4]={0};
    rg64_vertex v[3]={{{-1,1,-.5,1},{0,0},{255,0,0,255}},
        {{0,2,-.5,2},{1,0},{0,255,0,255}},{{-1,0,-.5,1},{0,1},{0,0,255,255}}};
    CHECK(rg64_rdp_setup(&p,320,240,&s,v,0xf0,0,blend)==1);
    CHECK(p.position[0]==0&&p.position[1]==0&&p.position[4]==160&&p.position[5]==0&&
          p.position[8]==0&&p.position[9]==120&&p.position[7]==.5f&&p.depth_compare&&p.depth_write);
    CHECK(rg64_rdp_setup(&p,320,240,&s,v,0x80,0,blend)==0); /* random RGB dither */
    CHECK(rg64_rdp_setup(&p,320,240,&s,v,0xf0,3,blend)==0); /* random alpha compare */
    v[2]=v[0];CHECK(rg64_rdp_setup(&p,320,240,&s,v,0xf0,0,blend)==2);
    v[2].position[3]=NAN;CHECK(!rg64_rdp_setup(&p,320,240,&s,v,0xf0,0,blend));
    puts("RDP projected setup and all 32768 divider reference entries verified by checksum");
    return 0;
}
