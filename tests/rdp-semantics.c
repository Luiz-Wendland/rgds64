/* ROM-free arithmetic oracles, independent of GLES and the Miyoo donor.
 * These are arithmetic references only: no edge rasterization, hidden
 * coverage storage, chroma key, noise or framebuffer blender in GLES.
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
/* Angrylion z_compare and paraLLEl depth_test: known integer inputs,
 * coverage 1..8 incoming, encoded 0..7 stored. No sample-mask generator.
 * This oracle is separate from the GLES approximation. */
enum { OPA, INTER, XLU, DEC };
static int depth_compare(int mode,unsigned z,unsigned dz,unsigned stored,unsigned dz_exp,
                         unsigned *coverage,unsigned mem_coverage){
    unsigned rz=expanded_z(stored),rd=1u<<dz_exp,e=stored>>11;
    int coplanar=e<3&&rd==32768u;
    if(e<3)rd=coplanar?65535u:(rd*2u>(16u>>e)?rd*2u:16u>>e);
    unsigned combined=floor_pow2(dz|rd),window=8u*combined;
    int far=rz==FAR_Z,front=z<rz,overflow=*coverage+mem_coverage>=8;
    int nearer=coplanar||(int)z-(int)window<=(int)rz;
    int farther=coplanar||z+window>=rz;
    if(mode==DEC)return !far&&nearer&&farther;
    if(mode==XLU)return front||far;
    if(mode==INTER&&front&&farther&&overflow){
        unsigned coef=((rz/combined)-(z/combined))&15u;
        unsigned n=(coef*(*coverage))/8u;
        *coverage=n>8u?8u:n;return 1;
    }
    return far||(overflow?front:nearer);
}
/* Coverage destination per Angrylion finalize_spanalpha. The saved
 * value is encoded (0..7), not the actual count (1..8). */
static unsigned coverage_store(unsigned mode,int blend,unsigned incoming,unsigned memory){
    unsigned sum=incoming+memory;
    if(mode==1)return sum%8;
    if(mode==2)return 7;
    if(mode==3)return memory;
    return blend?(sum>7?7:sum):(incoming-1);
}
static unsigned coverage_alpha(unsigned alpha,unsigned *count,int multiply,int select){
    unsigned a=alpha==255?256:alpha;
    unsigned product=(a*(*count)+4)/8;
    if(multiply)*count=product/32;
    if(select)a=multiply?product:32u*(*count);
    return a>255?255:a;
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
    CHECK(decal(200000,1,p,15)); /* RDP force-coplanar reference */
    /* OPA/XLU differ at equal Z and with partial coverage; INTER
     * may modify coverage rather than just accepting the fragment. */
    p=packed_z(240000);
    unsigned cv=3;
    CHECK(depth_compare(OPA,240032,8,p,3,&cv,1)&&cv==3);
    CHECK(!depth_compare(XLU,240000,8,p,3,&cv,1));
    cv=8;CHECK(!depth_compare(OPA,240000,8,p,3,&cv,0));
    cv=8;CHECK(depth_compare(INTER,239968,8,p,3,&cv,0)&&cv==4);
    cv=8;CHECK(depth_compare(XLU,240000,1,packed_z(FAR_Z),0,&cv,0));
    for(unsigned in=1;in<=8;in++)for(unsigned mem=0;mem<8;mem++){
        CHECK(coverage_store(0,0,in,mem)==in-1);
        CHECK(coverage_store(0,1,in,mem)==(in+mem>7?7:in+mem));
        CHECK(coverage_store(1,1,in,mem)==((in+mem)&7u));
        CHECK(coverage_store(2,1,in,mem)==7&&coverage_store(3,1,in,mem)==mem);
    }
    cv=8;CHECK(coverage_alpha(255,&cv,1,1)==255&&cv==8);
    cv=4;CHECK(coverage_alpha(128,&cv,1,1)==64&&cv==2);
    cv=4;CHECK(coverage_alpha(20,&cv,1,0)==20&&cv==0);
    cv=3;CHECK(coverage_alpha(17,&cv,0,1)==96&&cv==3);
    /* Clamping between cycles destroys recoverable signed intermediates. */
    int negative=cycle9(0,200,128,0);
    CHECK(negative==-100&&output8(negative)==0);
    CHECK(output8(cycle9(0,negative,128,0))==50);
    CHECK(output8(cycle9(0,output8(negative),128,0))==0);
    int high=cycle9(200,0,128,200);
    CHECK(high==300&&output8(high)==255);
    CHECK(output8(cycle9(high,0,128,0))==150);
    CHECK(output8(cycle9(output8(high),0,128,0))==128);
    puts("RDP reference: packed-Z roundtrip, four Z modes, coverage destination/alpha, signed two-cycle vectors");
    return 0;
}
