/* Independent integer-coordinate coverage vectors and Z/blend boundaries.
 * No ROM, no reference image captured from this implementation. */
#include "rgds64.h"
#include <stdio.h>
#include <string.h>
#define W 8
#define H 8
#define CHECK(x) do{if(!(x)){fprintf(stderr,"rdp-raster:%d %s\n",__LINE__,#x);goto done;}}while(0)
enum { AA=8, IM_RD=64, WRAP=256, ZAP=512, SAVE=768, INTER=1024,
       XLU=2048, DEC=3072, CVG_ALPHA=4096, ALPHA_CVG=8192, FORCE=16384 };
static const uint8_t black[4]={0,0,0,0},red[4]={255,0,0,255},
 blue[4]={0,0,255,255},green[4]={0,255,0,128},clear_green[4]={0,255,0,16};
static const uint8_t blend_color[4]={0,0,0,0};
static const float clear[4]={0,0,0,0},opaque[4]={0,0,0,1};
static const rg64_material mat={.cycles=1,.combine_w0=(15u<<5)|31u,
 .combine_w1=(15u<<24)|(7u<<21)|(7u<<18)|(4u<<6)|(7u<<3)|4u};
static void tri(rg64_vertex v[3],float x,float y,float n,unsigned z,const uint8_t c[4]){
    for(unsigned i=0;i<3;i++){
        v[i]=(rg64_vertex){.position={2.f*(x+(i==1?n:0))/W-1.f,
          1.f-2.f*(y+(i==2?n:0))/H,2.f*z/262143.f-1.f,1.f}};
        memcpy(v[i].rgba,c,4);
    }
}
static int cv_at(rg64 *r,uint32_t id,int x,int y,unsigned want){
    uint32_t got=0;
    if(!rg64_read_coverage(r,id,x,y,&got)||got!=want){
        fprintf(stderr,"coverage (%d,%d): got %u want %u\n",x,y,got,want);return 0;
    }return 1;
}
static int rgb(rg64 *r,int x,int y,unsigned red,unsigned green,unsigned blue){
    uint8_t c[4];if(!rg64_read_pixel(r,x,y,c))return 0;
    if(c[0]!=red||c[1]!=green||c[2]!=blue){
        fprintf(stderr,"RGB (%d,%d): got %u %u %u want %u %u %u\n",
            x,y,c[0],c[1],c[2],red,green,blue);return 0;
    }return 1;
}
static int draw(rg64 *r,const rg64_state *s,rg64_vertex v[3],uint32_t low){
    return rg64_draw_rdp_triangle(r,s,&mat,v,0xf0,low,blend_color);
}
/* Triangle in quarter units: left=5 top=5 right diagonal x+y=22.
 * Evaluate the eight documented staggered samples with integer inequalities. */
static unsigned count(int x,int y){
    unsigned n=0;
    for(int row=0;row<4;row++)for(int col=0;col<2;col++){
        int sx=4*x+(row&1)+2*col,sy=4*y+row;
        n+=sx>=5&&sy>=5&&sx+sy<22;
    }return n;
}
int main(void){
    int rc=1;char err[512];rg64 *r=rg64_create(W,H,err,sizeof err);
    if(!r){fprintf(stderr,"%s\n",err);return 1;}
    CHECK(rg64_enable_sampled_depth(r));
    uint32_t c=rg64_color_create(r,W,H),c2=rg64_color_create(r,W,H),
        z=rg64_depth_create(r,W,H),z2=rg64_depth_create(r,W,H);
    CHECK(c&&c2&&z&&z2&&rg64_bind_target(r,c,z)&&rg64_begin(r,clear));
    const rg64_state plain={.affine_shade=1},write={.depth_write=1,.affine_shade=1},
       test={.depth_test=1,.affine_shade=1};
    rg64_vertex v[3];rg64_stats before,after;
    for(unsigned reverse=0;reverse<2;reverse++){
        CHECK(rg64_begin(r,clear));
        tri(v,1.25f,1.25f,3,240000,red);
        if(reverse){rg64_vertex t=v[1];v[1]=v[2];v[2]=t;}
        CHECK(rg64_get_stats(r,&before)&&draw(r,&plain,v,AA|IM_RD|WRAP)&&rg64_get_stats(r,&after));
        CHECK(after.readbacks==before.readbacks);
        unsigned edge=0;
        for(int y=0;y<H;y++)for(int x=0;x<W;x++){
            unsigned n=count(x,y);CHECK(cv_at(r,c,x,y,n?n&7u:UINT32_MAX));
            if(n&&!(4*x+2>=5&&4*y+2>=5&&4*x+4*y+4<22))edge++;
        }CHECK(edge>0);
    }
    CHECK(rg64_copy_color(r,c2,c)&&cv_at(r,c2,1,1,count(1,1)&7u));
    /* Preserve hidden bits across overlap, and clear/import only on affected writes. */
    CHECK(draw(r,&plain,v,AA|IM_RD|WRAP)&&cv_at(r,c,1,1,(2*count(1,1))&7u));
    CHECK(draw(r,&plain,v,AA|IM_RD|SAVE)&&cv_at(r,c,1,1,(2*count(1,1))&7u));
    CHECK(draw(r,&plain,v,AA|IM_RD|ZAP)&&cv_at(r,c,1,1,7));
    CHECK(rg64_scissor(r,1,1,1,1)&&rg64_clear(r,RG64_CLEAR_COLOR,clear,0)&&cv_at(r,c,1,1,UINT32_MAX));
    CHECK(cv_at(r,c,2,2,7));
    CHECK(rg64_begin(r,clear));
    tri(v,-1,-1,20,240000,green);
    CHECK(draw(r,&plain,v,AA|IM_RD|WRAP|CVG_ALPHA|ALPHA_CVG)&&cv_at(r,c,3,3,4));
    CHECK(rg64_begin(r,clear));tri(v,-1,-1,20,240000,clear_green);
    CHECK(draw(r,&plain,v,AA|IM_RD|CVG_ALPHA)&&cv_at(r,c,3,3,UINT32_MAX));
    /* Test packed-Z quantization and all four modes with full/known coverage. */
    CHECK(rg64_begin(r,opaque));tri(v,-1,-1,20,240000,blue);
    CHECK(draw(r,&write,v,ZAP|IM_RD)&&cv_at(r,c,3,3,7)&&rgb(r,3,3,0,0,255));
    tri(v,-1,-1,20,240000,red);
    CHECK(draw(r,&test,v,AA|IM_RD|ZAP)&&rgb(r,3,3,0,0,255)); /* OPA overflow */
    CHECK(draw(r,&test,v,AA|IM_RD|ZAP|XLU)&&rgb(r,3,3,0,0,255)); /* equal XLU */
    CHECK(draw(r,&test,v,AA|IM_RD|ZAP|DEC)&&rgb(r,3,3,255,0,0));
    tri(v,-1,-1,20,240016,blue);
    CHECK(draw(r,&test,v,AA|IM_RD|ZAP|DEC)&&rgb(r,3,3,255,0,0)); /* outside DZ */
    tri(v,-1,-1,20,239996,blue);
    CHECK(draw(r,&test,v,AA|IM_RD|WRAP|INTER)&&cv_at(r,c,3,3,3)); /* 4 samples */
    CHECK(rg64_copy_depth(r,z2,z)&&rg64_bind_target(r,c,z2));
    tri(v,-1,-1,20,240000,red);
    CHECK(draw(r,&test,v,AA|IM_RD|ZAP|DEC)&&rgb(r,3,3,255,0,0));
    CHECK(rg64_clear(r,RG64_CLEAR_DEPTH,NULL,1));
    tri(v,-1,-1,20,240000,blue);
    CHECK(draw(r,&test,v,AA|IM_RD|ZAP|DEC)&&rgb(r,3,3,255,0,0)); /* far is not receiver */
    CHECK(draw(r,&test,v,AA|IM_RD|ZAP|XLU)&&rgb(r,3,3,0,0,255));
    /* Force-blended pixel alpha 128: weights 16 and 16, MEM blue=248,
     * green=255. Both quantize to RGB5=15 (expanded 123). */
    tri(v,-1,-1,20,240000,green);
    CHECK(draw(r,&plain,v,AA|IM_RD|ZAP|FORCE|(1u<<22))&&rgb(r,3,3,0,123,123));
    /* Two-cycle FOG*SHADE_A + PIXEL*(1-SHADE_A), then IN. Both
     * combine cycles select shade. Red fog and blue shade at alpha 128
     * produce 127/127 before RGB555 expansion (123/123). */
    rg64_material two=mat;two.cycles=2;
    two.combine_w0=(15u<<20)|(31u<<15)|(7u<<12)|(7u<<9)|(15u<<5)|31u;
    two.combine_w1=(15u<<28)|(15u<<24)|(7u<<21)|(7u<<18)|(4u<<15)|(7u<<12)|(4u<<9)|(4u<<6)|(7u<<3)|4u;
    memcpy(two.fog_color,red,4);
    const uint8_t fogshade[4]={0,0,255,128};
    CHECK(rg64_begin(r,opaque));tri(v,-1,-1,20,240000,fogshade);
    CHECK(rg64_draw_rdp_triangle(r,&plain,&two,v,0xf0,IM_RD|ZAP|(3u<<30)|(2u<<26),blend_color));
    CHECK(rgb(r,3,3,123,0,123));
    /* An ordinary draw invalidates only the touched hidden bits. */
    tri(v,1,1,3,240000,black);
    CHECK(rg64_draw_material(r,&plain,&mat,v,3)&&cv_at(r,c,1,1,UINT32_MAX)&&cv_at(r,c,6,6,7));
    CHECK(!rg64_draw_rdp_triangle(r,&plain,&mat,v,0x80,0,blend_color)); /* stochastic dither */
    CHECK(rg64_begin(r,clear)); /* unsupported command did not poison context */
    /* Nonuniform depth, subregion and row order; compare the one-region
     * encoding draw/readback with independently requested point samples. */
    uint32_t upload[W*H],region[3*4];
    for(unsigned i=0;i<W*H;i++){
        unsigned depth=(i+1)*4000;
        upload[i]=(depth<<14)|(depth>>4);
    }
    CHECK(rg64_depth_upload(r,z2,upload,W*H)&&rg64_scissor(r,1,1,3,3));
    CHECK(rg64_get_stats(r,&before)&&rg64_read_depth18_region(r,z2,2,1,3,4,region,12)&&rg64_get_stats(r,&after));
    CHECK(after.readbacks==before.readbacks+1&&after.target_switches==before.target_switches);
    for(int y=0;y<4;y++)for(int x=0;x<3;x++){
        uint32_t point=0;
        CHECK(rg64_read_depth18(r,z2,x+2,4-y,&point)&&point==region[y*3+x]);
        CHECK(point==(unsigned)((3+y)*W+3+x)*4000u);
    }
    CHECK(!rg64_read_depth18_region(r,z2,7,7,2,2,region,12));
    puts("RDP projected: independent 8-sample masks, persistent coverage, all four Z modes, ordered RGB555 blend, no draw readbacks");
    rc=0;
done:rg64_destroy(r);return rc;
}
