#define _POSIX_C_SOURCE 200809L
#include "rgds64.h"
#include <GLES3/gl3.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define W 64
#define H 64
#define CHECK(x) do{if(!(x)){fprintf(stderr,"region-copy:%d %s\n",__LINE__,#x);goto done;}}while(0)
static uint64_t depth_pixels,color_pixels;
void __real_glBlitFramebuffer(GLint,GLint,GLint,GLint,GLint,GLint,GLint,GLint,GLbitfield,GLenum);
void __wrap_glBlitFramebuffer(GLint x,GLint y,GLint x1,GLint y1,GLint a,GLint b,GLint a1,GLint b1,GLbitfield mask,GLenum filter){
    uint64_t pixels=(uint64_t)abs(x1-x)*(uint64_t)abs(y1-y);
    if(mask&GL_DEPTH_BUFFER_BIT)depth_pixels+=pixels;
    if(mask&GL_COLOR_BUFFER_BIT)color_pixels+=pixels;
    __real_glBlitFramebuffer(x,y,x1,y1,a,b,a1,b1,mask,filter);
}
static void tri(rg64_vertex v[3],float x,float y,float size,float z,const uint8_t rgba[4]){
    const float dx[3]={0,1,0},dy[3]={0,0,1};
    for(int i=0;i<3;i++){
        float w=i==1?2.f:1.f;
        v[i]=(rg64_vertex){.position={(2*(x+dx[i]*size)/W-1)*w,(2*(y+dy[i]*size)/H-1)*w,z*w,w}};
        memcpy(v[i].rgba,rgba,4);
    }
}
typedef struct{uint8_t out[W*H*4];uint64_t depth,metadata,blend,blits;} Result;
static int run(int region,Result *out){
    int rc=1;rg64 *r=NULL;
    CHECK(!setenv("RG64_RECEIVER_DZ","1",1)&&!setenv("RG64_DECAL_DIRECT","0",1)&&
          !setenv("RG64_DECAL_REGION",region?"1":"0",1)&&!setenv("RG64_MEMORY_BLEND_REGION",region?"1":"0",1));
    char error[512];r=rg64_create(W,H,error,sizeof error);CHECK(r&&rg64_enable_sampled_depth(r));
    uint32_t color=rg64_color_create(r,W,H),z=rg64_depth_create(r,W,H),z2=rg64_depth_create(r,W,H);
    const float clear[4]={0,0,0,1};
    const uint8_t blue[4]={0,0,255,255},red[4]={255,0,0,255},green[4]={0,255,0,96};
    const rg64_state writer={.depth_test=1,.depth_write=1,.affine_shade=1},
        decal={.depth_test=1,.affine_shade=1},blend={.blend=1,.affine_shade=1};
    const rg64_material shade={.cycles=1,.combine_w0=(15u<<5)|31u,
        .combine_w1=(15u<<24)|(7u<<21)|(7u<<18)|(4u<<6)|(7u<<3)|4u};
    rg64_vertex v[3];
    CHECK(color&&z&&z2&&rg64_bind_target(r,color,z)&&rg64_begin(r,clear));
    tri(v,0,0,128,0,blue);CHECK(rg64_draw_material(r,&writer,&shade,v,3));
    depth_pixels=color_pixels=0;
    tri(v,5,5,6,0,red);CHECK(rg64_submit_resident_decal(r,&decal,&shade,v,3)&&rg64_flush(r));
    CHECK(rg64_submit_resident_decal(r,&decal,&shade,v,3)&&rg64_flush(r));
    CHECK(rg64_decal_depth_blits(r)==1);
    tri(v,12,12,6,0,red);CHECK(rg64_submit_resident_decal(r,&decal,&shade,v,3)&&rg64_flush(r));
    /* Scissored depth writes invalidate the same source; far should
     * reject the next decal, including previously copied pixels. */
    CHECK(rg64_scissor(r,4,H-16,12,12)&&rg64_clear(r,RG64_CLEAR_DEPTH,NULL,1.f));
    tri(v,5,5,6,0,blue);CHECK(rg64_submit_resident_decal(r,&decal,&shade,v,3)&&rg64_flush(r));
    CHECK(rg64_bind_target(r,color,z2)&&rg64_clear(r,RG64_CLEAR_DEPTH,NULL,1.f));
    tri(v,22,22,8,0,red);CHECK(rg64_submit_resident_decal(r,&decal,&shade,v,3)&&rg64_flush(r));
    out->depth=depth_pixels;out->metadata=color_pixels;out->blits=rg64_decal_depth_blits(r);
    /* Rebind original Z. Distinct regions and overlapping primitives
     * require current memory color on every triangle. */
    CHECK(rg64_bind_target(r,color,z)&&rg64_set_material_quantization(r,RG64_COLOR_RGBA5551)&&
          rg64_set_material_memory_blend(r,1));
    color_pixels=0;
    tri(v,6,6,7,0,green);CHECK(rg64_submit_material(r,&blend,&shade,v,3));
    CHECK(rg64_submit_material(r,&blend,&shade,v,3));
    CHECK(rg64_scissor(r,10,H-22,12,12));
    tri(v,-20,-20,40,0,green);CHECK(rg64_submit_material(r,&blend,&shade,v,3)&&rg64_flush(r));
    tri(v,14,14,9,0,green);CHECK(rg64_submit_material(r,&blend,&shade,v,3)&&rg64_flush(r));
    out->blend=color_pixels;
    rg64_stats stats;CHECK(rg64_get_stats(r,&stats)&&stats.readbacks==0);
    CHECK(rg64_read_rgba(r,out->out,sizeof out->out));
    /* Receiver interior remains red where the far-clear rejected blue. */
    CHECK(out->out[4*(6*W+6)]>0);
    rc=0;
done:rg64_destroy(r);return rc==0;
}
int main(void){
    Result full={0},region={0};
    if(!run(0,&full)||!run(1,&region))return 1;
    if(memcmp(full.out,region.out,sizeof full.out)||!region.depth||!region.blend||
       region.depth>=full.depth||region.metadata>=full.metadata||region.blend>=full.blend){
        fputs("regional copies must reduce submitted area with byte-identical RGBA\n",stderr);return 1;
    }
    printf("regional copy pixels: depth %llu -> %llu, DZ %llu -> %llu, color %llu -> %llu; snapshots %llu -> %llu; RGBA identical\n",
      (unsigned long long)full.depth,(unsigned long long)region.depth,
      (unsigned long long)full.metadata,(unsigned long long)region.metadata,
      (unsigned long long)full.blend,(unsigned long long)region.blend,
      (unsigned long long)full.blits,(unsigned long long)region.blits);
    return 0;
}
