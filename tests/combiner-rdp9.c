/* Independent expected values from the signed-9 arithmetic oracle
 * (tests/rdp-semantics.c), checked at actual GPU pixels. No game assets. */
#include "rgds64.h"
#include <stdio.h>
#include <string.h>
typedef struct {uint32_t a,b,c,d,aa,ab,ac,ad;} Cycle;
static void pack(rg64_material *m,Cycle x,Cycle y){
    m->combine_w0=(x.a<<20)|(x.c<<15)|(x.aa<<12)|(x.ac<<9)|(y.a<<5)|y.c;
    m->combine_w1=(x.b<<28)|(y.b<<24)|(y.aa<<21)|(y.ac<<18)|
        (x.d<<15)|(x.ab<<12)|(x.ad<<9)|(y.d<<6)|(y.ab<<3)|y.ad;
}
#define CHECK(x) do{if(!(x)){fprintf(stderr,"signed RDP combiner:%d %s\n",__LINE__,#x);goto done;}}while(0)
static int render(rg64 *r,rg64_material *m,const uint8_t expected[4]){
    const float clear[]={0,0,0,0};
    const rg64_state state={0};
    const rg64_vertex v[]={{{-1,-1,0,1},{0,0},{128,128,128,128}},
        {{3,-1,0,1},{0,0},{128,128,128,128}},{{-1,3,0,1},{0,0},{128,128,128,128}}};
    uint8_t p[4];
    if(!rg64_begin(r,clear)||!rg64_draw_material(r,&state,m,v,3)||!rg64_read_pixel(r,2,2,p))return 0;
    if(memcmp(p,expected,4)){
        fprintf(stderr,"got %u,%u,%u,%u expected %u,%u,%u,%u\n",p[0],p[1],p[2],p[3],expected[0],expected[1],expected[2],expected[3]);return 0;
    }
    return 1;
}
int main(int argc,char **argv){
    int signed9=argc==2&&!strcmp(argv[1],"--rdp9"),rc=1;
    char error[512];rg64 *r=rg64_create(8,8,error,sizeof error);
    if(!r){fprintf(stderr,"%s\n",error);return 1;}
    rg64_material m={.cycles=2,.primitive={200,200,200,200}};
    const Cycle neg={15,3,4,7,7,3,4,7},recover={15,0,4,7,7,0,4,7};
    pack(&m,neg,recover);
    unsigned n=signed9?50:0;CHECK(render(r,&m,(uint8_t[4]){n,n,n,n}));
    const Cycle high={3,15,4,3,3,7,4,3},half={0,15,4,7,0,7,4,7};
    pack(&m,high,half);
    n=signed9?150:128;CHECK(render(r,&m,(uint8_t[4]){n,n,n,n}));
    /* C=COMBINED_ALPHA uses ordinary signed 9-bit interpretation, while
     * the A/B/D operands use the special expansion. */
    const Cycle signed_multiplier={4,15,7,3,0,7,4,7};
    pack(&m,high,signed_multiplier);
    CHECK(render(r,&m,signed9?(uint8_t[4]){94,94,94,150}:(uint8_t[4]){255,255,255,128}));
    /* ONE is 256 internally in RDP mode but clamps to 255 at output. */
    const Cycle one={15,15,31,6,7,7,7,6};m.cycles=1;pack(&m,one,one);
    CHECK(render(r,&m,(uint8_t[4]){255,255,255,255}));
    puts("signed two-cycle negative/overflow, signed multiplier and final clamp passed");rc=0;
done:rg64_destroy(r);return rc;
}
