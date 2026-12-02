#include "rgds_layout.h"
#include <assert.h>
#include <stdio.h>
int main(void){
    RgdsRect top,bottom,r;
    assert(rgds_layout_panels(1024,1536,1024,768,&top,&bottom));
    assert(top.w==1024&&top.h==768&&bottom.y==768&&bottom.h==768);
    assert(rgds_layout_fit(top,4,3,&r)&&r.x==0&&r.y==0&&r.w==1024&&r.h==768);
    assert(rgds_layout_fit((RgdsRect){10,20,800,480},4,3,&r)&&r.x==90&&r.y==20&&r.w==640&&r.h==480);
    assert(rgds_layout_panels(640,480,0,0,&top,&bottom)&&!bottom.h);
    assert(!rgds_layout_panels(640,480,640,0,&top,&bottom));
    assert(!rgds_layout_fit((RgdsRect){0,0,0,20},4,3,&r));
    puts("Native panel geometry and aspect fit passed");
}
