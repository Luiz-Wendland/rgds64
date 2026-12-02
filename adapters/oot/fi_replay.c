#include "fi_replay.h"
#include "rg64_fi_wire.h"
#include "gfx_priv.h"
#include <stdio.h>
#include <stdlib.h>
static const rg64_fi_packet *active;
static rg64_fi_packet *owned;
static uint32_t address(const void *p){
    uintptr_t a=(uintptr_t)p;return a>UINT32_MAX?0:(uint32_t)a;
}
static const float *mtx(const void *p){return rg64_fi_mtx(active,address(p));}
static const void *vtx(const void *p,unsigned bytes){return rg64_fi_vtx(active,address(p),bytes);}
static int tile(const void *p,uint32_t *w0,uint32_t *w1){
    const rg64_fi_tile *t=rg64_fi_scroll(active,address(p));
    if(!t)return 0;*w0=t->w0;*w1=t->w1;return 1;
}
static const uint32_t *cmd(const void *p){return rg64_fi_cmd(active,address(p));}
int oot_fi_bind(const rg64_fi_packet *p,uint32_t dl,uint32_t end){
    if(active||gx_mtx_lookup||gx_vtx_lookup||gx_tile_lookup||gx_cmd_lookup||
       !rg64_fi_validate(p)||p->dl!=dl||p->end!=end)return 0;
    active=p;gx_mtx_lookup=mtx;gx_vtx_lookup=vtx;gx_tile_lookup=tile;gx_cmd_lookup=cmd;
    return 1;
}
int oot_fi_replay_open(const char *path,uint32_t dl,uint32_t end){
    FILE *f=fopen(path,"rb");if(!f)return 0;
    rg64_fi_packet *p=malloc(sizeof *p);
    int ok=p&&fread(p,1,sizeof *p,f)==sizeof *p&&fgetc(f)==EOF&&!ferror(f)&&
           oot_fi_bind(p,dl,end);
    fclose(f);
    if(!ok){free(p);return 0;}
    owned=p;
    fprintf(stderr,"[fi-replay] step=%u/3 matrices=%u skins=%u tiles=%u commands=%u\n",
            p->step,p->matrices,p->skins,p->tiles,p->commands);
    return 1;
}
void oot_fi_replay_close(void){
    if(!active)return;
    gx_mtx_lookup=NULL;gx_vtx_lookup=NULL;gx_tile_lookup=NULL;gx_cmd_lookup=NULL;
    free(owned);owned=NULL;active=NULL;
}
