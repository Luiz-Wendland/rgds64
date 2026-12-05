#include "rgds_recon_gfx.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void) {
    const uint8_t raw[8]={0x12,0x34,0xab,0xcd,0x80,0x01,0xfe,0xdc};
    const uint64_t generated64[1]={UINT64_C(0x1234abcd8001fedc)};
    const uint32_t generated32[2]={UINT32_C(0x1234abcd),UINT32_C(0x8001fedc)};
    _Alignas(8) uint8_t out[24];
    for (int fmt=RGDS_TEX_FMT_RGBA16; fmt<=RGDS_TEX_FMT_I8; ++fmt) {
        for (size_t word=4;word<=8;word+=4) {
            rgds_gfx_texture_desc_t d={.format=fmt,.offset=word==4?4:0,.size_bytes=8,.has_tlut=true};
            size_t n=0,a=0;
            memset(out,0xcc,sizeof(out));
            assert(rgds_gfx_reconstruct_texture(&d,raw,sizeof(raw),out,sizeof(out),&n,&a)==RGDS_OK);
            assert(n==8 && a==word && out[8]==0xcc);
            assert(!memcmp(out,word==4?(const void*)generated32:(const void*)generated64,8));
            for (size_t k=0;k<8;++k) assert(out[k^(word-1)]==raw[k]);
            memcpy(out+1,raw,8);
            assert(rgds_gfx_reconstruct_texture(&d,out+1,8,out,sizeof(out),NULL,NULL)==RGDS_OK);
            assert(!memcmp(out,word==4?(const void*)generated32:(const void*)generated64,8));
        }
    }
    rgds_gfx_texture_desc_t d={.format=RGDS_TEX_FMT_CI4,.offset=0,.size_bytes=8};
    memset(out,0xcc,sizeof(out)); size_t n=99,a=99;
    assert(rgds_gfx_reconstruct_texture(&d,raw,8,out,8,&n,&a)==RGDS_ERR_BAD_STATE);
    assert(out[0]==0xcc && n==99 && a==99);
    d.has_tlut=true;
    assert(rgds_gfx_reconstruct_texture(&d,raw,8,out+1,8,&n,&a)==RGDS_ERR_INVALID_ARG);
    assert(rgds_gfx_reconstruct_texture(&d,raw,8,out,7,&n,&a)==RGDS_ERR_RESOURCE_LIMIT);
    assert(rgds_gfx_reconstruct_texture(&d,raw,7,out,8,&n,&a)==RGDS_ERR_INVALID_ARG);
    d.format=(rgds_gfx_tex_fmt_t)99;
    assert(rgds_gfx_reconstruct_texture(&d,raw,8,out,8,&n,&a)==RGDS_ERR_INVALID_ARG);
    assert(out[0]==0xcc && n==99 && a==99);
    puts("PASS: all nine formats match compiler u32/u64 arrays and donor swizzle");
    return 0;
}
