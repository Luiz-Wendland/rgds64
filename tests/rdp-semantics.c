/* ROM-free arithmetic oracles, independent of GLES and the Miyoo donor.
 * These deliberately do not claim to emulate coverage, rasterization,
 * chroma key, noise or the framebuffer blender.
 * References: Angrylion 9c8b9ed src/core/n64video/rdp/{zbuffer,combiner}.c;
 * paraLLEl-RDP 1cecd04 parallel-rdp/shaders/{z_encode,depth_test,combiner}.h.
 * Original test implementation of the documented arithmetic, not imported code.
 */
#include <stdint.h>
#include <stdio.h>

#define FAR_Z 262143u
static const unsigned base[8]={0,131072,196608,229376,245760,253952,258048,260096};
static const unsigned stride[8]={64,32,16,8,4,2,1,1};
static unsigned packed_z(unsigned z){
    unsigned e=0;
    while(e<7&&z>=base[e+1])++e;
    return (e<<11)|((z-base[e])/stride[e]);
}
static unsigned expanded_z(unsigned p){
    unsigned e=p>>11;
    return base[e]+(p&2047u)*stride[e];
}
static unsigned floor_pow2(unsigned n){
    unsigned p=0;
    while(n){p=p?p*2u:1u;n/=2u;}
    return p;
}
/* The DEC comparison alone. RDP receives normalized incoming DZ and
 * hidden receiver DZ exponent separately from packed Z. */
static int decal(unsigned z,unsigned dz,unsigned stored,unsigned dz_exp){
    unsigned rz=expanded_z(stored),rd=1u<<dz_exp,e=stored>>11;
    if(rz==FAR_Z)return 0;
    if(e<3){
        if(rd==32768u)return 1;
        rd*=2u;
        if(rd<(16u>>e))rd=16u>>e;
    }
    unsigned t=8u*floor_pow2(dz|rd);
    return z>rz?z-rz<=t:rz-z<=t;
}
static int special9(int x){
    unsigned u=(unsigned)x&511u;
    return u>=384u?(int)u-512:(int)u;
}
static int signed9(int x){
    unsigned u=(unsigned)x&511u;
    return u>=256u?(int)u-512:(int)u;
}
static int floor_div256(int x){return x>=0?x/256:-((-x+255)/256);}
static int cycle9(int a,int b,int c,int d){
    return floor_div256((special9(a)-special9(b))*signed9(c)+128)+special9(d);
}
static int output8(int x){
    int v=special9(x);
    return v<0?0:v>255?255:v;
}
#define CHECK(x) do{if(!(x)){fprintf(stderr,"RDP reference line %d: %s\n",__LINE__,#x);return 1;}}while(0)
int main(void){
    for(unsigned z=0;z<=FAR_Z;z++){
        unsigned p=packed_z(z),v=expanded_z(p);
        CHECK(p<16384u&&v<=z&&z-v<stride[p>>11]);
        CHECK(packed_z(v)==p);
    }
    CHECK(expanded_z(packed_z(FAR_Z))==FAR_Z);
    unsigned p=packed_z(200000);
    CHECK(decal(200192,1,p,7)&&decal(199808,1,p,7));
    CHECK(!decal(200192,1,p,0));
    CHECK(!decal(200000,32768,packed_z(FAR_Z),15));
    p=packed_z(4096);
    CHECK(decal(4224,1,p,0)&&!decal(4225,1,p,0));
    CHECK(decal(200000,1,p,15)); /* RDP force-coplanar, not GLES candidate */
    /* Clamping between cycles destroys recoverable signed intermediates. */
    int negative=cycle9(0,200,128,0);
    CHECK(negative==-100&&output8(negative)==0);
    CHECK(output8(cycle9(0,negative,128,0))==50);
    CHECK(output8(cycle9(0,output8(negative),128,0))==0);
    int high=cycle9(200,0,128,200);
    CHECK(high==300&&output8(high)==255);
    CHECK(output8(cycle9(high,0,128,0))==150);
    CHECK(output8(cycle9(output8(high),0,128,0))==128);
    puts("RDP reference: packed-Z exhaustive roundtrip, DEC receiver DZ, signed two-cycle vectors");
    return 0;
}
