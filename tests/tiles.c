#include "rgds64.h"
#include <stdio.h>
#include <string.h>

/* Texture rows as uploaded; raw S10.5 coordinates. */
static const uint8_t texels[16]={10,20,30,255,110,20,30,255,30,100,30,255,210,180,30,255};
static int pixel(rg64 *r,rg64_state *s,rg64_material *m,float u,float v,const uint8_t want[4],int scissor){
    const float clear[4]={0,0,0,0};
    rg64_vertex tri[3]={{{-1,-1,0,1},{u,v},{255,255,255,255}},
                        {{3,-1,0,1},{u,v},{255,255,255,255}},
                        {{-1,3,0,1},{u,v},{255,255,255,255}}};
    uint8_t p[4*4*4];
    if(!rg64_begin(r,clear)||(scissor&&!rg64_scissor(r,0,0,2,2))||
       !rg64_draw_material(r,s,m,tri,3)||!rg64_read_rgba(r,p,sizeof p))return 0;
    const uint8_t *got=p+(2*4+1)*4;
    if(memcmp(got,want,4)){
        fprintf(stderr,"tile %.2f %.2f: got %u %u %u %u expected %u %u %u %u\n",
            u,v,got[0],got[1],got[2],got[3],want[0],want[1],want[2],want[3]);return 0;
    }
    if(scissor&&(p[(0*4+1)*4+3]!=0||p[(3*4+3)*4+3]!=0))return 0;
    return 1;
}
/* Independent four-corner donor formula. The two triangle halves meet
 * at fs+ft=32; include that diagonal, both extremes and signed rounding.
 * Use only nonnegative division after a bias to emulate arithmetic shift. */
static int floor_div32(int n){return n>=0?n/32:-((-n+31)/32);}
static void reference_three(int fs,int ft,uint8_t want[4]){
    for(int ch=0;ch<4;ch++){
        int a=texels[ch],b=texels[4+ch],c=texels[8+ch],d=texels[12+ch];
        int v=fs+ft>=32?d+floor_div32((32-fs)*(c-d)+(32-ft)*(b-d)+16):
                        a+floor_div32(fs*(b-a)+ft*(c-a)+16);
        want[ch]=(uint8_t)(v<0?0:v>255?255:v);
    }
}
int main(void){
    char error[1024];rg64 *r=rg64_create(4,4,error,sizeof error);
    if(!r){fprintf(stderr,"%s\n",error);return 1;}
    uint32_t tex=rg64_texture_create(r,2,2,texels);
    rg64_state s={.texture=tex};
    /* D=TEXEL0, alpha D=TEXEL0, other terms zero in cycle 1. */
    rg64_material m={.cycles=1,.combine_w0=(15u<<5)|31u,
        .combine_w1=(15u<<24)|(7u<<21)|(7u<<18)|(1u<<6)|(7u<<3)|1u,
        .tile={{.mode=RG64_TILE_POINT,.clip_width=2,.clip_height=2}}};
    int ok=tex!=0;
    ok=ok&&pixel(r,&s,&m,32,0,texels+4,0);
    ok=ok&&pixel(r,&s,&m,-32,0,texels,0);
    m.tile[0].masks=1;
    ok=ok&&pixel(r,&s,&m,-32,0,texels+4,0);
    m.tile[0].cms=1;
    ok=ok&&pixel(r,&s,&m,-32,0,texels,0);
    ok=ok&&pixel(r,&s,&m,64,0,texels+4,0);
    m.tile[0].cms=3;
    ok=ok&&pixel(r,&s,&m,-32,0,texels,0);
    m.tile[0].cms=0;m.tile[0].masks=0;
    m.tile[0].shifts=1;m.tile[0].uls=4;
    ok=ok&&pixel(r,&s,&m,128,0,texels+4,0);
    m.tile[0].shifts=15;m.tile[0].uls=0;
    ok=ok&&pixel(r,&s,&m,16,0,texels+4,0);
    m.tile[0].shifts=0;m.tile[0].mode=RG64_TILE_THREE_POINT;
    const uint8_t lower[4]={40,40,30,255},upper[4]={140,120,30,255};
    ok=ok&&pixel(r,&s,&m,8,8,lower,0);
    ok=ok&&pixel(r,&s,&m,24,24,upper,1);
    /* Vary both axes, including negative upper-half deltas and the
     * exact diagonal. All samples use the real GLES shader. */
    const int fractions[][2]={{0,0},{0,31},{31,0},{31,31},{1,30},{1,31},{1,1},
        {15,16},{16,16},{16,17},{17,15},{30,1},{30,2},{7,24},{7,25},{7,26}};
    for(unsigned i=0;i<sizeof fractions/sizeof fractions[0];i++){
        uint8_t want[4];int u=fractions[i][0],v=fractions[i][1];
        reference_three(u,v,want);
        ok=ok&&pixel(r,&s,&m,(float)u,(float)v,want,0);
    }
    /* Upper triangle crossing a negative masked boundary. Mirror/clamp
     * still apply to each selected corner, not to the interpolation. */
    m.tile[0].masks=1;m.tile[0].maskt=1;
    ok=ok&&pixel(r,&s,&m,-8,-8,lower,0);
    m.tile[0].cms=1;m.tile[0].cmt=1;
    ok=ok&&pixel(r,&s,&m,-8,-8,texels,0);
    m.tile[0].cms=0;m.tile[0].cmt=0;m.tile[0].masks=0;m.tile[0].maskt=0;
    /* Read TEXEL1 using its own tile rather than tile 0. */
    s.texture=0;m.texture1=tex;
    m.combine_w1=(m.combine_w1&~((7u<<6)|7u))|(2u<<6)|2u;
    m.tile[1]=(rg64_tile){.mode=RG64_TILE_POINT,.clip_width=2,.clip_height=2,.ult=4};
    ok=ok&&pixel(r,&s,&m,32,32,texels+4,0);
    rg64_texture_delete(r,tex);rg64_destroy(r);
    if(ok)puts("N64 point/three-point, negative coordinates, wrap, mirror, clamp, shift, tile1 and scissor passed");
    return ok?0:1;
}
