#include "rg64_fi_wire.h"
#include <stdio.h>
#include <stdlib.h>
#define CHECK(x) do {if(!(x)){fprintf(stderr,"FI line %d: %s\n",__LINE__,#x);free(p);return 1;}}while(0)
int main(void){
    rg64_fi_packet *p=calloc(1,sizeof *p);if(!p)return 1;
    p->magic=RG64_FI_MAGIC;p->version=RG64_FI_VERSION;p->dl=RG64_FI_BASE;p->end=p->dl+RG64_FI_SPAN;
    p->step=1;p->matrices=1;p->matrix[0].addr=p->dl+0x1000;p->matrix[0].matrix[0]=2.f;
    p->skins=1;p->skin[0]=(rg64_fi_skin){p->dl+0x2000,32,0};p->vertex_bytes=32;p->vertices[16]=7;
    p->tiles=1;p->tile[0]=(rg64_fi_tile){p->dl+0x3000,0xf2000000u,5};
    p->commands=1;p->command[0].addr=p->dl+0x4000;p->command[0].words[0]=0xfa000000u;
    CHECK(rg64_fi_validate(p));
    CHECK(rg64_fi_mtx(p,p->dl+0x1000)[0]==2.f);
    CHECK(!rg64_fi_mtx(p,p->dl+0x1008));
    CHECK(*(const uint8_t*)rg64_fi_vtx(p,p->dl+0x2010,16)==7);
    CHECK(!rg64_fi_vtx(p,p->dl+0x2010,17));
    CHECK(rg64_fi_scroll(p,p->dl+0x3000)->w1==5);
    CHECK(rg64_fi_cmd(p,p->dl+0x4000)[0]==0xfa000000u);
    p->matrix[0].matrix[0]=NAN;CHECK(!rg64_fi_validate(p));p->matrix[0].matrix[0]=2.f;
    p->skin[0].bytes=48;CHECK(!rg64_fi_validate(p));p->skin[0].bytes=32;
    p->commands=RG64_FI_CMD_MAX+1;CHECK(!rg64_fi_validate(p));p->commands=1;
    p->command[0].words[0]=0x01000000u;CHECK(!rg64_fi_validate(p));
    free(p);puts("Fixed-width FI replay transport and range guards passed");return 0;
}
