#include "rgds64_miyoo64.h"
#include <stdio.h>
#include <string.h>
#include <math.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"failed: %s at %d\n",#x,__LINE__); return 1; } } while(0)
static void putf(unsigned char *p,float f){memcpy(p,&f,4);}
static void vertex(unsigned char *p,float x,float y,float z,float invw,float u,float v){
    putf(p,u);putf(p+4,v);p[8]=255;p[9]=0;p[10]=0;p[11]=255;
    putf(p+12,x);putf(p+16,y);putf(p+20,z);putf(p+24,invw);
}
int main(void){
    unsigned char raw[85],*p=raw+1; /* unaligned byte stream */
    rg64_vertex v[3];
    vertex(p,0,64,.25f,1,0,1);
    vertex(p+28,64,64,.25f,.5f,1,1);
    vertex(p+56,32,0,.25f,.25f,.5f,0);
    CHECK(rg64_hh_convert(p,84,1,64,64,1,v,3)==RG64_HH_OK);
    CHECK(v[0].position[0]==-1&&v[0].position[1]==-1&&v[0].position[2]==-.5f);
    CHECK(v[1].position[0]==2&&v[1].position[3]==2&&v[2].position[1]==4);
    CHECK(v[2].uv[0]==.5f&&v[2].rgba[0]==255);
    p[28+9]=255;
    CHECK(rg64_hh_convert(p,84,1,64,64,1,v,3)==RG64_HH_OK);
    CHECK(rg64_hh_convert(p,84,1,64,64,0,v,3)==RG64_HH_OK);
    CHECK(v[1].position[3]==1&&v[1].rgba[1]==255);
    putf(p+24,0);
    CHECK(rg64_hh_convert(p,84,1,64,64,1,v,3)==RG64_HH_OK);
    CHECK(v[0].position[3]==1&&v[1].position[3]==1&&v[2].position[3]==1);
    CHECK(rg64_hh_convert(p,83,1,64,64,1,v,3)==RG64_HH_BAD_ARGUMENT);
    CHECK(rg64_hh_convert(p,84,1,64,64,1,v,2)==RG64_HH_BAD_ARGUMENT);
    CHECK(rg64_hh_convert(p,84,SIZE_MAX,64,64,1,v,3)==RG64_HH_BAD_ARGUMENT);
    putf(p+20,NAN);
    CHECK(rg64_hh_convert(p,84,1,64,64,0,v,3)==RG64_HH_BAD_VERTEX);
    vertex(p,0,64,.25f,1,0,1);p[28+9]=0;
    CHECK(rg64_hh_convert(p,84,1,64,64,0,v,3)==RG64_HH_OK);
    char error[512];
    rg64 *r=rg64_create(64,64,error,sizeof error);
    if(!r){fprintf(stderr,"%s\n",error);return 1;}
    float clear[4]={0,0,0,1};rg64_state s={.depth_test=1,.depth_write=1,.affine_shade=1};unsigned char pixels[64*64*4];
    CHECK(rg64_begin(r,clear));
    CHECK(rg64_submit(r,&s,v,3));
    CHECK(rg64_read_rgba(r,pixels,sizeof pixels));
    CHECK(pixels[(32*64+32)*4]==255 && pixels[(32*64+32)*4+1]==0);
    CHECK(pixels[(60*64+2)*4]==0);
    /* Vary shade and reciprocal W independently: donor shade is affine
       but texture coordinates remain perspective-correct. */
    vertex(p,0,64,.25f,1,0,1);
    vertex(p+28,64,64,.25f,.5f,1,1);
    vertex(p+56,32,0,.25f,.25f,.5f,0);
    p[56+8]=0;p[56+9]=255;
    CHECK(rg64_hh_convert(p,84,1,64,64,1,v,3)==RG64_HH_OK);
    const size_t sample=(32*64+32)*4;
    CHECK(rg64_begin(r,clear));CHECK(rg64_draw(r,&s,v,3));
    CHECK(rg64_read_rgba(r,pixels,sizeof pixels));
    CHECK(pixels[sample+1]>=128&&pixels[sample+1]<=131);
    /* One-cycle mode evaluates the second selector bank: D=SHADE for RGB/A. */
    rg64_material m={.cycles=1,.combine_w0=(15u<<5)|31u,
        .combine_w1=(15u<<24)|(7u<<21)|(7u<<18)|(4u<<6)|(7u<<3)|4u};
    CHECK(rg64_begin(r,clear));CHECK(rg64_draw_material(r,&s,&m,v,3));
    CHECK(rg64_read_rgba(r,pixels,sizeof pixels));
    CHECK(pixels[sample+1]>=128&&pixels[sample+1]<=131);
    /* Switch back to original perspective shade; batching must flush. */
    CHECK(rg64_begin(r,clear));CHECK(rg64_submit(r,&s,v,3));
    s.affine_shade=0;CHECK(rg64_submit(r,&s,v,3));
    CHECK(rg64_read_rgba(r,pixels,sizeof pixels));
    CHECK(pixels[sample+1]<100);
    rg64_destroy(r);
    puts("Miyoo64 packed vertices: conversion, perspective, validation and GPU draw passed");
    return 0;
}
