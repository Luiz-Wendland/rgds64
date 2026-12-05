#include "rgds_rom_wire.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void put32(uint8_t* p, uint32_t x) {
    p[0]=x>>24; p[1]=x>>16; p[2]=x>>8; p[3]=x;
}
static size_t literal(uint8_t* p, const char* str) {
    size_t n=strlen(str); assert(n<=8);
    memset(p,0,16); memcpy(p,"Yaz0",4); put32(p+4,(uint32_t)n);
    p[16]=0xff; memcpy(p+17,str,n); return 17+n;
}
static void row(uint8_t* p, uint32_t a,uint32_t b,uint32_t c,uint32_t d) {
    put32(p,a); put32(p+4,b); put32(p+8,c); put32(p+12,d);
}
int main(void) {
    uint8_t yaz[64]={0}, out[64]; size_t n=99, blocks=99;
    memcpy(yaz,"Yaz0",4); put32(yaz+4,5);
    yaz[16]=0x80; yaz[17]='A'; yaz[18]=0x20; yaz[19]=0;
    assert(rgds_rom_yaz0(yaz,20,NULL,0,&n)==RGDS_OK && n==5);
    assert(rgds_rom_yaz0(yaz,20,out,sizeof(out),&n)==RGDS_OK && !memcmp(out,"AAAAA",5));
    memset(out,0xcc,sizeof(out)); n=99;
    assert(rgds_rom_yaz0(yaz,19,out,sizeof(out),&n)==RGDS_ERR_INVALID_ARG && n==99 && out[0]==0xcc);
    assert(rgds_rom_yaz0(yaz,20,out,4,&n)==RGDS_ERR_RESOURCE_LIMIT && out[0]==0xcc);
    assert(rgds_rom_yaz0(yaz,20,yaz+4,20,&n)==RGDS_ERR_INVALID_ARG);
    put32(yaz+4,4);
    assert(rgds_rom_yaz0(yaz,20,out,sizeof(out),&n)==RGDS_ERR_INVALID_ARG && out[0]==0xcc);
    uint8_t yar[128]={0}; size_t first=literal(yar+12,"first"), second=literal(yar+12+first,"second");
    put32(yar,12); put32(yar+4,(uint32_t)first); put32(yar+8,(uint32_t)(first+second));
    assert(rgds_rom_yar(yar,sizeof(yar),NULL,0,&n,&blocks)==RGDS_OK && n==11 && blocks==2);
    assert(rgds_rom_yar(yar,sizeof(yar),out,sizeof(out),&n,&blocks)==RGDS_OK && !memcmp(out,"firstsecond",11));
    memset(out,0xcc,sizeof(out)); n=blocks=99;
    assert(rgds_rom_yar(yar,sizeof(yar),out,10,&n,&blocks)==RGDS_ERR_RESOURCE_LIMIT && out[0]==0xcc && n==99 && blocks==99);
    yar[12+first]='X';
    assert(rgds_rom_yar(yar,sizeof(yar),out,sizeof(out),&n,&blocks)==RGDS_ERR_INVALID_ARG && out[0]==0xcc);
    yar[12+first]='Y'; put32(yar+8,(uint32_t)first);
    assert(rgds_rom_yar(yar,sizeof(yar),out,sizeof(out),&n,&blocks)==RGDS_ERR_INVALID_ARG);
    put32(yar,0); assert(rgds_rom_yar(yar,4,NULL,0,&n,&blocks)==RGDS_OK && !n && !blocks);
    uint8_t rom[512]={0}; memcpy(rom+256,"raw!",4); size_t clen=literal(rom+300,"hello");
    row(rom+32,0,4,256,0); row(rom+48,4,9,300,(uint32_t)(300+clen)); row(rom+64,9,12,UINT32_MAX,UINT32_MAX);
    rgds_rom_dma_entry_t e[3]; memset(e,0,sizeof(e));
    assert(rgds_rom_dma_parse(rom,sizeof(rom),32,NULL,0,&n)==RGDS_OK && n==3);
    assert(rgds_rom_dma_parse(rom,sizeof(rom),32,e,3,&n)==RGDS_OK && e[1].compressed && e[2].syms);
    assert(rgds_rom_dma_extract(rom,sizeof(rom),e,out,sizeof(out),&n)==RGDS_OK && n==4 && !memcmp(out,"raw!",4));
    assert(rgds_rom_dma_extract(rom,sizeof(rom),e+1,out,sizeof(out),&n)==RGDS_OK && n==5 && !memcmp(out,"hello",5));
    assert(rgds_rom_dma_extract(rom,sizeof(rom),e+2,out,sizeof(out),&n)==RGDS_ERR_UNIMPLEMENTED);
    memset(out,0xcc,sizeof(out)); ++e[1].vrom_end;
    assert(rgds_rom_dma_extract(rom,sizeof(rom),e+1,out,sizeof(out),&n)==RGDS_ERR_INVALID_ARG && out[0]==0xcc);
    n=99; e[0].vrom_start=99;
    assert(rgds_rom_dma_parse(rom,sizeof(rom),32,e,2,&n)==RGDS_ERR_RESOURCE_LIMIT && n==99 && e[0].vrom_start==99);
    assert(rgds_rom_dma_parse(rom,80,32,e,3,&n)==RGDS_ERR_INVALID_ARG && n==99);
    put32(rom+76,0);
    assert(rgds_rom_dma_parse(rom,sizeof(rom),32,e,3,&n)==RGDS_ERR_INVALID_ARG && n==99 && e[0].vrom_start==99);
    puts("PASS: native Yaz0, donor YAR, DMA SYMS, atomic rejection and bounds");
    return 0;
}
