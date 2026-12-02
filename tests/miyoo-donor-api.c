/* Run the same adapter against the actual SM64 or MK64 donor API and
 * gfx_cc implementation. No game assets, no modified core per title. */
#include "rg64_hh_donor.h"
#include "gfx_rendering_api.h"
#include "gfx_cc.h"
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"donor adapter:%d %s\n",__LINE__,#x);goto done;}}while(0)
static void pack(uint8_t *p,float x,float y){
    float uv[2]={.5f,.5f},pos[4]={x,y,.5f,1};
    memcpy(p,uv,8);memset(p+8,255,4);memcpy(p+12,pos,16);
}
int main(void){
    char error[512];rg64 *r=rg64_create(8,16,error,sizeof error);
    if(!r){fprintf(stderr,"%s\n",error);return 1;}
    rg64_hh_donor *s=NULL;rg64_frame hud={0};int rc=1;
    float packed[21];uint8_t *raw=(uint8_t *)packed;
    pack(raw,0,0);pack(raw+28,16,0);pack(raw+56,0,16);
    s=rg64_hh_donor_open(r,8,8,4,256,3,0);CHECK(s);
    struct GfxRenderingAPI *api=rg64_hh_donor_api(s);CHECK(api&&api->z_is_from_0_to_1());
    api->init();CHECK(api->create_and_load_new_shader(SHADER_TEXEL0<<9));
    bool used[2];uint8_t inputs;
    api->shader_get_info(api->lookup_shader(SHADER_TEXEL0<<9),&inputs,used);
    CHECK(!inputs&&used[0]&&!used[1]);
    uint32_t slot=api->new_texture();CHECK(slot==1);
    api->select_texture(0,slot);
    const uint8_t red[4]={255,0,0,255};
    api->upload_texture(red,1,1,3);
    api->set_sampler_parameters(0,false,2,2);
    api->start_frame();api->set_viewport(0,0,8,8);api->set_scissor(0,0,4,8);
    api->draw_triangles(packed,sizeof packed,1);api->end_frame();api->finish_render();
    const rg64_frame *game=rg64_hh_donor_ready(s);CHECK(game&&!rg64_hh_donor_error(s));
    const float green[4]={0,1,0,1};
    CHECK(rg64_frame_open(&hud,r,8,8)&&rg64_frame_begin(&hud,green)&&rg64_frame_end(&hud));
    CHECK(rg64_set_present_mode(r,RG64_PRESENT_TEXTURE));
    CHECK(rg64_present_color(r,game->color,0,0,8,8,0)&&rg64_frame_layer(&hud,0,8,8,8,0));
    CHECK(rg64_bind_target(r,0,0));
    uint8_t p[4];const uint8_t g[4]={0,255,0,255};
    CHECK(rg64_read_pixel(r,2,2,p)&&!memcmp(p,red,4));
    CHECK(rg64_read_pixel(r,6,2,p)&&!p[0]&&!p[1]&&!p[2]);
    CHECK(rg64_read_pixel(r,2,10,p)&&!memcmp(p,g,4));
    /* A real unsupported shader can be inventoried but never presented. */
    CHECK(api->create_and_load_new_shader((SHADER_TEXEL0<<9)|SHADER_OPT_FOG));
    api->start_frame();api->draw_triangles(packed,sizeof packed,1);
    api->end_frame();CHECK(rg64_hh_donor_error(s)&&strstr(rg64_hh_donor_error(s),"fog")&&!rg64_hh_donor_ready(s));
    rg64_hh_donor_close(s);s=NULL;
    s=rg64_hh_donor_open(r,8,8,2,64,3,0);CHECK(s);
    rg64_hh_donor_unsupported(s,"direct sprite hook");
    CHECK(rg64_hh_donor_error(s)&&!rg64_hh_donor_ready(s));
    puts("pinned donor callback draw, panel isolation, explicit unsupported gate passed");rc=0;
done:rg64_hh_donor_close(s);rg64_frame_close(&hud);rg64_destroy(r);return rc;
}
