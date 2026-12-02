#include "rgds_tex_index.h"
#include <stdio.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"texture index line %d: %s\n",__LINE__,#x);return 1;}}while(0)
int main(void){
    RgdsTexIndex t={0};uint64_t keys[RGDS_TEX_SLOTS]={0},k=0;unsigned w[RGDS_TEX_SLOTS]={0},steps=0;
    for(unsigned i=0;i<RGDS_TEX_SLOTS;i++){
        while(rgds_tex_bucket(k,16,16)!=0)k++;
        keys[i]=k;w[i]=16;rgds_tex_set(&t,i,k++,16,16);
    }
    for(unsigned i=0;i<RGDS_TEX_SLOTS;i++)CHECK(rgds_tex_find(&t,keys[i],16,16,NULL)==(int)i);
    for(unsigned i=0;i<RGDS_TEX_SLOTS;i+=3){
        rgds_tex_set(&t,i,keys[i],32,16);w[i]=32;
        CHECK(rgds_tex_find(&t,keys[i],16,16,NULL)==-1);
    }
    for(unsigned i=0;i<RGDS_TEX_SLOTS;i++)CHECK(rgds_tex_find(&t,keys[i],w[i],16,NULL)==(int)i);
    memset(&t,0,sizeof t);
    for(unsigned i=0;i<RGDS_TEX_SLOTS;i++){keys[i]=i;rgds_tex_set(&t,i,i,16,16);}
    for(unsigned n=0;n<10000;n++){
        unsigned j=(n*17u)%RGDS_TEX_SLOTS;uint64_t old=keys[j];
        CHECK(rgds_tex_find(&t,old,16,16,&steps)==(int)j);
        if(n%3==0){rgds_tex_set(&t,j,1000+n,16,16);keys[j]=1000+n;CHECK(rgds_tex_find(&t,old,16,16,NULL)<0);}
    }
    CHECK(steps<40000);
    puts("texture index: collisions, dimensions, eviction and distributed lookup");return 0;
}
