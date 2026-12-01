#define _GNU_SOURCE
#include "oot_gpu_hooks.h"
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <string.h>
#include <time.h>

#define BASE 0x80000000u
#define SPAN (16u<<20)
#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif
static uint32_t read32(const uint8_t *p){
    return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);
}
static void write32(FILE *f,uint32_t n){
    uint8_t b[4]={(uint8_t)n,(uint8_t)(n>>8),(uint8_t)(n>>16),(uint8_t)(n>>24)};
    fwrite(b,1,4,f);
}
/* Same optional HD hooks as the donor replay, disabled for this native test. */
GxTex *gx_hd_lookup(GxTex *tx,const GxTile *tl,const uint8_t *src,unsigned stride){
    (void)tx;(void)tl;(void)src;(void)stride;return NULL;
}
void gx_hd_free(GxTex *h){(void)h;}
static int fixture(const char *path){
    /* A synthetic native F3DZEX2 capture. One full red fill and one green
       triangle with identity matrices. No ROM or extracted assets. */
    GxCapState st={0};
    st.cimgAddr=BASE+0x10000;st.cimgWidth=320;st.cimgFmt=0;st.cimgSiz=2;
    st.scissorX1=320;st.scissorY1=240;
    st.texScaleS=st.texScaleT=1.f;
    st.omH=GX_CYC_FILL<<GX_CYC_SHIFT;
    const uint32_t dl[]={
        ((uint32_t)GX_SETFILLCOLOR<<24),0xf801f801u,
        ((uint32_t)GX_FILLRECT<<24)|(319u*4u<<12)|(239u*4u),0,
        ((uint32_t)GX_RDPSETOTHERMODE<<24),0,
        ((uint32_t)GX_SETCOMBINE<<24)|(15u<<5)|31u,
            (15u<<24)|(7u<<21)|(7u<<18)|(4u<<6)|(7u<<3)|4u,
        ((uint32_t)GX_VTX<<24)|(3u<<12)|6u,0x1000,
        ((uint32_t)GX_TRI1<<24)|(0u<<16)|(2u<<8)|4u,0,
        ((uint32_t)GX_ENDDL<<24),0
    };
    uint8_t page[4096]={0};FILE *f=fopen(path,"wb");
    if(!f)return 0;
    fwrite("OOTCAP1",1,8,f);write32(f,BASE);write32(f,BASE+SPAN);
    write32(f,sizeof st);write32(f,2);
    fwrite(&st,1,sizeof st,f);
    memcpy(page,dl,sizeof dl);write32(f,BASE);fwrite(page,1,sizeof page,f);
    memset(page,0,sizeof page);
    int16_t pos[3][3]={{-1,-1,0},{1,-1,0},{0,1,0}};
    for(int i=0;i<3;++i){
        memcpy(page+i*16,pos[i],6);page[i*16+13]=255;page[i*16+15]=255;
    }
    write32(f,BASE+0x1000);fwrite(page,1,sizeof page,f);
    return fclose(f)==0;
}
double oot_gpu_now_ms(void){
    struct timespec ts;
    if(clock_gettime(CLOCK_MONOTONIC,&ts)!=0)return 0;
    return ts.tv_sec*1000.0+ts.tv_nsec/1000000.0;
}
static int parse_probe(const char *s,int *x,int *y){
    char *end;long px=strtol(s,&end,10);
    if(end==s||*end!=','||px<0||px>=320)return 0;
    const char *ys=end+1;long py=strtol(ys,&end,10);
    if(end==ys||*end||py<0||py>=240)return 0;
    *x=(int)px;*y=(int)py;return 1;
}
int main(int argc,char **argv){
    if(argc==3&&!strcmp(argv[1],"--fixture"))return fixture(argv[2])?0:1;
    int arg=1,px=-1,py=-1,timing=0;
    if(argc>1&&!strcmp(argv[1],"--probe")){
        if(argc!=5||!parse_probe(argv[2],&px,&py)){fprintf(stderr,"invalid probe: expected X,Y within 320x240\n");return 2;}
        arg=3;
    }else if(argc>1&&!strcmp(argv[1],"--timing")){arg=2;timing=1;}
    if(argc-arg!=2||argv[arg][0]=='-'){fprintf(stderr,"usage: %s [--probe X,Y | --timing] trusted-local.cap output.ppm\n",argv[0]);return 2;}
    double t=timing?oot_gpu_now_ms():0,load_ms=0,egl_ms=0,setup_ms=0,submit_ms=0;
    /* The capture reader bounds its own allocations and page writes. The
       inherited interpreter is not a sandbox: only run trusted local captures. */
    FILE *f=fopen(argv[arg],"rb");uint8_t header[24];
    if(!f||fread(header,1,sizeof header,f)!=sizeof header||memcmp(header,"OOTCAP1",8)){
        if(f)fclose(f);fprintf(stderr,"invalid capture\n");return 1;
    }
    uint32_t dl=read32(header+8),end=read32(header+12),size=read32(header+16),n=read32(header+20);
    GxCapState st;
    if(dl<BASE||dl>=end||(dl&7)||end<=BASE||end>BASE+SPAN||n>SPAN/4096||
       size!=sizeof st||fread(&st,1,sizeof st,f)!=sizeof st){
        fclose(f);fprintf(stderr,"unsupported capture header/state\n");return 1;
    }
    void *mem=mmap((void *)(uintptr_t)BASE,SPAN,PROT_READ|PROT_WRITE,
                   MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0);
    if(mem==MAP_FAILED||(uintptr_t)mem!=BASE){
        if(mem!=MAP_FAILED)munmap(mem,SPAN);fclose(f);
        fprintf(stderr,"cannot map capture memory\n");return 1;
    }
    uint8_t seen[SPAN/4096]={0},addrbuf[4];int ok=1;
    for(uint32_t i=0;i<n;++i){
        if(fread(addrbuf,1,4,f)!=4){ok=0;break;}
        uint32_t addr=read32(addrbuf);
        if(addr<BASE||addr>BASE+SPAN-4096||(addr&4095)||seen[(addr-BASE)/4096]||
           fread((void *)(uintptr_t)addr,1,4096,f)!=4096){ok=0;break;}
        seen[(addr-BASE)/4096]=1;
    }
    if(!seen[(dl-BASE)/4096]||fgetc(f)!=EOF)ok=0;
    fclose(f);
    if(!ok){fprintf(stderr,"invalid capture pages\n");munmap(mem,SPAN);return 1;}
    if(timing){load_ms=oot_gpu_now_ms()-t;t=oot_gpu_now_ms();}
    char error[1024];rg64 *r=rg64_create(320,240,error,sizeof error);
    if(!r){fprintf(stderr,"%s\n",error);munmap(mem,SPAN);return 1;}
    if(timing){egl_ms=oot_gpu_now_ms()-t;t=oot_gpu_now_ms();}
    printf("renderer: %s\n",rg64_gpu_name(r));
    gx_ram_end=end;gx_hr_max=gx_hr_max_opt=320;gx_hr_fixo=1;
    gx_fast=0;gx_brilho=0;gx_pontilhado=0;
    gx_rdp_init();gx_cap_load(&st);gx_hr_pass_begin();
    oot_gpu_start(r);
    if(px>=0&&!oot_gpu_set_probe(px,py)){oot_gpu_stop();munmap(mem,SPAN);return 2;}
    if(timing){setup_ms=oot_gpu_now_ms()-t;t=oot_gpu_now_ms();}
    ok=gx_render(dl,NULL)==0&&gx.nBad==0;
    if(timing)submit_ms=oot_gpu_now_ms()-t;
    oot_gpu_timing stages={0};
    ok=ok&&oot_gpu_finish(argv[arg+1],timing?&stages:NULL);
    if(ok&&timing)printf("Cold replay wall ms: capture_load=%.3f egl_create=%.3f setup=%.3f "
        "interpret_submit=%.3f flush_target=%.3f gpu_wait=%.3f readback=%.3f ppm_write=%.3f\n",
        load_ms,egl_ms,setup_ms,submit_ms,stages.flush_ms,stages.wait_ms,stages.readback_ms,stages.write_ms);
    oot_gpu_stop();munmap(mem,SPAN);
    if(!ok)fprintf(stderr,"replay failed; no validated output\n");
    return ok?0:1;
}
