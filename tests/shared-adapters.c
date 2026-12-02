/* Exercise the two intentionally distinct input ABIs on the same core.
 * Compose independent frames into a stacked drawable without CPU copies. */
#include "rgds64_miyoo64_frame.h"
#include "rg64_fast3d.h"
#include <stdio.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"shared adapters:%d %s\n",__LINE__,#x);goto done;}}while(0)
static void pack(uint8_t *p,float x,float y){
    float uv[2]={.5f,.5f},xyz[4]={x,y,.5f,1.f};
    const uint8_t color[4]={255,0,0,255};
    memcpy(p,uv,8);memcpy(p+8,color,4);memcpy(p+12,xyz,16);
}
int main(void){
    char error[512];rg64 *r=rg64_create(8,16,error,sizeof error);
    if(!r){fprintf(stderr,"%s\n",error);return 1;}
    int rc=1;rg64_hh_frame top={0};rg64_frame bottom={0};
    const float bg[4]={0,0,0,1};
    rg64_vertex scratch[3];rg64_state state={0};
    uint8_t packed[84];pack(packed,0,0);pack(packed+28,16,0);pack(packed+56,0,16);
    const float f3d[]={-1,-1,0,1,0,1,0, 3,-1,0,1,0,1,0, -1,3,0,1,0,1,0};
    CHECK(rg64_hh_frame_open(&top,r,8,8)&&rg64_frame_open(&bottom,r,8,8));
    CHECK(rg64_f3d_frame_queue(&bottom,1u<<9,&state,0,f3d,21,1,scratch,3)==RG64_F3D_BAD_ARGUMENT);
    CHECK(rg64_hh_frame_begin(&top,bg));
    CHECK(rg64_hh_frame_draw(&top,&state,NULL,packed,sizeof packed,1,scratch,3));
    CHECK(rg64_hh_frame_end(&top));
    CHECK(rg64_frame_begin(&bottom,bg));
    CHECK(rg64_f3d_frame_queue(&bottom,1u<<9,&state,0,f3d,21,1,scratch,3)==RG64_F3D_OK);
    CHECK(rg64_f3d_frame_queue(&bottom,1u<<25,&state,0,f3d,21,1,scratch,3)==RG64_F3D_FOG);
    CHECK(rg64_frame_end(&bottom));
    CHECK(rg64_set_present_mode(r,RG64_PRESENT_TEXTURE));
    CHECK(rg64_frame_blit(&top,0,0,8,8,0));
    CHECK(rg64_frame_layer(&bottom,0,8,8,8,0));
    rg64_stats st;CHECK(rg64_get_stats(r,&st)&&st.readbacks==0);
    CHECK(rg64_bind_target(r,0,0));
    uint8_t p[4];const uint8_t red[4]={255,0,0,255},green[4]={0,255,0,255};
    CHECK(rg64_read_pixel(r,2,2,p)&&!memcmp(p,red,4));
    CHECK(rg64_read_pixel(r,2,10,p)&&!memcmp(p,green,4));
    puts("packed handheld and PC Fast3D share a renderer and compose two independent panels");
    rc=0;
done:rg64_frame_close(&bottom);rg64_hh_frame_close(&top);rg64_destroy(r);return rc;
}
