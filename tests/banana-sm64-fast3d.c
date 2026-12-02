#include <assert.h>
#include <stdio.h>
#include <string.h>
#define RGDS_TEXTURE_SLOTS 8
#include "gfx_pc.c"

static unsigned names,binds,uploads,draws,bound[2],active;
static uint8_t contents[RGDS_TEXTURE_SLOTS+1][16];
static unsigned widths[RGDS_TEXTURE_SLOTS+1],heights[RGDS_TEXTURE_SLOTS+1];
static uint32_t new_texture(void){assert(names<RGDS_TEXTURE_SLOTS);return ++names;}
static void select_texture(int tile,uint32_t name){
    assert(tile>=0&&tile<2&&name>0&&name<=RGDS_TEXTURE_SLOTS);
    active=(unsigned)tile;bound[tile]=name;binds++;
}
static void upload_texture(const uint8_t *rgba,int w,int h){
    unsigned n=bound[active];
    assert(n&&w>0&&h>0&&w*h<=4);
    widths[n]=(unsigned)w;heights[n]=(unsigned)h;
    memcpy(contents[n],rgba,(size_t)w*h*4);uploads++;
}
static void sampler(int tile,bool linear,uint32_t s,uint32_t t){
    (void)linear;(void)s;(void)t;active=(unsigned)tile;
}
static void draw_triangles(float *data,size_t len,size_t triangles){
    assert(data==buf_vbo&&len==6&&triangles==1);draws++;
}
static struct GfxRenderingAPI mock={
    .new_texture=new_texture,.select_texture=select_texture,.upload_texture=upload_texture,
    .set_sampler_parameters=sampler,.draw_triangles=draw_triangles
};
static void load(int tile,const uint8_t *bytes,unsigned size,unsigned pitch,unsigned format,unsigned bits){
    rdp.loaded_texture[tile].addr=bytes;rdp.loaded_texture[tile].size_bytes=size;
    rdp.texture_tile.line_size_bytes=pitch;rdp.texture_tile.fmt=format;rdp.texture_tile.siz=bits;
    import_texture(tile);
}
static void queue(void){buf_vbo_len=6;buf_vbo_num_tris=1;}
int main(void){
    gfx_rapi=&mock;
    static const uint8_t red[8]={0xf8,1,0xf8,1,0xf8,1,0xf8,1};
    static const uint8_t blue[8]={0,0x3f,0,0x3f,0,0x3f,0,0x3f};
    load(0,red,8,4,G_IM_FMT_RGBA,G_IM_SIZ_16b);
    assert(uploads==1&&widths[bound[0]]==2&&heights[bound[0]]==2);
    queue();
    load(0,red,8,4,G_IM_FMT_RGBA,G_IM_SIZ_16b);
    assert(draws==0&&uploads==1&&binds==1&&buf_vbo_len==6);
    load(0,red,8,8,G_IM_FMT_RGBA,G_IM_SIZ_16b);
    assert(draws==1&&uploads==2&&widths[bound[0]]==4&&heights[bound[0]]==1);
    load(1,blue,8,4,G_IM_FMT_RGBA,G_IM_SIZ_16b);
    const unsigned keep=bound[1];uint8_t saved[16];memcpy(saved,contents[keep],16);
    static uint8_t data[64][8];
    for(unsigned i=0;i<64;i++){
        data[i][0]=(uint8_t)i;
        load(0,data[i],8,4,G_IM_FMT_RGBA,G_IM_SIZ_16b);
        assert(bound[0]!=keep&&bound[1]==keep&&!memcmp(saved,contents[keep],16));
    }
    unsigned before=uploads;
    load(1,blue,8,4,G_IM_FMT_RGBA,G_IM_SIZ_16b);
    assert(uploads==before);
    static uint8_t palette[32]={0xf8,1};
    static const uint8_t ci[2]={0,0};
    rdp.texture_to_load.addr=palette;rdp.texture_to_load.siz=G_IM_SIZ_16b;
    gfx_dp_load_tlut(G_TX_LOADTILE,15);
    load(0,ci,2,1,G_IM_FMT_CI,G_IM_SIZ_4b);
    assert(contents[bound[0]][0]==255&&contents[bound[0]][1]==0);
    before=uploads;unsigned prior_draws=draws;
    queue();gfx_dp_load_tlut(G_TX_LOADTILE,15);
    load(0,ci,2,1,G_IM_FMT_CI,G_IM_SIZ_4b);
    assert(uploads==before&&draws==prior_draws&&buf_vbo_len==6);
    palette[0]=7;palette[1]=0xc1;
    gfx_dp_load_tlut(G_TX_LOADTILE,15);
    load(0,ci,2,1,G_IM_FMT_CI,G_IM_SIZ_4b);
    assert(uploads==before+1&&draws==prior_draws+1);
    assert(contents[bound[0]][0]==0&&contents[bound[0]][1]==255);
    puts("Prepared SM64 Fast3D: redundant load preserves batch, pitch changes upload, active tile survives eviction, changed TLUT refreshes pixels");
}
