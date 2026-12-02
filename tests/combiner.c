#include "rgds64.h"
#include "combiner.h"
#include <stdio.h>
#include <string.h>

typedef struct {uint32_t a,b,c,d,aa,ab,ac,ad;} Cycle;
static void pack(rg64_material *m,Cycle x,Cycle y){
    m->combine_w0=(x.a<<20)|(x.c<<15)|(x.aa<<12)|(x.ac<<9)|(y.a<<5)|y.c;
    m->combine_w1=(x.b<<28)|(y.b<<24)|(y.aa<<21)|(y.ac<<18)|
        (x.d<<15)|(x.ab<<12)|(x.ad<<9)|(y.d<<6)|(y.ab<<3)|y.ad;
}
static int test(rg64 *r,rg64_state *s,rg64_material *m,const uint8_t t0[4],
                const uint8_t t1[4],const uint8_t expected[4],int rejected){
    const uint8_t shade[4]={128,128,128,255};
    const float clear[4]={0,0,0,0};
    rg64_vertex v[3]={{{-1,-1,0,1},{0,0},{128,128,128,255}},
                      {{1,-1,0,1},{1,0},{128,128,128,255}},
                      {{0,1,0,1},{0.5f,1},{128,128,128,255}}};
    uint8_t cpu[4],pixels[8*8*4];
    if(!rg64_combiner_eval(m,t0,t1,shade,cpu)||memcmp(cpu,expected,4)){
        fprintf(stderr,"CPU combiner mismatch\n");return 0;
    }
    if(!rg64_begin(r,clear)||!rg64_draw_material(r,s,m,v,3)||!rg64_read_rgba(r,pixels,sizeof pixels)){
        fprintf(stderr,"draw failed\n");return 0;
    }
    const uint8_t black[4]={0};
    const uint8_t *want=rejected?black:expected,*got=pixels+(4*8+4)*4;
    if(memcmp(got,want,4)){
        fprintf(stderr,"GPU mismatch: got %u %u %u %u expected %u %u %u %u\n",
            got[0],got[1],got[2],got[3],want[0],want[1],want[2],want[3]);return 0;
    }
    return 1;
}
static int test_dither(rg64 *r){
    static const unsigned b[16]={0,8,2,10,12,4,14,6,3,11,1,9,15,7,13,5};
    rg64_state s={0};rg64_material m={.cycles=1,.alpha_compare=3};
    const Cycle prim={15,15,31,3,7,7,7,3};
    pack(&m,prim,prim);
    m.primitive[0]=255;m.primitive[3]=128;
    const float clear[4]={0,0,0,0};
    const rg64_vertex v[6]={
        {{-1,-1,0,1},{0,0},{255,255,255,255}},{{1,-1,0,1},{0,0},{255,255,255,255}},
        {{1,1,0,1},{0,0},{255,255,255,255}},{{-1,-1,0,1},{0,0},{255,255,255,255}},
        {{1,1,0,1},{0,0},{255,255,255,255}},{{-1,1,0,1},{0,0},{255,255,255,255}}
    };
    uint8_t pixels[8*8*4];
    if(!rg64_begin(r,clear)||!rg64_draw_material(r,&s,&m,v,6)||!rg64_read_rgba(r,pixels,sizeof pixels))return 0;
    for(unsigned y=0;y<8;y++)for(unsigned x=0;x<8;x++){
        unsigned expected=128>=16*b[((7-y)&3)*4+(x&3)]+8?255:0;
        if(pixels[(y*8+x)*4]!=expected){fprintf(stderr,"Bayer mismatch at %u,%u\n",x,y);return 0;}
    }
    return 1;
}
int main(void){
    char error[1024];
    rg64 *r=rg64_create(8,8,error,sizeof error);
    if(!r){fprintf(stderr,"%s\n",error);return 1;}
    const uint8_t t0[4]={200,100,50,200},t1[4]={128,128,128,255};
    uint32_t a=rg64_texture_create(r,1,1,t0),b=rg64_texture_create(r,1,1,t1);
    int ok=a&&b;
    rg64_state s={.texture=a};
    rg64_material m={.cycles=1,.texture1=b};
    Cycle copy={15,15,31,1,7,7,7,1};
    pack(&m,copy,copy);
    ok=ok&&test(r,&s,&m,t0,t1,t0,0);
    rg64_stats before,after;
    ok=ok&&rg64_get_stats(r,&before)&&test(r,&s,&m,t0,t1,t0,0)&&rg64_get_stats(r,&after);
    ok=ok&&before.uniform_updates==after.uniform_updates&&before.program_binds==after.program_binds&&
       before.texture_binds==after.texture_binds;
    m.alpha_compare=1;m.alpha_threshold=201;
    ok=ok&&test(r,&s,&m,t0,t1,t0,1);
    m.alpha_compare=0;m.cycles=2;
    /* cycle 0 = TEXEL0*SHADE, alpha TEXEL0. Cycle 1 = COMBINED*TEXEL0+ENV.
       The donor remaps cycle-1 TEXEL0 to tile 1. */
    Cycle first={1,15,4,7,7,7,7,1},second={0,15,1,5,7,7,7,0};
    pack(&m,first,second);
    m.environment[0]=10;m.environment[1]=20;m.environment[2]=30;
    const uint8_t dual[4]={60,45,43,200};
    ok=ok&&test(r,&s,&m,t0,t1,dual,0);
    m.environment[0]=20;
    const uint8_t changed[4]={70,45,43,200};
    ok=ok&&test(r,&s,&m,t0,t1,changed,0);
    /* Negative intermediate: (0-TEXEL0)*SHADE + ENV. */
    m.cycles=1;
    Cycle negative={15,1,4,5,7,7,7,6};
    pack(&m,copy,negative);
    m.environment[0]=120;m.environment[1]=70;m.environment[2]=25;
    const uint8_t neg[4]={20,20,0,255};
    ok=ok&&test(r,&s,&m,t0,t1,neg,0);
    /* Fog uses shade alpha; existing test vertices use alpha 255.
       Fully fogged RGB is exact and combiner alpha is unchanged. */
    m.fog_blend=1;m.fog_color[0]=16;m.fog_color[1]=64;m.fog_color[2]=128;
    const uint8_t fogged[4]={16,64,128,255};
    ok=ok&&test(r,&s,&m,t0,t1,fogged,0);
    m.fog_blend=0;
    ok=ok&&test(r,&s,&m,t0,t1,neg,0)&&test_dither(r);
    /* The unused first-cycle RGB A selector creates distinct cache keys
       while D supplies the same primitive color in both cycles. Exercise
       more than the 64-entry cache, then re-render the evicted first key. */
    rg64_material stress={.cycles=1};
    const Cycle prim={15,15,31,3,7,7,7,3};
    const uint8_t expected[4]={17,63,129,255};
    memcpy(stress.primitive,expected,4);
    rg64_state plain={0};
    rg64_stats cold,warm;
    ok=ok&&rg64_get_stats(r,&cold);
    for(unsigned i=0;i<80&&ok;i++){
        Cycle unused=prim;unused.a=i&15;unused.c=(i>>4)&31;unused.b=13;
        pack(&stress,unused,prim);
        ok=test(r,&plain,&stress,t0,t1,expected,0);
    }
    ok=ok&&rg64_get_stats(r,&warm)&&warm.shader_misses-cold.shader_misses==80;
    Cycle unused=prim;unused.a=0;unused.c=0;unused.b=13;
    pack(&stress,unused,prim);
    ok=ok&&test(r,&plain,&stress,t0,t1,expected,0)&&rg64_get_stats(r,&cold)&&
       cold.shader_misses==warm.shader_misses+1;
    ok=ok&&test(r,&plain,&stress,t0,t1,expected,0)&&rg64_get_stats(r,&warm)&&
       warm.shader_hits==cold.shader_hits+1;
    rg64_texture_delete(r,a);rg64_texture_delete(r,b);rg64_destroy(r);
    /* A newly created context must not reuse an old GLuint. */
    r=rg64_create(8,8,error,sizeof error);
    if(!r)return 1;
    ok=ok&&test(r,&plain,&stress,t0,t1,expected,0);
    rg64_destroy(r);
    if(ok)puts("N64 selector, dual-cycle remap, alpha threshold, uniform reuse and signed math passed");
    return ok?0:1;
}
