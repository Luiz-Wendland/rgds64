#define _GNU_SOURCE
#include "oot_gpu_hooks.h"
#include "capture.h"
#include "sequence.h"
#include "fi_replay.h"
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <string.h>
#include <time.h>

#define BASE OOT_CAPTURE_BASE
#define SPAN OOT_CAPTURE_SPAN
#define FRAME_BYTES (320u*240u*4u)
#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif
static void write32(FILE *f,uint32_t n){
    uint8_t b[4]={(uint8_t)n,(uint8_t)(n>>8),(uint8_t)(n>>16),(uint8_t)(n>>24)};
    fwrite(b,1,4,f);
}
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
static int parse_probe(const char *s,int *x,int *y){
    char *end;long px=strtol(s,&end,10);
    if(end==s||*end!=','||px<0||px>=320)return 0;
    const char *ys=end+1;long py=strtol(ys,&end,10);
    if(end==ys||*end||py<0||py>=240)return 0;
    *x=(int)px;*y=(int)py;return 1;
}
/* Repeat one capture in a single EGL context. The legacy repeat keeps
 * programs only; resident also keeps CPU/GPU texture caches and target
 * storage. Both restore captured RAM and logical framebuffer state.
 * Neither workload represents gameplay FPS. */
static int repeat_capture(rg64 *renderer,void *mem,const GxCapState *st,uint32_t dl,
                          unsigned repeat,int profile,int resident,const char *output){
    uint8_t *ram=malloc(SPAN),*reference=malloc(FRAME_BYTES);
    if(!ram||!reference){free(ram);free(reference);return 0;}
    memcpy(ram,mem,SPAN);
    gx_rdp_init();
    /* Snapshot before restoring capture state: no decoded texture pointers. */
    GxState initial=gx;
    uint32_t target=0;
    int ok=1;
    for(unsigned i=0;i<repeat&&ok;++i){
        double t=oot_gpu_now_ms();
        if(i){
            if(!oot_gpu_release_frame(resident)){ok=0;break;}
            if(!resident)gx_tex_flush();
            memcpy(mem,ram,SPAN);
            gx=initial;
            if(resident)oot_gpu_reset_cpu_texture_memo();
        }
        gx_cap_load(st);gx_hr_pass_begin();
        if(!oot_gpu_start(renderer)){ok=0;break;}
        double reset_ms=oot_gpu_now_ms()-t;
        rg64_stats before={0},after={0};
        if(!rg64_get_stats(renderer,&before)||
           !oot_gpu_diagnostics(profile,0,OOT_DIAG_NORMAL)){ok=0;break;}
        unsigned decodes_before=gx_stN[0];
        uint64_t decode_ns_before=gx_stNs[0];
        t=oot_gpu_now_ms();
        ok=gx_render(dl,NULL)==0&&gx.nBad==0;
        double submit_ms=oot_gpu_now_ms()-t;
        oot_gpu_timing stages={0};
        if(!ok||!oot_gpu_finish(NULL,&stages)||!rg64_get_stats(renderer,&after)){ok=0;break;}
        size_t size=0;uint32_t actual_target=0;
        const uint8_t *pixels=oot_gpu_frame(&size,&actual_target);
        if(!pixels||size!=FRAME_BYTES){ok=0;break;}
        if(!i){memcpy(reference,pixels,size);target=actual_target;}
        else if(target!=actual_target||memcmp(reference,pixels,size)!=0){
            fprintf(stderr,"repeat %u: RGBA or output target differs from first iteration\n",i+1);
            ok=0;break;
        }
        printf("Repeat wall ms: iteration=%u phase=%s reset=%.3f interpret_submit=%.3f "
            "flush_target=%.3f gpu_wait=%.3f readback=%.3f shader_hits=%llu shader_misses=%llu "
            "draws=%llu upload_bytes=%llu readbacks=%llu rgba_match=1 "
            "resident=%d cpu_texture_decodes=%u cpu_texture_decode_ms=%.3f "
            "program_binds=%llu texture_binds=%llu uniform_updates=%llu vertex_orphans=%llu\n",
            i+1,i?"warm":"cold",reset_ms,submit_ms,stages.flush_ms,stages.wait_ms,stages.readback_ms,
            (unsigned long long)(after.shader_hits-before.shader_hits),
            (unsigned long long)(after.shader_misses-before.shader_misses),
            (unsigned long long)(after.draw_calls-before.draw_calls),
            (unsigned long long)(after.upload_bytes-before.upload_bytes),
            (unsigned long long)(after.readbacks-before.readbacks),resident,
            gx_stN[0]-decodes_before,(gx_stNs[0]-decode_ns_before)/1e6,
            (unsigned long long)(after.program_binds-before.program_binds),
            (unsigned long long)(after.texture_binds-before.texture_binds),
            (unsigned long long)(after.uniform_updates-before.uniform_updates),
            (unsigned long long)(after.vertex_orphans-before.vertex_orphans));
    }
    if(ok)ok=oot_gpu_write_ppm(output);
    free(reference);free(ram);
    return ok;
}
static int parse_repeat(const char *s,unsigned *count){
    char *end;long n=strtol(s,&end,10);
    if(end==s||*end||n<2||n>100)return 0;
    *count=(unsigned)n;return 1;
}
int oot_gpu_decal_selftest(void);
int main(int argc,char **argv){
    if(argc>1&&!strcmp(argv[1],"--sequence"))return oot_sequence_cli(argc,argv);
    if(argc==2&&!strcmp(argv[1],"--selftest-decal"))return oot_gpu_decal_selftest()?0:1;
    if(argc==3&&!strcmp(argv[1],"--fixture"))return fixture(argv[2])?0:1;
    int arg=1,px=-1,py=-1,timing=0;
    const char *fi_path=NULL;
    unsigned repeat=0;
    int profile=0,resident=0,inspect=0,experiment=OOT_DIAG_NORMAL;
    if(argc>1&&!strcmp(argv[1],"--interpolation")){
        if(argc!=5)return 2;
        fi_path=argv[2];arg=3;
    }else if(argc>1&&!strcmp(argv[1],"--probe")){
        if(argc!=5||!parse_probe(argv[2],&px,&py)){fprintf(stderr,"invalid probe: expected X,Y within 320x240\n");return 2;}
        arg=3;
    }else if(argc>1&&!strcmp(argv[1],"--timing")){arg=2;timing=1;}
    else if(argc>1&&(!strcmp(argv[1],"--repeat")||!strcmp(argv[1],"--profile")||
                     !strcmp(argv[1],"--resident")||!strcmp(argv[1],"--resident-profile"))){
        if(argc!=5||!parse_repeat(argv[2],&repeat)){fprintf(stderr,"invalid repeat: expected 2..100\n");return 2;}
        resident=!strcmp(argv[1],"--resident")||!strcmp(argv[1],"--resident-profile");
        profile=!strcmp(argv[1],"--profile")||!strcmp(argv[1],"--resident-profile");arg=3;
    }else if(argc>1&&!strcmp(argv[1],"--inspect")){
        inspect=1;arg=2;
    }else if(argc>1&&!strcmp(argv[1],"--experiment")){
        if(argc!=5){fprintf(stderr,"experiment requires a name, capture and output\n");return 2;}
        if(!strcmp(argv[2],"decal-no-depth"))experiment=OOT_DIAG_DECAL_NO_DEPTH;
        else if(!strcmp(argv[2],"decal-no-alpha"))experiment=OOT_DIAG_DECAL_NO_ALPHA;
        else if(!strcmp(argv[2],"skip-blended-fill"))experiment=OOT_DIAG_SKIP_BLENDED_FILL;
        else if(!strcmp(argv[2],"decal-tolerance"))experiment=OOT_DIAG_DECAL_TOLERANCE;
        else{fprintf(stderr,"unknown diagnostic experiment\n");return 2;}
        arg=3;
    }
    if(argc-arg!=2||argv[arg][0]=='-'){
        fprintf(stderr,"usage: %s [--interpolation FILE | --probe X,Y | --timing | --repeat N | --profile N | --resident N | --resident-profile N | --inspect | --experiment NAME] trusted-local.cap output.ppm\n",argv[0]);return 2;
    }
    double t=timing?oot_gpu_now_ms():0,load_ms=0,egl_ms=0,setup_ms=0,submit_ms=0;
    oot_capture capture;
    if(!oot_capture_read(argv[arg],&capture))return 1;
    void *mem=oot_capture_map();
    if(!mem||!oot_capture_restore(mem,&capture)){
        oot_capture_unmap(mem);oot_capture_free(&capture);return 1;
    }
    uint32_t dl=capture.dl,end=capture.end;
    GxCapState st=capture.state;
    oot_capture_free(&capture);
    int ok=1;
    if(timing){load_ms=oot_gpu_now_ms()-t;t=oot_gpu_now_ms();}
    char error[1024];rg64 *r=rg64_create(320,240,error,sizeof error);
    if(!r){fprintf(stderr,"%s\n",error);oot_capture_unmap(mem);return 1;}
    if(timing){egl_ms=oot_gpu_now_ms()-t;t=oot_gpu_now_ms();}
    printf("renderer: %s\n",rg64_gpu_name(r));
    gx_ram_end=end;gx_hr_max=gx_hr_max_opt=320;gx_hr_fixo=1;
    gx_fast=0;gx_brilho=0;gx_pontilhado=0;
    if(repeat){
        /* Register ownership even if snapshot allocation fails. */
        oot_gpu_start(r);
        ok=repeat_capture(r,mem,&st,dl,repeat,profile,resident,argv[arg+1]);
        oot_gpu_stop();oot_capture_unmap(mem);
        if(!ok)fprintf(stderr,"repeat replay failed; no validated output\n");
        return ok?0:1;
    }
    gx_rdp_init();gx_cap_load(&st);gx_hr_pass_begin();
    oot_gpu_start(r);
    if(!oot_gpu_diagnostics(0,inspect,experiment)||(px>=0&&!oot_gpu_set_probe(px,py))){
        oot_gpu_stop();oot_capture_unmap(mem);return 2;
    }
    if(timing){setup_ms=oot_gpu_now_ms()-t;t=oot_gpu_now_ms();}
    if(fi_path&&!oot_fi_replay_open(fi_path,dl,end)){
        fprintf(stderr,"invalid or mismatched FI sidecar\n");
        oot_gpu_stop();oot_capture_unmap(mem);return 2;
    }
    ok=gx_render(dl,NULL)==0&&gx.nBad==0;
    oot_fi_replay_close();
    if(timing)submit_ms=oot_gpu_now_ms()-t;
    oot_gpu_timing stages={0};
    ok=ok&&oot_gpu_finish(argv[arg+1],timing?&stages:NULL);
    if(ok&&timing)printf("Cold replay wall ms: capture_load=%.3f egl_create=%.3f setup=%.3f "
        "interpret_submit=%.3f flush_target=%.3f gpu_wait=%.3f readback=%.3f ppm_write=%.3f\n",
        load_ms,egl_ms,setup_ms,submit_ms,stages.flush_ms,stages.wait_ms,stages.readback_ms,stages.write_ms);
    oot_gpu_stop();oot_capture_unmap(mem);
    if(!ok)fprintf(stderr,"replay failed; no validated output\n");
    return ok?0:1;
}
