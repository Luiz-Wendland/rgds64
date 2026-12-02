#include "rgds_pixels.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static void verify(size_t w,size_t h){
    uint32_t page[18]={0};
    page[0]=0xdeadbeef;page[w*h+1]=0xabcdef12;
    uint32_t *p=page+1;
    for(size_t i=0;i<w*h;i++)p[i]=0x120000u+(uint32_t)i*257u;
    rgds_rgb_page_to_rgba_bottom_up(p,w,h);
    assert(page[0]==0xdeadbeef&&page[w*h+1]==0xabcdef12);
    const uint8_t *bytes=(const uint8_t *)p;
    for(size_t y=0;y<h;y++)for(size_t x=0;x<w;x++){
        uint32_t rgb=0x120000u+(uint32_t)((h-1-y)*w+x)*257u;
        size_t i=(y*w+x)*4;
        assert(bytes[i]==(uint8_t)(rgb>>16)&&bytes[i+1]==(uint8_t)(rgb>>8)&&
            bytes[i+2]==(uint8_t)rgb&&bytes[i+3]==255);
    }
}
int main(void){
    verify(4,4);verify(3,3);verify(1,1);verify(4,1);
    puts("In-place RGB -> RGBA orientation and bounds passed");
}
